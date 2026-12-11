/* Part of the loader (included by loader.c, not compiled alone): the USB command channel: a small server of the fastboot protocol. */
/* ------------------------------------------------------------------------ */
/* USB command channel: a small fastboot-protocol server.                    */
/*                                                                          */
/* Host side (stock `fastboot` tool):                                        */
/*   fastboot stage payload.bin    download a new "XNUP" payload            */
/*   fastboot oem run [N]          run its kernel (optionally stop at N)    */
/*   fastboot getvar result        blocks until the kernel is back          */
/*   fastboot get_staged log.txt   fetch loader + kernel log                */
/*   fastboot oem hang             stop petting the watchdog (test)         */
/*   fastboot reboot               cold reset                               */

#include "../../../../include/board/usbhost_handoff.h"
#include "../../../../include/board/mtp.h"

#define USB_EP_OUT   0x01
#define USB_EP_IN    0x81
#define USB_CHUNK    (1024 * 1024)

static usb_device_protocol *USB;
static int download_to_ramdisk;
static int download_ramdisk_append;
static uint8_t *usb_rx_buf, *usb_tx_buf;
static int usb_connected;
static int usb_rx_queued;
static uint8_t *mtp_rx_buf, *mtp_tx_buf;
static void mtp_link_changed(void);
static int mtp_event(uint32_t msg, const usb_device_event_data *data);

static void
usb_state_changed(const usb_device_event_data *data)
{
	usb_connected = data->device_state == UsbDeviceStateConnected;
	usb_rx_queued = 0;
	USB->abort_xfer(USB_EP_OUT);
	USB->abort_xfer(USB_EP_IN);
	mtp_link_changed();
}

static const uint8_t usb_dev_desc[18] = { 18, 1, 0x10, 0x02, 0, 0, 0, 64, 0xd1, 0x18, 0x0d, 0xd0, 0x00, 0x01, 1, 2, 3, 1 };
static const uint8_t usb_ss_dev_desc[18] = { 18, 1, 0x00, 0x03, 0, 0, 0, 9, 0xd1, 0x18, 0x0d, 0xd0, 0x00, 0x01, 1, 2, 3, 1 };
static const uint8_t usb_cfg_desc[62] = {
	9, 2, 62, 0, 2, 1, 0, 0x80, 0x50,
	9, 4, 0, 0, 2, 0xff, 0x42, 0x03, 4,
	7, 5, USB_EP_IN, 2, 0x00, 0x02, 0,
	7, 5, USB_EP_OUT, 2, 0x00, 0x02, 0,
	9, 4, 1, 0, 3, 0x06, 0x01, 0x01, 5,
	7, 5, 0x82, 2, 0x00, 0x02, 0,
	7, 5, 0x02, 2, 0x00, 0x02, 0,
	7, 5, 0x83, 3, 28, 0, 6,
};
static const uint8_t usb_ss_cfg_desc[92] = {
	9, 2, 92, 0, 2, 1, 0, 0x80, 0x10,
	9, 4, 0, 0, 2, 0xff, 0x42, 0x03, 4,
	7, 5, USB_EP_IN, 2, 0x00, 0x04, 0,   6, 0x30, 4, 0, 0, 0,
	7, 5, USB_EP_OUT, 2, 0x00, 0x04, 0,  6, 0x30, 4, 0, 0, 0,
	9, 4, 1, 0, 3, 0x06, 0x01, 0x01, 5,
	7, 5, 0x82, 2, 0x00, 0x04, 0,        6, 0x30, 15, 0, 0, 0,
	7, 5, 0x02, 2, 0x00, 0x04, 0,        6, 0x30, 15, 0, 0, 0,
	7, 5, 0x83, 3, 28, 0, 6,             6, 0x30, 0, 0, 28, 0,
};
static const uint8_t usb_qualifier[10] = { 10, 6, 0x00, 0x02, 0xff, 0xff, 0xff, 64, 1, 0 };
static const uint8_t usb_bos[42] = {
	5, 0x0f, 42, 0, 3,
	7, 0x10, 0x02, 0x06, 0, 0, 0,
	10, 0x10, 0x03, 0x00, 0x0e, 0x00, 0x01, 0x07, 0x65, 0x00,
	20, 0x10, 0x0a, 0x00, 0x01, 0, 0, 0, 0x00, 0x11, 0, 0, 0x30, 0x40, 0x0a, 0x00, 0xb0, 0x40, 0x0a, 0x00,
};
static const uint8_t usb_str0[4] = { 4, 3, 0x09, 0x04 };
static const uint8_t usb_str_mfr[8] = { 8, 3, 'X', 0, 'N', 0, 'U', 0 };
static const uint8_t usb_str_prod[20] = { 20, 3, 'x', 0, 'n', 0, 'u', 0, 'l', 0, 'o', 0, 'a', 0, 'd', 0, 'e', 0, 'r', 0 };
static const uint8_t usb_str_serial[20] = { 20, 3, 'x', 0, 'n', 0, 'u', 0, 'l', 0, 'o', 0, 'a', 0, 'd', 0, 'e', 0, 'r', 0 };
static const uint8_t usb_str_iface[18] = { 18, 3, 'f', 0, 'a', 0, 's', 0, 't', 0, 'b', 0, 'o', 0, 'o', 0, 't', 0 };
static const uint8_t usb_str_mtp[8] = { 8, 3, 'M', 0, 'T', 0, 'P', 0 };

