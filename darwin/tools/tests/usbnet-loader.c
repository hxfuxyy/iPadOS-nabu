#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define USB_EP_OUT 0x01
#define USB_EP_IN 0x81
#define USB_CHUNK (1024 * 1024)
#define EFI_ERROR(status) ((status) != 0)
#define READ_SYSREG(name) (name)
enum { UsbDeviceEventNoEvent, UsbDeviceEventDeviceStateChange, UsbDeviceEventTransferNotification };
enum { UsbDeviceTransferStatusActive, UsbDeviceTransferStatusCompleteOK, UsbDeviceTransferStatusCancelled };
enum { UsbDeviceStateConnected, UsbDeviceStateDisconnected };
typedef union {
	uint32_t device_state;
	struct { uint32_t status; uint8_t endpoint_index; uint64_t bytes_completed; } transfer;
} usb_device_event_data;

static uint8_t usb_rx_buf[USB_CHUNK], usb_tx_buf[USB_CHUNK];
static uint64_t CNTVCT_EL0, CNTFRQ_EL0 = 1000, host_last_cmd;
static int usb_connected = 1;
static unsigned endpoint, length, aborted;
static uint32_t event;
static usb_device_event_data notification;
static char status[5], payload[64];
static struct {
	int (*abort_xfer)(uint8_t);
	int (*send)(uint8_t, uint64_t, void *);
	void (*handle_event)(uint32_t *, uint64_t *, usb_device_event_data *);
} usb, *USB = &usb;

static int abort_transfer(uint8_t ep) { aborted = ep; return 0; }
static int starts_with(const char *s, const char *p) { return !strncmp(s, p, strlen(p)); }
static int str_eq(const char *a, const char *b) { return !strcmp(a, b); }
static void flush_dcache(uint64_t lo, uint64_t hi) { assert(lo < hi); }
static void clean_dcache(uint64_t lo, uint64_t hi) { assert(lo < hi); }

static void
fb_reply(const char *code, const char *text)
{
	snprintf(status, sizeof(status), "%s", code);
	snprintf(payload, sizeof(payload), "%s", text);
}

static int64_t
usb_tx(const uint8_t *buf, uint64_t n)
{
	assert(n == 8 && !memcmp(buf, "OKAYHKN2", 8));
	return n;
}

static int
submit(uint8_t ep, uint64_t n, void *buf)
{
	assert(n <= USB_CHUNK);
	assert(buf == (ep == USB_EP_OUT ? usb_rx_buf : usb_tx_buf));
	endpoint = ep;
	length = n;
	return 0;
}

static void
handle_event(uint32_t *msg, uint64_t *size, usb_device_event_data *data)
{
	(void)size;
	*msg = event;
	*data = notification;
	event = UsbDeviceEventNoEvent;
}

#include "../../../arch/arm64/boot/src/usbnet.c"

static void
complete(unsigned size)
{
	event = UsbDeviceEventTransferNotification;
	notification.transfer.status = UsbDeviceTransferStatusCompleteOK;
	notification.transfer.endpoint_index = endpoint;
	notification.transfer.bytes_completed = size;
	usbnet_poll_session();
}

static unsigned
request(unsigned op, unsigned count, unsigned frame_size)
{
	memset(usb_rx_buf, 0, HK_NET_HEADER);
	hk_net_put16(usb_rx_buf, count);
	hk_net_put16(usb_rx_buf + 6, op);
	unsigned size = HK_NET_HEADER;
	for (unsigned i = 0; i < count; i++) {
		hk_net_put16(usb_rx_buf + size, frame_size);
		memset(usb_rx_buf + size + 2, i, frame_size);
		size += 2 + frame_size;
	}
	if (size % 64 == 0) usb_rx_buf[size++] = 0;
	return size;
}

