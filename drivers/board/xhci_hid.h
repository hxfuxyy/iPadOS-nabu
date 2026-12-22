#ifndef HAKIOS_XHCI_HID_H
#define HAKIOS_XHCI_HID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dwc3_sm8150.h"

/* USB standard descriptor types. */
#define USB_DESC_DEVICE         0x01u
#define USB_DESC_CONFIGURATION  0x02u
#define USB_DESC_INTERFACE      0x04u
#define USB_DESC_ENDPOINT       0x05u
#define USB_DESC_HID            0x21u
#define USB_DESC_HID_REPORT     0x22u

/* USB standard / HID class requests. */
#define USB_REQ_SET_CONFIGURATION 0x09u
#define USB_HID_REQ_SET_REPORT    0x09u
#define USB_HID_REQ_SET_IDLE      0x0au
#define USB_HID_REQ_SET_PROTOCOL  0x0bu

#define USB_HID_REPORT_TYPE_INPUT   0x01u
#define USB_HID_REPORT_TYPE_OUTPUT  0x02u
#define USB_HID_REPORT_TYPE_FEATURE 0x03u

#define USB_CLASS_HID           0x03u
#define USB_HID_SUBCLASS_BOOT   0x01u
#define USB_HID_PROTO_KEYBOARD  0x01u

/* HID Usage Pages. */
#define USB_HID_PAGE_KEYBOARD   0x07u
#define USB_HID_PAGE_LEDS       0x08u
#define USB_HID_PAGE_CONSUMER   0x0cu

/* HID LED Usage IDs (Usage Page 0x08) and standard bitmask positions. */
#define USB_HID_LED_NUM_LOCK    0x01u
#define USB_HID_LED_CAPS_LOCK   0x02u
#define USB_HID_LED_SCROLL_LOCK 0x03u
#define USB_HID_LED_MASK_NUM    0x01u
#define USB_HID_LED_MASK_CAPS   0x02u
#define USB_HID_LED_MASK_SCROLL 0x04u

/* HID Keyboard Usage IDs (Usage Page 0x07). */
#define USB_HID_KEY_CAPS_LOCK   0x39u

/* Standard USB Boot Keyboard modifier base usage (bits 0..7 -> 0xE0..0xE7). */
#define USB_HID_MOD_BASE_USAGE  0xe0u
#define USB_HID_KEY_ROLLOVER    0x01u
#define USB_HID_MAX_KEYS        6u

struct usb_hid_kbd_endpoint {
	bool found;
	bool is_boot_kbd;
	uint8_t config_value;
	uint8_t interface_num;
	uint8_t ep_addr;
	uint16_t max_packet_size;
	uint8_t interval;
	uint8_t out_ep_addr;
	uint16_t out_max_packet_size;
	uint8_t out_interval;
};

struct usb_hid_iface {
	uint8_t interface_num;
	uint8_t subclass;
	uint8_t protocol;
	uint16_t report_desc_len;
	uint8_t in_ep_addr;
	uint16_t in_max_packet_size;
	uint8_t in_interval;
	uint8_t out_ep_addr;
	uint16_t out_max_packet_size;
	uint8_t out_interval;
};

struct usb_hid_led_desc {
	bool found;
	uint8_t report_id;
	uint8_t num_bit;
	uint8_t caps_bit;
	uint8_t scroll_bit;
	uint8_t report_bytes;
};

struct usb_hid_kbd_layout {
	bool found;
	uint8_t report_id;
	uint16_t mod_bit_off;
	uint8_t mod_count;
	uint16_t key_bit_off;
	uint8_t key_bit_size;
	uint8_t key_count;
	bool key_is_bitmap;
	uint16_t key_usage_min;
};

#define USB_HID_CONSUMER_MAX_USAGES 32u
#define USB_HID_CONSUMER_MAX_KEYS   4u
#define USB_HID_USAGE_AC_PAN        0x0238u

struct usb_hid_consumer_layout {
	bool found;
	uint8_t report_id;
	uint16_t bit_off;
	uint16_t bit_size;
	uint16_t report_count;
	bool is_variable;
	bool have_range;
	uint16_t usage_min;
	uint16_t usage_max;
	int32_t logical_min;
	int64_t logical_max;
	bool have_logical_max;
	uint16_t usage_count;
	uint16_t usages[USB_HID_CONSUMER_MAX_USAGES];
};

struct usb_hid_consumer_state {
	uint16_t keys[USB_HID_CONSUMER_MAX_KEYS];
};

struct usb_hid_kbd_state {
	uint8_t modifiers;
	uint8_t keys[USB_HID_MAX_KEYS];
};

typedef void (*usb_hid_key_cb)(void *ctx, uint16_t usage_page, uint16_t usage, bool down);

static inline uint32_t
usb_hid_extract_bits_u32(const uint8_t *buf, size_t len, uint32_t bit_off, uint16_t bit_size)
{
	if (buf == NULL || bit_size == 0u || bit_size > 32u) {
		return 0u;
	}
	if ((uint64_t)bit_off + (uint64_t)bit_size > (uint64_t)len * 8u) {
		return 0u;
	}
	uint32_t val = 0u;
	for (uint16_t i = 0; i < bit_size; i++) {
		uint32_t pos = bit_off + i;
		uint8_t bit = (uint8_t)((buf[pos >> 3] >> (pos & 7u)) & 1u);
		val |= (uint32_t)bit << i;
	}
	return val;
}

static inline int32_t
usb_hid_extract_bits_s32(const uint8_t *buf, size_t len, uint32_t bit_off, uint16_t bit_size)
{
	uint32_t val = usb_hid_extract_bits_u32(buf, len, bit_off, bit_size);
	if (bit_size > 0u && bit_size < 32u) {
		uint32_t sign = 1u << (bit_size - 1u);
		if ((val & sign) != 0u) {
			val |= ~((1u << bit_size) - 1u);
		}
	}
	return (int32_t)val;
}

static inline int32_t
usb_hid_sign_extend(uint32_t val, size_t dsize)
{
	if (dsize == 1u && (val & 0x80u) != 0u) {
		val |= 0xffffff00u;
	} else if (dsize == 2u && (val & 0x8000u) != 0u) {
		val |= 0xffff0000u;
	}
	return (int32_t)val;
}

static inline uint8_t
xhci_ep_dci(uint8_t ep_addr)
{
	uint8_t num = ep_addr & 0x0fu;
	uint8_t dir = (ep_addr & 0x80u) ? 1u : 0u;
	return (uint8_t)(num * 2u + dir);
}

static inline uint32_t
xhci_default_ep0_mps(uint8_t speed)
{
	switch (speed) {
	case XHCI_SPEED_LOW:   return 8u;
	case XHCI_SPEED_FULL:  return 64u;
	case XHCI_SPEED_HIGH:  return 64u;
	case XHCI_SPEED_SUPER: return 512u;
	default:               return 8u;
	}
}

/*
 * Convert USB bInterval to xHCI Endpoint Context Interval (exponent of 125 us).
 * See xHCI 1.1 Table 65.
 */
