/*
 * libhakios-brightness.dylib: Darwin's brightness slider and its automatic brightness switch, to the kernel's
 * backlight (hw.backlight.*: drivers/board/backlight.c).
 *
 * On an iPhone the slider of Control Center and of Settings, and the switch of Auto-Brightness, are
 * properties of CoreBrightness: a process sets "DisplayBrightness" (0.0 to 1.0) or "DisplayBrightnessAuto"
 * on a BrightnessSystemClient, which hands it to the BrightnessSystem in backboardd, which sets the panel.
 * Here CoreBrightness has no panel it knows (there is no Apple display driver), so the value goes nowhere.
 *
 * This library is put into the processes that set those properties and into backboardd (root26-darwin.sh's
 * inject.conf), and replaces -setProperty:forKey: and -copyPropertyForKey: of both classes, whichever of
 * them the process has:
 *
 *   set DisplayBrightness          hw.backlight.level = value x 1000, then CoreBrightness's own as before
 *   set DisplayBrightnessAuto      hw.backlight.auto
 *   copy DisplayBrightness         the light on the panel now (it moves when the brightness is automatic)
 *   copy DisplayBrightnessAuto     the kernel's switch
 *
 * so the kernel decides, and every process sees the same values. Nothing else is touched. A method that is
 * not there, or whose types are not the expected ones, is left alone and said so on standard error. A class
 * whose framework is loaded later (a Control Center module's) is looked for again as each image is loaded.
 *
 * Boot-arg bl_trace=1: every key set or asked for through these methods, with its value, on standard error
 * (to find the keys of a newer Darwin).
 */
#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

typedef struct {
	int hour;
	int minute;
} cb_time_t;

typedef struct {
	cb_time_t from_time;
	cb_time_t to_time;
} cb_schedule_t;

typedef struct {
	signed char active;
	signed char enabled;
	signed char sun_schedule_permitted;
	int mode;
	cb_schedule_t schedule;
	unsigned long long disable_flags;
	signed char available;
} cb_status_t;

typedef signed char (*set_fn)(id, SEL, id, id);
typedef id (*copy_fn)(id, SEL, id);
typedef signed char (*bl_supports_fn)(id, SEL);
typedef signed char (*bl_set_bool_fn)(id, SEL, signed char);
typedef signed char (*bl_set_bool_opt_fn)(id, SEL, signed char, int);
typedef signed char (*bl_set_strength_fn)(id, SEL, float, signed char);
typedef signed char (*bl_set_strength_period_fn)(id, SEL, float, float, signed char);
typedef signed char (*bl_get_strength_fn)(id, SEL, float *);
typedef signed char (*bl_get_status_fn)(id, SEL, cb_status_t *);

/* the two classes: client (any process) and server (backboardd) */
enum { CLIENT, SERVER, CLASSES };
static const char *const class_names[CLASSES] = { "BrightnessSystemClient", "BrightnessSystem" };
static set_fn original_set[CLASSES];
static copy_fn original_copy[CLASSES];
static bl_supports_fn orig_bl_supports;
static bl_set_bool_fn orig_bl_set_enabled;
static bl_set_bool_opt_fn orig_bl_set_enabled_opt;
static bl_set_bool_fn orig_bl_set_active;
static bl_set_strength_fn orig_bl_set_strength;
static bl_set_strength_period_fn orig_bl_set_strength_period;
static bl_set_strength_fn orig_bl_set_cct;
static bl_set_strength_period_fn orig_bl_set_cct_period;
static bl_get_strength_fn orig_bl_get_strength;
static bl_get_status_fn orig_bl_get_status;
static bool trace;
static char process[64] = "?";

static void
say(const char *text)
{
	write(2, text, strlen(text));
}

static void
say_console(const char *text)
{
	size_t len = strlen(text);
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);

	write(2, text, len);
	if (fd >= 0) {
		write(fd, text, len);
		close(fd);
	}
}

