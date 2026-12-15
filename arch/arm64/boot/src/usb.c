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

#define USB_EP_OUT     0x01
#define USB_EP_IN      0x81
#define USB_CHUNK      (1024 * 1024)
#define USB_CMD_RX_LEN 1024

#define DWC3_DCFG      0xc700u
#define DWC3_DSTS      0xc70cu
#define DWC3_DALEPENA  0xc720u
#define DWC3_EP1_MASK  0x0cu

static usb_device_protocol *USB;
static int download_to_ramdisk;
static int download_ramdisk_append;
static uint8_t *usb_rx_buf, *usb_tx_buf;
static int usb_connected;
static int usb_rx_queued;
static int usb_tx_busy;
static uint64_t usb_rx_err_at;
static int usb_hw_init;
static uint32_t usb_hw_last_addr, usb_hw_last_link, usb_hw_last_dalepena;
static int usb_hw_reset_seen;
static uint64_t usb_hw_cfg_since, usb_hw_ep1_missing_since;
static int usbhost_kernel_owns;
static uint8_t *mtp_rx_buf, *mtp_tx_buf;
static void mtp_link_changed(void);
static int mtp_event(uint32_t msg, const usb_device_event_data *data);

static int
usb_hw_read(uint32_t *dcfg, uint32_t *dsts, uint32_t *dalepena)
{
	if (PLAT == NULL || PLAT->usb == 0 || usbhost_kernel_owns) {
		return 0;
	}
	*dcfg = *(volatile uint32_t *)(uintptr_t)(PLAT->usb + DWC3_DCFG);
	*dsts = *(volatile uint32_t *)(uintptr_t)(PLAT->usb + DWC3_DSTS);
	*dalepena = *(volatile uint32_t *)(uintptr_t)(PLAT->usb + DWC3_DALEPENA);
	return 1;
}

static void
usb_state_changed(const usb_device_event_data *data)
{
	int was_connected = usb_connected;
	int had_rx = usb_rx_queued;
	int had_tx = usb_tx_busy;
	uint32_t dcfg = 0, dsts = 0, dalepena = 0;

	usb_hw_read(&dcfg, &dsts, &dalepena);
	usb_connected = data->device_state == UsbDeviceStateConnected;
	usb_rx_queued = 0;
	usb_tx_busy = 0;
	usb_rx_err_at = 0;
	usb_hw_reset_seen = 0;
	usb_hw_cfg_since = 0;
	usb_hw_ep1_missing_since = 0;
	print("usb: state %s (raw=%d prev=%d rx_q=%d tx_b=%d dcfg=%x dsts=%x dalepena=%x)\n",
	    usb_connected ? "connected" : "disconnected", (uint64_t)data->device_state,
	    (uint64_t)was_connected, (uint64_t)had_rx, (uint64_t)had_tx,
	    (uint64_t)dcfg, (uint64_t)dsts, (uint64_t)dalepena);
	usbnet_cancel();
	if (!usb_connected || had_rx) {
		USB->abort_xfer(USB_EP_OUT);
	}
	if (!usb_connected || had_tx) {
		USB->abort_xfer(USB_EP_IN);
	}
	mtp_link_changed();
}