static inline uint8_t
xhci_int_ep_interval(uint8_t speed, uint8_t bInterval)
{
	if (bInterval == 0) {
		bInterval = 1;
	}
	if (speed == XHCI_SPEED_HIGH || speed == XHCI_SPEED_SUPER) {
		if (bInterval > 16u) {
			bInterval = 16u;
		}
		return (uint8_t)(bInterval - 1u);
	}
	/* Low / Full speed: bInterval is in 1 ms frames; xHCI wants floor(log2(bInterval * 8)). */
	uint32_t microframes = (uint32_t)bInterval * 8u;
	uint8_t exp = 0;
	while (microframes > 1u && exp < 15u) {
		microframes >>= 1;
		exp++;
	}
	if (exp < 3u) {
		exp = 3u;
	}
	return exp;
}

static inline struct xhci_trb
xhci_trb_configure_ep(uint64_t input_ctx_phys, uint8_t slot_id)
{
	return (struct xhci_trb){
		.param = input_ctx_phys,
		.status = 0,
		.control = (XHCI_TRB_TYPE_CONFIGURE_EP << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_evaluate_ctx(uint64_t input_ctx_phys, uint8_t slot_id)
{
	return (struct xhci_trb){
		.param = input_ctx_phys,
		.status = 0,
		.control = (XHCI_TRB_TYPE_EVALUATE_CTX << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_normal(uint64_t data_phys, uint32_t length, bool ioc)
{
	return (struct xhci_trb){
		.param = data_phys,
		.status = length & 0x1ffffu,
		.control = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
		    (ioc ? (XHCI_TRB_IOC | XHCI_TRB_ISP) : 0u),
	};
}

static inline struct xhci_trb
xhci_trb_hid_get_report_desc(uint8_t iface, uint16_t length)
{
	/* USB HID 1.11 §7.1.1: bmRequestType=0x81 (Device-to-Host, Standard, Interface), bRequest=0x06, wValue=0x2200. */
	return xhci_trb_setup_stage(0x81u, 0x06u,
	    (uint16_t)(USB_DESC_HID_REPORT << 8), iface, length, XHCI_TRB_TRT_IN_DATA);
}

static inline struct xhci_trb
xhci_trb_set_configuration(uint8_t config_value)
{
	return xhci_trb_setup_stage(0x00u, USB_REQ_SET_CONFIGURATION,
	    config_value, 0u, 0u, XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_hid_set_protocol(uint8_t iface, uint8_t protocol)
{
	/* bmRequestType=0x21 (Host-to-Device, Class, Interface), bRequest=0x0B (SET_PROTOCOL), wValue=0 (Boot) / 1 (Report). */
	return xhci_trb_setup_stage(0x21u, USB_HID_REQ_SET_PROTOCOL,
	    protocol, iface, 0u, XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_hid_set_idle(uint8_t iface, uint8_t duration, uint8_t report_id)
{
	uint16_t wValue = (uint16_t)(((uint16_t)duration << 8) | report_id);
	return xhci_trb_setup_stage(0x21u, USB_HID_REQ_SET_IDLE,
	    wValue, iface, 0u, XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_hid_set_report(uint8_t iface, uint8_t report_type, uint8_t report_id, uint16_t length)
{
	/* USB HID 1.11 §7.2.2: bmRequestType=0x21 (Host-to-Device, Class, Interface), bRequest=0x09 (SET_REPORT). */
	uint16_t wValue = (uint16_t)(((uint16_t)report_type << 8) | report_id);
	return xhci_trb_setup_stage(0x21u, USB_HID_REQ_SET_REPORT,
	    wValue, iface, length, XHCI_TRB_TRT_OUT_DATA);
}

/*
 * Build an Input Context for ADDRESS_DEVICE (Slot + EP0).
 * buf must be at least 33 * (csz ? 64 : 32) bytes and 64-byte aligned.
 */
static inline void
xhci_build_address_input_ctx(void *buf, bool csz, uint8_t root_port_1based,
    uint8_t speed, uint32_t ep0_mps, uint64_t ep0_ring_phys)
{
	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	memset(base, 0, 33u * stride);

	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * stride);
	uint32_t *ep0 = (uint32_t *)(void *)(base + 2u * stride);

	/* Add Slot Context (bit 0) and EP0 Context (bit 1). */
	icc[1] = (1u << 0) | (1u << 1);

	/* Slot Context: Speed [23:20], Context Entries=1 [31:27], Root Hub Port [23:16] in DW1. */
	slot[0] = ((uint32_t)(speed & 0xfu) << 20) | (1u << 27);
	slot[1] = ((uint32_t)root_port_1based << 16);

	/* EP0 Context: CErr=3 [2:1], EP Type=Control(4) [5:3], MaxPacketSize [31:16]. */
	ep0[1] = (3u << 1) | (XHCI_EP_TYPE_CONTROL << 3) | ((ep0_mps & 0xffffu) << 16);
	/* TR Dequeue Pointer | DCS=1. */
	ep0[2] = (uint32_t)(ep0_ring_phys & 0xfffffff0ull) | 1u;
	ep0[3] = (uint32_t)(ep0_ring_phys >> 32);
	/* Average TRB Length = 8. */
	ep0[4] = 8u;
}

/*
 * Build an Input Context for EVALUATE_CONTEXT updating EP0 MaxPacketSize
 * (e.g. after reading bMaxPacketSize0 from a Full-Speed device descriptor).
 */
static inline void
xhci_build_eval_ep0_mps_ctx(void *buf, bool csz, uint32_t ep0_mps)
{
	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	memset(base, 0, 33u * stride);

	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *ep0 = (uint32_t *)(void *)(base + 2u * stride);

	/* Add EP0 Context (bit 1) only. */
	icc[1] = (1u << 1);
	ep0[1] = (3u << 1) | (XHCI_EP_TYPE_CONTROL << 3) | ((ep0_mps & 0xffffu) << 16);
	ep0[4] = 8u;
}

/*
 * Build an Input Context for CONFIGURE_ENDPOINT adding a single Interrupt IN endpoint.
 */
static inline bool
xhci_build_configure_int_in_ctx(void *buf, bool csz, uint8_t root_port_1based,
    uint8_t speed, uint8_t ep_addr, uint16_t max_packet_size, uint8_t bInterval,
    uint64_t ep_ring_phys)
{
	uint8_t dci = xhci_ep_dci(ep_addr);
	if (dci < 2u || dci > 31u || max_packet_size == 0) {
		return false;
	}
	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	memset(base, 0, 33u * stride);

	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * stride);
	uint32_t *ep = (uint32_t *)(void *)(base + (size_t)(1u + dci) * stride);

	/* Add Slot Context (bit 0) and target DCI. */
	icc[1] = (1u << 0) | (1u << dci);

	/* Slot Context: Speed, Context Entries = dci, Root Hub Port. */
	slot[0] = ((uint32_t)(speed & 0xfu) << 20) | ((uint32_t)dci << 27);
	slot[1] = ((uint32_t)root_port_1based << 16);

	uint8_t interval = xhci_int_ep_interval(speed, bInterval);
	/* DW0: Interval [23:16]. */
	ep[0] = ((uint32_t)interval << 16);
	/* DW1: CErr=3 [2:1], EP Type=Int IN (7) [5:3], MaxPacketSize [31:16]. */
	ep[1] = (3u << 1) | (XHCI_EP_TYPE_INT_IN << 3) | ((uint32_t)max_packet_size << 16);
	/* DW2-DW3: TR Dequeue Pointer | DCS=1. */
	ep[2] = (uint32_t)(ep_ring_phys & 0xfffffff0ull) | 1u;
	ep[3] = (uint32_t)(ep_ring_phys >> 32);
	/* DW4: Average TRB Length [15:0], Max ESIT Payload Lo [31:16]. */
	ep[4] = (uint32_t)max_packet_size | ((uint32_t)max_packet_size << 16);
	return true;
}

/*
 * Build an Input Context for CONFIGURE_ENDPOINT adding an Interrupt IN endpoint and an optional
 * Interrupt OUT endpoint (when out_ep_addr != 0 and out_max_packet_size != 0).
 */
static inline bool
xhci_build_configure_int_in_out_ctx(void *buf, bool csz, uint8_t root_port_1based,
    uint8_t speed, uint8_t in_ep_addr, uint16_t in_mps, uint8_t in_interval, uint64_t in_ring_phys,
    uint8_t out_ep_addr, uint16_t out_mps, uint8_t out_interval, uint64_t out_ring_phys)
{
	uint8_t in_dci = xhci_ep_dci(in_ep_addr);
	if (in_dci < 2u || in_dci > 31u || in_mps == 0) {
		return false;
	}
	uint8_t out_dci = 0;
	if (out_ep_addr != 0 && (out_ep_addr & 0x80u) == 0 && out_mps > 0 && out_ring_phys != 0) {
		out_dci = xhci_ep_dci(out_ep_addr);
		if (out_dci < 2u || out_dci > 31u || out_dci == in_dci) {
			out_dci = 0;
		}
	}

	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	memset(base, 0, 33u * stride);

	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * stride);
	uint32_t *in_ep = (uint32_t *)(void *)(base + (size_t)(1u + in_dci) * stride);

	uint8_t max_dci = out_dci > in_dci ? out_dci : in_dci;
	icc[1] = (1u << 0) | (1u << in_dci) | (out_dci ? (1u << out_dci) : 0u);
	slot[0] = ((uint32_t)(speed & 0xfu) << 20) | ((uint32_t)max_dci << 27);
	slot[1] = ((uint32_t)root_port_1based << 16);

	uint8_t in_iv = xhci_int_ep_interval(speed, in_interval);
	in_ep[0] = ((uint32_t)in_iv << 16);
	in_ep[1] = (3u << 1) | (XHCI_EP_TYPE_INT_IN << 3) | ((uint32_t)in_mps << 16);
	in_ep[2] = (uint32_t)(in_ring_phys & 0xfffffff0ull) | 1u;
	in_ep[3] = (uint32_t)(in_ring_phys >> 32);
	in_ep[4] = (uint32_t)in_mps | ((uint32_t)in_mps << 16);

	if (out_dci != 0) {
		uint32_t *out_ep = (uint32_t *)(void *)(base + (size_t)(1u + out_dci) * stride);
		uint8_t out_iv = xhci_int_ep_interval(speed, out_interval);
		out_ep[0] = ((uint32_t)out_iv << 16);
		out_ep[1] = (3u << 1) | (XHCI_EP_TYPE_INT_OUT << 3) | ((uint32_t)out_mps << 16);
		out_ep[2] = (uint32_t)(out_ring_phys & 0xfffffff0ull) | 1u;
		out_ep[3] = (uint32_t)(out_ring_phys >> 32);
		out_ep[4] = (uint32_t)out_mps | ((uint32_t)out_mps << 16);
	}
	return true;
}

static inline bool
xhci_add_int_ep_to_ctx(void *buf, bool csz, uint8_t speed, uint8_t ep_addr,
    uint16_t mps, uint8_t interval, uint64_t ring_phys)
{
	if (buf == NULL || ep_addr == 0 || mps == 0 || ring_phys == 0) {
		return false;
	}
	uint8_t dci = xhci_ep_dci(ep_addr);
	if (dci < 2u || dci > 31u) {
		return false;
	}
	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * stride);
	if ((icc[1] & (1u << dci)) != 0) {
		return false;
	}
	icc[1] |= (1u << dci);
	uint8_t cur_max = (uint8_t)((slot[0] >> 27) & 0x1fu);
	if (dci > cur_max) {
		slot[0] = (slot[0] & ~(0x1fu << 27)) | ((uint32_t)dci << 27);
	}
	uint32_t *ep = (uint32_t *)(void *)(base + (size_t)(1u + dci) * stride);
	uint8_t iv = xhci_int_ep_interval(speed, interval);
	ep[0] = ((uint32_t)iv << 16);
	uint32_t type = (ep_addr & 0x80u) != 0 ? XHCI_EP_TYPE_INT_IN : XHCI_EP_TYPE_INT_OUT;
	ep[1] = (3u << 1) | (type << 3) | ((uint32_t)mps << 16);
	ep[2] = (uint32_t)(ring_phys & 0xfffffff0ull) | 1u;
	ep[3] = (uint32_t)(ring_phys >> 32);
	ep[4] = (uint32_t)mps | ((uint32_t)mps << 16);
	return true;
}

/*
 * Parse a USB Configuration Descriptor blob and locate the HID Keyboard Interrupt IN endpoint.
 * Prefers Boot Protocol Keyboard (Class=3, SubClass=1, Protocol=1); falls back to the first
 * HID interface with an Interrupt IN endpoint.
 */
static inline struct usb_hid_kbd_endpoint
usb_parse_hid_keyboard_config(const uint8_t *desc, size_t len)
{
	struct usb_hid_kbd_endpoint best = {0};
	if (desc == NULL || len < 9u || desc[1] != USB_DESC_CONFIGURATION) {
		return best;
	}
	uint16_t total_len = (uint16_t)desc[2] | ((uint16_t)desc[3] << 8);
	if (total_len < len) {
		len = total_len;
	}
	uint8_t cfg_val = desc[5];
	bool in_hid_iface = false;
	bool cur_is_boot_kbd = false;
	uint8_t cur_iface = 0;
	uint8_t cur_out_ep = 0;
	uint16_t cur_out_mps = 0;
	uint8_t cur_out_interval = 0;

	size_t off = 0;
	while (off + 2u <= len) {
		uint8_t dlen = desc[off];
		uint8_t dtype = desc[off + 1u];
		if (dlen < 2u || off + dlen > len) {
			break;
		}
		if (dtype == USB_DESC_INTERFACE && dlen >= 9u) {
			uint8_t iface_num = desc[off + 2u];
			uint8_t cls = desc[off + 5u];
			uint8_t sub = desc[off + 6u];
			uint8_t proto = desc[off + 7u];
			in_hid_iface = (cls == USB_CLASS_HID);
			cur_is_boot_kbd = in_hid_iface &&
			    sub == USB_HID_SUBCLASS_BOOT &&
			    proto == USB_HID_PROTO_KEYBOARD;
			cur_iface = iface_num;
			cur_out_ep = 0;
			cur_out_mps = 0;
			cur_out_interval = 0;
		} else if (dtype == USB_DESC_ENDPOINT && dlen >= 7u && in_hid_iface) {
			uint8_t ep_addr = desc[off + 2u];
			uint8_t attrs = desc[off + 3u];
			uint16_t mps = (uint16_t)desc[off + 4u] | ((uint16_t)desc[off + 5u] << 8);
			uint8_t interval = desc[off + 6u];
			bool is_int_in = ((ep_addr & 0x80u) != 0) && ((attrs & 0x03u) == 0x03u);
			bool is_int_out = ((ep_addr & 0x80u) == 0) && ((attrs & 0x03u) == 0x03u);
			if (is_int_out && mps > 0 && cur_out_ep == 0) {
				cur_out_ep = ep_addr;
				cur_out_mps = mps;
				cur_out_interval = interval;
				if (best.found && best.interface_num == cur_iface && best.out_ep_addr == 0) {
					best.out_ep_addr = ep_addr;
					best.out_max_packet_size = mps;
					best.out_interval = interval;
				}
			}
			if (is_int_in && mps >= 8u) {
				if (!best.found || (cur_is_boot_kbd && !best.is_boot_kbd)) {
					best.found = true;
					best.is_boot_kbd = cur_is_boot_kbd;
					best.config_value = cfg_val;
					best.interface_num = cur_iface;
					best.ep_addr = ep_addr;
					best.max_packet_size = mps;
					best.interval = interval;
					best.out_ep_addr = cur_out_ep;
					best.out_max_packet_size = cur_out_mps;
					best.out_interval = cur_out_interval;
				}
			}
		}
		off += dlen;
	}
	return best;
}

/*
 * Parse all HID interfaces and their HID Report Descriptor lengths from a USB Configuration
 * Descriptor blob.  Fetching GET_DESCRIPTOR(HID_REPORT) for every HID interface matches Linux
 * usbhid / Windows enumeration and satisfies MCU firmware enum completion checks (e.g. Nanosic
 * WN8030 on Xiaomi Pad 5 requires all 4 HID report descriptors before allowing input reports).
 */
static inline size_t
usb_parse_hid_interfaces(const uint8_t *desc, size_t len, struct usb_hid_iface *out, size_t max_out)
{
	if (desc == NULL || len < 9u || desc[1] != USB_DESC_CONFIGURATION || out == NULL || max_out == 0) {
		return 0;
	}
	uint16_t total_len = (uint16_t)desc[2] | ((uint16_t)desc[3] << 8);
	if (total_len < len) {
		len = total_len;
	}

	size_t count = 0;
	bool in_hid_iface = false;
	size_t off = 0;
	while (off + 2u <= len) {
		uint8_t dlen = desc[off];
		uint8_t dtype = desc[off + 1u];
		if (dlen < 2u || off + dlen > len) {
			break;
		}
		if (dtype == USB_DESC_INTERFACE && dlen >= 9u) {
			uint8_t iface_num = desc[off + 2u];
			uint8_t alt_setting = desc[off + 3u];
			uint8_t cls = desc[off + 5u];
			uint8_t sub = desc[off + 6u];
			uint8_t proto = desc[off + 7u];
			in_hid_iface = (cls == USB_CLASS_HID && alt_setting == 0);
			if (in_hid_iface && count < max_out) {
				memset(&out[count], 0, sizeof(out[count]));
				out[count].interface_num = iface_num;
				out[count].subclass = sub;
				out[count].protocol = proto;
				out[count].report_desc_len = 64u;
				count++;
			} else if (in_hid_iface) {
				in_hid_iface = false;
			}
		} else if (dtype == USB_DESC_HID && dlen >= 9u && in_hid_iface && count > 0) {
			/* HID descriptor: bDescriptorType at +6, wDescriptorLength at +7..+8. */
			if (desc[off + 6u] == USB_DESC_HID_REPORT) {
				uint16_t rlen = (uint16_t)desc[off + 7u] | ((uint16_t)desc[off + 8u] << 8);
				if (rlen > 0) {
					out[count - 1u].report_desc_len = rlen;
				}
			}
		} else if (dtype == USB_DESC_ENDPOINT && dlen >= 7u && in_hid_iface && count > 0) {
			uint8_t ep_addr = desc[off + 2u];
			uint8_t attrs = desc[off + 3u];
			uint16_t mps = (uint16_t)desc[off + 4u] | ((uint16_t)desc[off + 5u] << 8);
			uint8_t interval = desc[off + 6u];
			if (((ep_addr & 0x80u) != 0) && ((attrs & 0x03u) == 0x03u) &&
			    mps > 0 && out[count - 1u].in_ep_addr == 0) {
				out[count - 1u].in_ep_addr = ep_addr;
				out[count - 1u].in_max_packet_size = mps;
				out[count - 1u].in_interval = interval;
			} else if (((ep_addr & 0x80u) == 0) && ((attrs & 0x03u) == 0x03u) &&
			    mps > 0 && out[count - 1u].out_ep_addr == 0) {
				out[count - 1u].out_ep_addr = ep_addr;
				out[count - 1u].out_max_packet_size = mps;
				out[count - 1u].out_interval = interval;
			}
		}
		off += dlen;
	}
	return count;
}

static inline struct usb_hid_kbd_layout
usb_hid_parse_kbd_layout(const uint8_t *rdesc, size_t len)
{
	struct usb_hid_kbd_layout layout = {0};
	if (rdesc == NULL || len == 0) {
		return layout;
	}

	struct {
		uint32_t usage_page;
		uint32_t report_size;
		uint32_t report_count;
		uint8_t report_id;
	} g = {0}, gstack[4];
	unsigned gsp = 0;

	uint32_t usage = 0;
	uint32_t usage_min = 0, usage_max = 0;
	bool have_range = false;
	unsigned depth = 0;
	bool in_kbd_app = false;
	bool have_mod = false;
	bool have_keys = false;

	struct {
		uint8_t id;
		uint16_t bits;
	} in_bits[16];
	size_t in_cnt = 0;

	size_t off = 0;
	while (off < len) {
		uint8_t hdr = rdesc[off++];
		if (hdr == 0xfeu) {
			if (off + 2u > len) {
				break;
			}
			uint8_t lsize = rdesc[off];
			off += 2u + lsize;
			continue;
		}
		uint8_t sz_code = hdr & 0x03u;
		size_t dsize = (sz_code == 3u) ? 4u : sz_code;
		if (off + dsize > len) {
			break;
		}
		uint32_t val = 0;
		for (size_t i = 0; i < dsize; i++) {
			val |= ((uint32_t)rdesc[off + i]) << (8u * i);
		}
		off += dsize;

		uint8_t itype = (hdr >> 2) & 0x03u;
		uint8_t itag = (hdr >> 4) & 0x0fu;
		if (itype == 1u) {
			switch (itag) {
			case 0u: g.usage_page = val; break;
			case 7u: g.report_size = val; break;
			case 8u: g.report_id = (uint8_t)(val & 0xffu); break;
			case 9u: g.report_count = val; break;
			case 10u:
				if (gsp < 4u) {
					gstack[gsp++] = g;
				}
				break;
			case 11u:
				if (gsp > 0) {
					g = gstack[--gsp];
				}
				break;
			default:
				break;
			}
		} else if (itype == 2u) {
			switch (itag) {
			case 0u: usage = dsize == 4u ? (val & 0xffffu) : val; break;
			case 1u: usage_min = dsize == 4u ? (val & 0xffffu) : val; have_range = true; break;
			case 2u: usage_max = dsize == 4u ? (val & 0xffffu) : val; have_range = true; break;
			default: break;
			}
		} else if (itype == 0u) {
			if (itag == 0x8u) {
				size_t idx = in_cnt;
				for (size_t i = 0; i < in_cnt; i++) {
					if (in_bits[i].id == g.report_id) {
						idx = i;
						break;
					}
				}
				if (idx == in_cnt && in_cnt < 16u) {
					in_bits[in_cnt].id = g.report_id;
					in_bits[in_cnt].bits = 0;
					in_cnt++;
				}
				uint16_t bit_start = idx < in_cnt ? in_bits[idx].bits : 0u;
				uint32_t field_bits = g.report_size * g.report_count;
				bool is_const = (val & 0x01u) != 0u;
				bool is_var = (val & 0x02u) != 0u;

				if (in_kbd_app && !is_const && g.usage_page == USB_HID_PAGE_KEYBOARD && field_bits > 0u) {
					if (!layout.found) {
						layout.found = true;
						layout.report_id = g.report_id;
					}
					if (layout.report_id == g.report_id) {
						if (is_var && g.report_size == 1u && g.report_count == 8u &&
						    have_range && usage_min == USB_HID_MOD_BASE_USAGE && !have_mod) {
							layout.mod_bit_off = bit_start;
							layout.mod_count = 8u;
							have_mod = true;
						} else if (!is_var && g.report_size == 8u && g.report_count >= 1u && !have_keys) {
							layout.key_bit_off = bit_start;
							layout.key_bit_size = 8u;
							layout.key_count = g.report_count > 16u ? 16u : (uint8_t)g.report_count;
							layout.key_is_bitmap = false;
							have_keys = true;
						} else if (is_var && g.report_size == 1u && g.report_count > 8u &&
						    have_range && usage_min < USB_HID_MOD_BASE_USAGE && !have_keys) {
							layout.key_bit_off = bit_start;
							layout.key_bit_size = 1u;
							layout.key_count = g.report_count > 240u ? 240u : (uint8_t)g.report_count;
							layout.key_is_bitmap = true;
							layout.key_usage_min = (uint16_t)usage_min;
							have_keys = true;
						}
					}
				}
				if (idx < in_cnt && in_bits[idx].bits + field_bits <= 0xffffu) {
					in_bits[idx].bits = (uint16_t)(in_bits[idx].bits + field_bits);
				}
			} else if (itag == 0xau) {
				if (depth == 0 && val == 1u) {
					in_kbd_app = (g.usage_page == 0x01u && (usage == 0x06u || usage == 0x07u));
				}
				depth++;
			} else if (itag == 0xcu) {
				if (depth > 0) {
					depth--;
				}
				if (depth == 0) {
					in_kbd_app = false;
				}
			}
			usage = 0;
			usage_min = 0;
			usage_max = 0;
			have_range = false;
			(void)usage_max;
		}
	}
	return layout;
}

static inline struct usb_hid_consumer_layout
usb_hid_parse_consumer_layout(const uint8_t *rdesc, size_t len)
{
	struct usb_hid_consumer_layout layout = {0};
	if (rdesc == NULL || len == 0) {
		return layout;
	}

	struct {
		uint32_t usage_page;
		int32_t logical_min;
		int64_t logical_max;
		bool have_logical_max;
		uint32_t report_size;
		uint32_t report_count;
		uint8_t report_id;
	} g = {0}, gstack[4];
	unsigned gsp = 0;

	uint32_t usage_min = 0, usage_max = 0;
	bool have_range = false, foreign_usage = false;
	uint16_t usages[USB_HID_CONSUMER_MAX_USAGES];
	uint16_t usage_cnt = 0;
	unsigned depth = 0;
	bool in_consumer_app = false;

	struct {
		uint8_t id;
		uint16_t bits;
	} in_bits[16];
	size_t in_cnt = 0;

	size_t off = 0;
	while (off < len) {
		uint8_t hdr = rdesc[off++];
		if (hdr == 0xfeu) {
			if (off + 2u > len) {
				break;
			}
			uint8_t lsize = rdesc[off];
			off += 2u + lsize;
			continue;
		}
		uint8_t sz_code = hdr & 0x03u;
		size_t dsize = (sz_code == 3u) ? 4u : sz_code;
		if (off + dsize > len) {
			break;
		}
		uint32_t val = 0;
		for (size_t i = 0; i < dsize; i++) {
			val |= ((uint32_t)rdesc[off + i]) << (8u * i);
		}
		off += dsize;

		uint8_t itype = (hdr >> 2) & 0x03u;
		uint8_t itag = (hdr >> 4) & 0x0fu;
		if (itype == 1u) {
			switch (itag) {
			case 0u: g.usage_page = val; break;
			case 1u: g.logical_min = usb_hid_sign_extend(val, dsize); break;
			case 2u:
				g.logical_max = g.logical_min < 0 ? (int64_t)usb_hid_sign_extend(val, dsize) : (int64_t)val;
				g.have_logical_max = true;
				break;
			case 7u: g.report_size = val; break;
			case 8u: g.report_id = (uint8_t)(val & 0xffu); break;
			case 9u: g.report_count = val; break;
			case 10u:
				if (gsp < 4u) {
					gstack[gsp++] = g;
				}
				break;
			case 11u:
				if (gsp > 0) {
					g = gstack[--gsp];
				}
				break;
			default:
				break;
			}
		} else if (itype == 2u) {
			uint32_t u = dsize == 4u ? (val & 0xffffu) : val;
			if (itag <= 2u && dsize == 4u && (val >> 16) != USB_HID_PAGE_CONSUMER)
				foreign_usage = true;
			switch (itag) {
			case 0u:
				if (usage_cnt < USB_HID_CONSUMER_MAX_USAGES) {
					usages[usage_cnt++] = (uint16_t)u;
				}
				break;
			case 1u:
				usage_min = u;
				have_range = true;
				break;
			case 2u:
				usage_max = u;
				have_range = true;
				break;
			default:
				break;
			}
		} else if (itype == 0u) {
			if (itag == 0x8u) {
				size_t idx = in_cnt;
				for (size_t i = 0; i < in_cnt; i++) {
					if (in_bits[i].id == g.report_id) {
						idx = i;
						break;
					}
				}
				if (idx == in_cnt && in_cnt < 16u) {
					in_bits[in_cnt].id = g.report_id;
					in_bits[in_cnt].bits = 0;
					in_cnt++;
				}
				uint16_t bit_start = idx < in_cnt ? in_bits[idx].bits : 0u;
				uint64_t field_bits = (uint64_t)g.report_size * g.report_count;
				bool is_const = (val & 0x01u) != 0u;
				bool is_var = (val & 0x02u) != 0u;

				if (in_consumer_app && !layout.found && !is_const && !foreign_usage && (val & 0x04u) == 0 &&
				    idx < in_cnt && bit_start + field_bits <= 512u &&
				    g.usage_page == USB_HID_PAGE_CONSUMER && field_bits > 0u &&
				    g.report_size <= 16u && g.report_count > 0u &&
				    (have_range ? usage_min <= usage_max && usage_max <= 0xffffu : usage_cnt > 0)) {
					bool is_pan_only = (usage_cnt == 1u && usages[0] == USB_HID_USAGE_AC_PAN);
					if (!is_pan_only) {
						layout.found = true;
						layout.report_id = g.report_id;
						layout.bit_off = bit_start;
						layout.bit_size = (uint16_t)g.report_size;
						layout.report_count = (uint16_t)g.report_count;
						layout.is_variable = is_var;
						layout.logical_min = g.logical_min;
						layout.logical_max = g.logical_max;
						layout.have_logical_max = g.have_logical_max;
						layout.have_range = have_range;
						if (have_range) {
							layout.usage_min = (uint16_t)usage_min;
							layout.usage_max = (uint16_t)usage_max;
						} else if (usage_cnt > 0) {
							layout.usage_count = usage_cnt;
							memcpy(layout.usages, usages, sizeof(uint16_t) * usage_cnt);
						}
					}
				}
				if (idx < in_cnt) {
					uint64_t end = in_bits[idx].bits + field_bits;
					in_bits[idx].bits = end > 0xffffu ? 0xffffu : (uint16_t)end;
				}
			} else if (itag == 0xau) {
				if (depth == 0 && val == 1u) {
					in_consumer_app = (g.usage_page == USB_HID_PAGE_CONSUMER &&
					    usage_cnt > 0 && usages[0] == 0x01u);
				}
				depth++;
			} else if (itag == 0xcu) {
				if (depth > 0) {
					depth--;
				}
				if (depth == 0) {
					in_consumer_app = false;
				}
			}
			usage_min = 0;
			usage_max = 0;
			have_range = false;
			foreign_usage = false;
			usage_cnt = 0;
		}
	}
	return layout;
}

/*
 * Scan a HID Report Descriptor for a Generic Desktop (0x01) / Keyboard (0x06) Application
 * Collection and return its Report ID (item 0x85), or 0 if no Report ID is used.
 */
static inline uint8_t
usb_hid_find_kbd_report_id(const uint8_t *rdesc, size_t len)
{
	struct usb_hid_kbd_layout layout = usb_hid_parse_kbd_layout(rdesc, len);
	return layout.found ? layout.report_id : 0u;
}

/*
 * Parse a HID Report Descriptor for a Keyboard LED Output Report (Usage Page 0x08).
 * Tracks bit offsets per Report ID so devices with or without Report IDs, and devices that
 * expose only Caps Lock (bit 0) or standard Num/Caps/Scroll (bits 0..2), are handled accurately.
 */
static inline struct usb_hid_led_desc
usb_hid_parse_led_output(const uint8_t *rdesc, size_t len)
{
	struct usb_hid_led_desc res = {
		.found = false,
		.report_id = 0,
		.num_bit = 0xffu,
		.caps_bit = 0xffu,
		.scroll_bit = 0xffu,
		.report_bytes = 1u,
	};
	if (rdesc == NULL || len == 0) {
		return res;
	}

	struct {
		uint32_t usage_page;
		uint32_t report_size;
		uint32_t report_count;
		uint8_t report_id;
	} g = {0}, gstack[4];
	unsigned gsp = 0;

	uint32_t usage_min = 0, usage_max = 0;
	bool have_range = false;
	uint32_t usages[16];
	size_t usage_cnt = 0;

	struct {
		uint8_t id;
		uint16_t bits;
	} out_bits[16];
	size_t out_cnt = 0;

	size_t off = 0;
	while (off < len) {
		uint8_t hdr = rdesc[off++];
		if (hdr == 0xfeu) {
			if (off + 2u > len) {
				break;
			}
			uint8_t lsize = rdesc[off];
			off += 2u + lsize;
			continue;
		}
		uint8_t sz_code = hdr & 0x03u;
		size_t dsize = (sz_code == 3u) ? 4u : sz_code;
		if (off + dsize > len) {
			break;
		}
		uint32_t val = 0;
		for (size_t i = 0; i < dsize; i++) {
			val |= ((uint32_t)rdesc[off + i]) << (8u * i);
		}
		off += dsize;

		uint8_t itype = (hdr >> 2) & 0x03u;
		uint8_t itag = (hdr >> 4) & 0x0fu;
		if (itype == 1u) {
			/* Global items. */
			switch (itag) {
			case 0u: g.usage_page = val; break;
			case 7u: g.report_size = val; break;
			case 8u: g.report_id = (uint8_t)(val & 0xffu); break;
			case 9u: g.report_count = val; break;
			case 10u:
				if (gsp < 4u) {
					gstack[gsp++] = g;
				}
				break;
			case 11u:
				if (gsp > 0) {
					g = gstack[--gsp];
				}
				break;
			default:
				break;
			}
		} else if (itype == 2u) {
			/* Local items. */
			switch (itag) {
			case 0u:
				if (usage_cnt < 16u) {
					usages[usage_cnt++] = val;
				}
				break;
			case 1u:
				usage_min = val;
				have_range = true;
				break;
			case 2u:
				usage_max = val;
				have_range = true;
				break;
			default:
				break;
			}
		} else if (itype == 0u) {
			/* Main items. */
			if (itag == 9u) {
				/* Output item (0x91). */
				size_t idx = out_cnt;
				for (size_t i = 0; i < out_cnt; i++) {
					if (out_bits[i].id == g.report_id) {
						idx = i;
						break;
					}
				}
				if (idx == out_cnt && out_cnt < 16u) {
					out_bits[out_cnt].id = g.report_id;
					out_bits[out_cnt].bits = 0;
					out_cnt++;
				}
				if (idx < out_cnt) {
					uint32_t bit_start = out_bits[idx].bits;
					uint32_t field_bits = g.report_size * g.report_count;
					if (g.usage_page == USB_HID_PAGE_LEDS && (val & 0x01u) == 0u &&
					    g.report_size == 1u && g.report_count > 0u) {
						for (uint32_t i = 0; i < g.report_count && bit_start + i < 64u; i++) {
							uint32_t u = 0;
							if (have_range) {
								u = (usage_min + i <= usage_max) ? (usage_min + i) : usage_max;
							} else if (usage_cnt > 0) {
								u = usages[i < usage_cnt ? i : (usage_cnt - 1u)];
							}
							uint8_t bit = (uint8_t)(bit_start + i);
							if (u == USB_HID_LED_NUM_LOCK) {
								if (!res.found) {
									res.report_id = g.report_id;
								}
								if (res.report_id == g.report_id) {
									res.num_bit = bit;
								}
							} else if (u == USB_HID_LED_CAPS_LOCK) {
								if (!res.found) {
									res.found = true;
									res.report_id = g.report_id;
								}
								if (res.report_id == g.report_id) {
									res.caps_bit = bit;
								}
							} else if (u == USB_HID_LED_SCROLL_LOCK) {
								if (!res.found) {
									res.report_id = g.report_id;
								}
								if (res.report_id == g.report_id) {
									res.scroll_bit = bit;
								}
							}
						}
					}
					if (out_bits[idx].bits + field_bits <= 0xffffu) {
						out_bits[idx].bits = (uint16_t)(out_bits[idx].bits + field_bits);
					}
				}
			}
			/* Local items reset after every Main item. */
			usage_min = 0;
			usage_max = 0;
			have_range = false;
			usage_cnt = 0;
		}
	}

	if (res.found) {
		for (size_t i = 0; i < out_cnt; i++) {
			if (out_bits[i].id == res.report_id) {
				uint32_t bytes = ((uint32_t)out_bits[i].bits + 7u) / 8u;
				if (bytes < 1u) {
					bytes = 1u;
				}
				if (bytes > 8u) {
					bytes = 8u;
				}
				res.report_bytes = (uint8_t)bytes;
				break;
			}
		}
	}
	return res;
}

/*
 * Build a USB HID LED Output Report payload from a parsed descriptor and standard LED bitmask
 * (bit 0 = Num Lock, bit 1 = Caps Lock, bit 2 = Scroll Lock). Returns total byte length (1..9).
 */
static inline size_t
usb_hid_build_led_report(const struct usb_hid_led_desc *desc, uint8_t led_mask, uint8_t out[9])
{
	if (out == NULL) {
		return 0;
	}
	memset(out, 0, 9u);
	uint8_t rptid = (desc != NULL) ? desc->report_id : 0u;
	uint8_t rbytes = (desc != NULL && desc->report_bytes >= 1u && desc->report_bytes <= 8u) ?
	    desc->report_bytes : 1u;
	uint8_t *payload = out;
	size_t total = rbytes;
	if (rptid != 0) {
		out[0] = rptid;
		payload = &out[1];
		total = 1u + rbytes;
	}
	uint8_t num_bit = (desc != NULL && desc->found) ? desc->num_bit : 0u;
	uint8_t caps_bit = (desc != NULL && desc->found) ? desc->caps_bit : 1u;
	uint8_t scroll_bit = (desc != NULL && desc->found) ? desc->scroll_bit : 2u;

	if ((led_mask & USB_HID_LED_MASK_NUM) != 0 && num_bit < rbytes * 8u) {
		payload[num_bit / 8u] |= (uint8_t)(1u << (num_bit % 8u));
	}
	if ((led_mask & USB_HID_LED_MASK_CAPS) != 0 && caps_bit < rbytes * 8u) {
		payload[caps_bit / 8u] |= (uint8_t)(1u << (caps_bit % 8u));
	}
	if ((led_mask & USB_HID_LED_MASK_SCROLL) != 0 && scroll_bit < rbytes * 8u) {
		payload[scroll_bit / 8u] |= (uint8_t)(1u << (scroll_bit % 8u));
	}
	return total;
}

static inline bool
usb_hid_key_in_list(const uint8_t list[USB_HID_MAX_KEYS], uint8_t key)
{
	if (key < 0x04u) {
		return false;
	}
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		if (list[i] == key) {
			return true;
		}
	}
	return false;
}

/*
 * Process an 8-byte USB HID Boot Keyboard report or a 9-byte Report-ID-prefixed Keyboard report.
 * When expected_report_id != 0, only reports beginning with that Report ID (length >= 9) are
 * accepted (other collections sharing the same endpoint, e.g. Mouse Report ID 0x02, are ignored).
 * Emits key-up events before key-down events for any state changes.
 */
static inline void
usb_hid_kbd_process_report_id(struct usb_hid_kbd_state *state, const uint8_t *report, size_t len,
    uint8_t expected_report_id, usb_hid_key_cb cb, void *ctx)
{
	if (state == NULL || report == NULL || cb == NULL || len < 8u) {
		return;
	}
	if (expected_report_id != 0) {
		if (len < 9u || report[0] != expected_report_id) {
			return;
		}
		report += 1;
	} else if (len == 9u && (report[0] == 0x01u || report[0] == 0x05u) && report[2] == 0x00u) {
		/* Auto-strip common Keyboard Report IDs (0x01 / 0x05) when no report desc ID was parsed. */
		report += 1;
	}
	uint8_t mods = report[0];
	const uint8_t *keys = &report[2];

	/* Check for phantom / rollover error (0x01 in key array): ignore report. */
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		if (keys[i] == USB_HID_KEY_ROLLOVER) {
			return;
		}
	}

	/* 1. Released modifiers. */
	uint8_t mod_diff = state->modifiers ^ mods;
	for (unsigned bit = 0; bit < 8u; bit++) {
		uint8_t mask = (uint8_t)(1u << bit);
		if ((mod_diff & mask) != 0 && (mods & mask) == 0) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, (uint16_t)(USB_HID_MOD_BASE_USAGE + bit), false);
		}
	}
	/* 2. Released normal keys. */
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		uint8_t old_k = state->keys[i];
		if (old_k >= 0x04u && !usb_hid_key_in_list(keys, old_k)) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, old_k, false);
		}
	}
	/* 3. Pressed modifiers. */
	for (unsigned bit = 0; bit < 8u; bit++) {
		uint8_t mask = (uint8_t)(1u << bit);
		if ((mod_diff & mask) != 0 && (mods & mask) != 0) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, (uint16_t)(USB_HID_MOD_BASE_USAGE + bit), true);
		}
	}
	/* 4. Pressed normal keys. */
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		uint8_t new_k = keys[i];
		if (new_k >= 0x04u && !usb_hid_key_in_list(state->keys, new_k)) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, new_k, true);
		}
	}

	state->modifiers = mods;
	memcpy(state->keys, keys, USB_HID_MAX_KEYS);
}