static bool
read_value(const char *name, int *value)
{
	size_t size = sizeof(*value);

	return sysctlbyname(name, value, &size, NULL, 0) == 0;
}

static bool
write_value(const char *name, int value)
{
	return sysctlbyname(name, NULL, NULL, &value, sizeof(value)) == 0;
}

static bool
scalar_of(CFTypeRef value, double *out)
{
	if (value == NULL) {
		return false;
	}
	if (CFGetTypeID(value) == CFBooleanGetTypeID()) {
		*out = CFBooleanGetValue((CFBooleanRef)value) ? 1.0 : 0.0;
		return true;
	}
	if (CFGetTypeID(value) == CFNumberGetTypeID()) {
		return CFNumberGetValue((CFNumberRef)value, kCFNumberDoubleType, out);
	}
	return false;
}

static bool
dict_number_of(CFDictionaryRef dict, const char *const *names, unsigned count, double *out)
{
	for (unsigned i = 0; i < count; i++) {
		CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, names[i], kCFStringEncodingUTF8);
		CFTypeRef entry = name != NULL ? CFDictionaryGetValue(dict, name) : NULL;
		if (name != NULL) {
			CFRelease(name);
		}
		if (scalar_of(entry, out)) {
			return true;
		}
	}
	return false;
}

/* a number or a boolean, as a double; false if it is neither */
static bool
number_of(CFTypeRef value, double *out)
{
	if (scalar_of(value, out)) {
		return true;
	}
	if (value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID()) {
		static const char *const names[] = { "DisplayBrightness", "Brightness", "brightness", "Value", "value", "Level", "level" };
		return dict_number_of((CFDictionaryRef)value, names, sizeof(names) / sizeof(names[0]), out);
	}
	return false;
}

static bool
key_is(CFTypeRef key, CFStringRef name)
{
	return key != NULL && CFGetTypeID(key) == CFStringGetTypeID() && CFEqual(key, name);
}

static void
trace_key(const char *what, int which, CFTypeRef key, CFTypeRef value)
{
	char k[96] = "?", line[256];
	double number = 0;

	if (!trace) {
		return;
	}
	if (key != NULL && CFGetTypeID(key) == CFStringGetTypeID()) {
		CFStringGetCString((CFStringRef)key, k, sizeof(k), kCFStringEncodingUTF8);
	}
	if (number_of(value, &number)) {
		snprintf(line, sizeof(line), "hakios-brightness: %s: %s %s %s = %g\n", process, class_names[which], what, k, number);
	} else {
		char kind[256] = "";
		if (value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID()) {
			CFStringRef text = CFCopyDescription(value);
			if (text != NULL) {
				CFStringGetCString(text, kind, sizeof(kind), kCFStringEncodingUTF8);
				CFRelease(text);
			}
		}
		snprintf(line, sizeof(line), "hakios-brightness: %s: %s %s %s%s %s\n", process, class_names[which], what, k,
		    value != NULL ? " (not a number)" : "", kind);
	}
	say(line);
}

static void
write_nightshift(const char *src, int enabled)
{
	int v = enabled ? 1 : 0;
	bool ok = write_value("hw.display.nightshift", v);
	char line[256];

	snprintf(line, sizeof(line), "hakios-brightness: nightshift %s %s en=%d (%s)\n", process, src, v, ok ? "ok" : "fail");
	say_console(line);
}

static void
write_warmth(const char *src, double number)
{
	int warmth = (int)(number * 1000.0 + 0.5);
	int clamped = warmth < 0 ? 0 : warmth > 1000 ? 1000 : warmth;
	bool ok = write_value("hw.display.warmth", clamped);
	char line[256];

	snprintf(line, sizeof(line), "hakios-brightness: nightshift %s %s warmth=%d (%s)\n", process, src, clamped, ok ? "ok" : "fail");
	say_console(line);
}

