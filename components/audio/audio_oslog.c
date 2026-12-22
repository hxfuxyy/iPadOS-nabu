/*
 * audiomxd's own os_log, on the console (included by audio_plugin.c: the plug-in is loaded into audiomxd,
 * so this needs no injected library and no rule in etc/inject.conf).
 *
 * VirtualAudio (/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin), which decides whether our Speaker becomes
 * the built-in speaker port, says why it refuses a device only through os_log ("Could not add PhysicalDevice
 * ID: %lu UID: %s. Reason: %s", "EXCEPTION (std::logic_error) [...]: \"TapStream is enabled by policy but not
 * found\"", ...), subsystem com.apple.coreaudio, categories va_devmgr, va_rtmgr, va_vaport, ... There is no
 * log daemon reading those here, and audiomxd's job has no OS_ACTIVITY_DT_MODE, so none of it reached the
 * live log (audio7-live.log).
 *
 * VirtualAudio is an ordinary Mach-O on disk, not in the shared cache: its calls to _os_log_impl,
 * _os_log_error_impl, _os_log_fault_impl, os_log_type_enabled and os_log_create go through its own
 * __auth_got. Each entry that holds one of those functions is pointed at a wrapper here, which formats the
 * message (the os_log argument buffer: summary byte, count byte, then per argument a descriptor byte -- type
 * in the high nibble -- a size byte and the value) onto standard error, which the audiomxd job sends to
 * /dev/console, and then calls the original, so nothing else changes. Every image of audiomxd outside the
 * shared cache is treated this way (audiomxd itself and the HAL plug-ins), now and when loaded later.
 * Messages of the frameworks in the shared cache (CoreAudio's HAL itself) are not reached by this.
 *
 * Boot-arg audiolog=N (or HAKIOS_AUDIO_OSLOG=N in audiomxd's environment): 0 off; 1 (default) default,
 * error and fault messages; 2 info as well; 3 debug as well (2 and 3 also answer os_log_type_enabled with
 * yes for those levels, in the tapped images only). Rate-limited: a burst of LOG_BURST lines, then
 * LOG_PER_SECOND a second, and each format string at most LOG_PER_FORMAT times in LOG_FORMAT_WINDOW
 * seconds; what is dropped is counted and said.
 */
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <os/lock.h>
#include <os/log.h>
#include <ptrauth.h>
#include <sys/sysctl.h>

#define LOG_BURST               400
#define LOG_PER_SECOND          120
#define LOG_PER_FORMAT          12
#define LOG_FORMAT_WINDOW       10
#define LOG_LINE                1024

typedef void (*os_log_impl_t)(void *, os_log_t, os_log_type_t, const char *, uint8_t *, uint32_t);
typedef os_log_t (*os_log_create_t)(const char *, const char *);
typedef bool (*os_log_type_enabled_t)(os_log_t, os_log_type_t);

static int oslog_level = 1;
static __thread int oslog_busy;

static os_log_impl_t original_impl, original_error_impl, original_fault_impl, original_debug_impl;
static os_log_create_t original_create;
static os_log_type_enabled_t original_type_enabled;

/* ---- which log handle is which category (os_log_create through the tapped images) ---- */

#define LOG_NAMES               256
static struct {
	os_log_t log;
	char name[48];
} log_names[LOG_NAMES];
static unsigned log_names_used;
static os_unfair_lock names_lock = OS_UNFAIR_LOCK_INIT;

static void
remember_log(os_log_t log, const char *subsystem, const char *category)
{
	os_unfair_lock_lock(&names_lock);
	if (log != NULL && log_names_used < LOG_NAMES) {
		log_names[log_names_used].log = log;
		snprintf(log_names[log_names_used].name, sizeof(log_names[0].name), "%s%s%s",
		    category != NULL ? category : "", subsystem != NULL && strcmp(subsystem, "com.apple.coreaudio") != 0 ? "@" : "",
		    subsystem != NULL && strcmp(subsystem, "com.apple.coreaudio") != 0 ? subsystem : "");
		log_names_used++;
	}
	os_unfair_lock_unlock(&names_lock);
}

