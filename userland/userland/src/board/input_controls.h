/* Input policy shared by the two BackBoard injectors. */
static void
cover_state(IOHIDServiceClientRef buttons, uint32_t closed, bool lock_held)
{
	uint32_t power;
	size_t size = sizeof(power);

	if (!sleep_key || buttons == NULL || lock_held || closed > 1) {
		return;
	}
	if (sysctlbyname("hw.backlight.power", &power, &size, NULL, 0) != 0 ||
	    size != sizeof(power) || power > 2) {
		say("hall: display power unavailable\n");
		return;
	}
	if ((power != 0) != closed) {
		say("hall: %s, display already %s\n", closed ? "closed" : "open", power ? "lit" : "off");
		return;
	}
	say("hall: %s -> power-key short press\n", closed ? "closed" : "open");
	struct hakios_touch press = {
		.time = mach_absolute_time(), .type = HAKIOS_BUTTON_DOWN, .finger = HAKIOS_BUTTON_LOCK,
	};
	send_button(buttons, &press);
	usleep(30000);
	press.time = mach_absolute_time();
	press.type = HAKIOS_BUTTON_UP;
	send_button(buttons, &press);
}

#define ORIENTATION_SYSCTL "kern.hakios.orientation"

static bool
read_orientation(int *value)
{
	size_t size = sizeof(*value);

	return sysctlbyname(ORIENTATION_SYSCTL, value, &size, NULL, 0) == 0 &&
	    size == sizeof(*value) && *value >= -1 && *value <= 3;
}

static void
orientation_start(void)
{
	int value;

	/* The kernel rejects reads with ENOENT when rotate=1 is absent. */
	if (!read_orientation(&value)) {
		return;
	}

	Class cls = objc_getClass("BKOrientationManager");
	SEL shared = sel_registerName("sharedInstance");
	SEL update = sel_registerName("updateDeviceOrientation:changeSource:");
	SEL current = sel_registerName("currentRawDeviceOrientation");
	bool use_manager = cls != Nil && class_getClassMethod(cls, shared) != NULL &&
	    class_getInstanceMethod(cls, update) != NULL && class_getInstanceMethod(cls, current) != NULL;

	Class hid_cls = objc_getClass("BKHIDSystemInterface");
	SEL hid_update = sel_registerName("hidSystem:receivedUpdatedDeviceOrientation:");
	bool use_hid = !use_manager && hid_cls != Nil && class_getClassMethod(hid_cls, shared) != NULL &&
	    class_getInstanceMethod(hid_cls, hid_update) != NULL;
	if (!use_manager && !use_hid) {
		say("rotate: BackBoard orientation manager API unavailable\n");
		return;
	}

	dispatch_queue_t queue = dispatch_queue_create("hakios.orientation",
	    DISPATCH_QUEUE_SERIAL_WITH_AUTORELEASE_POOL);
	dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
	__block int previous = -1, attempted = -1;
	dispatch_source_set_event_handler(timer, ^{
		int requested;
		if (!read_orientation(&requested) || requested < 0) {
			return;
		}
		static const long long orientations[] = { 1, 3, 2, 4 };
		long long device = orientations[requested];
		if (use_hid) {
			if (requested == previous) {
				return;
			}
			id hid = ((id (*)(Class, SEL))objc_msgSend)(hid_cls, shared);
			if (hid == nil) {
				return;
			}
			((void (*)(id, SEL, id, long long))objc_msgSend)(hid, hid_update, nil, device);
			say("rotate: orientation %d requested via BackBoard HID\n", requested);
			previous = requested;
			return;
		}
		id manager = ((id (*)(Class, SEL))objc_msgSend)(cls, shared);
		if (manager == nil) {
			return;
		}
		long long raw = ((long long (*)(id, SEL))objc_msgSend)(manager, current);
		if (requested == previous && raw == device) {
			return;
		}
		((void (*)(id, SEL, long long, long long))objc_msgSend)(manager, update, device, 2);
		raw = ((long long (*)(id, SEL))objc_msgSend)(manager, current);
		if (raw == device || requested != attempted) {
			say("rotate: orientation %d requested, BackBoard raw %lld (%s)\n",
			    requested, raw, raw == device ? "accepted" : "pending");
		}
		attempted = requested;
		if (raw == device) {
			previous = requested;
		}
	});
	dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC, 20 * NSEC_PER_MSEC);
	dispatch_resume(timer);
	say("rotate: BackBoard orientation control ready%s\n", use_hid ? " (HID)" : "");
}