static void EFIAPI
usb_dummy_notify(void *event, void *ctx)
{
}

#define USB_CFG_FASTBOOT_ONLY    32
#define USB_SS_CFG_FASTBOOT_ONLY 44

static uint8_t usb_cfg_live[sizeof(usb_cfg_desc)], usb_ss_cfg_live[sizeof(usb_ss_cfg_desc)];
static const void *usb_cfg_ptr = usb_cfg_live, *usb_ss_cfg_ptr = usb_ss_cfg_live;
static const void *usb_strings[6] = { usb_str0, usb_str_mfr, usb_str_prod, usb_str_serial, usb_str_iface, usb_str_mtp };
static usb_device_descriptor_set usb_set;
static int usb_mtp_exposed;

static void
usb_descriptors(int with_mtp)
{
	memcpy(usb_cfg_live, usb_cfg_desc, sizeof(usb_cfg_desc));
	memcpy(usb_ss_cfg_live, usb_ss_cfg_desc, sizeof(usb_ss_cfg_desc));
	if (!with_mtp) {
		usb_cfg_live[2] = USB_CFG_FASTBOOT_ONLY;
		usb_cfg_live[4] = 1;
		usb_ss_cfg_live[2] = USB_SS_CFG_FASTBOOT_ONLY;
		usb_ss_cfg_live[4] = 1;
	}
	usb_mtp_exposed = with_mtp;
}

static int
usb_expose_mtp(void)
{
	if (USB == NULL || usb_mtp_exposed) return 0;
	USB->stop();
	usb_descriptors(1);
	efi_status s = USB->start_ex(&usb_set);
	print("usb: MTP interface added for the system's MTP daemon: %x\n", (uint64_t)s);
	if (EFI_ERROR(s)) {
		usb_descriptors(0);
		s = USB->start_ex(&usb_set);
		print("usb: back to fastboot alone: %x\n", (uint64_t)s);
		if (EFI_ERROR(s)) USB = NULL;
		return 0;
	}
	usb_connected = 0;
	usb_rx_queued = 0;
	return 1;
}