static const char *
log_name(os_log_t log, void *dso, char *room, size_t size)
{
	Dl_info info;

	if (log == OS_LOG_DEFAULT) {
		goto image;
	}
	os_unfair_lock_lock(&names_lock);
	for (unsigned i = 0; i < log_names_used; i++) {
		if (log_names[i].log == log) {
			snprintf(room, size, "%s", log_names[i].name);
			os_unfair_lock_unlock(&names_lock);
			return room;
		}
	}
	os_unfair_lock_unlock(&names_lock);
image:
	if (dso != NULL && dladdr(dso, &info) && info.dli_fname != NULL) {
		const char *slash = strrchr(info.dli_fname, '/');

		snprintf(room, size, "%s", slash != NULL ? slash + 1 : info.dli_fname);
	} else {
		snprintf(room, size, "-");
	}
	return room;
}

/* ---- rate limit ---- */

static os_unfair_lock rate_lock = OS_UNFAIR_LOCK_INIT;
static uint64_t rate_second;
static unsigned rate_tokens = LOG_BURST;
static unsigned long rate_dropped, rate_dropped_said;
#define FORMAT_SLOTS            64
static struct {
	const char *format;
	uint64_t window;
	unsigned count;
} format_seen[FORMAT_SLOTS];

/* Whether this format may be said now; *dropped: how many lines were dropped since the last summary. */
static bool
rate_allows(const char *format, unsigned long *dropped)
{
	uint64_t now = mach_absolute_time();
	static mach_timebase_info_data_t timebase;
	uint64_t second;
	unsigned slot = (unsigned)(((uintptr_t)format >> 3) % FORMAT_SLOTS);
	bool ok;

	if (timebase.denom == 0) {
		mach_timebase_info(&timebase);
	}
	second = now / (1000000000ULL * timebase.denom / timebase.numer);
	os_unfair_lock_lock(&rate_lock);
	if (second != rate_second) {
		uint64_t refill = rate_second == 0 ? 0 : (second - rate_second) * LOG_PER_SECOND;

		rate_tokens = rate_tokens + refill > LOG_BURST ? LOG_BURST : rate_tokens + (unsigned)refill;
		rate_second = second;
	}
	if (format_seen[slot].format != format || format_seen[slot].window != second / LOG_FORMAT_WINDOW) {
		format_seen[slot].format = format;
		format_seen[slot].window = second / LOG_FORMAT_WINDOW;
		format_seen[slot].count = 0;
	}
	ok = rate_tokens > 0 && format_seen[slot].count < LOG_PER_FORMAT;
	if (ok) {
		rate_tokens--;
		format_seen[slot].count++;
		*dropped = rate_dropped - rate_dropped_said;
		rate_dropped_said = rate_dropped;
	} else {
		rate_dropped++;
		*dropped = 0;
	}
	os_unfair_lock_unlock(&rate_lock);
	return ok;
}

/* ---- the os_log argument buffer ---- */

enum {
	ARG_SCALAR = 0, ARG_COUNT = 1, ARG_STRING = 2, ARG_POINTER = 3, ARG_OBJECT = 4, ARG_WIDE_STRING = 5, ARG_ERRNO = 6,
};

struct args {
	const uint8_t *at, *end;
	unsigned left;
};

struct arg {
	unsigned type, size;
	const uint8_t *data;
};

static bool
next_arg(struct args *a, struct arg *out)
{
	if (a->left == 0 || a->at + 2 > a->end) {
		return false;
	}
	out->type = a->at[0] >> 4;
	out->size = a->at[1];
	out->data = a->at + 2;
	if (out->data + out->size > a->end) {
		a->left = 0;
		return false;
	}
	a->at = out->data + out->size;
	a->left--;
	return true;
}

static uint64_t
arg_unsigned(const struct arg *v)
{
	uint8_t b;
	uint16_t h;
	uint32_t w;
	uint64_t q;

	switch (v->size) {
	case 1:
		memcpy(&b, v->data, 1);
		return b;
	case 2:
		memcpy(&h, v->data, 2);
		return h;
	case 4:
		memcpy(&w, v->data, 4);
		return w;
	case 8:
		memcpy(&q, v->data, 8);
		return q;
	}
	return 0;
}

static int64_t
arg_signed(const struct arg *v)
{
	uint64_t u = arg_unsigned(v);

	switch (v->size) {
	case 1:
		return (int8_t)u;
	case 2:
		return (int16_t)u;
	case 4:
		return (int32_t)u;
	}
	return (int64_t)u;
}

static const void *
arg_pointer(const struct arg *v)
{
	return v->size == sizeof(void *) ? (const void *)(uintptr_t)arg_unsigned(v) : NULL;
}

struct line {
	char text[LOG_LINE];
	size_t used;
};