static inline void
usb_hid_kbd_apply_state(struct usb_hid_kbd_state *state, uint8_t mods,
    const uint8_t keys[USB_HID_MAX_KEYS], usb_hid_key_cb cb, void *ctx)
{
	uint8_t mod_diff = state->modifiers ^ mods;
	for (unsigned bit = 0; bit < 8u; bit++) {
		uint8_t mask = (uint8_t)(1u << bit);
		if ((mod_diff & mask) != 0 && (mods & mask) == 0) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, (uint16_t)(USB_HID_MOD_BASE_USAGE + bit), false);
		}
	}
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		uint8_t old_k = state->keys[i];
		if (old_k >= 0x04u && !usb_hid_key_in_list(keys, old_k)) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, old_k, false);
		}
	}
	for (unsigned bit = 0; bit < 8u; bit++) {
		uint8_t mask = (uint8_t)(1u << bit);
		if ((mod_diff & mask) != 0 && (mods & mask) != 0) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, (uint16_t)(USB_HID_MOD_BASE_USAGE + bit), true);
		}
	}
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		uint8_t new_k = keys[i];
		if (new_k >= 0x04u && !usb_hid_key_in_list(state->keys, new_k)) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, new_k, true);
		}
	}
	state->modifiers = mods;
	memcpy(state->keys, keys, USB_HID_MAX_KEYS);
}

