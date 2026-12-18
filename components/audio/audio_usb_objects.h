#ifndef HAKIOS_AUDIO_USB_OBJECTS_H
#define HAKIOS_AUDIO_USB_OBJECTS_H

#include <stdbool.h>
#include <stdint.h>

enum {
	USB_OBJECT_FIRST = 0x100,
	USB_OBJECT_COUNT = 7,
	USB_NOTIFY_ATTEMPTS = 3,
};

struct usb_device_notice {
	uint32_t generation;
	uint32_t object;
	unsigned attempts_left;
	uint64_t retry_at;
	bool list_read;
	bool uid_read;
	bool delivered;
};

static inline bool
usb_notice_complete(const struct usb_device_notice *notice)
{
	return notice->delivered && notice->list_read && (notice->object == 0 || notice->uid_read);
}

static inline bool
usb_notice_observe(struct usb_device_notice *notice, uint32_t generation, uint32_t object, bool uid)
{
	if (notice->generation != generation || notice->object != object || (uid && object == 0))
		return false;

	bool *read = uid ? &notice->uid_read : &notice->list_read;
	if (*read)
		return false;
	*read = true;
	return true;
}

static inline bool
usb_notice_begin(struct usb_device_notice *notice, uint64_t now, uint64_t delay)
{
	if (notice->attempts_left == 0 || now < notice->retry_at || usb_notice_complete(notice))
		return false;
	notice->attempts_left--;
	notice->retry_at = now + delay;
	return true;
}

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
