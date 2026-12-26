#include "../../../../include/board/usbhost_handoff.h"

static uint8_t usbhost_storage[HK_USBHOST_MAP_SIZE + HK_USBHOST_PAGE - 1];
static struct hk_usbhost_handoff *usbhost_handoff;
static uint64_t usbhost_retry_at;
static int usbhost_retry_pending;
static uint32_t usbhost_data_seen;
static int usbhost_reconnect_stopped;
static int usb_hw_read(uint32_t *, uint32_t *, uint32_t *);

static int
usbhost_gadget_configured(void)
{
	uint32_t dcfg, dsts, dalepena;
	return usb_hw_read(&dcfg, &dsts, &dalepena) && ((dcfg >> 3) & 0x7fu) != 0 &&
	    ((dsts >> 18) & 0xfu) <= 2 && (dalepena & 0xcu) == 0xcu;
}

static int
usb_worker_yield_requested(void)
{
	if (running_live == NULL) return 0;
	if (__atomic_load_n(&usb_worker_stop, __ATOMIC_ACQUIRE)) return 1;
	if (usbhost_handoff == NULL) return 0;
	uintptr_t req = (uintptr_t)&usbhost_handoff->kernel_req;
	flush_dcache(req, req + sizeof(usbhost_handoff->kernel_req));
	if (usbhost_handoff->kernel_req.value == HK_USB0_OWNER_KERNEL) return 1;
	uintptr_t attach = (uintptr_t)&usbhost_handoff->data_attach;
	flush_dcache(attach, attach + sizeof(usbhost_handoff->data_attach));
	return usbhost_handoff->data_attach.value != usbhost_data_seen && !usbhost_gadget_configured();
}

static void
usbhost_handoff_prepare(int enabled)
{
	usbhost_kernel_owns = 0;
	usbhost_retry_pending = 0;
	usbhost_data_seen = 0;
	usbhost_reconnect_stopped = 0;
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
usbhost_reset_gadget_state(void)
{
	usb_rx_queued = 0;
	usb_tx_busy = 0;
	usb_connected = 0;
	usb_rx_err_at = 0;
	usb_hw_init = 0;
	usb_hw_reset_seen = 0;
	usb_hw_cfg_since = 0;
	usb_hw_ep1_missing_since = 0;
	mtp_link_changed();
}

static int
usbhost_stop_gadget(void)
{
	usbnet_cancel();
	usb_connected = 0;
	mtp_link_changed();
	if (USB == NULL) return 1;
	if (usb_rx_queued) {
		USB->abort_xfer(USB_EP_OUT);
		usb_rx_queued = 0;
	}
	if (usb_tx_busy) {
		USB->abort_xfer(USB_EP_IN);
		usb_tx_busy = 0;
	}
	if (USB->stop == NULL) return 0;
	usb_hw_stopped = 1;
	if (!EFI_ERROR(USB->stop())) return 1;
	usb_hw_stopped = 0;
	return 0;
}

static int
usbhost_start_gadget(void)
{
	efi_status s = 0;
	if (USB != NULL && usb_set.device_descriptor != NULL) {
		s = USB->start_ex(&usb_set);
	}
	if (EFI_ERROR(s)) {
		usbhost_retry_at = READ_SYSREG(CNTVCT_EL0);
		if (!usbhost_retry_pending) print("usb: isolated gadget restart failed %x\n", s);
		usbhost_retry_pending = 1;
		return 0;
	}
	usb_hw_stopped = 0;
	usbhost_retry_pending = 0;
	usbhost_reset_gadget_state();
	return 1;
}

static void
usbhost_handoff_reclaim(void)
{
	if (!usbhost_kernel_owns || !usbhost_start_gadget()) return;
	usbhost_kernel_owns = 0;
	print("usb: reclaimed from kernel: 0\n");
	if (usbhost_handoff != NULL) {
		usbhost_handoff->loader_ack.value = HK_USB0_OWNER_LOADER;
		clean_dcache((uint64_t)(uintptr_t)&usbhost_handoff->loader_ack,
		    (uint64_t)(uintptr_t)&usbhost_handoff->loader_ack + sizeof(usbhost_handoff->loader_ack));
	}
}

static int
usbhost_data_attach_poll(void)
{
	uintptr_t line = (uintptr_t)&usbhost_handoff->data_attach;
	flush_dcache(line, line + sizeof(usbhost_handoff->data_attach));
	uint32_t attach = usbhost_handoff->data_attach.value;
	if (attach == usbhost_data_seen) return 0;
	if (!usbhost_reconnect_stopped && usbhost_gadget_configured()) {
		usbhost_data_seen = attach;
		return 0;
	}
	if (!usbhost_reconnect_stopped && !usbhost_stop_gadget()) {
		if (!usbhost_retry_pending) print("usb: data attach gadget stop failed\n");
		usbhost_retry_at = READ_SYSREG(CNTVCT_EL0);
		usbhost_retry_pending = 1;
		return 1;
	}
	usbhost_reconnect_stopped = 1;
	if (!usbhost_start_gadget()) return 1;
	usbhost_reconnect_stopped = 0;
	usbhost_data_seen = attach;
	print("usb: restarted gadget for data attach\n");
	return 0;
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
	if (usbhost_retry_pending && seconds_since(usbhost_retry_at) < 1) return 1;
	if (req == HK_USB0_OWNER_KERNEL && !usbhost_kernel_owns) {

		if (!usbhost_stop_gadget()) {
			usbhost_retry_at = READ_SYSREG(CNTVCT_EL0);
			if (!usbhost_retry_pending) print("usb: isolated gadget stop failed\n");
			usbhost_retry_pending = 1;
			return 1;
		}
		usbhost_reconnect_stopped = 0;
		usbhost_retry_pending = 0;
		usbhost_kernel_owns = 1;
		print("usb: isolated gadget stopped for host\n");
		usbhost_handoff->loader_ack.value = HK_USB0_OWNER_KERNEL;
		clean_dcache((uint64_t)(uintptr_t)&usbhost_handoff->loader_ack,
		    (uint64_t)(uintptr_t)&usbhost_handoff->loader_ack + sizeof(usbhost_handoff->loader_ack));
	} else if (req == HK_USB0_OWNER_LOADER && usbhost_kernel_owns) {
		usbhost_handoff_reclaim();
	}
	if (req == HK_USB0_OWNER_LOADER && !usbhost_kernel_owns) return usbhost_data_attach_poll();
	return usbhost_kernel_owns;
}