static void
write_cct(const char *src, double cct)
{
	double strength = (6500.0 - cct) / (6500.0 - 2700.0);

	if (strength < 0.0) {
		strength = 0.0;
	} else if (strength > 1.0) {
		strength = 1.0;
	}
	write_warmth(src, strength);
}

/* What the kernel is told, for a property of ours (any other is not looked at). */
static void
to_kernel(CFTypeRef key, CFTypeRef value)
{
	double number;

	if ((key_is(key, CFSTR("BlueReductionStatus")) || key_is(key, CFSTR("CBBlueReductionStatus"))) &&
	    value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID()) {
		static const char *const en_keys[] = { "BlueReductionEnabled", "BlueReductionActive", "Enabled", "Active" };
		static const char *const str_keys[] = { "BlueLightReductionFactor", "BlueReductionFactor", "BlueReductionStrength", "ColorShiftStrength" };
		static const char *const cct_keys[] = { "BlueLightReductionCCT", "BlueReductionCCT", "CCT" };

		if (dict_number_of((CFDictionaryRef)value, en_keys, sizeof(en_keys) / sizeof(en_keys[0]), &number)) {
			write_nightshift("prop:status", number != 0.0 ? 1 : 0);
		}
		if (dict_number_of((CFDictionaryRef)value, str_keys, sizeof(str_keys) / sizeof(str_keys[0]), &number)) {
			write_warmth("prop:status", number);
		} else if (dict_number_of((CFDictionaryRef)value, cct_keys, sizeof(cct_keys) / sizeof(cct_keys[0]), &number)) {
			write_cct("prop:status-cct", number);
		}
		return;
	}
	if (key_is(key, CFSTR("BlueReductionEnabled")) || key_is(key, CFSTR("BlueLightReductionEnabled")) ||
	    key_is(key, CFSTR("BlueReductionActive"))) {
		static const char *const en_keys[] = {
			"BlueReductionEnabledValue", "BlueReductionEnabled", "BlueReductionActive", "Enabled", "Active", "Value", "value"
		};

		if (scalar_of(value, &number) ||
		    (value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID() &&
		    dict_number_of((CFDictionaryRef)value, en_keys, sizeof(en_keys) / sizeof(en_keys[0]), &number))) {
			write_nightshift("prop:enabled", number != 0.0 ? 1 : 0);
		}
		return;
	}
	if (key_is(key, CFSTR("BlueLightReductionFactor")) || key_is(key, CFSTR("BlueReductionFactor")) ||
	    key_is(key, CFSTR("BlueReductionStrength")) || key_is(key, CFSTR("ColorShiftStrength"))) {
		static const char *const str_keys[] = {
			"BlueLightReductionFactorValue", "BlueLightReductionFactor", "BlueReductionFactor",
			"BlueReductionStrength", "Strength", "Factor", "Value", "value"
		};

		if (scalar_of(value, &number) ||
		    (value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID() &&
		    dict_number_of((CFDictionaryRef)value, str_keys, sizeof(str_keys) / sizeof(str_keys[0]), &number))) {
			write_warmth("prop:factor", number);
		}
		return;
	}
	if (key_is(key, CFSTR("BlueLightReductionCCT")) || key_is(key, CFSTR("BlueReductionCCT"))) {
		static const char *const cct_keys[] = { "BlueLightReductionCCTValue", "BlueLightReductionCCT", "CCT", "Value", "value" };

		if (scalar_of(value, &number) ||
		    (value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID() &&
		    dict_number_of((CFDictionaryRef)value, cct_keys, sizeof(cct_keys) / sizeof(cct_keys[0]), &number))) {
			write_cct("prop:cct", number);
		}
		return;
	}
	if (!number_of(value, &number)) {
		return;
	}
	if (key_is(key, CFSTR("DisplayBrightness"))) {
		int level = (int)(number * 1000.0 + 0.5);

		write_value("hw.backlight.level", level < 0 ? 0 : level > 1000 ? 1000 : level);
	} else if (key_is(key, CFSTR("DisplayBrightnessAuto"))) {
		write_value("hw.backlight.auto", number != 0.0 ? 1 : 0);
	}
}