static inline void
usb_hid_kbd_process_report_layout(struct usb_hid_kbd_state *state,
    const struct usb_hid_kbd_layout *layout, const uint8_t *report, size_t len,
    usb_hid_key_cb cb, void *ctx)
{
	if (state == NULL || report == NULL || cb == NULL || len == 0) {
		return;
	}
	if (layout == NULL || !layout->found || (layout->mod_count == 0 && layout->key_count == 0)) {
		usb_hid_kbd_process_report_id(state, report, len,
		    layout != NULL ? layout->report_id : 0u, cb, ctx);
		return;
	}
	if (layout->report_id != 0) {
		if (report[0] != layout->report_id) {
			return;
		}
		report += 1;
		len -= 1;
	}
	uint32_t need_bits = 0;
	if (layout->mod_count > 0) {
		uint32_t end = (uint32_t)layout->mod_bit_off + layout->mod_count;
		if (end > need_bits) {
			need_bits = end;
		}
	}
	if (layout->key_count > 0) {
		uint32_t end = (uint32_t)layout->key_bit_off +
		    (uint32_t)layout->key_count * (uint32_t)layout->key_bit_size;
		if (end > need_bits) {
			need_bits = end;
		}
	}
	if (need_bits == 0 || (uint64_t)len * 8u < need_bits) {
		return;
	}

	uint8_t mods = state->modifiers;
	if (layout->mod_count > 0) {
		mods = (uint8_t)usb_hid_extract_bits_u32(report, len, layout->mod_bit_off, layout->mod_count);
	}
	uint8_t keys[USB_HID_MAX_KEYS] = {0};
	if (layout->key_count > 0) {
		if (!layout->key_is_bitmap) {
			unsigned out_i = 0;
			for (unsigned i = 0; i < layout->key_count; i++) {
				uint8_t k = (uint8_t)usb_hid_extract_bits_u32(report, len,
				    (uint32_t)layout->key_bit_off + i * layout->key_bit_size,
				    layout->key_bit_size);
				if (k == USB_HID_KEY_ROLLOVER) {
					return;
				}
				if (k >= 0x04u && out_i < USB_HID_MAX_KEYS && !usb_hid_key_in_list(keys, k)) {
					keys[out_i++] = k;
				}
			}
		} else {
			unsigned out_i = 0;
			for (unsigned i = 0; i < layout->key_count && out_i < USB_HID_MAX_KEYS; i++) {
				if (usb_hid_extract_bits_u32(report, len,
				    (uint32_t)layout->key_bit_off + i, 1u) != 0u) {
					uint32_t u = (uint32_t)layout->key_usage_min + i;
					if (u >= 0x04u && u <= 0xffu) {
						keys[out_i++] = (uint8_t)u;
					}
				}
			}
		}
	}
	usb_hid_kbd_apply_state(state, mods, keys, cb, ctx);
}