static int
usb_hw_check(void)
{
	uint32_t dcfg, dsts, dalepena;

	if (USB == NULL || !usb_hw_read(&dcfg, &dsts, &dalepena)) {
		return 0;
	}
	uint32_t addr = (dcfg >> 3) & 0x7fu;
	uint32_t link = (dsts >> 18) & 0xfu;
	uint32_t speed = dsts & 0x7u;
	int ep1_en = (dalepena & DWC3_EP1_MASK) == DWC3_EP1_MASK;
	uint64_t now = READ_SYSREG(CNTVCT_EL0), freq = READ_SYSREG(CNTFRQ_EL0);

	if (!usb_hw_init) {
		usb_hw_init = 1;
		usb_hw_last_addr = addr;
		usb_hw_last_link = link;
		usb_hw_last_dalepena = dalepena;
		return 0;
	}
	if (addr != usb_hw_last_addr || dalepena != usb_hw_last_dalepena ||
	    (link > 2) != (usb_hw_last_link > 2)) {
		print("usb: hw addr=%d->%d link=%d->%d spd=%d dalepena=%x->%x conn=%d rx_q=%d\n",
		    (uint64_t)usb_hw_last_addr, (uint64_t)addr,
		    (uint64_t)usb_hw_last_link, (uint64_t)link, (uint64_t)speed,
		    (uint64_t)usb_hw_last_dalepena, (uint64_t)dalepena,
		    (uint64_t)usb_connected, (uint64_t)usb_rx_queued);
		if ((usb_hw_last_addr != 0 && addr != usb_hw_last_addr) ||
		    ((usb_hw_last_dalepena & DWC3_EP1_MASK) == DWC3_EP1_MASK && !ep1_en)) {
			usb_hw_reset_seen = 1;
			usb_hw_cfg_since = 0;
		}
		usb_hw_last_addr = addr;
		usb_hw_last_link = link;
		usb_hw_last_dalepena = dalepena;
	}
	if (addr != 0 && ep1_en && link <= 2) {
		usb_hw_ep1_missing_since = 0;
		if (usb_hw_reset_seen || !usb_connected) {
			if (usb_hw_cfg_since == 0) {
				usb_hw_cfg_since = now;
			} else if (now - usb_hw_cfg_since >= freq / 2) {
				print("usb: hw configured without state event (addr=%d dalepena=%x dsts=%x conn=%d rx_q=%d)\n",
				    (uint64_t)addr, (uint64_t)dalepena, (uint64_t)dsts,
				    (uint64_t)usb_connected, (uint64_t)usb_rx_queued);
				usbnet_cancel();
				USB->abort_xfer(USB_EP_OUT);
				USB->abort_xfer(USB_EP_IN);
				usb_connected = 1;
				usb_rx_queued = 0;
				usb_tx_busy = 0;
				usb_rx_err_at = 0;
				usb_hw_reset_seen = 0;
				usb_hw_cfg_since = 0;
				mtp_link_changed();
				return 1;
			}
		} else {
			usb_hw_cfg_since = 0;
		}
	} else if (addr != 0 && !ep1_en && link <= 2) {
		usb_hw_cfg_since = 0;
		if (usb_hw_ep1_missing_since == 0) {
			usb_hw_ep1_missing_since = now;
		} else if (usb_hw_ep1_missing_since != ~0ULL && now - usb_hw_ep1_missing_since >= freq) {
			print("usb: hw addr=%d link=%d with EP1 disabled (dalepena=%x)\n",
			    (uint64_t)addr, (uint64_t)link, (uint64_t)dalepena);
			usb_hw_ep1_missing_since = ~0ULL;
		}
	} else {
		usb_hw_cfg_since = 0;
		usb_hw_ep1_missing_since = 0;
	}
	return 0;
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
	usbnet_cancel();
	if (usb_rx_queued) {
		USB->abort_xfer(USB_EP_OUT);
		usb_rx_queued = 0;
	}
	if (usb_tx_busy) {
		USB->abort_xfer(USB_EP_IN);
		usb_tx_busy = 0;
	}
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
	usb_tx_busy = 0;
	usb_hw_init = 0;
	usb_hw_reset_seen = 0;
	usb_hw_cfg_since = 0;
	usb_hw_ep1_missing_since = 0;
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

static void
usb_drain_aborted(uint8_t endpoint)
{
	for (unsigned i = 0; i < 16; i++) {
		uint32_t msg = UsbDeviceEventNoEvent;
		uint64_t size = 0;
		usb_device_event_data data;

		USB->handle_event(&msg, &size, &data);
		if (msg == UsbDeviceEventNoEvent) {
			break;
		}
		if (msg == UsbDeviceEventDeviceStateChange) {
			usb_state_changed(&data);
			break;
		}
		if (mtp_event(msg, &data)) {
			continue;
		}
		if (msg == UsbDeviceEventTransferNotification && data.transfer.endpoint_index == endpoint &&
		    data.transfer.status != UsbDeviceTransferStatusActive) {
			break;
		}
	}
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
		if (msg == UsbDeviceEventOemEvent) {
			print("usb: oem event raw0=%x\n", data.raw[0]);
			continue;
		}
		if (mtp_event(msg, &data)) {
			continue;
		}

		if (msg == UsbDeviceEventTransferNotification) {
			if (data.transfer.status == UsbDeviceTransferStatusActive) {
				continue;
			}
			if (data.transfer.endpoint_index == USB_EP_OUT && endpoint != USB_EP_OUT) {
				usb_rx_queued = 0;
			}
			if (data.transfer.endpoint_index == endpoint) {
				if (data.transfer.status != UsbDeviceTransferStatusCompleteOK) {
					print("usb: ep %x xfer status=%d\n",
					    (uint64_t)endpoint, (uint64_t)data.transfer.status);
					return -1;
				}
				return (int64_t)data.transfer.bytes_completed;
			}
		}
		if (usb_hw_check() && endpoint == 0xff && usb_connected) {
			return -1;
		}
		if (running_live != NULL && READ_SYSREG(CNTVCT_EL0) - began > 3 * freq) {
			if (endpoint != 0xff) {
				efi_status s = USB->abort_xfer(endpoint);
				print("usb: ep %x wait timeout, abort=%x\n", (uint64_t)endpoint, (uint64_t)s);
				usb_drain_aborted(endpoint);
			}
			return -1;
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
	} else {
		efi_status s = USB->send(USB_EP_OUT, len, buf);
		if (EFI_ERROR(s)) {
			print("usb: ep_out send len=%d failed %x, aborting\n", len, (uint64_t)s);
			USB->abort_xfer(USB_EP_OUT);
			usb_drain_aborted(USB_EP_OUT);
			s = USB->send(USB_EP_OUT, len, buf);
			if (EFI_ERROR(s)) {
				print("usb: ep_out send retry failed %x\n", (uint64_t)s);
				return -1;
			}
		}
	}
	return usb_wait(USB_EP_OUT);
}

static int64_t
usb_tx(const uint8_t *data, uint64_t len)
{
	if (data != usb_tx_buf) {
		memcpy(usb_tx_buf, data, len);
	}
	efi_status s = USB->send(USB_EP_IN, len, usb_tx_buf);
	if (EFI_ERROR(s)) {
		print("usb: ep_in send len=%d failed %x, aborting\n", len, (uint64_t)s);
		USB->abort_xfer(USB_EP_IN);
		usb_drain_aborted(USB_EP_IN);
		usb_tx_busy = 0;
		s = USB->send(USB_EP_IN, len, usb_tx_buf);
		if (EFI_ERROR(s)) {
			print("usb: ep_in send retry failed %x\n", (uint64_t)s);
			return -1;
		}
	}
	usb_tx_busy = 1;
	int64_t r = usb_wait(USB_EP_IN);
	usb_tx_busy = 0;
	return r;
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
	efi_status s = 0;
	if (USB != NULL && usb_set.device_descriptor != NULL) {
		s = USB->start_ex(&usb_set);
	}
	usb_rx_queued = 0;
	usb_tx_busy = 0;
	usb_connected = 0;
	usb_rx_err_at = 0;
	usb_hw_init = 0;
	usb_hw_reset_seen = 0;
	usb_hw_cfg_since = 0;
	usb_hw_ep1_missing_since = 0;
	usbhost_kernel_owns = 0;
	mtp_link_changed();
	print("usb: reclaimed from kernel: %x\n", (uint64_t)s);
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
		print("usb: handoff to kernel\n");
		usbnet_cancel();
		if (USB != NULL) {
			if (usb_rx_queued) {
				USB->abort_xfer(USB_EP_OUT);
				usb_rx_queued = 0;
			}
			if (usb_tx_busy) {
				USB->abort_xfer(USB_EP_IN);
				usb_tx_busy = 0;
			}
			if (USB->stop != NULL) {
				(void)USB->stop();
			}
		}
		usb_connected = 0;
		mtp_link_changed();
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
