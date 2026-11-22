/* Ethernet link carried by the loader running on another core. */
#include <libkern/libkern.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <sys/board/net.h>
#include <sys/board/usbnet.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "log.h"

#define USBNET_UNIT 1
#define USBNET_POLL_FRAMES 64u

static struct hk_net_shared *shared;
static unsigned int attached;
SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios, OID_AUTO, usbnet, CTLFLAG_RD | CTLFLAG_LOCKED,
    &attached, 0, "loader USB Ethernet interface attached");

static void
usbnet_barrier(void)
{
	/* Complete writes from the non-cacheable XNU mapping before publication. */
	__asm__ volatile("dsb sy" ::: "memory");
}

/*
 * The rings are mapped VM_WIMG_WCOMB, which faults on unaligned accesses: a frame starts 2 bytes into its 4-byte
 * aligned slot (after the length), so memcpy/mbuf_copydata straight to or from it panicked ("Unaligned kernel data
 * abort" in memmove from usbnet_poll). Move whole slots as aligned 32-bit words through a normal buffer instead.
 */
static unsigned
usbnet_slot_read(const struct hk_net_slot *slot, uint32_t *dst)
{
	const volatile uint32_t *src = (const volatile uint32_t *)(const void *)slot;
	uint16_t length;
	dst[0] = src[0];
	memcpy(&length, dst, sizeof(length));
	if (!hk_net_frame_ok(length)) return 0;
	for (size_t i = 1; i < (2u + length + 3) / 4; i++)
		dst[i] = src[i];
	return length;
}

static void
usbnet_slot_write(struct hk_net_slot *slot, const uint8_t *src, size_t bytes)
{
	volatile uint32_t *dst = (volatile uint32_t *)(void *)slot;
	for (size_t i = 0; i < (bytes + 3) / 4; i++) {
		uint32_t w;
		memcpy(&w, src + i * 4, 4);
		dst[i] = w;
	}
}

_Static_assert(sizeof(struct hk_net_slot) % 4 == 0, "usbnet slots must stay 4-byte multiples");

/* The shared Ethernet driver serializes output. */
static bool
usbnet_transmit(mbuf_t packet, size_t length)
{
	struct hk_net_ring *ring = &shared->to_host;
	uint32_t head = ring->head.value;

	if (length < HK_NET_MIN || length > HK_NET_MAX || head - ring->tail.value >= HK_NET_SLOTS) return false;
	usbnet_barrier();
	struct hk_net_slot *slot = hk_net_slot(ring, head);
	static uint32_t out[(sizeof(struct hk_net_slot) + 3) / 4];   /* output is serialized */
	uint8_t *buf = (uint8_t *)out;
	if (mbuf_copydata(packet, 0, length, buf + 2) != 0) return false;
	uint16_t len16 = (uint16_t)length;
	memcpy(buf, &len16, 2);
	usbnet_slot_write(slot, buf, 2 + length);
	usbnet_barrier();
	ring->head.value = head + 1;
	usbnet_barrier();
	return true;
}

static unsigned
usbnet_poll(void)
{
	struct hk_net_ring *ring = &shared->to_kernel;
	uint32_t tail = ring->tail.value;
	uint32_t count = ring->head.value - tail;
	uint32_t raw[(sizeof(struct hk_net_slot) + 3) / 4];
	uint8_t *frame = (uint8_t *)raw + 2;

	if (!count || count > HK_NET_SLOTS) return 0;
	/* Publish space during a burst, then let the network thread repoll immediately. */
	if (count > USBNET_POLL_FRAMES) count = USBNET_POLL_FRAMES;
	usbnet_barrier();
	for (uint32_t i = 0; i < count; i++) {
		unsigned length = usbnet_slot_read(hk_net_slot(ring, tail + i), raw);
		if (length)
			hakios_net_input_unit(USBNET_UNIT, frame, length);
	}
	usbnet_barrier();
	ring->tail.value = tail + count;
	usbnet_barrier();
	return count;
}

static const struct hakios_net_link usbnet_link = {
	.name = "loader USB",
	.unit = USBNET_UNIT,
	.address = { 0x02, 0x48, 0x4b, 0x77, 0x00, 0x02 },
	.up = true,
	.transmit = usbnet_transmit,
	.poll = usbnet_poll,
	.poll_fast_us = 100,
};

void
hakios_usbnet_init(void)
{
	DTEntry chosen;
	const void *value;
	unsigned int size;
	uint32_t enabled = 0;
	uint64_t pa;

	if (!PE_parse_boot_argn("usbnet", &enabled, sizeof(enabled)) || enabled != 1) return;
	if (SecureDTLookupEntry(NULL, "/chosen", &chosen) != kSuccess ||
	    SecureDTGetProperty(chosen, "usbnet-shared-pa", &value, &size) != kSuccess ||
	    size != sizeof(pa)) {
		hakios_say("usbnet: no resident loader rings\n");
		return;
	}
	memcpy(&pa, value, sizeof(pa));
	if (!pa || pa % HK_NET_PAGE || pa > UINT64_MAX - HK_NET_MAP_SIZE) return;
	shared = (void *)ml_io_map_unmappable((vm_offset_t)pa, HK_NET_MAP_SIZE, VM_WIMG_WCOMB);
	if (!shared || shared->magic != HK_NET_MAGIC || !hakios_net_attach(&usbnet_link)) {
		hakios_say("usbnet: cannot map rings or attach en1\n");
		if (shared) ml_io_unmap((vm_offset_t)shared, HK_NET_MAP_SIZE);
		shared = NULL;
		return;
	}
	shared->ready.value = 1;
	usbnet_barrier();
	attached = 1;
	hakios_say("usbnet: en1 attached, rings ready\n");
}