static int
usb_start(void)
{
	static const efi_guid usb_guid = QCOM_USB_DEVICE_GUID;
	static const efi_guid init_guid = QCOM_USB_INIT_EVENT_GUID;
	usb_device_descriptor_set *set = &usb_set;
	void *event;

	if (!EFI_ERROR(BS->create_event_ex(0x200 , 8 , usb_dummy_notify, NULL,
	    &init_guid, &event))) {
		BS->signal_event(event);
		BS->close_event(event);
	}
	if (EFI_ERROR(BS->locate_protocol(&usb_guid, NULL, (void **)&USB))) {
		print("usb: device protocol not found\n");
		return 0;
	}
	usb_descriptors(0);
	set->device_descriptor = usb_dev_desc;
	set->descriptors = &usb_cfg_ptr;
	set->ss_device_descriptor = usb_ss_dev_desc;
	set->ss_descriptors = &usb_ss_cfg_ptr;
	set->device_qualifier = usb_qualifier;
	set->bos = usb_bos;
	set->string_count = 6;
	set->strings = usb_strings;
	efi_status s = USB->start_ex(set);
	if (EFI_ERROR(s)) {
		print("usb: start failed %x\n", s);
		USB = NULL;
		return 0;
	}
	if (EFI_ERROR(USB->allocate_transfer_buffer(USB_CHUNK, (void **)&usb_rx_buf)) ||
	    EFI_ERROR(USB->allocate_transfer_buffer(USB_CHUNK, (void **)&usb_tx_buf))) {
		print("usb: no transfer buffers\n");
		USB = NULL;
		return 0;
	}
	if (EFI_ERROR(USB->allocate_transfer_buffer(HK_MTP_XFER, (void **)&mtp_rx_buf)) ||
	    EFI_ERROR(USB->allocate_transfer_buffer(HK_MTP_XFER, (void **)&mtp_tx_buf))) {
		print("usb: no MTP transfer buffers\n");
		mtp_rx_buf = mtp_tx_buf = NULL;
	}
	print("usb: started\n");
	return 1;
}

/*
 * Pump controller events until a transfer on `endpoint` finishes.
 * Returns the byte count, or -1 if the transfer was cancelled or the cable
 * state changed. Keeps the watchdog fed while idle.
 */
static int64_t
usb_wait(uint8_t endpoint)
{
	static uint64_t last_pet;
	uint64_t freq = READ_SYSREG(CNTFRQ_EL0), began = READ_SYSREG(CNTVCT_EL0);

	for (;;) {
		uint32_t msg = UsbDeviceEventNoEvent;
		uint64_t size = 0;
		usb_device_event_data data;

		USB->handle_event(&msg, &size, &data);
		if (msg == UsbDeviceEventDeviceStateChange) {
			usb_state_changed(&data);
			return -1;
		}
		if (mtp_event(msg, &data)) {
			continue;
		}

		if (running_live != NULL && READ_SYSREG(CNTVCT_EL0) - began > 3 * freq) {
			return -1;
		}
		if (msg == UsbDeviceEventTransferNotification && data.transfer.endpoint_index == endpoint) {
			return data.transfer.status == UsbDeviceTransferStatusCompleteOK ? (int64_t)data.transfer.bytes_completed : -1;
		}
		if (READ_SYSREG(CNTVCT_EL0) - last_pet > freq) {
			last_pet = READ_SYSREG(CNTVCT_EL0);
			wdt_pet();
		}
	}
}

static int64_t
usb_rx(uint8_t *buf, uint64_t len)
{
	if (usb_rx_queued) {
		usb_rx_queued = 0;
	} else if (EFI_ERROR(USB->send(USB_EP_OUT, len, buf))) {
		return -1;
	}
	return usb_wait(USB_EP_OUT);
}

static int64_t
usb_tx(const uint8_t *data, uint64_t len)
{
	if (data != usb_tx_buf) {
		memcpy(usb_tx_buf, data, len);
	}
	if (EFI_ERROR(USB->send(USB_EP_IN, len, usb_tx_buf))) {
		return -1;
	}
	return usb_wait(USB_EP_IN);
}

static void
fb_reply(const char *code, const char *text)
{
	uint32_t n = 0;
	for (; *code; code++) {
		usb_tx_buf[n++] = (uint8_t)*code;
	}
	for (; *text && n < 63; text++) {
		usb_tx_buf[n++] = (uint8_t)*text;
	}
	usb_tx(usb_tx_buf, n);
}

static int64_t
fb_reply_data(uint64_t len)
{
	char msg[13] = "DATA00000000";
	for (int i = 0; i < 8; i++) {
		msg[4 + i] = "0123456789abcdef"[(len >> (28 - 4 * i)) & 0xf];
	}
	return usb_tx((const uint8_t *)msg, 12);
}

static int
starts_with(const char *s, const char *prefix)
{
	while (*prefix) {
		if (*s++ != *prefix++) {
			return 0;
		}
	}
	return 1;
}