static void
put(struct line *l, const char *s, size_t n)
{
	if (l->used + n > sizeof(l->text) - 1) {
		n = sizeof(l->text) - 1 - l->used;
	}
	memcpy(l->text + l->used, s, n);
	l->used += n;
	l->text[l->used] = 0;
}

static void
putf(struct line *l, const char *format, ...)
{
	char room[LOG_LINE];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(room, sizeof(room), format, ap);
	va_end(ap);
	if (n > 0) {
		put(l, room, (size_t)n < sizeof(room) ? (size_t)n : sizeof(room) - 1);
	}
}

/* A CF/ObjC object's description (%@). */
static void
put_object(struct line *l, const void *object, const char *spec)
{
	char room[512];
	CFStringRef description;

	if (object == NULL) {
		put(l, "(null)", 6);
		return;
	}
	description = CFCopyDescription((CFTypeRef)object);
	if (description == NULL || !CFStringGetCString(description, room, sizeof(room), kCFStringEncodingUTF8)) {
		snprintf(room, sizeof(room), "<object %p>", object);
	}
	if (description != NULL) {
		CFRelease(description);
	}
	putf(l, spec, room);
}

/* The format with its arguments, as printf would: os_log's annotations ({public}, {bool}, ...) are skipped. */
static void
render(struct line *l, const char *format, const uint8_t *buffer, uint32_t size)
{
	struct args a = { buffer, buffer + size, 0 };
	const char *p = format;

	if (buffer != NULL && size >= 2) {
		a.at = buffer + 2;
		a.left = buffer[1];
	}
	while (*p != 0 && l->used < sizeof(l->text) - 1) {
		const char *percent = strchr(p, '%');
		char spec[32], conversion;
		size_t n = 0;
		int star[2], stars = 0;
		bool longs = false;
		struct arg v;

		if (percent == NULL) {
			put(l, p, strlen(p));
			break;
		}
		put(l, p, (size_t)(percent - p));
		p = percent + 1;
		if (*p == '%') {
			put(l, "%", 1);
			p++;
			continue;
		}
		if (*p == '{') {
			const char *close = strchr(p, '}');

			if (close == NULL) {
				break;
			}
			p = close + 1;
		}
		spec[n++] = '%';
		while (*p != 0 && strchr("-+ #0'", *p) != NULL && n < sizeof(spec) - 8) {
			spec[n++] = *p++;
		}
		for (int part = 0; part < 2; part++) {
			if (part == 1) {
				if (*p != '.') {
					break;
				}
				spec[n++] = *p++;
			}
			if (*p == '*') {
				star[stars++] = next_arg(&a, &v) ? (int)arg_signed(&v) : 0;
				spec[n++] = '*';
				p++;
			} else {
				while (*p >= '0' && *p <= '9' && n < sizeof(spec) - 8) {
					spec[n++] = *p++;
				}
			}
		}
		while (*p != 0 && strchr("hlqjztL", *p) != NULL) {
			longs = longs || *p == 'l' || *p == 'q' || *p == 'j' || *p == 'z' || *p == 't';
			p++;
		}
		conversion = *p;
		if (conversion == 0) {
			break;
		}
		p++;
		if (!next_arg(&a, &v)) {
			put(l, "<?>", 3);
			continue;
		}
		switch (conversion) {
		case 'd':
		case 'i':
			spec[n++] = 'l';
			spec[n++] = 'l';
			spec[n++] = 'd';
			spec[n] = 0;
			if (stars == 2) {
				putf(l, spec, star[0], star[1], (long long)arg_signed(&v));
			} else if (stars == 1) {
				putf(l, spec, star[0], (long long)arg_signed(&v));
			} else {
				putf(l, spec, (long long)arg_signed(&v));
			}
			break;
		case 'u':
		case 'o':
		case 'x':
		case 'X':
		case 'c':
		case 'C':
			if (conversion == 'c' || conversion == 'C') {
				spec[n++] = 'c';
				spec[n] = 0;
				putf(l, spec, (int)arg_unsigned(&v));
				break;
			}
			spec[n++] = 'l';
			spec[n++] = 'l';
			spec[n++] = conversion;
			spec[n] = 0;
			if (stars == 1) {
				putf(l, spec, star[0], (unsigned long long)arg_unsigned(&v));
			} else {
				putf(l, spec, (unsigned long long)arg_unsigned(&v));
			}
			break;
		case 'p':
			putf(l, "%p", arg_pointer(&v));
			break;
		case 'f':
		case 'F':
		case 'e':
		case 'E':
		case 'g':
		case 'G':
		case 'a':
		case 'A': {
			double d = 0;

			if (v.size == sizeof(double)) {
				memcpy(&d, v.data, sizeof(d));
			} else if (v.size == sizeof(float)) {
				float f;

				memcpy(&f, v.data, sizeof(f));
				d = f;
			}
			spec[n++] = conversion;
			spec[n] = 0;
			if (stars == 2) {
				putf(l, spec, star[0], star[1], d);
			} else if (stars == 1) {
				putf(l, spec, star[0], d);
			} else {
				putf(l, spec, d);
			}
			break;
		}
		case 's':
			spec[n++] = 's';
			spec[n] = 0;
			if (v.type == ARG_STRING) {
				const char *s = arg_pointer(&v);

				s = s != NULL ? s : "(null)";
				if (stars == 2) {
					putf(l, spec, star[0], star[1], s);
				} else if (stars == 1) {
					putf(l, spec, star[0], s);
				} else {
					putf(l, spec, s);
				}
			} else {
				put(l, "<?s>", 4);
			}
			break;
		case '@':
			if (v.type == ARG_OBJECT) {
				spec[n++] = 's';
				spec[n] = 0;
				put_object(l, arg_pointer(&v), stars == 0 ? spec : "%s");
			} else {
				put(l, "<?@>", 4);
			}
			break;
		case 'P': {
			const uint8_t *data = arg_pointer(&v);
			int count = stars > 0 ? star[stars - 1] : 0;

			if (data == NULL) {
				put(l, "(null)", 6);
				break;
			}
			for (int i = 0; i < count && i < 32; i++) {
				putf(l, "%02x", data[i]);
			}
			if (count > 32) {
				put(l, "...", 3);
			}
			break;
		}
		case 'm':
			putf(l, "%s", strerror((int)arg_signed(&v)));
			break;
		case 'S':
			put(l, "<wide string>", 13);
			break;
		default:
			putf(l, "<%%%c>", conversion);
			break;
		}
		(void)longs;
	}
}