static inline bool
usb_hid_consumer_in_list(const uint16_t list[USB_HID_CONSUMER_MAX_KEYS], uint16_t usage)
{
	if (usage == 0) {
		return false;
	}
	for (unsigned i = 0; i < USB_HID_CONSUMER_MAX_KEYS; i++) {
		if (list[i] == usage) {
			return true;
		}
	}
	return false;
}

static inline void
usb_hid_consumer_process_report(struct usb_hid_consumer_state *state,
    const struct usb_hid_consumer_layout *layout, const uint8_t *report, size_t len,
    usb_hid_key_cb cb, void *ctx)
{
	if (state == NULL || layout == NULL || !layout->found || report == NULL || cb == NULL || len == 0) {
		return;
	}
	if (layout->report_id != 0) {
		if (report[0] != layout->report_id) {
			return;
		}
		report += 1;
		len -= 1;
	}
	uint32_t need_bits = (uint32_t)layout->bit_off +
	    (uint32_t)layout->report_count * (uint32_t)layout->bit_size;
	if (need_bits == 0 || (uint64_t)len * 8u < need_bits) {
		return;
	}

	uint16_t cur[USB_HID_CONSUMER_MAX_KEYS] = {0};
	unsigned cur_cnt = 0;
	if (layout->is_variable) {
		for (uint16_t k = 0; k < layout->report_count && cur_cnt < USB_HID_CONSUMER_MAX_KEYS; k++) {
			uint32_t v = usb_hid_extract_bits_u32(report, len,
			    (uint32_t)layout->bit_off + (uint32_t)k * layout->bit_size, layout->bit_size);
			if (v == 0) {
				continue;
			}
			uint16_t u = 0;
			if (layout->usage_count > 0) {
				u = layout->usages[k < layout->usage_count ? k : (layout->usage_count - 1u)];
			} else {
				uint32_t calc = (uint32_t)layout->usage_min + k;
				if (layout->usage_max >= layout->usage_min && calc > layout->usage_max) {
					calc = layout->usage_max;
				}
				u = (uint16_t)calc;
			}
			if (u != 0 && u != USB_HID_USAGE_AC_PAN && !usb_hid_consumer_in_list(cur, u)) {
				cur[cur_cnt++] = u;
			}
		}
	} else {
		for (uint16_t k = 0; k < layout->report_count && cur_cnt < USB_HID_CONSUMER_MAX_KEYS; k++) {
			uint32_t v = usb_hid_extract_bits_u32(report, len,
			    (uint32_t)layout->bit_off + (uint32_t)k * layout->bit_size, layout->bit_size);
			if (v == 0) {
				continue;
			}
			int64_t value = v;
			if (layout->logical_min < 0 && (v & (1u << (layout->bit_size - 1u))) != 0)
				value -= 1u << layout->bit_size;
			if (value < layout->logical_min || (layout->have_logical_max && value > layout->logical_max))
				continue;
			uint32_t index = (uint32_t)(value - layout->logical_min);
			uint16_t u;
			if (layout->have_range) {
				if (index > (uint32_t)layout->usage_max - layout->usage_min)
					continue;
				u = (uint16_t)(layout->usage_min + index);
			} else {
				if (index >= layout->usage_count)
					continue;
				u = layout->usages[index];
			}
			if (u != 0 && u != USB_HID_USAGE_AC_PAN && !usb_hid_consumer_in_list(cur, u)) {
				cur[cur_cnt++] = u;
			}
		}
	}

	for (unsigned i = 0; i < USB_HID_CONSUMER_MAX_KEYS; i++) {
		uint16_t old_u = state->keys[i];
		if (old_u != 0 && !usb_hid_consumer_in_list(cur, old_u)) {
			cb(ctx, USB_HID_PAGE_CONSUMER, old_u, false);
		}
	}
	for (unsigned i = 0; i < USB_HID_CONSUMER_MAX_KEYS; i++) {
		uint16_t new_u = cur[i];
		if (new_u != 0 && !usb_hid_consumer_in_list(state->keys, new_u)) {
			cb(ctx, USB_HID_PAGE_CONSUMER, new_u, true);
		}
	}
	memcpy(state->keys, cur, sizeof(state->keys));
}

