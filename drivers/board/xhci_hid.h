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
#define USB_HID_REQ_SET_IDLE      0x0au
#define USB_HID_REQ_SET_PROTOCOL  0x0bu

#define USB_CLASS_HID           0x03u
#define USB_HID_SUBCLASS_BOOT   0x01u
#define USB_HID_PROTO_KEYBOARD  0x01u

/* HID Usage Pages. */
#define USB_HID_PAGE_KEYBOARD   0x07u
#define USB_HID_PAGE_CONSUMER   0x0cu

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
};

struct usb_hid_iface {
	uint8_t interface_num;
	uint16_t report_desc_len;
};

struct usb_hid_kbd_state {
	uint8_t modifiers;
	uint8_t keys[USB_HID_MAX_KEYS];
};

typedef void (*usb_hid_key_cb)(void *ctx, uint16_t usage_page, uint16_t usage, bool down);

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
		} else if (dtype == USB_DESC_ENDPOINT && dlen >= 7u && in_hid_iface) {
			uint8_t ep_addr = desc[off + 2u];
			uint8_t attrs = desc[off + 3u];
			uint16_t mps = (uint16_t)desc[off + 4u] | ((uint16_t)desc[off + 5u] << 8);
			uint8_t interval = desc[off + 6u];
			bool is_int_in = ((ep_addr & 0x80u) != 0) && ((attrs & 0x03u) == 0x03u);
			if (is_int_in && mps >= 8u) {
				if (!best.found || (cur_is_boot_kbd && !best.is_boot_kbd)) {
					best.found = true;
					best.is_boot_kbd = cur_is_boot_kbd;
					best.config_value = cfg_val;
					best.interface_num = cur_iface;
					best.ep_addr = ep_addr;
					best.max_packet_size = mps;
					best.interval = interval;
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
			in_hid_iface = (cls == USB_CLASS_HID && alt_setting == 0);
			if (in_hid_iface && count < max_out) {
				out[count].interface_num = iface_num;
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
		}
		off += dlen;
	}
	return count;
}

/*
 * Scan a HID Report Descriptor for a Generic Desktop (0x01) / Keyboard (0x06) Application
 * Collection and return its Report ID (item 0x85), or 0 if no Report ID is used.
 */
static inline uint8_t
usb_hid_find_kbd_report_id(const uint8_t *rdesc, size_t len)
{
	if (rdesc == NULL || len == 0) {
		return 0;
	}
	uint32_t usage_page = 0;
	uint32_t usage = 0;
	unsigned depth = 0;
	bool in_kbd_app = false;

	size_t off = 0;
	while (off < len) {
		uint8_t hdr = rdesc[off++];
		if (hdr == 0xfeu) {
			/* Long item: skip bDataSize + bLongItemTag + payload. */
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
			/* Global item */
			if (itag == 0u) {
				usage_page = val;
			} else if (itag == 8u && in_kbd_app && val > 0 && val <= 0xffu) {
				return (uint8_t)val;
			}
		} else if (itype == 2u) {
			/* Local item */
			if (itag == 0u) {
				usage = val;
			}
		} else if (itype == 0u) {
			/* Main item */
			if (itag == 0xau) {
				/* Collection */
				if (depth == 0 && val == 1u) {
					in_kbd_app = (usage_page == 0x01u && usage == 0x06u);
				}
				depth++;
			} else if (itag == 0xcu) {
				/* End Collection */
				if (depth > 0) {
					depth--;
				}
				if (depth == 0) {
					in_kbd_app = false;
				}
			}
			/* Local items reset after every Main item. */
			usage = 0;
		}
	}
	return 0;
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
	} else if (len >= 9u && (report[0] == 0x01u || report[0] == 0x05u) && report[2] == 0x00u) {
		/* Auto-strip common Keyboard Report IDs (0x01 / 0x05) when no report desc ID was parsed. */
		report += 1;
	}
	uint8_t mods = report[0];
	const uint8_t *keys = &report[2];

	/* Check for phantom / rollover error (0x01 in all 6 slots): ignore report. */
	bool rollover = true;
	for (unsigned i = 0; i < USB_HID_MAX_KEYS; i++) {
		if (keys[i] != USB_HID_KEY_ROLLOVER) {
			rollover = false;
			break;
		}
	}
	if (rollover) {
		return;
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