static void
tap_say(void *dso, os_log_t log, os_log_type_t type, const char *format, const uint8_t *buffer, uint32_t size)
{
	static const char *const levels[] = { "", "info ", "debug " };
	struct line l = { .used = 0 };
	char name[64];
	unsigned long dropped;
	const char *level, *text;

	if (format == NULL || oslog_busy) {
		return;
	}
	if (oslog_level == 0 &&
	    strstr(format, "creating a USB") == NULL &&
	    strstr(format, "USB Device- tearing down") == NULL &&
	    strstr(format, "Could not add PhysicalDevice") == NULL &&
	    strstr(format, "Could not create PhysicalDevice") == NULL &&
	    strstr(format, "PhysicalDevice to add could not be created") == NULL &&
	    strstr(format, "USB audio device has no streams") == NULL &&
	    strstr(format, "Unhandled transport type") == NULL &&
	    strstr(format, "Disallow USB Host Audio Output") == NULL) {
		return;
	}
	if (!rate_allows(format, &dropped)) {
		return;
	}
	oslog_busy = 1;
	level = type == OS_LOG_TYPE_ERROR ? "ERROR " : type == OS_LOG_TYPE_FAULT ? "FAULT " :
	    type <= OS_LOG_TYPE_DEBUG ? levels[type] : "";
	if (dropped != 0) {
		putf(&l, "hakios: oslog: (%lu lines dropped by the rate limit)\n", dropped);
	}
	putf(&l, "hakios: oslog: [%s] %s", log_name(log, dso, name, sizeof(name)), level);
	{
		struct line message = { .used = 0 };

		render(&message, format, buffer, size);
		for (text = message.text; *text == ' '; text++) {
		}
		put(&l, text, strlen(text));
	}
	if (l.used >= sizeof(l.text) - 1) {
		l.used = sizeof(l.text) - 5;
		l.text[l.used] = 0;
		put(&l, "...", 3);
	}
	put(&l, "\n", 1);
	say_put(l.text, l.used);
	oslog_busy = 0;
}

/* ---- the wrappers ---- */

static void
tap_impl(void *dso, os_log_t log, os_log_type_t type, const char *format, uint8_t *buffer, uint32_t size)
{
	tap_say(dso, log, type, format, buffer, size);
	original_impl(dso, log, type, format, buffer, size);
}

static void
tap_error_impl(void *dso, os_log_t log, os_log_type_t type, const char *format, uint8_t *buffer, uint32_t size)
{
	tap_say(dso, log, type, format, buffer, size);
	original_error_impl(dso, log, type, format, buffer, size);
}

