/*
 * After somebody allows a program to add a VPN configuration, nehelper wants the owner's passcode as well,
 * from LocalAuthentication. That needs a SEP; here it always fails, and the program is told "permission
 * denied". An iPad without a passcode skips this step, and so do we. The question whether the program may
 * add the configuration comes before it and is still asked.
 */
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>

static bool
no_prompt(id self, SEL selector)
{
	(void)self;
	(void)selector;
	fprintf(stderr, "hakios: vpn: allowed by the user, the passcode is not asked for\n");
	return false;
}

__attribute__((constructor))
static void
start(void)
{
	Class class = objc_getClass("NEUserNotification");
	Method method = class ? class_getClassMethod(class, sel_registerName("shouldPromptForLocalAuthentication")) : NULL;

	if (method != NULL) {
		method_setImplementation(method, (IMP)no_prompt);
	}
	fprintf(stderr, "hakios: vpn: nehelper's passcode step %s\n", method != NULL ? "left out" : "not found");
}
