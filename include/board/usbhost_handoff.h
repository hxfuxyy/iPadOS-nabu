/* Shared USB0 ownership handoff between the resident UEFI loader (reserved gadget core) and XNU USB host. */
#ifndef HK_USBHOST_HANDOFF_H
#define HK_USBHOST_HANDOFF_H

#include <stdint.h>

#define HK_USBHOST_MAGIC      0x31485548u /* "HUH1" */
#define HK_USBHOST_VERSION    3u
#define HK_USBHOST_PAGE       16384u

/* USB0 (0x0a600000) controller ownership states. */
#define HK_USB0_OWNER_LOADER  0u /* UEFI UsbDeviceDxe (fastboot / usbnet) */
#define HK_USB0_OWNER_KERNEL  1u /* XNU USB Host / xHCI OTG */

/* Opposite writers live on separate 128-byte cache lines (matches usbnet.h). */
struct hk_usbhost_line {
	volatile uint32_t value;
} __attribute__((aligned(128)));

struct hk_usbhost_handoff {
	uint32_t magic;
	uint32_t version;
	struct hk_usbhost_line kernel_req; /* Written only by XNU (0 = loader, 1 = kernel). */
	struct hk_usbhost_line loader_ack; /* Written only by gadget core (0 = loader, 1 = kernel). */
	struct hk_usbhost_line loader_usb; /* Written once before boot: 1 if UEFI USB gadget active. */
	struct hk_usbhost_line data_attach;
};

#define HK_USBHOST_MAP_SIZE \
	((sizeof(struct hk_usbhost_handoff) + HK_USBHOST_PAGE - 1u) & ~(HK_USBHOST_PAGE - 1u))

#endif /* HK_USBHOST_HANDOFF_H */
