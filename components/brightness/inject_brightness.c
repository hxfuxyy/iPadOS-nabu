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
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

typedef signed char (*set_fn)(id, SEL, id, id);
typedef id (*copy_fn)(id, SEL, id);
typedef signed char (*bl_supports_fn)(id, SEL);
typedef signed char (*bl_set_bool_fn)(id, SEL, signed char);
typedef signed char (*bl_set_strength_fn)(id, SEL, float, signed char);
typedef signed char (*bl_get_strength_fn)(id, SEL, float *);

/* the two classes: client (any process) and server (backboardd) */
enum { CLIENT, SERVER, CLASSES };
static const char *const class_names[CLASSES] = { "BrightnessSystemClient", "BrightnessSystem" };
static set_fn original_set[CLASSES];
static copy_fn original_copy[CLASSES];
static bl_supports_fn orig_bl_supports;
static bl_set_bool_fn orig_bl_set_enabled;
static bl_set_bool_fn orig_bl_set_active;
static bl_set_strength_fn orig_bl_set_strength;
static bl_get_strength_fn orig_bl_get_strength;
static bool trace;
static char process[64] = "?";

static void
say(const char *text)
{
	write(2, text, strlen(text));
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

/* a number or a boolean, as a double; false if it is neither */
static bool
number_of(CFTypeRef value, double *out)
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
	if (CFGetTypeID(value) == CFDictionaryGetTypeID()) {
		static const char *const names[] = { "DisplayBrightness", "Brightness", "brightness", "Value", "value", "Level", "level" };
		for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
			CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, names[i], kCFStringEncodingUTF8);
			CFTypeRef entry = CFDictionaryGetValue((CFDictionaryRef)value, name);
			CFRelease(name);
			if (entry != NULL && CFGetTypeID(entry) == CFNumberGetTypeID()) {
				return CFNumberGetValue((CFNumberRef)entry, kCFNumberDoubleType, out);
			}
		}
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
write_warmth(double number)
{
	int warmth = (int)(number * 1000.0 + 0.5);

	write_value("hw.display.warmth", warmth < 0 ? 0 : warmth > 1000 ? 1000 : warmth);
}

/* What the kernel is told, for a property of ours (any other is not looked at). */
static void
to_kernel(CFTypeRef key, CFTypeRef value)
{
	double number;

	if ((key_is(key, CFSTR("BlueReductionStatus")) || key_is(key, CFSTR("CBBlueReductionStatus"))) &&
	    value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID()) {
		CFTypeRef entry = CFDictionaryGetValue((CFDictionaryRef)value, CFSTR("BlueReductionEnabled"));
		if (number_of(entry, &number)) {
			write_value("hw.display.nightshift", number != 0.0 ? 1 : 0);
		}
		entry = CFDictionaryGetValue((CFDictionaryRef)value, CFSTR("BlueLightReductionFactor"));
		if (entry == NULL) {
			entry = CFDictionaryGetValue((CFDictionaryRef)value, CFSTR("BlueReductionFactor"));
		}
		if (number_of(entry, &number)) {
			write_warmth(number);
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
	} else if (key_is(key, CFSTR("BlueReductionEnabled")) || key_is(key, CFSTR("BlueLightReductionEnabled"))) {
		write_value("hw.display.nightshift", number != 0.0 ? 1 : 0);
	} else if (key_is(key, CFSTR("BlueLightReductionFactor")) || key_is(key, CFSTR("BlueReductionFactor")) ||
	    key_is(key, CFSTR("BlueReductionStrength")) || key_is(key, CFSTR("ColorShiftStrength"))) {
		write_warmth(number);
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
	if (key_is(key, CFSTR("BlueReductionAvailable"))) {
		if (!read_value("hw.display.nightshift", &value)) {
			return NULL;
		}
		return CFRetain(kCFBooleanTrue);
	}
	if (key_is(key, CFSTR("BlueReductionEnabled")) || key_is(key, CFSTR("BlueLightReductionEnabled"))) {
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
	write_value("hw.display.nightshift", enabled ? 1 : 0);
	if (orig_bl_set_enabled) {
		(void)orig_bl_set_enabled(self, sel, enabled);
	}
	return 1;
}

static signed char
bl_set_active(id self, SEL sel, signed char active)
{
	write_value("hw.display.nightshift", active ? 1 : 0);
	if (orig_bl_set_active) {
		(void)orig_bl_set_active(self, sel, active);
	}
	return 1;
}

static signed char
bl_set_strength(id self, SEL sel, float strength, signed char commit)
{
	write_warmth((double)strength);
	if (orig_bl_set_strength) {
		(void)orig_bl_set_strength(self, sel, strength, commit);
	}
	return 1;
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
	char types[32];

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
	m = class_getInstanceMethod(cls, sel_registerName("getStrength:"));
	if (m != NULL && types_of(m, types, sizeof(types)) &&
	    (strcmp(types, "B@:^f") == 0 || strcmp(types, "c@:^f") == 0)) {
		orig_bl_get_strength = (bl_get_strength_fn)method_setImplementation(m, (IMP)bl_get_strength);
	}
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