/* The kernel's answer for one of ours, retained (a copy); NULL for any other key. */
static CFTypeRef
from_kernel(CFTypeRef key)
{
	int value;

	if (key_is(key, CFSTR("DisplayBrightness"))) {
		int automatic = 0;
		float level;

		if (!read_value(read_value("hw.backlight.auto", &automatic) && automatic ? "hw.backlight.shown" : "hw.backlight.level",
		    &value)) {
			return NULL;
		}
		level = (float)value / 1000.0f;
		return CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &level);
	}
	if (key_is(key, CFSTR("DisplayBrightnessAuto"))) {
		if (!read_value("hw.backlight.auto", &value)) {
			return NULL;
		}
		return CFRetain(value ? kCFBooleanTrue : kCFBooleanFalse);
	}
	if (key_is(key, CFSTR("CBBrightnessControlAvailable"))) {
		if (!read_value("hw.backlight.level", &value)) {
			return NULL;
		}
		return CFRetain(kCFBooleanTrue);
	}
	if (key_is(key, CFSTR("BlueReductionAvailable")) || key_is(key, CFSTR("BlueLightReductionSupported")) ||
	    key_is(key, CFSTR("BlueReductionSupported"))) {
		if (!read_value("hw.display.nightshift", &value)) {
			return NULL;
		}
		return CFRetain(kCFBooleanTrue);
	}
	if (key_is(key, CFSTR("BlueReductionEnabled")) || key_is(key, CFSTR("BlueLightReductionEnabled")) ||
	    key_is(key, CFSTR("BlueReductionActive"))) {
		if (!read_value("hw.display.nightshift", &value)) {
			return NULL;
		}
		return CFRetain(value ? kCFBooleanTrue : kCFBooleanFalse);
	}
	if (key_is(key, CFSTR("BlueLightReductionFactor")) || key_is(key, CFSTR("BlueReductionFactor")) ||
	    key_is(key, CFSTR("BlueReductionStrength")) || key_is(key, CFSTR("ColorShiftStrength"))) {
		float strength;

		if (!read_value("hw.display.warmth", &value)) {
			return NULL;
		}
		strength = (float)value / 1000.0f;
		return CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &strength);
	}
	return NULL;
}

static signed char
set_property(int which, id self, SEL selector, id value, id key)
{
	static bool first_done;
	if (!first_done && key_is((CFTypeRef)key, CFSTR("DisplayBrightness")) && value != NULL &&
	    CFGetTypeID((CFTypeRef)value) == CFNumberGetTypeID()) {
		int automatic = 0;
		first_done = true;
		if (read_value("hw.backlight.auto", &automatic) && automatic) {
			trace_key("set", which, (CFTypeRef)key, (CFTypeRef)value);
			return original_set[which](self, selector, value, key);
		}
		static const float full = 0.8f;
		value = (id)CFAutorelease(CFNumberCreate(kCFAllocatorDefault, kCFNumberFloatType, &full));
	} else if (key_is((CFTypeRef)key, CFSTR("DisplayBrightness"))) {
		first_done = true;
	}
	trace_key("set", which, (CFTypeRef)key, (CFTypeRef)value);
	if (key != NULL && CFGetTypeID((CFTypeRef)key) == CFStringGetTypeID()) {
		char k[96];
		if (CFStringGetCString((CFStringRef)key, k, sizeof(k), kCFStringEncodingUTF8) &&
		    (strstr(k, "Blue") != NULL || strstr(k, "Night") != NULL || strstr(k, "CCT") != NULL ||
		     strstr(k, "Shift") != NULL || strstr(k, "Warm") != NULL)) {
			char line[256];
			snprintf(line, sizeof(line), "hakios-brightness: %s %s set %s\n", process, class_names[which], k);
			say_console(line);
		}
	}
	to_kernel((CFTypeRef)key, (CFTypeRef)value);
	return original_set[which](self, selector, value, key);
}

