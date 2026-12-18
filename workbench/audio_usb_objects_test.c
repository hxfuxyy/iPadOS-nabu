#include <assert.h>
#include <stdio.h>

#include "../components/audio/audio_usb_objects.h"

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
	puts("audio_usb_objects_test: all tests passed");
	return 0;
}
