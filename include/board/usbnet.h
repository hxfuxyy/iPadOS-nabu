/* Shared between the resident loader and XNU. One producer and one consumer per ring. */
#ifndef HK_USBNET_H
#define HK_USBNET_H
#include <stdint.h>

#define HK_NET_MAGIC 0x324e4b48u /* HKN2, shared layout version */
#define HK_NET_PAGE  16384u
#define HK_NET_SLOTS 256u
#define HK_NET_MIN   14u
#define HK_NET_MAX   1514u
#define HK_NET_BATCH_FRAMES 128u

/* oem net-start 2 opens a session. Each bulk OUT is followed by one bulk IN.
 * Four little-endian uint16s: frame count, accepted OUT frames, OUT credits,
 * operation. Accepted and credits are zero on requests. Records are uint16
 * length + Ethernet bytes, with a zero pad if needed to end in a short USB
 * packet at all supported endpoint packet sizes (multiples of 64). */
#define HK_NET_HEADER 8u
#define HK_NET_DATA   0u
#define HK_NET_STOP   1u
#define HK_NET_ERROR  2u
#define HK_NET_WIRE_MAX (HK_NET_HEADER + HK_NET_BATCH_FRAMES * (2 + HK_NET_MAX) + 1)
#define HK_NET_USB_BUFFER ((HK_NET_WIRE_MAX + 1023u) & ~1023u)

/* Opposite writers never touch the same cache line. Slots are producer-owned. */
struct hk_net_index {
	volatile uint32_t value;
} __attribute__((aligned(128)));

struct hk_net_slot {
	uint16_t length;
	uint8_t frame[HK_NET_MAX];
} __attribute__((aligned(128)));

struct hk_net_ring {
	struct hk_net_index head;
	struct hk_net_index tail;
	struct hk_net_slot slots[HK_NET_SLOTS];
};

struct hk_net_shared {
	uint32_t magic;
	struct hk_net_index ready; /* written by XNU after the Ethernet interface attaches */
	struct hk_net_ring to_kernel;
	struct hk_net_ring to_host;
};

#define HK_NET_MAP_SIZE ((sizeof(struct hk_net_shared) + HK_NET_PAGE - 1) & ~(HK_NET_PAGE - 1))

static inline struct hk_net_slot *
hk_net_slot(struct hk_net_ring *ring, uint32_t sequence)
{
	return &ring->slots[sequence % HK_NET_SLOTS];
}

static inline int
hk_net_frame_ok(unsigned length)
{
	return length >= HK_NET_MIN && length <= HK_NET_MAX;
}

static inline unsigned
hk_net_get16(const uint8_t *bytes)
{
	return bytes[0] | (unsigned)bytes[1] << 8;
}

static inline void
hk_net_put16(uint8_t *bytes, unsigned value)
{
	bytes[0] = (uint8_t)value;
	bytes[1] = (uint8_t)(value >> 8);
}
#endif