static inline void
usb_hid_consumer_release_all(struct usb_hid_consumer_state *state, usb_hid_key_cb cb, void *ctx)
{
	if (state == NULL || cb == NULL) {
		return;
	}
	for (unsigned i = 0; i < USB_HID_CONSUMER_MAX_KEYS; i++) {
		if (state->keys[i] != 0) {
			cb(ctx, USB_HID_PAGE_CONSUMER, state->keys[i], false);
			state->keys[i] = 0;
		}
	}
}

static inline void
usb_hid_kbd_process_report(struct usb_hid_kbd_state *state, const uint8_t *report, size_t len,
    usb_hid_key_cb cb, void *ctx)
{
	usb_hid_kbd_process_report_id(state, report, len, 0u, cb, ctx);
}

static inline void
usb_hid_kbd_release_all(struct usb_hid_kbd_state *state, usb_hid_key_cb cb, void *ctx)
{
	if (state == NULL || cb == NULL) {
		return;
	}
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		if (state->keys[i] >= 0x04u) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, state->keys[i], false);
			state->keys[i] = 0;
		}
	}
	for (unsigned bit = 0; bit < 8u; bit++) {
		uint8_t mask = (uint8_t)(1u << bit);
		if ((state->modifiers & mask) != 0) {
			cb(ctx, USB_HID_PAGE_KEYBOARD, (uint16_t)(USB_HID_MOD_BASE_USAGE + bit), false);
		}
	}
	state->modifiers = 0;
}

#endif