static void
tap_fault_impl(void *dso, os_log_t log, os_log_type_t type, const char *format, uint8_t *buffer, uint32_t size)
{
	tap_say(dso, log, type, format, buffer, size);
	original_fault_impl(dso, log, type, format, buffer, size);
}

static void
tap_debug_impl(void *dso, os_log_t log, os_log_type_t type, const char *format, uint8_t *buffer, uint32_t size)
{
	tap_say(dso, log, type, format, buffer, size);
	original_debug_impl(dso, log, type, format, buffer, size);
}

static os_log_t
tap_create(const char *subsystem, const char *category)
{
	os_log_t log = original_create(subsystem, category);

	remember_log(log, subsystem, category);
	return log;
}

static bool
tap_type_enabled(os_log_t log, os_log_type_t type)
{
	if ((type == OS_LOG_TYPE_INFO && oslog_level >= 2) || (type == OS_LOG_TYPE_DEBUG && oslog_level >= 3)) {
		return true;
	}
	return original_type_enabled(log, type);
}

#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
typedef OSStatus (*hal_listener_t)(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *);
typedef OSStatus (*hal_listener_change_t)(AudioObjectID, const AudioObjectPropertyAddress *, hal_listener_t, void *);
typedef OSStatus (*hal_get_data_t)(AudioObjectID, const AudioObjectPropertyAddress *, UInt32, const void *, UInt32 *, void *);
typedef OSStatus (*hal_get_size_t)(AudioObjectID, const AudioObjectPropertyAddress *, UInt32, const void *, UInt32 *);

static const AudioObjectPropertyAddress physical_devices = { 'rdv#', kAudioObjectPropertyScopeGlobal, 0 };
static hal_listener_change_t original_add_listener, original_remove_listener;
static hal_get_data_t hal_get_data;
static hal_get_size_t hal_get_size;
static pthread_mutex_t route_listener_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	hal_listener_t callback;
	void *context;
} route_listeners[8];
static unsigned route_listener_count;
static bool route_listener_hooks;

static bool
is_physical_devices_address(AudioObjectID object, const AudioObjectPropertyAddress *address)
{
	return object == 1 && address != NULL && address->mSelector == physical_devices.mSelector &&
	       address->mScope == physical_devices.mScope && address->mElement == physical_devices.mElement;
}

static bool
usb_route_listener_ready(void)
{
	pthread_mutex_lock(&route_listener_lock);
	bool ready = route_listener_hooks && route_listener_count != 0;
	pthread_mutex_unlock(&route_listener_lock);
	return ready;
}

static OSStatus
virtual_audio_add_listener(AudioObjectID object, const AudioObjectPropertyAddress *address, hal_listener_t callback, void *context)
{
	OSStatus status = original_add_listener(object, address, callback, context);
	if (callback == NULL || !is_physical_devices_address(object, address))
		return status;
	if (status != 0) {
		say("hakios: audio: VirtualAudio rdv# listener status=%d\n", (int)status);
		return status;
	}

	pthread_mutex_lock(&route_listener_lock);
	unsigned slot = sizeof(route_listeners) / sizeof(route_listeners[0]);
	for (unsigned i = 0; i < sizeof(route_listeners) / sizeof(route_listeners[0]); i++) {
		if (route_listeners[i].callback == callback && route_listeners[i].context == context) {
			slot = i;
			break;
		}
		if (route_listeners[i].callback == NULL && slot == sizeof(route_listeners) / sizeof(route_listeners[0]))
			slot = i;
	}
	bool added = slot < sizeof(route_listeners) / sizeof(route_listeners[0]) && route_listeners[slot].callback == NULL;
	if (added) {
		route_listeners[slot].callback = callback;
		route_listeners[slot].context = context;
		route_listener_count++;
	}
	pthread_mutex_unlock(&route_listener_lock);
	if (added)
		say("hakios: audio: VirtualAudio rdv# listener registered\n");
	return status;
}

static OSStatus
virtual_audio_remove_listener(AudioObjectID object, const AudioObjectPropertyAddress *address, hal_listener_t callback, void *context)
{
	if (callback != NULL && is_physical_devices_address(object, address)) {
		pthread_mutex_lock(&route_listener_lock);
		for (unsigned i = 0; i < sizeof(route_listeners) / sizeof(route_listeners[0]); i++) {
			if (route_listeners[i].callback == callback && route_listeners[i].context == context) {
				route_listeners[i].callback = NULL;
				route_listeners[i].context = NULL;
				route_listener_count--;
				break;
			}
		}
		pthread_mutex_unlock(&route_listener_lock);
	}
	return original_remove_listener(object, address, callback, context);
}

