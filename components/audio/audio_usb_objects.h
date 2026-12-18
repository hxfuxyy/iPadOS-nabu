#ifndef HAKIOS_AUDIO_USB_OBJECTS_H
#define HAKIOS_AUDIO_USB_OBJECTS_H

#include <stdint.h>

enum {
	USB_OBJECT_FIRST = 0x100,
	USB_OBJECT_COUNT = 7,
};

static inline uint32_t
usb_object_next(uint32_t base)
{
	return base == 0 ? USB_OBJECT_FIRST : base + USB_OBJECT_COUNT;
}

static inline uint32_t
usb_object_local(uint32_t object, uint32_t base, uint32_t first)
{
	if (object < USB_OBJECT_FIRST)
		return object >= first && object - first < USB_OBJECT_COUNT ? 0 : object;
	if (base == 0 || object < base || object - base >= USB_OBJECT_COUNT)
		return 0;
	return first + object - base;
}

#endif