int
main(void)
{
	assert(usbnet_boot_enabled("bootcpu=7 usbnet=1"));
	assert(!usbnet_boot_enabled("xusbnet=1 usbnet=10 usbnet=0"));
	usb.abort_xfer = abort_transfer;
	usb.send = submit;
	usb.handle_event = handle_event;
	usbnet_prepare(0);
	usbnet_command("oem net-start 2", 1);
	assert(!strcmp(payload, "requires running kernel with usbnet=1"));
	usbnet_prepare(1);
	assert((uintptr_t)net_shared % HK_NET_PAGE == 0);
	assert(net_shared->magic == HK_NET_MAGIC);
	usbnet_command("oem net-start 1", 1);
	assert(!strcmp(payload, "use net-start 2"));
	usbnet_command("oem net-start 2", 0);
	assert(!strcmp(payload, "requires running kernel with usbnet=1"));
	usbnet_command("oem net-start 2", 1);
	assert(!strcmp(payload, "usbnet not ready"));
	net_shared->ready.value = 1;
	usbnet_command("oem net-start 2", 1);
	assert(net_phase == NET_OUT && endpoint == USB_EP_OUT && length == HK_NET_USB_BUFFER);

	struct hk_net_ring *rx = &net_shared->to_kernel;
	struct hk_net_ring *tx = &net_shared->to_host;
	rx->head.value = rx->tail.value = UINT32_MAX;
	tx->tail.value = UINT32_MAX;
	tx->head.value = tx->tail.value + HK_NET_BATCH_FRAMES + 1;
	for (unsigned i = 0; i < HK_NET_BATCH_FRAMES + 1; i++) {
		struct hk_net_slot *slot = hk_net_slot(tx, tx->tail.value + i);
		slot->length = HK_NET_MAX;
		memset(slot->frame, i, HK_NET_MAX);
	}
	unsigned size = request(HK_NET_DATA, HK_NET_BATCH_FRAMES, HK_NET_MAX);
	CNTVCT_EL0++;
	complete(size);
	assert(host_last_cmd == CNTVCT_EL0);
	assert(net_phase == NET_IN && endpoint == USB_EP_IN && length == size);
	assert(hk_net_get16(usb_tx_buf) == HK_NET_BATCH_FRAMES);
	assert(hk_net_get16(usb_tx_buf + 2) == HK_NET_BATCH_FRAMES);
	assert(hk_net_get16(usb_tx_buf + 4) == HK_NET_SLOTS - HK_NET_BATCH_FRAMES);
	assert(!memcmp(usb_tx_buf + HK_NET_HEADER, usb_rx_buf + HK_NET_HEADER, size - HK_NET_HEADER));
	assert(rx->head.value == UINT32_MAX + HK_NET_BATCH_FRAMES);
	assert(hk_net_slot(rx, 0)->length == HK_NET_MAX && hk_net_slot(rx, 0)->frame[HK_NET_MAX - 1] == 1);
	complete(size - 1);
	assert(net_phase == NET_IDLE && tx->tail.value == UINT32_MAX);

	usbnet_command("oem net-start 2", 1);
	rx->head.value = rx->tail.value + HK_NET_SLOTS - 1;
	complete(request(HK_NET_DATA, 2, HK_NET_MIN));
	assert(hk_net_get16(usb_tx_buf + 2) == 1 && hk_net_get16(usb_tx_buf + 4) == 0);
	assert(rx->head.value == rx->tail.value + HK_NET_SLOTS);
	complete(length);
	assert(net_phase == NET_OUT && tx->tail.value == UINT32_MAX + HK_NET_BATCH_FRAMES);
	complete(request(HK_NET_DATA, 0, 0));
	assert(hk_net_get16(usb_tx_buf) == 1 && hk_net_get16(usb_tx_buf + 2) == 0);
	complete(length);
	assert(tx->head.value == tx->tail.value);

	rx->tail.value = rx->head.value;
	size = request(HK_NET_DATA, 1, 54);
	assert(size == 65);
	complete(size);
	assert(hk_net_get16(usb_tx_buf + 2) == 1);
	complete(length);
	hk_net_slot(tx, tx->head.value++)->length = 54;
	complete(request(HK_NET_DATA, 0, 0));
	assert(length == 65 && usb_tx_buf[64] == 0 && hk_net_get16(usb_tx_buf) == 1);
	complete(length);
	complete(request(HK_NET_STOP, 0, 0));
	assert(net_phase == NET_CLOSING && hk_net_get16(usb_tx_buf + 6) == HK_NET_STOP);
	complete(length);
	assert(net_phase == NET_IDLE);

	usbnet_command("oem net-start 2", 1);
	uint32_t before = rx->head.value;
	complete(request(HK_NET_DATA, 1, 54) - 1);
	assert(net_phase == NET_CLOSING && rx->head.value == before);
	assert(hk_net_get16(usb_tx_buf + 6) == HK_NET_ERROR);
	complete(length);
	assert(net_phase == NET_IDLE);

	usbnet_command("oem net-start 2", 1);
	CNTVCT_EL0 += CNTFRQ_EL0 / 2;
	usbnet_poll_session();
	assert(net_phase == NET_IDLE && aborted == USB_EP_OUT);
	usbnet_command("oem net-start 2", 1);
	event = UsbDeviceEventDeviceStateChange;
	notification.device_state = UsbDeviceStateDisconnected;
	usbnet_poll_session();
	assert(net_phase == NET_IDLE && !usb_connected);

	usbnet_prepare(1);
	assert(net_shared->ready.value == 0 && rx->head.value == 0 && tx->tail.value == 0);
	return 0;
}
