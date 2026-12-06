#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <os/log.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

typedef void (*transition_fn)(id, SEL, long long, double, id);
typedef void (*transition2_fn)(id, SEL, long long, double);
typedef void (*complete_fn)(id, SEL, long long, id);

typedef double (*timeout_fn)(id, SEL, double);

typedef CFStringRef (*mode_name_fn)(long long);

extern id objc_retain(id value);
extern void objc_release(id value);

static transition_fn original_transition;
static transition2_fn original_transition2;
static mode_name_fn mode_name;
static bool trace;
static int trace_fd = -1;
static timeout_fn original_timeout;
static SEL complete_sel;
static dispatch_queue_t completion_queue;

static void
say(const char *text)
{
	if (trace && trace_fd < 0) {
		os_log_error(OS_LOG_DEFAULT, "%{public}s", text);
		return;
	}
	write(trace_fd >= 0 ? trace_fd : STDERR_FILENO, text, strlen(text));
}

/*
 * a method's type encoding without the offsets ("v40@0:8q16d24@?32" -> "v@:qd@?"); what is checked:
 * (mode, ramp duration, the block told of a new always-on brightness curve) and (mode, error)
 */
static bool
types_of(Method m, char *out, size_t size)
{
	const char *t = method_getTypeEncoding(m);
	size_t n = 0;

	if (t == NULL) {
		return false;
	}
	for (; *t != '\0' && n + 1 < size; t++) {
		if (*t < '0' || *t > '9') {
			out[n++] = *t;
		}
	}
	out[n] = '\0';
	return true;
}

/* the mode: an integer of either width */
static bool
is_integer(char c)
{
	return c == 'q' || c == 'Q' || c == 'i' || c == 'I';
}

/* the kernel's backlight: 0 dark, 1 lit, 2 dimmed (nothing happens where the kernel has none) */
static void
set_power(int power)
{
	sysctlbyname("hw.backlight.power", NULL, NULL, &power, sizeof(power));
}

/* what a display mode means for the panel, by Darwin's name for it: -1 when it cannot be told */
static int
power_for(long long mode)
{
	char name[64] = "";
	CFStringRef text = mode_name ? mode_name(mode) : NULL;
	int power = -1;

	if (text != NULL && CFGetTypeID(text) == CFStringGetTypeID()) {
		CFStringGetCString(text, name, sizeof(name), kCFStringEncodingUTF8);
		power = strstr(name, "Off") != NULL ? 0 : strstr(name, "Dim") != NULL ? 2 : 1;
	}
	if (trace) {
		char line[128];

		snprintf(line, sizeof(line), "hakios: SpringBoard: display mode %lld (%s): panel %s\n", mode, name[0] ? name : "?",
		    power == 0 ? "dark" : power == 2 ? "dimmed" : power == 1 ? "lit" : "left alone");
		say(line);
	}
	return power;
}

static void
complete_transition(id display, long long mode, double duration, int power, uint64_t started)
{
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(duration * 1e9)),
	    completion_queue, ^{
		if (power == 0) {
			set_power(0);
		}
		((complete_fn)objc_msgSend)(display, complete_sel, mode, nil);
		objc_release(display);
		if (trace) {
			char line[160];
			uint64_t elapsed = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started;

			snprintf(line, sizeof(line),
			    "hakios: SpringBoard: completed display mode %lld after %.1f ms (requested ramp %.1f ms)\n",
			    mode, elapsed / 1e6, duration * 1e3);
			say(line);
		}
	});
}

static void
transition(id self, SEL selector, long long mode, double duration, id curve_changed)
{
	uint64_t started = trace ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
	int power = power_for(mode);

	if (power > 0) {
		set_power(power);
	}
	id display = objc_retain(self);
	original_transition(self, selector, mode, duration, curve_changed);
	complete_transition(display, mode, duration, power, started);
}

static void
transition2(id self, SEL selector, long long mode, double duration)
{
	uint64_t started = trace ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
	int power = power_for(mode);

	if (power > 0) {
		set_power(power);
	}
	id display = objc_retain(self);
	original_transition2(self, selector, mode, duration);
	complete_transition(display, mode, duration, power, started);
}

