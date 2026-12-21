/* Resident EFI image memory, excluded from the XNU window by the firmware memory map. */
#include "../../../../include/board/usbnet.h"

/* PE/COFF limits static alignment to 8 KiB. Reserve room to align the
 * physical mapping to a full XNU page, with no other data on its pages. */
static uint8_t net_storage[HK_NET_MAP_SIZE + HK_NET_PAGE - 1];
static struct hk_net_shared *net_shared;
static int usbnet_enabled;

#define NET_CACHE(op, object) do {                                      \
	uint64_t at = (uint64_t)(uintptr_t)&(object);                     \
	op(at, at + sizeof(object));                                    \
} while (0)

static int
usbnet_boot_enabled(const char *args)
{
	for (const char *p = args; *p; p++)
		if ((p == args || p[-1] == ' ') && starts_with(p, "usbnet=1") &&
		    (p[8] == 0 || p[8] == ' ')) return 1;
	return 0;
}

static void
usbnet_prepare(int enabled)
{
	usbnet_enabled = enabled;
	if (!enabled) return;
	uintptr_t pa = ((uintptr_t)net_storage + HK_NET_PAGE - 1) & ~(uintptr_t)(HK_NET_PAGE - 1);
	net_shared = (void *)pa;
	memset(net_shared, 0, sizeof(*net_shared));
	net_shared->magic = HK_NET_MAGIC;
	NET_CACHE(flush_dcache, *net_shared);
}

_Static_assert(HK_NET_USB_BUFFER <= USB_CHUNK, "usbnet bulk buffer exceeds USB DMA buffer");

enum usbnet_phase { NET_IDLE, NET_OUT, NET_IN, NET_CLOSING };
static enum usbnet_phase net_phase;
static uint64_t net_deadline;
static unsigned net_sent_slots, net_reply_size;

static void
usbnet_cancel(void)
{
	if (net_phase != NET_IDLE) {
		USB->abort_xfer(net_phase == NET_OUT ? USB_EP_OUT : USB_EP_IN);
		net_phase = NET_IDLE;
	}
}

/* Ring spans wrap at most once. Do cache maintenance once per span, before
 * publishing the producer head or reading consumer-owned frame contents. */
static void
usbnet_sync_slots(struct hk_net_ring *ring, uint32_t start, unsigned count,
    void (*sync)(uint64_t, uint64_t))
{
	unsigned index = start % HK_NET_SLOTS;
	unsigned first = HK_NET_SLOTS - index;
	if (!count) return;
	if (first > count) first = count;
	sync((uintptr_t)&ring->slots[index], (uintptr_t)&ring->slots[index + first]);
	if (count > first)
		sync((uintptr_t)&ring->slots[0], (uintptr_t)&ring->slots[count - first]);
}

static int
usbnet_valid_request(uint64_t size)
{
	if (size < HK_NET_HEADER || size > HK_NET_WIRE_MAX) return 0;
	unsigned count = hk_net_get16(usb_rx_buf);
	unsigned op = hk_net_get16(usb_rx_buf + 6);
	if (count > HK_NET_BATCH_FRAMES || hk_net_get16(usb_rx_buf + 2) ||
	    hk_net_get16(usb_rx_buf + 4) || (op != HK_NET_DATA && (op != HK_NET_STOP || count)))
		return 0;

	unsigned offset = HK_NET_HEADER;
	for (unsigned i = 0; i < count; i++) {
		if (size - offset < 2) return 0;
		unsigned length = hk_net_get16(usb_rx_buf + offset);
		if (!hk_net_frame_ok(length) || length > size - offset - 2) return 0;
		offset += 2 + length;
	}
	if (offset % 64 == 0)
		return size == offset + 1 && usb_rx_buf[offset] == 0;
	return size == offset;
}

/* The advertised credits are a lower bound until the next request, since
 * only this core adds frames to the ring. Accept an ordered prefix if needed. */
static unsigned
usbnet_receive(unsigned count, unsigned *credits)
{
	struct hk_net_ring *ring = &net_shared->to_kernel;
	NET_CACHE(flush_dcache, ring->tail);
	uint32_t head = ring->head.value;
	uint32_t used = head - ring->tail.value;
	unsigned free = used <= HK_NET_SLOTS ? HK_NET_SLOTS - used : 0;
	if (count > free) count = free;
	*credits = free - count;
	if (!count) return 0;

	const uint8_t *bytes = usb_rx_buf + HK_NET_HEADER;
	for (unsigned i = 0; i < count; i++) {
		struct hk_net_slot *slot = hk_net_slot(ring, head + i);
		slot->length = hk_net_get16(bytes);
		memcpy(slot->frame, bytes + 2, slot->length);
		bytes += 2 + slot->length;
	}
	usbnet_sync_slots(ring, head, count, clean_dcache);
	ring->head.value = head + count;
	NET_CACHE(clean_dcache, ring->head);
	return count;
}

