#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PREFERENCES     CFSTR("com.hakios.animations")
#define SPEED_DEFAULT   1.3
#define SPEED_LEAST     0.5
#define SPEED_MOST      3.0
#define STATE_TRACKING  1

struct spring_parameters {
	double damping_ratio;
	double response;
	bool has_initial_damping_ratio;
	bool has_initial_response;
	double initial_damping_ratio;
	double initial_response;
	double damping_ratio_smoothing;
	double response_smoothing;
	double target_smoothing;
	double projection_deceleration;
	double retarget_impulse;
};

_Static_assert(sizeof(struct spring_parameters) == 0x50, "UIViewSpringAnimationParameters");
_Static_assert(offsetof(struct spring_parameters, retarget_impulse) == 0x48, "UIViewSpringAnimationParameters");

static struct spring_parameters (*original_parameters)(id, SEL, int, int);
static double (*original_response)(id, SEL);

static void
say(const char *text)
{
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY);

	write(fd >= 0 ? fd : STDERR_FILENO, text, strlen(text));
	if (fd >= 0) {
		close(fd);
	}
}

static double
speed(void)
{
	static dispatch_once_t once;
	static double value = SPEED_DEFAULT;

	dispatch_once(&once, ^{
		CFTypeRef wanted = CFPreferencesCopyAppValue(CFSTR("Speed"), PREFERENCES);
		char line[96];
		double number;

		if (wanted != NULL) {
			if (CFGetTypeID(wanted) == CFNumberGetTypeID() &&
			    CFNumberGetValue((CFNumberRef)wanted, kCFNumberDoubleType, &number) &&
			    number >= SPEED_LEAST && number <= SPEED_MOST) {
				value = number;
			}
			CFRelease(wanted);
		}
		snprintf(line, sizeof(line), "hakios: animations: SpringBoard's springs run at %.2f of their speed\n", value);
		say(line);
	});
	return value;
}

static struct spring_parameters
parameters(id self, SEL selector, int from, int to)
{
	struct spring_parameters spring = original_parameters(self, selector, from, to);

	if (to != STATE_TRACKING) {
		spring.response /= speed();
	}
	return spring;
}

static double
response(id self, SEL selector)
{
	return original_response(self, selector) / speed();
}

static bool
returns(Method method, const char *type)
{
	char *actual = method == NULL ? NULL : method_copyReturnType(method);
	bool same = actual != NULL && strncmp(actual, type, strlen(type)) == 0;

	free(actual);
	return same;
}

__attribute__((constructor))
static void
hakios_animations_init(void)
{
	Class settings = objc_getClass("SBFFluidBehaviorSettings");
	Method spring = NULL, time = NULL;

	if (settings != NULL) {
		spring = class_getInstanceMethod(settings, sel_registerName("parametersForTransitionFromState:toState:"));
		time = class_getInstanceMethod(settings, sel_registerName("response"));
	}
	if (!returns(spring, "{?=ddBBddddddd}") || !returns(time, "d")) {
		char *type = spring == NULL ? NULL : method_copyReturnType(spring);
		char line[256];

		snprintf(line, sizeof(line), "hakios: animations: the springs' parameters are not the ones known (%s); left alone\n",
		    type != NULL ? type : "none");
		say(line);
		free(type);
		return;
	}
	original_parameters = (struct spring_parameters (*)(id, SEL, int, int))method_getImplementation(spring);
	original_response = (double (*)(id, SEL))method_getImplementation(time);
	method_setImplementation(spring, (IMP)parameters);
	method_setImplementation(time, (IMP)response);
	say("hakios: animations: SpringBoard's springs are sped up\n");
}