/* Darwin's function that names a display mode, by the names it has had */
static void
mode_name_init(void)
{
	static const char *const names[] = {
		"NSStringFromBLSBacklightDisplayMode", "NSStringFromBLSDisplayMode", "NSStringFromBLSHDisplayMode",
		"BLSBacklightDisplayModeDescription",
	};
	char arguments[1024], line[160];
	size_t size = sizeof(arguments);

	if (sysctlbyname("kern.bootargs", arguments, &size, NULL, 0) == 0) {
		arguments[sizeof(arguments) - 1] = '\0';
		trace = strstr(arguments, "bl_trace=1") != NULL;
		if (trace) {
			trace_fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_CLOEXEC);
		}
	}
	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]) && mode_name == NULL; i++) {
		mode_name = (mode_name_fn)dlsym(RTLD_DEFAULT, names[i]);
		if (mode_name != NULL) {
			snprintf(line, sizeof(line), "hakios: SpringBoard: display modes named by %s: the panel follows them\n", names[i]);
			say(line);
		}
	}
	if (mode_name == NULL) {
		say("hakios: SpringBoard: no function that names a display mode: the panel does not follow them\n");
	}
}

static double
timeout(id self, SEL selector, double base)
{
	double t = original_timeout(self, selector, base);

	return t > 0 ? t + 24 * 60 * 60 : t;
}

static void
idle_timer_init(void)
{
	Class timer = objc_getClass("SBBacklightIdleTimer");
	Method m = timer ? class_getInstanceMethod(timer, sel_registerName("_effectiveTimeoutForBaseTimeout:")) : NULL;
	char types[32] = "?", line[160];

	if (m == NULL || !types_of(m, types, sizeof(types)) || strcmp(types, "d@:d") != 0) {
		snprintf(line, sizeof(line), "hakios: SpringBoard: no -[SBBacklightIdleTimer _effectiveTimeoutForBaseTimeout:] (%s); idle timer left alone\n", types);
		say(line);
		return;
	}
	original_timeout = (timeout_fn)method_setImplementation(m, (IMP)timeout);
	say("hakios: SpringBoard: the idle timer dims and sleeps a day later\n");
}

__attribute__((constructor)) static void
backlight_init(void)
{
	Class interface = objc_getClass("BLSHOSDisplayInterface");
	SEL transition_sel = sel_registerName("transitionToDisplayMode:withDuration:didChangeAlwaysOnBrightnessCurve:");
	bool has_curve_arg = true;
	Method m = interface ? class_getInstanceMethod(interface, transition_sel) : NULL;
	Method done;
	char types[32] = "?", done_types[32] = "?", line[256];

	mode_name_init();
	idle_timer_init();
	if (m == NULL) {
		interface = objc_getClass("BLSHBacklightOSInterfaceProvider");
		transition_sel = sel_registerName("transitionToDisplayMode:withDuration:");
		has_curve_arg = false;
		m = interface ? class_getInstanceMethod(interface, transition_sel) : NULL;
	}
	complete_sel = sel_registerName("didCompleteTransitionToDisplayMode:withError:");
	done = interface ? class_getInstanceMethod(interface, complete_sel) : NULL;
	if (m == NULL || done == NULL) {
		say("hakios: SpringBoard: no BLSH display mode methods; backlight left alone\n");
		return;
	}
	if (!types_of(m, types, sizeof(types)) || !types_of(done, done_types, sizeof(done_types)) ||
	    strcmp(types + 4, has_curve_arg ? "d@?" : "d") != 0 || strncmp(types, "v@:", 3) != 0 || !is_integer(types[3]) ||
	    strlen(done_types) != 5 || strncmp(done_types, "v@:", 3) != 0 || !is_integer(done_types[3]) || done_types[4] != '@') {
		snprintf(line, sizeof(line), "hakios: SpringBoard: display mode methods are %s / %s; backlight left alone\n",
		    types, done_types);
		say(line);
		return;
	}
	completion_queue = dispatch_get_main_queue();
#ifdef HAKIOS_BACKLIGHT_NABU
	dispatch_queue_t panel_queue = dispatch_queue_create("org.hakios.display-completion",
	    dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
	if (panel_queue != NULL) {
		completion_queue = panel_queue;
	}
#endif
	if (has_curve_arg) {
		original_transition = (transition_fn)method_setImplementation(m, (IMP)transition);
	} else {
		original_transition2 = (transition2_fn)method_setImplementation(m, (IMP)transition2);
	}
	snprintf(line, sizeof(line), "hakios: SpringBoard: display mode changes complete after their ramp (%s)\n", types);
	say(line);
}