static id
copy_property(int which, id self, SEL selector, id key)
{
	CFTypeRef ours = from_kernel((CFTypeRef)key);
	id theirs;

	if (ours != NULL) {
		trace_key("copy (ours)", which, (CFTypeRef)key, ours);
		return (id)ours;
	}
	theirs = original_copy[which](self, selector, key);
	trace_key("copy", which, (CFTypeRef)key, (CFTypeRef)theirs);
	return theirs;
}

static signed char client_set(id s, SEL c, id v, id k) { return set_property(CLIENT, s, c, v, k); }
static signed char server_set(id s, SEL c, id v, id k) { return set_property(SERVER, s, c, v, k); }
static id client_copy(id s, SEL c, id k) { return copy_property(CLIENT, s, c, k); }
static id server_copy(id s, SEL c, id k) { return copy_property(SERVER, s, c, k); }
static const IMP set_imps[CLASSES] = { (IMP)client_set, (IMP)server_set };
static const IMP copy_imps[CLASSES] = { (IMP)client_copy, (IMP)server_copy };

/* a method's type encoding without the offsets ("B32@0:8@16@24" -> "B@:@@") */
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

static bool looked[CLASSES];
static bool bluelight_looked;

static signed char
bl_supports(id self, SEL sel)
{
	int value;

	if (read_value("hw.display.nightshift", &value)) {
		return 1;
	}
	return orig_bl_supports ? orig_bl_supports(self, sel) : 0;
}

static signed char
bl_set_enabled(id self, SEL sel, signed char enabled)
{
	write_nightshift("CBBlueLightClient:setEnabled:", enabled ? 1 : 0);
	if (orig_bl_set_enabled) {
		(void)orig_bl_set_enabled(self, sel, enabled);
	}
	return 1;
}

static signed char
bl_set_enabled_opt(id self, SEL sel, signed char enabled, int option)
{
	write_nightshift("CBBlueLightClient:setEnabled:withOption:", enabled ? 1 : 0);
	if (orig_bl_set_enabled_opt) {
		(void)orig_bl_set_enabled_opt(self, sel, enabled, option);
	}
	return 1;
}

static signed char
bl_set_active(id self, SEL sel, signed char active)
{
	write_nightshift("CBBlueLightClient:setActive:", active ? 1 : 0);
	if (orig_bl_set_active) {
		(void)orig_bl_set_active(self, sel, active);
	}
	return 1;
}

static signed char
bl_set_strength(id self, SEL sel, float strength, signed char commit)
{
	write_warmth("CBBlueLightClient:setStrength:commit:", (double)strength);
	if (orig_bl_set_strength) {
		(void)orig_bl_set_strength(self, sel, strength, commit);
	}
	return 1;
}

static signed char
bl_set_strength_period(id self, SEL sel, float strength, float period, signed char commit)
{
	write_warmth("CBBlueLightClient:setStrength:withPeriod:commit:", (double)strength);
	if (orig_bl_set_strength_period) {
		(void)orig_bl_set_strength_period(self, sel, strength, period, commit);
	}
	return 1;
}

static signed char
bl_set_cct(id self, SEL sel, float cct, signed char commit)
{
	write_cct("CBBlueLightClient:setCCT:commit:", (double)cct);
	if (orig_bl_set_cct) {
		(void)orig_bl_set_cct(self, sel, cct, commit);
	}
	return 1;
}

static signed char
bl_set_cct_period(id self, SEL sel, float cct, float period, signed char commit)
{
	write_cct("CBBlueLightClient:setCCT:withPeriod:commit:", (double)cct);
	if (orig_bl_set_cct_period) {
		(void)orig_bl_set_cct_period(self, sel, cct, period, commit);
	}
	return 1;
}

