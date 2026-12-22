/*
 * Generalized xHCI host primitives, USB 2.0 Hub helpers, composite descriptor parsing,
 * string descriptor decoding, and HID mouse report parsing.
 * Pure C header — shared by drivers/board/usbhost.c and host unit tests.
 */
#ifndef HAKIOS_XHCI_USB_H
#define HAKIOS_XHCI_USB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dwc3_sm8150.h"
#include "xhci_hid.h"

/* Standard USB descriptor types / classes. */
#define USB_DESC_STRING         0x03u
#define USB_DESC_HUB            0x29u

#define USB_REQ_CLEAR_FEATURE   0x01u
#define USB_REQ_SET_FEATURE     0x03u
#define USB_REQ_SET_INTERFACE   0x0bu

#define USB_CLASS_MASS_STORAGE  0x08u
#define USB_CLASS_HUB           0x09u

#define USB_HID_PROTO_MOUSE     0x02u

#define USB_MSC_SUBCLASS_SCSI   0x06u
#define USB_MSC_PROTO_BOT       0x50u

/* USB 2.0 Hub class feature selectors (Chapter 11, Table 11-17). */
#define USB_HUB_FEAT_PORT_RESET       4u
#define USB_HUB_FEAT_PORT_POWER       8u
#define USB_HUB_FEAT_C_PORT_CONN      16u
#define USB_HUB_FEAT_C_PORT_ENABLE    17u
#define USB_HUB_FEAT_C_PORT_OC        19u
#define USB_HUB_FEAT_C_PORT_RESET     20u

/* USB 2.0 Hub wPortStatus bits (Table 11-21). */
#define USB_HUB_STAT_CONNECTION       (1u << 0)
#define USB_HUB_STAT_ENABLE           (1u << 1)
#define USB_HUB_STAT_OVER_CURRENT     (1u << 3)
#define USB_HUB_STAT_RESET            (1u << 4)
#define USB_HUB_STAT_POWER            (1u << 8)
#define USB_HUB_STAT_LOW_SPEED        (1u << 9)
#define USB_HUB_STAT_HIGH_SPEED       (1u << 10)

/* USB 2.0 Hub wPortChange bits (Table 11-22). */
#define USB_HUB_CHG_CONNECTION        (1u << 0)
#define USB_HUB_CHG_ENABLE            (1u << 1)
#define USB_HUB_CHG_OVER_CURRENT      (1u << 3)
#define USB_HUB_CHG_RESET             (1u << 4)

static inline bool
xhci_port_connected_unchanged(uint32_t portsc)
{
	return (portsc & (XHCI_PORTSC_CCS | XHCI_PORTSC_CSC | XHCI_PORTSC_OCA)) == XHCI_PORTSC_CCS;
}

static inline bool
xhci_root_port_debounced(uint32_t portsc, uint64_t now, uint64_t *stable_since)
{
	if (!xhci_port_connected_unchanged(portsc)) {
		*stable_since = 0;
		return false;
	}
	if (*stable_since == 0) {
		*stable_since = now;
		return false;
	}
	return now - *stable_since >= 100000u;
}

static inline bool
usb_hub_port_connected_unchanged(uint16_t status, uint16_t change)
{
	return (status & (USB_HUB_STAT_CONNECTION | USB_HUB_STAT_OVER_CURRENT)) ==
	    USB_HUB_STAT_CONNECTION && !(change & (USB_HUB_CHG_CONNECTION | USB_HUB_CHG_OVER_CURRENT));
}

struct xhci_dev_route {
	uint8_t root_port;    /* 1-based root hub port */
	uint8_t speed;        /* XHCI_SPEED_* */
	uint32_t route_str;   /* 20-bit xHCI Route String (0 for root devices) */
	uint8_t tt_hub_slot;  /* Parent HS hub slot ID for FS/LS behind HS hub (else 0) */
	uint8_t tt_port;      /* 1-based parent HS hub port for FS/LS behind HS hub (else 0) */
	bool is_hub;          /* true once identified as a USB Hub */
	uint8_t num_ports;    /* Hub bNbrPorts */
	uint8_t ttt;          /* Hub TT Think Time (0..3) */
	bool mtt;             /* Hub Multi-TT capable */
};

struct xhci_ep_cfg {
	uint8_t ep_addr;
	uint8_t ep_type;      /* XHCI_EP_TYPE_* */
	uint16_t max_packet_size;
	uint8_t max_burst;
	uint8_t bInterval;
	uint64_t ring_phys;
};