/*
 * Dynamic USB0 (0x0a600000) handoff between Core 0 UEFI UsbDeviceDxe and XNU USB Host (OTG).
 * When XNU requests ownership (kernel_req = HK_USB0_OWNER_KERNEL) upon Type-C Rd sink attach,
 * Core 0 cancels usbnet/fastboot transfers, calls USB->stop(), and acknowledges via loader_ack
 * so Core 0 never touches USB0 MMIO while XNU runs xHCI. On detach (or when the kernel exits),
 * Core 0 reclaims USB0 and restarts UsbDeviceDxe via USB->start_ex() so PC fastboot/usbnet
 * resumes seamlessly.
 */
static uint8_t usbhost_storage[HK_USBHOST_MAP_SIZE + HK_USBHOST_PAGE - 1];
static struct hk_usbhost_handoff *usbhost_handoff;
static int usbhost_kernel_owns;

static void
usbhost_handoff_prepare(int enabled)
{
	usbhost_kernel_owns = 0;
	if (!enabled) {
		usbhost_handoff = NULL;
		return;
	}
	uintptr_t pa = ((uintptr_t)usbhost_storage + HK_USBHOST_PAGE - 1) & ~(uintptr_t)(HK_USBHOST_PAGE - 1);
	usbhost_handoff = (struct hk_usbhost_handoff *)pa;
	memset(usbhost_handoff, 0, sizeof(*usbhost_handoff));
	usbhost_handoff->magic = HK_USBHOST_MAGIC;
	usbhost_handoff->version = HK_USBHOST_VERSION;
	usbhost_handoff->kernel_req.value = HK_USB0_OWNER_LOADER;
	usbhost_handoff->loader_ack.value = HK_USB0_OWNER_LOADER;
	usbhost_handoff->loader_usb.value = (USB != NULL) ? 1u : 0u;
	flush_dcache((uint64_t)(uintptr_t)usbhost_handoff,
	    (uint64_t)(uintptr_t)usbhost_handoff + sizeof(*usbhost_handoff));
}

static void
usbhost_handoff_reclaim(void)
{
	if (!usbhost_kernel_owns) {
		return;
	}
	if (USB != NULL && usb_set.device_descriptor != NULL) {
		(void)USB->start_ex(&usb_set);
	}
	usb_rx_queued = 0;
	usb_connected = 0;
	usbhost_kernel_owns = 0;
	if (usbhost_handoff != NULL) {
		usbhost_handoff->loader_ack.value = HK_USB0_OWNER_LOADER;
		clean_dcache((uint64_t)(uintptr_t)&usbhost_handoff->loader_ack,
		    (uint64_t)(uintptr_t)&usbhost_handoff->loader_ack + sizeof(usbhost_handoff->loader_ack));
	}
}

static int
usbhost_handoff_poll(void)
{
	if (usbhost_handoff == NULL) {
		return 0;
	}
	flush_dcache((uint64_t)(uintptr_t)&usbhost_handoff->kernel_req,
	    (uint64_t)(uintptr_t)&usbhost_handoff->kernel_req + sizeof(usbhost_handoff->kernel_req));
	uint32_t req = usbhost_handoff->kernel_req.value;
	if (req == HK_USB0_OWNER_KERNEL && !usbhost_kernel_owns) {
		usbnet_cancel();
		if (USB != NULL) {
			if (usb_rx_queued) {
				USB->abort_xfer(USB_EP_OUT);
				usb_rx_queued = 0;
			}
			if (USB->stop != NULL) {
				(void)USB->stop();
			}
		}
		usb_connected = 0;
		usbhost_kernel_owns = 1;
		usbhost_handoff->loader_ack.value = HK_USB0_OWNER_KERNEL;
		clean_dcache((uint64_t)(uintptr_t)&usbhost_handoff->loader_ack,
		    (uint64_t)(uintptr_t)&usbhost_handoff->loader_ack + sizeof(usbhost_handoff->loader_ack));
	} else if (req == HK_USB0_OWNER_LOADER && usbhost_kernel_owns) {
		usbhost_handoff_reclaim();
	}
	return usbhost_kernel_owns;
}

/*
 * One command from the host. While a kernel runs on another core (running_live) only what does
 * not disturb it: questions, the screen, the log so far, and "oem stop".
 */