static unsigned
usbnet_pack(unsigned *size)
{
	struct hk_net_ring *ring = &net_shared->to_host;
	uint32_t tail = ring->tail.value;
	NET_CACHE(flush_dcache, ring->head);
	uint32_t count = ring->head.value - tail;
	if (count > HK_NET_SLOTS) return 0;
	if (count > HK_NET_BATCH_FRAMES) count = HK_NET_BATCH_FRAMES;

	usbnet_sync_slots(ring, tail, count, flush_dcache);
	net_sent_slots = count;
	unsigned frames = 0;
	for (unsigned i = 0; i < count; i++) {
		struct hk_net_slot *slot = hk_net_slot(ring, tail + i);
		unsigned length = slot->length;
		if (!hk_net_frame_ok(length)) continue;
		hk_net_put16(usb_tx_buf + *size, length);
		memcpy(usb_tx_buf + *size + 2, slot->frame, length);
		*size += 2 + length;
		frames++;
	}
	return frames;
}

static void
usbnet_submit(uint8_t endpoint, unsigned size, uint8_t *buffer, enum usbnet_phase phase)
{
	net_phase = NET_IDLE;
	if (!EFI_ERROR(usb_submit(endpoint, size, buffer))) {
		net_phase = phase;
		net_deadline = READ_SYSREG(CNTVCT_EL0) + READ_SYSREG(CNTFRQ_EL0) / 2;
	}
}

static void
usbnet_post_out(void)
{
	usbnet_submit(USB_EP_OUT, HK_NET_USB_BUFFER, usb_rx_buf, NET_OUT);
}

static void
usbnet_reply(uint64_t received_size)
{
	unsigned size = HK_NET_HEADER;
	unsigned frames = 0, accepted = 0, credits = 0;
	unsigned op = HK_NET_ERROR;
	net_sent_slots = 0;
	if (usbnet_valid_request(received_size)) {
		op = hk_net_get16(usb_rx_buf + 6);
		if (op == HK_NET_DATA) {
			accepted = usbnet_receive(hk_net_get16(usb_rx_buf), &credits);
			frames = usbnet_pack(&size);
		}
	}
	hk_net_put16(usb_tx_buf, frames);
	hk_net_put16(usb_tx_buf + 2, accepted);
	hk_net_put16(usb_tx_buf + 4, credits);
	hk_net_put16(usb_tx_buf + 6, op);
	if (size % 64 == 0)
		usb_tx_buf[size++] = 0;
	net_reply_size = size;
	usbnet_submit(USB_EP_IN, size, usb_tx_buf, op == HK_NET_DATA ? NET_IN : NET_CLOSING);
}

/* Pump one event per pass so the loader can also service storage and watch XNU. */
static void
usbnet_poll_session(void)
{
	uint32_t msg = UsbDeviceEventNoEvent;
	uint64_t size = 0;
	usb_device_event_data data;
	USB->handle_event(&msg, &size, &data);
	if (msg == UsbDeviceEventDeviceStateChange) {
		usb_state_changed(&data);
		net_phase = NET_IDLE;
		return;
	}
	if (mtp_event(msg, &data)) return;
	uint8_t endpoint = net_phase == NET_OUT ? USB_EP_OUT : USB_EP_IN;
	if (msg == UsbDeviceEventTransferNotification && data.transfer.endpoint_index == endpoint &&
	    data.transfer.status != UsbDeviceTransferStatusActive) {
		if (data.transfer.status != UsbDeviceTransferStatusCompleteOK) {
			net_phase = NET_IDLE;
		} else if (net_phase == NET_OUT) {
			__atomic_store_n(&host_last_cmd, READ_SYSREG(CNTVCT_EL0), __ATOMIC_RELAXED);
			if (data.transfer.bytes_completed <= HK_NET_USB_BUFFER) {
				invalidate_dcache((uintptr_t)usb_rx_buf, (uintptr_t)usb_rx_buf + data.transfer.bytes_completed);
				usbnet_reply(data.transfer.bytes_completed);
			} else {
				net_phase = NET_IDLE;
			}
		} else if (net_phase == NET_IN && data.transfer.bytes_completed == net_reply_size) {
			if (net_sent_slots) {
				struct hk_net_ring *ring = &net_shared->to_host;
				ring->tail.value += net_sent_slots;
				NET_CACHE(clean_dcache, ring->tail);
			}
			usbnet_post_out();
		} else {
			net_phase = NET_IDLE;
		}
	} else if (READ_SYSREG(CNTVCT_EL0) >= net_deadline) {
		usbnet_cancel();
	}
}

static void
usbnet_command(const char *cmd, int busy)
{
	if (!str_eq(cmd, "oem net-start 2")) {
		fb_reply("FAIL", "use net-start 2");
		return;
	}
	if (!busy || !usbnet_enabled) {
		fb_reply("FAIL", "requires running kernel with usbnet=1");
		return;
	}
	NET_CACHE(flush_dcache, net_shared->ready);
	if (!net_shared->ready.value) {
		fb_reply("FAIL", "usbnet not ready");
		return;
	}
	static const uint8_t reply[] = "OKAYHKN2";
	if (usb_tx(reply, sizeof(reply) - 1) == sizeof(reply) - 1)
		usbnet_post_out();
	else
		USB->abort_xfer(USB_EP_IN);
}