/* Append one tier (depth 0..4, 1-based hub port) into an xHCI 20-bit Route String. */
static inline uint32_t
xhci_route_append(uint32_t parent_route, uint8_t depth, uint8_t hub_port_1based)
{
	if (depth >= 5u) {
		return parent_route & 0xfffffu;
	}
	uint32_t nibble = hub_port_1based > 15u ? 15u : (uint32_t)hub_port_1based;
	return (parent_route & 0xfffffu) | (nibble << (depth * 4u));
}

static inline uint8_t
usb_hub_port_speed(uint16_t port_status)
{
	if ((port_status & USB_HUB_STAT_LOW_SPEED) != 0) {
		return XHCI_SPEED_LOW;
	}
	if ((port_status & USB_HUB_STAT_HIGH_SPEED) != 0) {
		return XHCI_SPEED_HIGH;
	}
	return XHCI_SPEED_FULL;
}

/*
 * Build an Input Context for ADDRESS_DEVICE supporting root devices AND devices behind USB hubs
 * (including Route String and HS-Hub Transaction Translator fields for FS/LS devices).
 */
static inline void
xhci_build_address_input_ctx_route(void *buf, bool csz, const struct xhci_dev_route *route,
    uint32_t ep0_mps, uint64_t ep0_ring_phys)
{
	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	memset(base, 0, 33u * stride);

	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * stride);
	uint32_t *ep0 = (uint32_t *)(void *)(base + 2u * stride);

	icc[1] = (1u << 0) | (1u << 1);

	slot[0] = (route->route_str & 0xfffffu) |
	    ((uint32_t)(route->speed & 0xfu) << 20) |
	    (1u << 27);
	slot[1] = ((uint32_t)route->root_port << 16);
	if (route->tt_hub_slot != 0 && route->tt_port != 0) {
		slot[2] = (uint32_t)route->tt_hub_slot | ((uint32_t)route->tt_port << 8);
		if (route->mtt) {
			slot[0] |= (1u << 25);
		}
	}

	ep0[1] = (3u << 1) | (XHCI_EP_TYPE_CONTROL << 3) | ((ep0_mps & 0xffffu) << 16);
	ep0[2] = (uint32_t)(ep0_ring_phys & 0xfffffff0ull) | 1u;
	ep0[3] = (uint32_t)(ep0_ring_phys >> 32);
	ep0[4] = 8u;
}

/*
 * Build an Input Context for CONFIGURE_ENDPOINT configuring 1..N endpoints (Bulk / Interrupt)
 * and updating Slot Context (Context Entries, Hub flag, NumPorts, TTT, MTT, TT routing).
 */
static inline uint8_t
xhci_iso_ep_interval(uint8_t speed, uint8_t bInterval)
{
	if (bInterval == 0u) {
		bInterval = 1u;
	}
	if (speed == XHCI_SPEED_HIGH || speed == XHCI_SPEED_SUPER) {
		if (bInterval > 16u) {
			bInterval = 16u;
		}
		return (uint8_t)(bInterval - 1u);
	}
	if (bInterval > 13u) {
		bInterval = 13u;
	}
	return (uint8_t)(bInterval + 2u);
}

