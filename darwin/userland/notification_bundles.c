/*
 * /System/Library/UserNotifications/Bundles holds the notification settings of Apple's own programs (the
 * Clock, Reminders, Calendar ...). tools/select-system.py leaves them out of the system partition, and
 * SpringBoard then keeps what those programs send without showing it or playing its sound: a timer ran out
 * in silence. root26-darwin.sh puts the bundles in our image, and here SpringBoard is told to look there too.
 */
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#define BUNDLES "/hakios/lib/UserNotifications/Bundles"

static id (*original_directories)(id self, SEL selector);

static id
directories(id self, SEL selector)
{
	id list = original_directories(self, selector);
	id path = ((id (*)(id, SEL, const char *))objc_msgSend)((id)objc_getClass("NSString"),
	    sel_registerName("stringWithUTF8String:"), BUNDLES);
	id url = ((id (*)(id, SEL, id, bool))objc_msgSend)((id)objc_getClass("NSURL"),
	    sel_registerName("fileURLWithPath:isDirectory:"), path, true);

	if (list == NULL || url == NULL) {
		return list;
	}
	return ((id (*)(id, SEL, id))objc_msgSend)(list, sel_registerName("arrayByAddingObject:"), url);
}

__attribute__((constructor))
static void
start(void)
{
	Class class = objc_getClass("UNCNotificationSourceDescription");
	Method method = class ? class_getClassMethod(class, sel_registerName("systemSourceDirectoryURLs")) : NULL;
	bool there = access(BUNDLES, R_OK) == 0;

	if (method != NULL && there) {
		original_directories = (id (*)(id, SEL))method_getImplementation(method);
		method_setImplementation(method, (IMP)directories);
	}
	fprintf(stderr, "hakios: notifications: bundles %s, method %s\n", there ? "there" : "missing",
	    method != NULL ? "hooked" : "not found");
}