static signed char
bl_get_status(id self, SEL sel, cb_status_t *status)
{
	int value = 0;
	signed char ok = orig_bl_get_status ? orig_bl_get_status(self, sel, status) : 0;

	if (status != NULL && read_value("hw.display.nightshift", &value)) {
		if (!ok) {
			memset(status, 0, sizeof(*status));
		}
		status->available = 1;
		status->enabled = value ? 1 : 0;
		status->active = value ? 1 : 0;
		return 1;
	}
	return ok;
}

static signed char
bl_get_strength(id self, SEL sel, float *strength)
{
	int value;

	if (strength != NULL && read_value("hw.display.warmth", &value)) {
		*strength = (float)value / 1000.0f;
		return 1;
	}
	return orig_bl_get_strength ? orig_bl_get_strength(self, sel, strength) : 0;
}

static void
hook_bluelight(void)
{
	Class cls = bluelight_looked ? NULL : objc_getClass("CBBlueLightClient");
	char types[32], line[256];

	if (cls == NULL) {
		return;
	}
	bluelight_looked = true;
	Method m = class_getClassMethod(cls, sel_registerName("supportsBlueLightReduction"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:") == 0 || strcmp(types, "c@:") == 0)) {
		orig_bl_supports = (bl_supports_fn)method_setImplementation(m, (IMP)bl_supports);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setEnabled:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:B") == 0 || strcmp(types, "c@:c") == 0 || strcmp(types, "B@:c") == 0 || strcmp(types, "c@:B") == 0)) {
		orig_bl_set_enabled = (bl_set_bool_fn)method_setImplementation(m, (IMP)bl_set_enabled);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setEnabled:withOption:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:Bi") == 0 || strcmp(types, "c@:ci") == 0 || strcmp(types, "B@:ci") == 0 || strcmp(types, "c@:Bi") == 0 ||
	     strcmp(types, "B@:BI") == 0 || strcmp(types, "c@:cI") == 0 || strcmp(types, "B@:cI") == 0 || strcmp(types, "c@:BI") == 0)) {
		orig_bl_set_enabled_opt = (bl_set_bool_opt_fn)method_setImplementation(m, (IMP)bl_set_enabled_opt);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setActive:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:B") == 0 || strcmp(types, "c@:c") == 0 || strcmp(types, "B@:c") == 0 || strcmp(types, "c@:B") == 0)) {
		orig_bl_set_active = (bl_set_bool_fn)method_setImplementation(m, (IMP)bl_set_active);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setStrength:commit:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:fB") == 0 || strcmp(types, "c@:fc") == 0 || strcmp(types, "B@:fc") == 0 || strcmp(types, "c@:fB") == 0)) {
		orig_bl_set_strength = (bl_set_strength_fn)method_setImplementation(m, (IMP)bl_set_strength);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setStrength:withPeriod:commit:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:ffB") == 0 || strcmp(types, "c@:ffc") == 0 || strcmp(types, "B@:ffc") == 0 || strcmp(types, "c@:ffB") == 0)) {
		orig_bl_set_strength_period = (bl_set_strength_period_fn)method_setImplementation(m, (IMP)bl_set_strength_period);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setCCT:commit:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:fB") == 0 || strcmp(types, "c@:fc") == 0 || strcmp(types, "B@:fc") == 0 || strcmp(types, "c@:fB") == 0)) {
		orig_bl_set_cct = (bl_set_strength_fn)method_setImplementation(m, (IMP)bl_set_cct);
	}
	m = class_getInstanceMethod(cls, sel_registerName("setCCT:withPeriod:commit:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:ffB") == 0 || strcmp(types, "c@:ffc") == 0 || strcmp(types, "B@:ffc") == 0 || strcmp(types, "c@:ffB") == 0)) {
		orig_bl_set_cct_period = (bl_set_strength_period_fn)method_setImplementation(m, (IMP)bl_set_cct_period);
	}
	m = class_getInstanceMethod(cls, sel_registerName("getStrength:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:^f") == 0 || strcmp(types, "c@:^f") == 0)) {
		orig_bl_get_strength = (bl_get_strength_fn)method_setImplementation(m, (IMP)bl_get_strength);
	}
	m = class_getInstanceMethod(cls, sel_registerName("getBlueLightStatus:"));
	if (m != NULL) {
		orig_bl_get_status = (bl_get_status_fn)method_setImplementation(m, (IMP)bl_get_status);
	}
	snprintf(line, sizeof(line), "hakios-brightness: %s: CBBlueLightClient: en=%d enOpt=%d act=%d str=%d strP=%d cct=%d cctP=%d st=%d\n",
	    process, !!orig_bl_set_enabled, !!orig_bl_set_enabled_opt, !!orig_bl_set_active,
	    !!orig_bl_set_strength, !!orig_bl_set_strength_period, !!orig_bl_set_cct, !!orig_bl_set_cct_period,
	    !!orig_bl_get_status);
	say_console(line);
}

