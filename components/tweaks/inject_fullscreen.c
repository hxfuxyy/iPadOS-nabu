#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define PREFERENCES CFSTR("com.hakios.fullscreen")

static BOOL (*original_disables_classic_mode)(id, SEL);

static void
say(const char *text)
{
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);

	write(fd >= 0 ? fd : STDERR_FILENO, text, strlen(text));
	if (fd >= 0) {
		close(fd);
	}
}

static bool
tweak_enabled(void)
{
	CFTypeRef value = CFPreferencesCopyAppValue(CFSTR("Enabled"), PREFERENCES);
	bool enabled = true;

	if (value != NULL) {
		enabled = CFGetTypeID(value) != CFBooleanGetTypeID() || CFBooleanGetValue((CFBooleanRef)value);
		CFRelease(value);
	}
	return enabled;
}

static bool
excluded(CFStringRef identifier)
{
	CFTypeRef value = CFPreferencesCopyAppValue(CFSTR("Excluded"), PREFERENCES);
	bool found = false;

	if (value != NULL) {
		found = CFGetTypeID(value) == CFArrayGetTypeID() &&
		    CFArrayContainsValue((CFArrayRef)value, CFRangeMake(0, CFArrayGetCount((CFArrayRef)value)), identifier);
		CFRelease(value);
	}
	return found;
}

static BOOL
disables_classic_mode(id self, SEL selector)
{
	if (original_disables_classic_mode(self, selector)) {
		return YES;
	}
	CFStringRef identifier = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("bundleIdentifier"));

	return identifier != NULL && tweak_enabled() && !excluded(identifier);
}

__attribute__((constructor))
static void
hakios_fullscreen_init(void)
{
	Class info = objc_getClass("SBApplicationInfo");
	Method method = info == NULL ? NULL : class_getInstanceMethod(info, sel_registerName("disablesClassicMode"));
	const char *types = method == NULL ? NULL : method_getTypeEncoding(method);

	if (types == NULL || types[0] != 'B' || class_getInstanceMethod(info, sel_registerName("bundleIdentifier")) == NULL) {
		say("hakios: full screen: SpringBoard has no classic mode switch; left alone\n");
		return;
	}
	original_disables_classic_mode = (BOOL (*)(id, SEL))method_getImplementation(method);
	method_setImplementation(method, (IMP)disables_classic_mode);
	say("hakios: full screen: applications get the whole screen instead of classic mode\n");
}
