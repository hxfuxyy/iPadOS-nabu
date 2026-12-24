/*
 * Control Center's Bluetooth button. SpringBoard's BluetoothManager connects long before the controller has its firmware, and
 * the button keeps the manager it was made with. Both are put right here in the first minutes. Part of libhakios-sb.dylib.
 *
 * From ios-hyper (melvincarroz), APSL-2.0: NOTICE.md.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SBT_EVERY_S     5
#define SBT_LOOKS       60              /* five minutes */
#define SBT_STATE_ON    3
#define SBT_START_S     600             /* "after a start": this long since the kernel's */

static void
sbt_say(const char *format, ...)
{
	char line[300];
	int n = snprintf(line, sizeof(line), "sb-bluetooth: "), fd;
	va_list ap;

	va_start(ap, format);
	n += vsnprintf(line + n, sizeof(line) - (size_t)n, format, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 2) {
		n = sizeof(line) - 2;
	}
	line[n++] = '\n';
	fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK);
	if (fd >= 0) {
		(void)write(fd, line, (size_t)n);
		close(fd);
	}
}

/* the kernel's service "bluetooth": the controller has its firmware */
static bool
sbt_controller(void)
{
	io_service_t service = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceNameMatching("bluetooth"));

	if (service == MACH_PORT_NULL) {
		return false;
	}
	IOObjectRelease(service);
	return true;
}

static int
sbt_int(id object, const char *name)
{
	return ((int (*)(id, SEL))objc_msgSend)(object, sel_registerName(name));
}

static bool
sbt_bool(id object, const char *name)
{
	return ((BOOL (*)(id, SEL))objc_msgSend)(object, sel_registerName(name)) != NO;
}

/*
 * The button's own manager. It is asked for once, when Control Center is made with SpringBoard; when there was none to be had
 * then, the button keeps "none" for good: never on, and a tap does nothing. It is given the one there is now.
 */
static int (*button_state_was)(id, SEL);

static int
button_state(id button, SEL name)
{
	static int told, last = -1;
	Ivar place = class_getInstanceVariable(object_getClass(button), "_bluetoothManager");
	id manager = place != NULL ? object_getIvar(button, place) : nil;
	bool had = manager != nil;
	int state;

	if (place != NULL && !had) {
		manager = ((id (*)(id, SEL))objc_msgSend)((id)objc_getClass("BluetoothManager"), sel_registerName("sharedInstance"));
		if (manager != nil) {
			object_setIvarWithStrongDefault(button, place, manager);
		}
	}
	state = button_state_was(button, name);
	if ((state != last || !had) && told++ < 20) {
		last = state;
		sbt_say("the button: %s, state %d, shown as %d", had ? "has its manager" : manager != nil ? "had no manager, given one" :
		    "no manager to be had", state, ((int (*)(id, SEL, int))objc_msgSend)(button,
		    sel_registerName("_stateWithOverridesApplied:"), state));
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * (int64_t)NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			id round = ((id (*)(id, SEL))objc_msgSend)(button, sel_registerName("buttonViewForCollapsedConnectivityModule"));

			sbt_say("the button: drawn %p, selected %d, enabled %d", round, round != nil && sbt_bool(round, "isSelected"),
			    round != nil && sbt_bool(round, "isEnabled"));
		});
	}
	return state;
}

static bool
sbt_take_button(void)
{
	Class class = objc_getClass("CCUIBluetoothModuleViewController");
	Method method = class != Nil ? class_getInstanceMethod(class, sel_registerName("_currentState")) : NULL;

	if (button_state_was != NULL) {
		return true;
	}
	if (method == NULL || class_getInstanceVariable(class, "_bluetoothManager") == NULL ||
	    class_getInstanceMethod(class, sel_registerName("_stateWithOverridesApplied:")) == NULL ||
	    class_getInstanceMethod(class, sel_registerName("buttonViewForCollapsedConnectivityModule")) == NULL) {
		return false;
	}
	button_state_was = (int (*)(id, SEL))method_getImplementation(method);
	(void)method_setImplementation(method, (IMP)button_state);
	sbt_say("Control Center's button looked after");
	return true;
}

/* true: the button is right (or cannot be helped), no more looks */
static bool
sbt_look(void)
{
	static const char *const needed[] = { "available", "bluetoothState", "powerState", "denylistEnabled", "setDenylistEnabled:",
	    "_attach", "_cleanup:", "_updateBluetoothState" };
	static int last_state = -1, last_available = -1, unavailable;
	static bool ended;
	Class class = objc_getClass("BluetoothManager");
	id manager;
	int state, available;

	if (class == Nil || !sbt_controller()) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(needed) / sizeof(needed[0]); i++) {
		if (class_getInstanceMethod(class, sel_registerName(needed[i])) == NULL) {
			sbt_say("BluetoothManager has no -%s: left alone", needed[i]);
			return true;
		}
	}
	manager = ((id (*)(id, SEL))objc_msgSend)((id)class, sel_registerName("sharedInstance"));
	if (manager == nil) {
		return false;                   /* (made anew at the next look) */
	}
	available = sbt_bool(manager, "available");
	state = sbt_int(manager, "bluetoothState");
	if (state != last_state || available != last_available) {
		sbt_say("available %d, state %d", available, state);
		last_state = state;
		last_available = available;
	}
	if (!available) {
		/* (its own second attempt first; a session that never became one is given up) */
		if (++unavailable % 3 == 0) {
			((void (*)(id, SEL, BOOL))objc_msgSend)(manager, sel_registerName("_cleanup:"), YES);
			sbt_say("not connected to bluetoothd: connected again (%d)", sbt_bool(manager, "_attach"));
		}
		return false;
	}
	if (state == SBT_STATE_ON) {
		return true;
	}
	if (sbt_int(manager, "powerState") != 1) {
		return false;                   /* (off, or not on yet) */
	}
	if (sbt_bool(manager, "denylistEnabled")) {
		if (ended || clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW) / NSEC_PER_SEC > SBT_START_S) {
			return true;            /* (the user's own tap) */
		}
		ended = true;
		sbt_say("\"until tomorrow\" from before this start: ended");
		((void (*)(id, SEL, BOOL))objc_msgSend)(manager, sel_registerName("setDenylistEnabled:"), NO);
		return false;
	}
	sbt_say("powered, but state %d: looked at again", state);
	((void (*)(id, SEL))objc_msgSend)(manager, sel_registerName("_updateBluetoothState"));
	return false;
}

__attribute__((constructor))
static void
hakios_sb_bluetooth_init(void)
{
	static dispatch_source_t timer;
	static int looks;

	if (strcmp(getprogname(), "SpringBoard") != 0) {
		return;
	}
	timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
	dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, 15 * (int64_t)NSEC_PER_SEC), SBT_EVERY_S * NSEC_PER_SEC,
	    NSEC_PER_SEC);
	dispatch_source_set_event_handler(timer, ^{
		bool taken = sbt_take_button(), good = sbt_look();

		if ((taken && good) || ++looks >= SBT_LOOKS) {
			sbt_say("done after %d looks", looks);
			dispatch_source_cancel(timer);
		}
	});
	dispatch_resume(timer);
}