static void
hook(int which)
{
	Class cls = looked[which] ? NULL : objc_getClass(class_names[which]);
	Method set = cls ? class_getInstanceMethod(cls, sel_registerName("setProperty:forKey:")) : NULL;
	Method copy = cls ? class_getInstanceMethod(cls, sel_registerName("copyPropertyForKey:")) : NULL;
	char set_types[32] = "?", copy_types[32] = "?", line[256];

	if (cls == NULL) {
		return;
	}
	looked[which] = true;
	if (set != NULL && types_of(set, set_types, sizeof(set_types)) &&
	    (strcmp(set_types, "B@:@@") == 0 || strcmp(set_types, "c@:@@") == 0)) {
		original_set[which] = (set_fn)method_setImplementation(set, set_imps[which]);
	}
	if (copy != NULL && types_of(copy, copy_types, sizeof(copy_types)) && strcmp(copy_types, "@@:@") == 0) {
		original_copy[which] = (copy_fn)method_setImplementation(copy, copy_imps[which]);
	}
	snprintf(line, sizeof(line), "hakios-brightness: %s: %s: setProperty:forKey: %s (%s), copyPropertyForKey: %s (%s)\n",
	    process, class_names[which], original_set[which] ? "ours" : "LEFT ALONE", set_types,
	    original_copy[which] ? "ours" : "LEFT ALONE", copy_types);
	say(line);
}

/* (the Objective-C runtime has read an image's classes: those of a framework loaded only now) */
static void
image_loaded(const struct mach_header *header __attribute__((unused)))
{
	for (int which = 0; which < CLASSES; which++) {
		hook(which);
	}
	hook_bluelight();
}

__attribute__((constructor)) static void
brightness_init(void)
{
	char arguments[1024];
	size_t size = sizeof(arguments);
	int backend_ok, ns_val;
	bool ns_ok;
	char backend[16] = "?";
	size_t backend_size = sizeof(backend);

	if (sysctlbyname("kern.bootargs", arguments, &size, NULL, 0) == 0) {
		arguments[sizeof(arguments) - 1] = '\0';
		trace = strstr(arguments, "bl_trace=1") != NULL;
	}
	{
		const char *name = getprogname();

		if (name != NULL) {
			strlcpy(process, name, sizeof(process));
		}
	}
	backend_ok = sysctlbyname("hw.backlight.backend", backend, &backend_size, NULL, 0) == 0;
	ns_ok = read_value("hw.display.nightshift", &ns_val);
	if ((!backend_ok || strcmp(backend, "none") == 0) && !ns_ok) {
		char line[160];

		snprintf(line, sizeof(line), "hakios-brightness: %s: the kernel has no backlight (%s): CoreBrightness left alone\n",
		    process, backend_ok ? backend : "no hw.backlight");
		say(line);
		return;
	}
	for (int which = 0; which < CLASSES; which++) {
		hook(which);
	}
	hook_bluelight();
	objc_addLoadImageFunc(image_loaded);
}