static inline bool
xhci_build_configure_eps_ctx_dci(void *buf, bool csz, const struct xhci_dev_route *route,
    const struct xhci_ep_cfg *eps, size_t ep_count, uint8_t min_dci)
{
	if (buf == NULL || route == NULL || (ep_count > 0 && eps == NULL)) {
		return false;
	}
	size_t stride = csz ? 64u : 32u;
	uint8_t *base = (uint8_t *)buf;
	memset(base, 0, 33u * stride);

	uint32_t *icc = (uint32_t *)(void *)(base + 0u * stride);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * stride);

	uint32_t add_flags = (1u << 0);
	uint8_t max_dci = min_dci > 1u ? min_dci : 1u;
	if (max_dci > 31u) {
		max_dci = 31u;
	}

	for (size_t i = 0; i < ep_count; i++) {
		uint8_t dci = xhci_ep_dci(eps[i].ep_addr);
		if (dci < 2u || dci > 31u || eps[i].max_packet_size == 0) {
			return false;
		}
		if (dci > max_dci) {
			max_dci = dci;
		}
		add_flags |= (1u << dci);

		uint32_t *ep = (uint32_t *)(void *)(base + (size_t)(1u + dci) * stride);
		bool is_int = (eps[i].ep_type == XHCI_EP_TYPE_INT_IN ||
		    eps[i].ep_type == XHCI_EP_TYPE_INT_OUT);
		bool is_iso = (eps[i].ep_type == XHCI_EP_TYPE_ISOCH_IN ||
		    eps[i].ep_type == XHCI_EP_TYPE_ISOCH_OUT);
		uint8_t interval = is_iso ? xhci_iso_ep_interval(route->speed, eps[i].bInterval) :
		    (is_int ? xhci_int_ep_interval(route->speed, eps[i].bInterval) : 0u);
		uint32_t cerr = is_iso ? 0u : 3u;
		uint32_t max_burst = eps[i].max_burst;
		uint32_t avg_trb = (is_int || is_iso) ? (uint32_t)eps[i].max_packet_size : 3072u;
		uint32_t esit = (is_int || is_iso) ?
		    (uint32_t)eps[i].max_packet_size * (max_burst + 1u) : 0u;

		ep[0] = ((uint32_t)interval << 16);
		ep[1] = (cerr << 1) | ((uint32_t)(eps[i].ep_type & 0x7u) << 3) |
		    ((max_burst & 0xffu) << 8) |
		    ((uint32_t)eps[i].max_packet_size << 16);
		ep[2] = (uint32_t)(eps[i].ring_phys & 0xfffffff0ull) | 1u;
		ep[3] = (uint32_t)(eps[i].ring_phys >> 32);
		ep[4] = (avg_trb & 0xffffu) | ((esit & 0xffffu) << 16);
	}

	icc[1] = add_flags;

	uint32_t dw0 = (route->route_str & 0xfffffu) |
	    ((uint32_t)(route->speed & 0xfu) << 20) |
	    ((uint32_t)max_dci << 27);
	uint32_t dw1 = ((uint32_t)route->root_port << 16);
	uint32_t dw2 = 0u;

	if (route->tt_hub_slot != 0 && route->tt_port != 0) {
		dw2 |= (uint32_t)route->tt_hub_slot | ((uint32_t)route->tt_port << 8);
		if (!route->is_hub && route->mtt) {
			dw0 |= (1u << 25);
		}
	}
	if (route->is_hub) {
		dw0 |= (1u << 26); /* Hub bit */
		if (route->mtt) {
			dw0 |= (1u << 25); /* MTT bit */
		}
		dw1 |= ((uint32_t)route->num_ports << 24);
		if (route->speed == XHCI_SPEED_HIGH) {
			dw2 |= ((uint32_t)(route->ttt & 0x3u) << 16);
		}
	}

	slot[0] = dw0;
	slot[1] = dw1;
	slot[2] = dw2;
	return true;
}

enum xhci_ep_state {
	XHCI_EP_RUNNING = 1,
	XHCI_EP_HALTED = 2,
	XHCI_EP_STOPPED = 3,
	XHCI_EP_ERROR = 4,
};

static inline bool
xhci_quiesce_endpoint(uint8_t slot, uint8_t dci, enum xhci_ep_state state,
    const struct xhci_ring *ring, bool (*send)(struct xhci_trb, struct xhci_trb *))
{
	switch (state) {
	case XHCI_EP_RUNNING:
		if (!send(xhci_trb_stop_ep(slot, dci), NULL)) return false;
		break;
	case XHCI_EP_HALTED:
		if (!send(xhci_trb_reset_ep(slot, dci, false), NULL)) return false;
		break;
	case XHCI_EP_STOPPED:
	case XHCI_EP_ERROR:
		break;
	default:
		return false;
	}
	return send(xhci_trb_set_tr_deq(slot, dci, xhci_ring_enqueue_phys(ring), ring->cycle), NULL);
}

static inline bool
xhci_retry_bulk_td(uint8_t slot, uint8_t dci, uint64_t td, uint8_t cycle,
    bool (*send)(struct xhci_trb, struct xhci_trb *))
{
	return send(xhci_trb_reset_ep(slot, dci, true), NULL) &&
	    send(xhci_trb_set_tr_deq(slot, dci, td, cycle), NULL);
}

static inline bool
xhci_bulk_single_trb_fits(uint64_t addr, uint32_t len)
{
	return len != 0 && len <= 0x10000u - (uint32_t)(addr & 0xffffu);
}

static inline struct xhci_trb
xhci_trb_bulk(uint64_t addr, uint32_t len, bool dir_in)
{
	struct xhci_trb trb = xhci_trb_normal(addr, len, true);
	if (!dir_in) trb.control &= ~XHCI_TRB_ISP;
	return trb;
}

static inline bool
xhci_sync_event_matches(const struct xhci_trb *event, uint64_t last, uint64_t setup, uint64_t data)
{
	uint8_t cc = xhci_trb_comp_code(event);
	if ((event->control & XHCI_TRB_EVENT_DATA) ||
	    (cc >= XHCI_TRB_COMP_STOPPED && cc <= XHCI_TRB_COMP_STOPPED_SHORT_PACKET)) {
		return false;
	}
	return event->param != 0 &&
	    (event->param == last || event->param == setup || event->param == data);
}

