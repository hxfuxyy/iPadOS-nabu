#include "../../../../include/board/usbhost_handoff.h"

static uint8_t usbhost_storage[HK_USBHOST_MAP_SIZE + HK_USBHOST_PAGE - 1];
static struct hk_usbhost_handoff *usbhost_handoff;
static uint64_t usbhost_retry_at;
static int usbhost_retry_pending;

static int
usb_worker_yield_requested(void)
{
	if (running_live == NULL) return 0;
	if (__atomic_load_n(&usb_worker_stop, __ATOMIC_ACQUIRE)) return 1;
	if (usbhost_handoff == NULL) return 0;
	uintptr_t req = (uintptr_t)&usbhost_handoff->kernel_req;
	flush_dcache(req, req + sizeof(usbhost_handoff->kernel_req));
	return usbhost_handoff->kernel_req.value == HK_USB0_OWNER_KERNEL;
}

static void
usbhost_handoff_prepare(int enabled)
{
	usbhost_kernel_owns = 0;
	usbhost_retry_pending = 0;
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
	if (EFI_ERROR(s)) {
		usbhost_retry_at = READ_SYSREG(CNTVCT_EL0);
		if (!usbhost_retry_pending) print("usb: isolated gadget restart failed %x\n", s);
		usbhost_retry_pending = 1;
		return;
	}
	usbhost_retry_pending = 0;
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
	if (usbhost_retry_pending && seconds_since(usbhost_retry_at) < 1) return 1;
	if (req == HK_USB0_OWNER_KERNEL && !usbhost_kernel_owns) {

		usbnet_cancel();
		usb_connected = 0;
		mtp_link_changed();
		if (USB != NULL) {
			if (usb_rx_queued) {
				USB->abort_xfer(USB_EP_OUT);
				usb_rx_queued = 0;
			}
			if (usb_tx_busy) {
				USB->abort_xfer(USB_EP_IN);
				usb_tx_busy = 0;
			}
			if (USB->stop == NULL || EFI_ERROR(USB->stop())) {
				usbhost_retry_at = READ_SYSREG(CNTVCT_EL0);
				if (!usbhost_retry_pending) print("usb: isolated gadget stop failed\n");
				usbhost_retry_pending = 1;
				return 1;
			}
		}
		usbhost_retry_pending = 0;
		usbhost_kernel_owns = 1;
		print("usb: isolated gadget stopped for host\n");
		usbhost_handoff->loader_ack.value = HK_USB0_OWNER_KERNEL;
		clean_dcache((uint64_t)(uintptr_t)&usbhost_handoff->loader_ack,
		    (uint64_t)(uintptr_t)&usbhost_handoff->loader_ack + sizeof(usbhost_handoff->loader_ack));
	} else if (req == HK_USB0_OWNER_LOADER && usbhost_kernel_owns) {
		usbhost_handoff_reclaim();
	}
	return usbhost_kernel_owns;
}