static bool
refresh_usb_route(uint32_t generation, CFStringRef expected)
{
	const AudioObjectPropertyAddress uid_address = { kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, 0 };
	AudioObjectID ids[256];
	UInt32 bytes = 0;
	struct usb_route_snapshot snapshot = { 0 };
	OSStatus status = kAudioHardwareUnsupportedOperationError;
	unsigned refreshed = 0;

	if (hal_get_size != NULL && hal_get_data != NULL) {
		status = hal_get_size(1, &physical_devices, 0, NULL, &bytes);
		if (status == 0 && bytes < sizeof(ids) && bytes % sizeof(ids[0]) == 0) {
			bytes = sizeof(ids);
			status = hal_get_data(1, &physical_devices, 0, NULL, &bytes, ids);
			if (status == 0 && bytes < sizeof(ids) && bytes % sizeof(ids[0]) == 0) {
				snapshot.complete = true;
				for (unsigned i = 0; i < bytes / sizeof(ids[0]); i++) {
					CFStringRef uid = NULL;
					UInt32 size = sizeof(uid);
					OSStatus uid_status = hal_get_data(ids[i], &uid_address, 0, NULL, &size, &uid);
					if (uid_status != 0 || size != sizeof(uid) || uid == NULL) {
						snapshot.complete = false;
						continue;
					}
					if (CFEqual(uid, CFSTR("HakiosUSBAudio")) || CFStringHasPrefix(uid, CFSTR("HakiosUSBAudio-"))) {
						snapshot.usb_count++;
						if (expected != NULL && CFEqual(uid, expected))
							snapshot.matching_id = ids[i];
					}
					CFRelease(uid);
				}
			}
		}
	}
	if (usb_route_snapshot_ready(&snapshot, expected != NULL)) {
		pthread_mutex_lock(&route_listener_lock);
		if (route_listener_hooks) {
			for (unsigned i = 0; i < sizeof(route_listeners) / sizeof(route_listeners[0]); i++) {
				if (route_listeners[i].callback != NULL &&
				    route_listeners[i].callback(1, 1, &physical_devices, route_listeners[i].context) == 0)
					refreshed++;
			}
		}
		pthread_mutex_unlock(&route_listener_lock);
	}
	say("hakios: audio: USB physical rdv# gen=%u status=%d complete=%u usb=%u id=%u refresh=%u\n",
	    generation, (int)status, (unsigned)snapshot.complete, snapshot.usb_count, snapshot.matching_id, refreshed);
	return refreshed != 0;
}
#endif

#if defined(HAKIOS_AUDIO_NABU) || defined(HAKIOS_AUDIO_IPAD9)
static bool (*original_gestalt_bool)(CFStringRef);

static bool
virtual_audio_gestalt_bool(CFStringRef key)
{
	if (key != NULL && CFEqual(key, CFSTR("DeviceSupportsHaptics"))) {
		static bool logged;
		if (!__atomic_exchange_n(&logged, true, __ATOMIC_RELAXED))
			say("hakios: audio: VirtualAudio DeviceSupportsHaptics = false\n");
		return false;
	}
	return original_gestalt_bool(key);
}
#endif

/* ---- pointing the images' GOT entries at the wrappers ---- */

static struct tap_target {
	const char *symbol;
	void **original;
	void *replacement;
	int minimum_level;
	uintptr_t address;
	unsigned slots;
	bool virtual_audio_only;
	bool usb_route_only;
} targets[] = {
	{ "_os_log_impl", (void **)&original_impl, (void *)tap_impl, 1, 0, 0, false, false },
	{ "_os_log_error_impl", (void **)&original_error_impl, (void *)tap_error_impl, 1, 0, 0, false, false },
	{ "_os_log_fault_impl", (void **)&original_fault_impl, (void *)tap_fault_impl, 1, 0, 0, false, false },
	{ "_os_log_debug_impl", (void **)&original_debug_impl, (void *)tap_debug_impl, 1, 0, 0, false, false },
	{ "os_log_create", (void **)&original_create, (void *)tap_create, 1, 0, 0, false, false },
	{ "os_log_type_enabled", (void **)&original_type_enabled, (void *)tap_type_enabled, 2, 0, 0, false, false },
#if defined(HAKIOS_AUDIO_NABU) || defined(HAKIOS_AUDIO_IPAD9)
	{ "MGGetBoolAnswer", (void **)&original_gestalt_bool, (void *)virtual_audio_gestalt_bool, 0, 0, 0, true, false },
#endif
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	{ "AudioObjectAddPropertyListener", (void **)&original_add_listener, (void *)virtual_audio_add_listener, 0, 0, 0, true, true },
	{ "AudioObjectRemovePropertyListener", (void **)&original_remove_listener, (void *)virtual_audio_remove_listener, 0, 0, 0, true, true },
#endif
};
#define TARGETS                 (sizeof(targets) / sizeof(targets[0]))

