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
	return notice->delivered && notice->list_read &&
	       (notice->object == 0 || notice->uid_read);
}

struct usb_route_snapshot {
	uint32_t matching_id;
	unsigned usb_count;
	bool complete;
};

static inline bool
usb_route_snapshot_ready(const struct usb_route_snapshot *snapshot, bool connected)
{
	return snapshot->complete && (connected ? snapshot->usb_count == 1 && snapshot->matching_id != 0 :
	    snapshot->usb_count == 0);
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
usb_retry_begin(unsigned *attempts_left, uint64_t *retry_at, uint64_t now, uint64_t delay)
{
	if (*attempts_left == 0 || now < *retry_at)
		return false;
	(*attempts_left)--;
	*retry_at = now + delay;
	return true;
}

static inline bool
usb_notice_begin(struct usb_device_notice *notice, uint64_t now, uint64_t delay)
{
	return !usb_notice_complete(notice) && usb_retry_begin(&notice->attempts_left, &notice->retry_at, now, delay);
}

struct usb_route_notice {
	unsigned attempts_left;
	uint64_t retry_at;
};

static inline bool
usb_route_notice_begin(struct usb_route_notice *notice, bool listener_ready, uint64_t now, uint64_t delay)
{
	return listener_ready && usb_retry_begin(&notice->attempts_left, &notice->retry_at, now, delay);
}

static inline uint32_t
usb_object_next(uint32_t base)
{
	return base == 0 ? USB_OBJECT_FIRST : base + USB_OBJECT_COUNT;
}

static inline int64_t
usb_location_id(uint32_t base, bool connected)
{
	return connected && base >= USB_OBJECT_FIRST ? base : 0;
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
