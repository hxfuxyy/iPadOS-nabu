#pragma once

#include <stdint.h>

#define USB_MAX_SLOTS         8u
#define USB_RING_TRBS         64u
#define USB_EVT_RING_TRBS     256u
#define USB_CTRL_BUF_SIZE     4096u
#define USB_HID_BUF_STRIDE    512u
#define USB_MSC_IO_BUF_SIZE   65536u

#define USB_DMA_DCBAA_OFF     0x00000u
#define USB_DMA_CMD_RING_OFF  0x00800u
#define USB_DMA_EVT_RING_OFF  0x01000u
#define USB_DMA_ERST_OFF      0x02000u
#define USB_DMA_INPUT_CTX_OFF 0x03000u
#define USB_DMA_CTRL_BUF_OFF  0x04000u
#define USB_DMA_DEV_CTX_BASE  0x05000u /* 8 * 0x1000 = 0x08000 */
#define USB_DMA_RINGS_BASE    0x0d000u /* 8 * 4 * 0x0400 = 0x08000 */
#define USB_DMA_HID_BUF_BASE  0x15000u /* 8 * 2 * 0x0200 = 0x02000 */
#define USB_DMA_MSC_CBW_OFF   0x17000u
#define USB_DMA_MSC_CSW_OFF   0x17040u
#define USB_DMA_MSC_RINGS_BASE 0x18000u
#define USB_MSC_RING_OFF(idx, r) (USB_DMA_MSC_RINGS_BASE + (2u * (idx) + (r)) * 0x400u)

static inline uint32_t
usb_msc_data_offset(uint64_t base)
{
	uint32_t end = USB_MSC_RING_OFF(USB_MAX_SLOTS, 0u);
	return end + ((0u - (uint32_t)(base + end)) & 0xffffu);
}
#define USB_UAC_RING_TRBS     256u
#define USB_UAC_PKT_SLOTS     64u
#define USB_UAC_PKT_STRIDE    1024u
#define USB_UAC_IN_RING_TRBS  64u
#define USB_UAC_IN_PKT_SLOTS  16u
#define USB_UAC_IN_PKT_STRIDE 512u
#define USB_UAC_FB_RING_TRBS  64u
#define USB_UAC_PCM_FRAMES    8192u
#define USB_UAC_PREFILL_FRAMES 384u
#define USB_UAC_MAX_PKT_FRAMES 256u
#define USB_DMA_UAC_RING_OFF  0x3c000u
#define USB_DMA_UAC_BUF_OFF   0x3d000u
#define USB_DMA_UAC_IN_RING_OFF 0x4d000u
#define USB_DMA_UAC_FB_RING_OFF 0x4d400u
#define USB_DMA_UAC_FB_BUF_OFF  0x4d800u
#define USB_DMA_UAC_IN_BUF_OFF  0x4e000u
#define USB_DMA_TOTAL_SIZE    0x50000u

#define USB_SLOT_DEV_CTX_OFF(idx)     (USB_DMA_DEV_CTX_BASE + (uint32_t)(idx) * 0x1000u)
#define USB_SLOT_RING_OFF(idx, r)     (USB_DMA_RINGS_BASE + ((uint32_t)(idx) * 4u + (uint32_t)(r)) * 0x400u)
#define USB_SLOT_HID_BUF_OFF(idx, h)  (USB_DMA_HID_BUF_BASE + ((uint32_t)(idx) * 2u + (uint32_t)(h)) * USB_HID_BUF_STRIDE)
#define USB_UAC_PKT_OFF(slot)         (USB_DMA_UAC_BUF_OFF + (uint32_t)(slot) * USB_UAC_PKT_STRIDE)
#define USB_UAC_IN_PKT_OFF(slot)      (USB_DMA_UAC_IN_BUF_OFF + (uint32_t)(slot) * USB_UAC_IN_PKT_STRIDE)