static const struct mach_header_64 *own_image;

static bool
trace_usb_routes(void)
{
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	return true;
#else
	return false;
#endif
}

static bool
writable_page(uintptr_t at)
{
	vm_address_t page = (vm_address_t)at & ~(vm_address_t)(vm_page_size - 1);

	return vm_protect(mach_task_self(), page, vm_page_size, FALSE,
	           VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) == KERN_SUCCESS;
}

static void
readonly_page(uintptr_t at)
{
	vm_address_t page = (vm_address_t)at & ~(vm_address_t)(vm_page_size - 1);

	vm_protect(mach_task_self(), page, vm_page_size, FALSE, VM_PROT_READ);
}

/* The entries of one pointer section that hold a target, redirected. Returns how many. */
static unsigned
tap_section(const struct section_64 *s, intptr_t slide, bool constant, bool virtual_audio)
{
	uintptr_t *slot = (uintptr_t *)(s->addr + (uintptr_t)slide);
	size_t count = s->size / sizeof(uintptr_t);
	unsigned done = 0;

	for (size_t i = 0; i < count; i++) {
		uintptr_t raw = slot[i];
		uintptr_t plain = (uintptr_t)ptrauth_strip((void *)raw, ptrauth_key_asia);

		for (unsigned t = 0; t < TARGETS; t++) {
			uintptr_t replacement, expected;
			bool usb_log = oslog_level == 0 && virtual_audio && trace_usb_routes() &&
			    (targets[t].replacement == (void *)tap_impl || targets[t].replacement == (void *)tap_error_impl);

			if (targets[t].address == 0 || plain != targets[t].address ||
			    (oslog_level < targets[t].minimum_level && !usb_log) ||
			    (targets[t].virtual_audio_only && !virtual_audio)) {
				continue;
			}
			replacement = (uintptr_t)ptrauth_strip(targets[t].replacement, ptrauth_key_function_pointer);
			if (raw != plain) {
				expected = (uintptr_t)ptrauth_sign_unauthenticated((void *)plain, ptrauth_key_asia, &slot[i]);
				if (expected != raw) {
					say("hakios: oslog: %s at %p signed some other way; left alone\n", targets[t].symbol, (void *)&slot[i]);
					break;
				}
				replacement = (uintptr_t)ptrauth_sign_unauthenticated((void *)replacement, ptrauth_key_asia, &slot[i]);
			}
			if (constant && !writable_page((uintptr_t)&slot[i])) {
				say("hakios: oslog: %s at %p: the page cannot be made writable\n", targets[t].symbol, (void *)&slot[i]);
				break;
			}
			slot[i] = replacement;
			if (constant) {
				readonly_page((uintptr_t)&slot[i]);
			}
			targets[t].slots++;
			done++;
			break;
		}
	}
	return done;
}

