#include <assert.h>
#include <stdio.h>

#include "../components/audio/audio_usb_objects.h"

static void
test_notifications(void)
{
	struct usb_device_notice notice = {
		.generation = 1,
		.object = USB_OBJECT_FIRST,
		.attempts_left = USB_NOTIFY_ATTEMPTS,
	};
	assert(usb_notice_begin(&notice, 0, 20));
	notice.delivered = true;
	assert(!usb_notice_complete(&notice));
	assert(!usb_notice_begin(&notice, 19, 20));
	assert(usb_notice_begin(&notice, 20, 20));
	assert(usb_notice_observe(&notice, 1, USB_OBJECT_FIRST, false));
	assert(!usb_notice_observe(&notice, 1, USB_OBJECT_FIRST, false));
	assert(!usb_notice_complete(&notice));
	assert(usb_notice_observe(&notice, 1, USB_OBJECT_FIRST, true));
	assert(usb_notice_complete(&notice));
	assert(!usb_notice_begin(&notice, 40, 20));

	uint32_t replacement = usb_object_next(USB_OBJECT_FIRST);
	notice = (struct usb_device_notice){
		.generation = 2,
		.object = replacement,
		.attempts_left = USB_NOTIFY_ATTEMPTS,
	};
	assert(!usb_notice_observe(&notice, 1, USB_OBJECT_FIRST, true));
	assert(!usb_notice_observe(&notice, 2, USB_OBJECT_FIRST, false));
	assert(usb_notice_begin(&notice, 40, 20));
	assert(usb_notice_observe(&notice, 2, replacement, false));
	assert(usb_notice_observe(&notice, 2, replacement, true));
	assert(!usb_notice_complete(&notice));
	assert(usb_notice_begin(&notice, 60, 20));
	assert(usb_notice_begin(&notice, 80, 20));
	assert(!usb_notice_begin(&notice, 100, 20));

	notice = (struct usb_device_notice){
		.generation = 3,
		.attempts_left = USB_NOTIFY_ATTEMPTS,
	};
	assert(usb_notice_begin(&notice, 100, 20));
	notice.delivered = true;
	assert(!usb_notice_observe(&notice, 2, replacement, false));
	assert(!usb_notice_observe(&notice, 3, 0, true));
	assert(usb_notice_observe(&notice, 3, 0, false));
	assert(usb_notice_complete(&notice));
	assert(!usb_notice_begin(&notice, 120, 20));
}

static void
test_route_refresh(void)
{
	struct usb_route_notice notice = { .attempts_left = USB_NOTIFY_ATTEMPTS };
	struct usb_route_snapshot snapshot = { 0 };

	assert(!usb_route_notice_begin(&notice, false, 100, 20));
	assert(notice.attempts_left == USB_NOTIFY_ATTEMPTS);
	assert(usb_route_notice_begin(&notice, true, 100, 20));
	assert(!usb_route_snapshot_ready(&snapshot, false));
	assert(!usb_route_snapshot_ready(&snapshot, true));
	snapshot.complete = true;
	assert(!usb_route_snapshot_ready(&snapshot, true));
	assert(usb_route_snapshot_ready(&snapshot, false));

	snapshot.usb_count = 1;
	assert(!usb_route_snapshot_ready(&snapshot, true));
	assert(!usb_route_snapshot_ready(&snapshot, false));
	snapshot.matching_id = 47;
	snapshot.usb_count = 2;
	assert(!usb_route_snapshot_ready(&snapshot, true));
	assert(!usb_route_notice_begin(&notice, true, 119, 20));
	assert(usb_route_notice_begin(&notice, true, 120, 20));
	snapshot.usb_count = 1;
	assert(usb_route_snapshot_ready(&snapshot, true));
	assert(!usb_route_snapshot_ready(&snapshot, false));

	assert(usb_route_notice_begin(&notice, true, 140, 20));
	assert(!usb_route_notice_begin(&notice, true, 160, 20));
	notice = (struct usb_route_notice){ .attempts_left = USB_NOTIFY_ATTEMPTS };
	assert(usb_route_notice_begin(&notice, true, 160, 20));
	snapshot = (struct usb_route_snapshot){ .complete = true };
	assert(usb_route_snapshot_ready(&snapshot, false));
}

static void
test_location_id(void)
{
	uint32_t first = usb_object_next(0);
	uint32_t replacement = usb_object_next(first);

	assert(usb_location_id(0, false) == 0);
	assert(usb_location_id(0, true) == 0);
	assert(usb_location_id(first, true) == first);
	assert(usb_location_id(first, false) == 0);
	assert(usb_location_id(replacement, true) == replacement);
	assert(usb_location_id(UINT32_MAX, true) == INT64_C(4294967295));
}

int
main(void)
{
	const uint32_t first_local = 13;
	uint32_t headset = usb_object_next(0);
	uint32_t dongle = usb_object_next(headset);
	uint32_t reconnected = usb_object_next(dongle);

	assert(usb_object_local(2, 0, first_local) == 2);
	assert(usb_object_local(2, headset, first_local) == 2);
	assert(usb_object_local(first_local + USB_OBJECT_COUNT, headset, first_local) == first_local + USB_OBJECT_COUNT);
	assert(usb_object_local(headset - 1, headset, first_local) == headset - 1);
	assert(usb_object_local(headset + USB_OBJECT_COUNT, headset, first_local) == 0);
	for (uint32_t i = 0; i < USB_OBJECT_COUNT; i++) {
		assert(usb_object_local(headset + i, headset, first_local) == first_local + i);
		assert(usb_object_local(first_local + i, headset, first_local) == 0);
		assert(usb_object_local(headset + i, reconnected, first_local) == 0);
		assert(usb_object_local(reconnected + i, reconnected, first_local) == first_local + i);
		assert(usb_object_local(headset + i, dongle, first_local) == 0);
		assert(usb_object_local(dongle + i, headset, first_local) == 0);
		assert(usb_object_local(dongle + i, dongle, first_local) == first_local + i);
		assert(usb_object_local(dongle + i, 0, first_local) == 0);
	}
	test_notifications();
	test_route_refresh();
	test_location_id();
	puts("audio_usb_objects_test: all tests passed");
	return 0;
}