static inline bool
xhci_bulk_result(uint8_t cc, uint32_t len, uint32_t residual, bool dir_in, uint32_t *actual)
{
	if (residual > len ||
	    (cc == XHCI_TRB_COMP_SUCCESS && residual != 0) ||
	    (cc != XHCI_TRB_COMP_SUCCESS && !(dir_in && cc == XHCI_TRB_COMP_SHORT_PACKET))) {
		return false;
	}
	*actual = len - residual;
	return true;
}

static inline bool
xhci_bulk_can_retry(uint32_t len, uint32_t residual, uint8_t tt_slot)
{
	return len != 0 && residual == len && tt_slot == 0;
}

static inline struct xhci_trb
xhci_trb_reset_device(uint8_t slot)
{
	return (struct xhci_trb){
		.control = (XHCI_TRB_TYPE_RESET_DEVICE << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline bool
xhci_build_drop_audio_ctx(void *buf, bool csz, const struct xhci_dev_route *route,
    uint8_t remaining, uint8_t out, uint8_t feedback, uint8_t in)
{
	if (out < 2 || out > 31 || feedback == 1 || feedback > 31 || in == 1 || in > 31 ||
	    !xhci_build_configure_eps_ctx_dci(buf, csz, route, NULL, 0, remaining))
		return false;
	uint32_t *icc = (uint32_t *)buf;
	icc[0] = (1u << out) | (feedback ? 1u << feedback : 0) | (in ? 1u << in : 0);
	return true;
}

static inline bool
xhci_build_configure_eps_ctx(void *buf, bool csz, const struct xhci_dev_route *route,
    const struct xhci_ep_cfg *eps, size_t ep_count)
{
	return xhci_build_configure_eps_ctx_dci(buf, csz, route, eps, ep_count, 1u);
}

static inline bool
xhci_build_reconfigure_eps_ctx(void *buf, bool csz, const struct xhci_dev_route *route,
    const struct xhci_ep_cfg *eps, size_t ep_count, uint8_t min_dci)
{
	if (!xhci_build_configure_eps_ctx_dci(buf, csz, route, eps, ep_count, min_dci)) {
		return false;
	}
	uint32_t *icc = (uint32_t *)buf;
	icc[0] = icc[1] & ~1u;
	return true;
}

/* Standard / Hub control Setup Stage TRBs. */
static inline struct xhci_trb
xhci_trb_clear_ep_halt(uint8_t ep_addr)
{
	return xhci_trb_setup_stage(0x02u, USB_REQ_CLEAR_FEATURE, 0u, ep_addr, 0u,
	    XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_set_interface(uint8_t iface, uint8_t alt)
{
	return xhci_trb_setup_stage(0x01u, USB_REQ_SET_INTERFACE, alt, iface, 0u,
	    XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_isoch(uint64_t data_phys, uint32_t length, bool ioc)
{
	return (struct xhci_trb){
		.param = data_phys,
		.status = length & 0x1ffffu,
		.control = (XHCI_TRB_TYPE_ISOCH << XHCI_TRB_TYPE_SHIFT) |
		    XHCI_TRB_SIA |
		    (ioc ? XHCI_TRB_IOC : 0u),
	};
}

static inline uint32_t
xhci_isoch_completed_tds(const struct xhci_ring *ring, uint32_t inflight, uint64_t event_ptr)
{
	if (ring == NULL || inflight == 0u || ring->count < 2u || inflight >= ring->count ||
	    event_ptr < ring->phys_base) {
		return 0u;
	}
	uint64_t offset = event_ptr - ring->phys_base;
	uint32_t slots = ring->count - 1u;
	if (offset % sizeof(struct xhci_trb) != 0u ||
	    offset / sizeof(struct xhci_trb) >= slots) {
		return 0u;
	}
	uint32_t oldest = (ring->index + slots - inflight) % slots;
	uint32_t event_index = (uint32_t)(offset / sizeof(struct xhci_trb));
	uint32_t completed = (event_index + slots - oldest) % slots + 1u;
	return completed <= inflight ? completed : 0u;
}

static inline struct xhci_trb
xhci_trb_hub_get_descriptor(uint16_t length)
{
	return xhci_trb_setup_stage(0xa0u, 0x06u, (uint16_t)(USB_DESC_HUB << 8), 0u, length,
	    XHCI_TRB_TRT_IN_DATA);
}

static inline struct xhci_trb
xhci_trb_hub_get_port_status(uint8_t port_1based)
{
	return xhci_trb_setup_stage(0xa3u, 0x00u, 0u, port_1based, 4u, XHCI_TRB_TRT_IN_DATA);
}

static inline struct xhci_trb
xhci_trb_hub_set_port_feature(uint8_t port_1based, uint16_t feature)
{
	return xhci_trb_setup_stage(0x23u, USB_REQ_SET_FEATURE, feature, port_1based, 0u,
	    XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_hub_clear_port_feature(uint8_t port_1based, uint16_t feature)
{
	return xhci_trb_setup_stage(0x23u, USB_REQ_CLEAR_FEATURE, feature, port_1based, 0u,
	    XHCI_TRB_TRT_NO_DATA);
}

/* Decode a UTF-16LE USB String Descriptor into a NUL-terminated printable ASCII string. */
static inline size_t
usb_decode_string_desc(const uint8_t *desc, size_t desc_len, char *out, size_t out_size)
{
	if (out == NULL || out_size == 0) {
		return 0;
	}
	out[0] = '\0';
	if (desc == NULL || desc_len < 2u || desc[1] != USB_DESC_STRING) {
		return 0;
	}
	size_t blen = desc[0];
	if (blen < 2u) {
		return 0;
	}
	if (blen > desc_len) {
		blen = desc_len;
	}
	size_t pos = 0;
	for (size_t off = 2u; off + 1u < blen && pos + 1u < out_size; off += 2u) {
		uint16_t ch = (uint16_t)desc[off] | ((uint16_t)desc[off + 1u] << 8);
		if (ch == 0) {
			break;
		}
		out[pos++] = (ch >= 0x20u && ch < 0x7fu) ? (char)ch : '?';
	}
	while (pos > 0 && out[pos - 1u] == ' ') {
		pos--;
	}
	out[pos] = '\0';
	return pos;
}

/* Parsed composite USB device endpoints across Hub, HID Keyboard, HID Mouse, and Mass Storage. */
struct usb_hid_mouse_endpoint {
	bool found;
	bool is_boot_mouse;
	uint8_t interface_num;
	uint8_t ep_addr;
	uint16_t max_packet_size;
	uint8_t interval;
};

struct usb_msc_endpoint {
	bool found;
	uint8_t interface_num;
	uint8_t bulk_in_ep;
	uint16_t bulk_in_mps;
	uint8_t bulk_out_ep;
	uint16_t bulk_out_mps;
};

struct usb_hub_endpoint {
	bool found;
	bool is_mtt;
	uint8_t interface_num;
	uint8_t int_in_ep;
	uint16_t max_packet_size;
	uint8_t interval;
};

struct usb_parsed_config {
	uint8_t config_value;
	uint8_t primary_class;
	bool has_hid;
	struct usb_hid_kbd_endpoint kbd;
	struct usb_hid_mouse_endpoint mouse;
	struct usb_msc_endpoint msc;
	struct usb_hub_endpoint hub;
};

static inline struct usb_parsed_config
usb_parse_config(const uint8_t *desc, size_t len)
{
	struct usb_parsed_config out = {0};
	if (desc == NULL || len < 9u || desc[1] != USB_DESC_CONFIGURATION) {
		return out;
	}
	uint16_t total_len = (uint16_t)desc[2] | ((uint16_t)desc[3] << 8);
	if (total_len < len) {
		len = total_len;
	}
	out.config_value = desc[5];

	uint8_t cur_iface = 0;
	uint8_t cur_alt = 0;
	uint8_t cur_cls = 0;
	uint8_t cur_sub = 0;
	uint8_t cur_proto = 0;
	bool have_iface = false;

	/* Track MSC candidate endpoints per interface so we only accept complete IN+OUT pairs. */
	uint8_t msc_in_ep = 0, msc_out_ep = 0;
	uint16_t msc_in_mps = 0, msc_out_mps = 0;

	size_t off = 0;
	while (off + 2u <= len) {
		uint8_t dlen = desc[off];
		uint8_t dtype = desc[off + 1u];
		if (dlen < 2u || off + dlen > len) {
			break;
		}
		if (dtype == USB_DESC_INTERFACE && dlen >= 9u) {
			cur_iface = desc[off + 2u];
			cur_alt = desc[off + 3u];
			cur_cls = desc[off + 5u];
			cur_sub = desc[off + 6u];
			cur_proto = desc[off + 7u];
			have_iface = (cur_alt == 0);
			if (have_iface && out.primary_class == 0 && cur_cls != 0) {
				out.primary_class = cur_cls;
			}
			if (have_iface && cur_cls == USB_CLASS_MASS_STORAGE) {
				msc_in_ep = msc_out_ep = 0;
				msc_in_mps = msc_out_mps = 0;
			}
		} else if (dtype == USB_DESC_ENDPOINT && dlen >= 7u && have_iface) {
			uint8_t ep_addr = desc[off + 2u];
			uint8_t attrs = desc[off + 3u];
			uint16_t mps = (uint16_t)desc[off + 4u] | ((uint16_t)desc[off + 5u] << 8);
			uint8_t interval = desc[off + 6u];
			uint8_t xfer = attrs & 0x03u;
			bool dir_in = (ep_addr & 0x80u) != 0;

			if (cur_cls == USB_CLASS_HID && dir_in && xfer == 0x03u && mps >= 1u) {
				out.has_hid = true;
				bool is_boot_kbd = (cur_sub == USB_HID_SUBCLASS_BOOT &&
				    cur_proto == USB_HID_PROTO_KEYBOARD);
				bool is_boot_mouse = (cur_sub == USB_HID_SUBCLASS_BOOT &&
				    cur_proto == USB_HID_PROTO_MOUSE);
				if (is_boot_mouse) {
					if (!out.mouse.found) {
						out.mouse.found = true;
						out.mouse.is_boot_mouse = true;
						out.mouse.interface_num = cur_iface;
						out.mouse.ep_addr = ep_addr;
						out.mouse.max_packet_size = mps;
						out.mouse.interval = interval;
					}
				} else if (is_boot_kbd && mps >= 8u && !out.kbd.found) {
					out.kbd.found = true;
					out.kbd.is_boot_kbd = true;
					out.kbd.config_value = out.config_value;
					out.kbd.interface_num = cur_iface;
					out.kbd.ep_addr = ep_addr;
					out.kbd.max_packet_size = mps;
					out.kbd.interval = interval;
				}
			} else if (cur_cls == USB_CLASS_MASS_STORAGE &&
			    cur_sub == USB_MSC_SUBCLASS_SCSI &&
			    cur_proto == USB_MSC_PROTO_BOT &&
			    xfer == 0x02u && mps >= 8u) {
				if (dir_in && msc_in_ep == 0) {
					msc_in_ep = ep_addr;
					msc_in_mps = mps;
				} else if (!dir_in && msc_out_ep == 0) {
					msc_out_ep = ep_addr;
					msc_out_mps = mps;
				}
				if (!out.msc.found && msc_in_ep != 0 && msc_out_ep != 0) {
					out.msc.found = true;
					out.msc.interface_num = cur_iface;
					out.msc.bulk_in_ep = msc_in_ep;
					out.msc.bulk_in_mps = msc_in_mps;
					out.msc.bulk_out_ep = msc_out_ep;
					out.msc.bulk_out_mps = msc_out_mps;
				}
			} else if (cur_cls == USB_CLASS_HUB && dir_in && xfer == 0x03u && mps >= 1u) {
				if (!out.hub.found) {
					out.hub.found = true;
					out.hub.is_mtt = (cur_proto == 2u);
					out.hub.interface_num = cur_iface;
					out.hub.int_in_ep = ep_addr;
					out.hub.max_packet_size = mps;
					out.hub.interval = interval;
				}
			}
		}
		off += dlen;
	}
	return out;
}

/* HID Mouse report layout discovered from a HID Report Descriptor. */
struct usb_hid_mouse_layout {
	bool found;
	uint8_t report_id;  /* 0 if no Report ID prefix */
	bool xy_16bit;      /* true if X/Y are 16-bit signed LE instead of 8-bit signed */
	bool has_wheel;
	bool has_pan;
	uint16_t btn_bit_off;
	uint8_t btn_count;
	uint16_t x_bit_off;
	uint8_t x_bit_size;
	bool x_signed;
	uint16_t y_bit_off;
	uint8_t y_bit_size;
	bool y_signed;
	uint16_t wheel_bit_off;
	uint8_t wheel_bit_size;
	bool wheel_signed;
	uint16_t pan_bit_off;
	uint8_t pan_bit_size;
	bool pan_signed;
};

struct usb_hid_mouse_event {
	bool valid;
	uint8_t buttons;    /* Bit 0=Left, 1=Right, 2=Middle, 3=Back, 4=Forward */
	int16_t dx;
	int16_t dy;
	int16_t wheel;
	int16_t pan;
};

/*
 * Scan a HID Report Descriptor for a Generic Desktop (0x01) / Mouse (0x02) Application
 * Collection and extract its Report ID and exact bit offsets/sizes for buttons, X, Y, wheel, and pan.
 */
static inline struct usb_hid_mouse_layout
usb_hid_find_mouse_layout(const uint8_t *rdesc, size_t len)
{
	struct usb_hid_mouse_layout layout = {0};
	if (rdesc == NULL || len == 0) {
		return layout;
	}

	struct {
		uint32_t usage_page;
		int32_t logical_min;
		uint32_t report_size;
		uint32_t report_count;
		uint8_t report_id;
	} g = {0}, gstack[4];
	unsigned gsp = 0;

	uint32_t usages[16];
	size_t usage_cnt = 0;
	uint32_t usage_min = 0, usage_max = 0;
	bool have_range = false;
	unsigned depth = 0;
	bool in_mouse_app = false;
	bool have_id = false;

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
			off += 2u + rdesc[off];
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
			switch (itag) {
			case 0u:
				if (usage_cnt < 16u) {
					usages[usage_cnt++] = u;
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
				uint32_t field_bits = g.report_size * g.report_count;
				bool is_const = (val & 0x01u) != 0u;
				bool is_var = (val & 0x02u) != 0u;
				bool is_signed = g.logical_min < 0;

				if (in_mouse_app && !is_const && is_var && field_bits > 0u) {
					if (!have_id && (g.usage_page == 0x09u || g.usage_page == 0x01u || g.usage_page == USB_HID_PAGE_CONSUMER)) {
						layout.report_id = g.report_id;
						have_id = true;
					}
					if (have_id && layout.report_id == g.report_id) {
						if (g.usage_page == 0x09u && g.report_size == 1u && layout.btn_count == 0) {
							layout.btn_bit_off = bit_start;
							layout.btn_count = g.report_count > 8u ? 8u : (uint8_t)g.report_count;
							layout.found = true;
						} else if (g.usage_page == 0x01u || g.usage_page == USB_HID_PAGE_CONSUMER) {
							for (uint32_t k = 0; k < g.report_count; k++) {
								uint32_t u = 0;
								if (usage_cnt > 0) {
									u = usages[k < usage_cnt ? k : (usage_cnt - 1u)];
								} else if (have_range) {
									u = (usage_min + k <= usage_max) ? (usage_min + k) : usage_max;
								}
								uint16_t boff = (uint16_t)(bit_start + k * g.report_size);
								if (g.usage_page == 0x01u && u == 0x30u && layout.x_bit_size == 0 && g.report_size <= 16u) {
									layout.x_bit_off = boff;
									layout.x_bit_size = (uint8_t)g.report_size;
									layout.x_signed = is_signed;
									if (g.report_size == 16u) {
										layout.xy_16bit = true;
									}
									layout.found = true;
								} else if (g.usage_page == 0x01u && u == 0x31u && layout.y_bit_size == 0 && g.report_size <= 16u) {
									layout.y_bit_off = boff;
									layout.y_bit_size = (uint8_t)g.report_size;
									layout.y_signed = is_signed;
									if (g.report_size == 16u) {
										layout.xy_16bit = true;
									}
									layout.found = true;
								} else if (g.usage_page == 0x01u && u == 0x38u && !layout.has_wheel && g.report_size <= 16u) {
									layout.has_wheel = true;
									layout.wheel_bit_off = boff;
									layout.wheel_bit_size = (uint8_t)g.report_size;
									layout.wheel_signed = is_signed;
								} else if (g.usage_page == USB_HID_PAGE_CONSUMER && u == USB_HID_USAGE_AC_PAN &&
								    !layout.has_pan && g.report_size <= 16u) {
									layout.has_pan = true;
									layout.pan_bit_off = boff;
									layout.pan_bit_size = (uint8_t)g.report_size;
									layout.pan_signed = is_signed;
								}
							}
						}
					}
				}
				if (idx < in_cnt && in_bits[idx].bits + field_bits <= 0xffffu) {
					in_bits[idx].bits = (uint16_t)(in_bits[idx].bits + field_bits);
				}
			} else if (itag == 0xau) {
				if (depth == 0 && val == 1u && g.usage_page == 0x01u &&
				    usage_cnt > 0 && (usages[0] == 0x02u || usages[0] == 0x01u)) {
					in_mouse_app = true;
				}
				depth++;
			} else if (itag == 0xcu) {
				if (depth > 0) {
					depth--;
				}
				if (depth == 0) {
					in_mouse_app = false;
				}
			}
			usage_cnt = 0;
			usage_min = 0;
			usage_max = 0;
			have_range = false;
		}
	}
	return layout;
}

/* Parse a Boot Mouse (3/4 byte) or Report Mouse (8-bit or 16-bit X/Y) packet. */
static inline struct usb_hid_mouse_event
usb_hid_mouse_parse_report(const uint8_t *report, size_t len, uint8_t expected_report_id,
    bool xy_16bit)
{
	struct usb_hid_mouse_event ev = {0};
	if (report == NULL || len < 3u) {
		return ev;
	}
	if (expected_report_id != 0) {
		if (report[0] != expected_report_id) {
			return ev;
		}
		report += 1;
		len -= 1;
	}
	if (xy_16bit) {
		if (len < 5u) {
			return ev;
		}
		ev.buttons = report[0];
		ev.dx = (int16_t)((uint16_t)report[1] | ((uint16_t)report[2] << 8));
		ev.dy = (int16_t)((uint16_t)report[3] | ((uint16_t)report[4] << 8));
		if (len >= 6u) {
			ev.wheel = (int8_t)report[5];
		}
		ev.valid = true;
		return ev;
	}
	if (len < 3u) {
		return ev;
	}
	ev.buttons = report[0];
	ev.dx = (int8_t)report[1];
	ev.dy = (int8_t)report[2];
	if (len >= 4u) {
		ev.wheel = (int8_t)report[3];
	}
	ev.valid = true;
	return ev;
}

static inline struct usb_hid_mouse_event
usb_hid_mouse_parse_report_layout(const struct usb_hid_mouse_layout *layout,
    const uint8_t *report, size_t len)
{
	struct usb_hid_mouse_event ev = {0};
	if (report == NULL || len == 0) {
		return ev;
	}
	if (layout == NULL || !layout->found) {
		return usb_hid_mouse_parse_report(report, len,
		    layout != NULL ? layout->report_id : 0u,
		    layout != NULL ? layout->xy_16bit : false);
	}
	if (layout->report_id != 0) {
		if (report[0] != layout->report_id) {
			return ev;
		}
		report += 1;
		len -= 1;
	}
	uint32_t need_bits = 0;
	if (layout->btn_count > 0) {
		uint32_t end = (uint32_t)layout->btn_bit_off + layout->btn_count;
		if (end > need_bits) need_bits = end;
	}
	if (layout->x_bit_size > 0) {
		uint32_t end = (uint32_t)layout->x_bit_off + layout->x_bit_size;
		if (end > need_bits) need_bits = end;
	}
	if (layout->y_bit_size > 0) {
		uint32_t end = (uint32_t)layout->y_bit_off + layout->y_bit_size;
		if (end > need_bits) need_bits = end;
	}
	if (need_bits == 0 || (uint64_t)len * 8u < need_bits) {
		return ev;
	}
	if (layout->btn_count > 0) {
		ev.buttons = (uint8_t)usb_hid_extract_bits_u32(report, len,
		    layout->btn_bit_off, layout->btn_count);
	}
	if (layout->x_bit_size > 0) {
		int32_t v = layout->x_signed ?
		    usb_hid_extract_bits_s32(report, len, layout->x_bit_off, layout->x_bit_size) :
		    (int32_t)usb_hid_extract_bits_u32(report, len, layout->x_bit_off, layout->x_bit_size);
		ev.dx = (int16_t)v;
	}
	if (layout->y_bit_size > 0) {
		int32_t v = layout->y_signed ?
		    usb_hid_extract_bits_s32(report, len, layout->y_bit_off, layout->y_bit_size) :
		    (int32_t)usb_hid_extract_bits_u32(report, len, layout->y_bit_off, layout->y_bit_size);
		ev.dy = (int16_t)v;
	}
	if (layout->has_wheel && (uint64_t)layout->wheel_bit_off + layout->wheel_bit_size <= (uint64_t)len * 8u) {
		int32_t v = layout->wheel_signed ?
		    usb_hid_extract_bits_s32(report, len, layout->wheel_bit_off, layout->wheel_bit_size) :
		    (int32_t)usb_hid_extract_bits_u32(report, len, layout->wheel_bit_off, layout->wheel_bit_size);
		ev.wheel = (int16_t)v;
	}
	if (layout->has_pan && (uint64_t)layout->pan_bit_off + layout->pan_bit_size <= (uint64_t)len * 8u) {
		int32_t v = layout->pan_signed ?
		    usb_hid_extract_bits_s32(report, len, layout->pan_bit_off, layout->pan_bit_size) :
		    (int32_t)usb_hid_extract_bits_u32(report, len, layout->pan_bit_off, layout->pan_bit_size);
		ev.pan = (int16_t)v;
	}
	ev.valid = true;
	return ev;
}

#endif /* HAKIOS_XHCI_USB_H */