static void
tap_image(const struct mach_header *header, intptr_t slide)
{
	const struct mach_header_64 *mh = (const struct mach_header_64 *)header;
	const struct load_command *lc;
	unsigned done = 0;
	Dl_info info;

	if (mh->magic != MH_MAGIC_64 || (mh->flags & MH_DYLIB_IN_CACHE) != 0 || mh == own_image) {
		return;
	}
	const char *path = dladdr(mh, &info) && info.dli_fname != NULL ? info.dli_fname : "";
	bool virtual_audio = strstr(path, "/VirtualAudio.plugin/VirtualAudio") != NULL;
	lc = (const struct load_command *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const struct load_command *)((const uint8_t *)lc + lc->cmdsize)) {
		const struct segment_command_64 *seg = (const struct segment_command_64 *)lc;
		const struct section_64 *s;
		bool constant;

		if (lc->cmd != LC_SEGMENT_64) {
			continue;
		}
		if (strcmp(seg->segname, "__DATA_CONST") != 0 && strcmp(seg->segname, "__AUTH_CONST") != 0 &&
		    strcmp(seg->segname, "__DATA") != 0 && strcmp(seg->segname, "__AUTH") != 0) {
			continue;
		}
		constant = strcmp(seg->segname, "__DATA_CONST") == 0 || strcmp(seg->segname, "__AUTH_CONST") == 0;
		s = (const struct section_64 *)(seg + 1);
		for (uint32_t j = 0; j < seg->nsects; j++, s++) {
			uint32_t type = s->flags & SECTION_TYPE;

			if (type == S_NON_LAZY_SYMBOL_POINTERS || type == S_LAZY_SYMBOL_POINTERS ||
			    strcmp(s->sectname, "__auth_got") == 0 || strcmp(s->sectname, "__got") == 0 ||
			    strcmp(s->sectname, "__auth_ptr") == 0) {
				done += tap_section(s, slide, constant, virtual_audio);
			}
		}
	}
	if (done != 0) {
		say("hakios: oslog: wrapped %u imports in %s\n", done, *path ? path : "an image");
	}
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	if (virtual_audio) {
		unsigned hooks = 0;
		for (unsigned t = 0; t < TARGETS; t++) {
			if (targets[t].usb_route_only && targets[t].slots != 0)
				hooks++;
		}
		pthread_mutex_lock(&route_listener_lock);
		route_listener_hooks = hooks == 2;
		pthread_mutex_unlock(&route_listener_lock);
		say("hakios: audio: VirtualAudio rdv# hooks=%u/2\n", hooks);
	}
#endif
}

/* Boot-arg NAME=N (kern.bootargs), or `fallback` when it is not there (also used by audio_plugin.c). */
static int
boot_arg_number(const char *name, int fallback)
{
	char args[1024] = "", key[32];
	size_t size = sizeof(args) - 1;
	const char *at;

	snprintf(key, sizeof(key), "%s=", name);
	if (sysctlbyname("kern.bootargs", args, &size, NULL, 0) == 0) {
		for (at = strstr(args, key); at != NULL; at = strstr(at + 1, key)) {
			if (at == args || at[-1] == ' ') {
				return atoi(at + strlen(key));
			}
		}
	}
	return fallback;
}

static int
oslog_configured_level(void)
{
	const char *env = getenv("HAKIOS_AUDIO_OSLOG");

	if (env != NULL && *env >= '0' && *env <= '9') {
		return atoi(env);
	}
	return boot_arg_number("audiolog", 0);
}

__attribute__((constructor)) static void
oslog_tap_start(void)
{
	Dl_info me;

	oslog_level = oslog_configured_level();
	bool disable_haptics_route = false;
#if defined(HAKIOS_AUDIO_NABU)
	disable_haptics_route = boot_arg_number("audio_no_haptics", 1) == 1;
#elif defined(HAKIOS_AUDIO_IPAD9)
	disable_haptics_route = boot_arg_number("audio_no_haptics", 0) == 1;
#endif
	if (oslog_level <= 0 && !disable_haptics_route && !trace_usb_routes())
		return;
	if (dladdr((const void *)ptrauth_strip((void *)&oslog_tap_start, ptrauth_key_function_pointer), &me)) {
		own_image = me.dli_fbase;
	}
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	hal_get_data = dlsym(RTLD_DEFAULT, "AudioObjectGetPropertyData");
	hal_get_size = dlsym(RTLD_DEFAULT, "AudioObjectGetPropertyDataSize");
#endif
	for (unsigned t = 0; t < TARGETS; t++) {
		if (targets[t].usb_route_only ? !trace_usb_routes() : targets[t].virtual_audio_only && !disable_haptics_route)
			continue;
		void *original = dlsym(RTLD_DEFAULT, targets[t].symbol);

		*targets[t].original = original;
		targets[t].address = original == NULL ? 0 :
		    (uintptr_t)ptrauth_strip(original, ptrauth_key_function_pointer);
	}
	if (original_impl == NULL && !disable_haptics_route && !trace_usb_routes()) {
		say("hakios: oslog: _os_log_impl not found; audiomxd's os_log stays off the console\n");
		return;
	}
	say("hakios: oslog: level %d (audiolog=N: 0 full mirror off, 1 default/error/fault, 2 +info, 3 +debug), "
	    "%d lines/s after a burst of %d, %d per format in %d s\n", oslog_level, LOG_PER_SECOND, LOG_BURST,
	    LOG_PER_FORMAT, LOG_FORMAT_WINDOW);
	_dyld_register_func_for_add_image(tap_image);
}
