/*
 * Host unit tests for Xiaomi Pad 5 (nabu) keyboard driver primitives:
 *   - SM8150 GCC_USB30_SEC clock/GDSC bringup
 *   - SNPS Femto V2 HS USB2 PHY init
 *   - xHCI Input Context (Address Device & Configure Interrupt IN EP)
 *   - USB HID Configuration Descriptor parser
 *   - USB HID Boot Keyboard report diffing & disconnect release
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/dwc3_sm8150.h"
#include "../drivers/board/xhci_hid.h"
#include "../drivers/board/xiaomi_kb_pogo.h"
#include "../include/board/input.h"

struct mock_gcc {
	uint32_t gdscr;
	uint32_t cbcr[8];
	unsigned gdsc_polls;
	bool fail_gdsc;
};

static uint32_t
mock_gcc_slot(uint32_t off)
{
	switch (off) {
	case GCC_CFG_NOC_USB3_SEC_AXI_CBCR: return 0;
	case GCC_AGGRE_USB3_SEC_AXI_CBCR:   return 1;
	case GCC_USB30_SEC_MASTER_CBCR:     return 2;
	case GCC_USB30_SEC_SLEEP_CBCR:      return 3;
	case GCC_USB30_SEC_MOCK_UTMI_CBCR:  return 4;
	case GCC_USB3_SEC_PHY_AUX_CBCR:     return 5;
	case GCC_USB3_SEC_PHY_COM_AUX_CBCR: return 6;
	default:                            return 7;
	}
}

static uint32_t
mock_gcc_read32(void *ctx, uint32_t off)
{
	struct mock_gcc *g = (struct mock_gcc *)ctx;
	if (off == GCC_USB30_SEC_GDSCR) {
		if (!g->fail_gdsc && (g->gdscr & GCC_GDSCR_SW_COLLAPSE) == 0) {
			if (++g->gdsc_polls >= 2u) {
				g->gdscr |= GCC_GDSCR_PWR_ON;
			}
		}
		return g->gdscr;
	}
	return g->cbcr[mock_gcc_slot(off)];
}

static void
mock_gcc_write32(void *ctx, uint32_t off, uint32_t val)
{
	struct mock_gcc *g = (struct mock_gcc *)ctx;
	if (off == GCC_USB30_SEC_GDSCR) {
		g->gdscr = val;
		return;
	}
	uint32_t idx = mock_gcc_slot(off);
	if ((val & GCC_CBCR_CLK_ENABLE) != 0) {
		val &= ~GCC_CBCR_CLK_OFF;
	}
	g->cbcr[idx] = val;
}

static void
test_gcc_usb30_sec(void)
{
	struct mock_gcc g = { .gdscr = GCC_GDSCR_SW_COLLAPSE };
	for (unsigned i = 0; i < 8; i++) {
		g.cbcr[i] = GCC_CBCR_CLK_OFF;
	}
	struct dwc3_mmio io = { .read32 = mock_gcc_read32, .write32 = mock_gcc_write32, .ctx = &g };

	assert(!gcc_usb30_sec_powered(&io, NULL, NULL));
	assert(gcc_usb30_sec_enable(&io, 16u));

	uint32_t gdscr = 0, master = 0;
	assert(gcc_usb30_sec_powered(&io, &gdscr, &master));
	assert((gdscr & GCC_GDSCR_PWR_ON) != 0);
	assert((master & GCC_CBCR_CLK_OFF) == 0);
	for (unsigned i = 0; i < 7; i++) {
		assert((g.cbcr[i] & GCC_CBCR_CLK_ENABLE) != 0);
		assert((g.cbcr[i] & GCC_CBCR_CLK_OFF) == 0);
	}

	/* Verify timeout failure when GDSC refuses to power on. */
	struct mock_gcc bad = { .gdscr = GCC_GDSCR_SW_COLLAPSE, .fail_gdsc = true };
	struct dwc3_mmio bad_io = { .read32 = mock_gcc_read32, .write32 = mock_gcc_write32, .ctx = &bad };
	assert(!gcc_usb30_sec_enable(&bad_io, 4u));
}

struct mock_phy {
	uint32_t regs[0x100 / 4];
	bool saw_por_high;
	bool saw_por_low_after_high;
};

static uint32_t
mock_phy_read32(void *ctx, uint32_t off)
{
	struct mock_phy *p = (struct mock_phy *)ctx;
	assert(off < 0x100u && (off & 3u) == 0);
	return p->regs[off / 4u];
}

static void
mock_phy_write32(void *ctx, uint32_t off, uint32_t val)
{
	struct mock_phy *p = (struct mock_phy *)ctx;
	assert(off < 0x100u && (off & 3u) == 0);
	if (off == SNPS_HSPHY_UTMI_CTRL5) {
		if ((val & SNPS_HSPHY_POR) != 0) {
			p->saw_por_high = true;
		} else if (p->saw_por_high) {
			p->saw_por_low_after_high = true;
		}
	}
	p->regs[off / 4u] = val;
}

static void
test_snps_hsphy(void)
{
	struct mock_phy p = {0};
	p.regs[SNPS_HSPHY_CTRL_COMMON0 / 4u] = SNPS_HSPHY_SIDDQ;
	struct dwc3_mmio io = { .read32 = mock_phy_read32, .write32 = mock_phy_write32, .ctx = &p };

	assert(snps_femto_hsphy_init(&io));
	assert(p.saw_por_high);
	assert(p.saw_por_low_after_high);
	assert((p.regs[SNPS_HSPHY_CTRL_COMMON0 / 4u] & SNPS_HSPHY_SIDDQ) == 0);
	assert((p.regs[SNPS_HSPHY_CTRL_COMMON0 / 4u] & SNPS_HSPHY_FSEL_MASK) == SNPS_HSPHY_FSEL_19P2MHZ);
	assert((p.regs[SNPS_HSPHY_CTRL_COMMON0 / 4u] & SNPS_HSPHY_RETENABLEN) != 0);
	assert((p.regs[SNPS_HSPHY_REFCLK_CTRL / 4u] & SNPS_HSPHY_REFCLK_MASK) == SNPS_HSPHY_CLKCORE);
	assert(p.regs[SNPS_HSPHY_CFG0 / 4u] == 0);
}

static void
test_xhci_contexts(void)
{
	assert(xhci_ep_dci(0x81u) == 3u);
	assert(xhci_ep_dci(0x01u) == 2u);
	assert(xhci_ep_dci(0x82u) == 5u);
	assert(xhci_int_ep_interval(XHCI_SPEED_FULL, 8u) == 6u);
	assert(xhci_int_ep_interval(XHCI_SPEED_HIGH, 4u) == 3u);

	uint8_t ctx64[33u * 64u];
	xhci_build_address_input_ctx(ctx64, true, 1u, XHCI_SPEED_FULL, 8u, 0x80104000ull);
	const uint32_t *icc = (const uint32_t *)(const void *)(ctx64 + 0);
	const uint32_t *slot = (const uint32_t *)(const void *)(ctx64 + 64u);
	const uint32_t *ep0 = (const uint32_t *)(const void *)(ctx64 + 128u);
	assert(icc[1] == 0x3u);
	assert(((slot[0] >> 20) & 0xfu) == XHCI_SPEED_FULL);
	assert(((slot[1] >> 16) & 0xffu) == 1u);
	assert(((ep0[1] >> 3) & 0x7u) == XHCI_EP_TYPE_CONTROL);
	assert((ep0[1] >> 16) == 8u);
	assert(ep0[2] == (0x80104000u | 1u));

	assert(xhci_build_configure_int_in_ctx(ctx64, true, 1u, XHCI_SPEED_FULL,
	    0x81u, 8u, 10u, 0x80104400ull));
	const uint32_t *ep1_in = (const uint32_t *)(const void *)(ctx64 + 4u * 64u);
	assert(icc[1] == ((1u << 0) | (1u << 3)));
	assert(((slot[0] >> 27) & 0x1fu) == 3u);
	assert(((ep1_in[1] >> 3) & 0x7u) == XHCI_EP_TYPE_INT_IN);
	assert((ep1_in[1] >> 16) == 8u);
	assert(ep1_in[2] == (0x80104400u | 1u));

	/* Verify EVALUATE_CONTEXT EP0 MPS update. */
	xhci_build_eval_ep0_mps_ctx(ctx64, true, 8u);
	assert(icc[1] == (1u << 1));
	assert((ep0[1] >> 16) == 8u);
	struct xhci_trb eval_trb = xhci_trb_evaluate_ctx(0x80102000ull, 1u);
	assert(xhci_trb_type(&eval_trb) == XHCI_TRB_TYPE_EVALUATE_CTX);
	assert(xhci_trb_slot_id(&eval_trb) == 1u);

	/* Regression: PORTSC neutral mask must strip PED (RW1CS), PR, W1C bits while preserving PP. */
	uint32_t post_reset_portsc = XHCI_PORTSC_CCS | XHCI_PORTSC_PED | XHCI_PORTSC_PP |
	    XHCI_PORTSC_CSC | XHCI_PORTSC_PRC | (XHCI_SPEED_FULL << XHCI_PORTSC_SPEED_SHIFT);
	uint32_t clear_write = xhci_portsc_neutral(post_reset_portsc) | XHCI_PORTSC_CSC | XHCI_PORTSC_PRC;
	assert((clear_write & XHCI_PORTSC_PED) == 0);
	assert((clear_write & XHCI_PORTSC_PR) == 0);
	assert((clear_write & XHCI_PORTSC_PP) != 0);
	assert((clear_write & XHCI_PORTSC_CSC) != 0);
	assert((clear_write & XHCI_PORTSC_PRC) != 0);
}

static void
test_usb_hid_config_parser(void)
{
	/* Composite device: Interface 0 = generic HID (vendor), Interface 1 = Boot Keyboard. */
	static const uint8_t cfg[] = {
		/* Configuration Descriptor (9 bytes, wTotalLength = 59) */
		9, USB_DESC_CONFIGURATION, 59, 0, 2, 1, 0, 0xa0, 50,
		/* Interface 0: Generic HID (SubClass=0, Proto=0) */
		9, USB_DESC_INTERFACE, 0, 0, 1, USB_CLASS_HID, 0, 0, 0,
		/* HID Descriptor */
		9, USB_DESC_HID, 0x11, 0x01, 0, 1, 0x22, 32, 0,
		/* Endpoint 0x82 Interrupt IN, MPS=64, interval=10 */
		7, USB_DESC_ENDPOINT, 0x82, 0x03, 64, 0, 10,
		/* Interface 1: Boot Keyboard (SubClass=1, Proto=1) */
		9, USB_DESC_INTERFACE, 1, 0, 1, USB_CLASS_HID, USB_HID_SUBCLASS_BOOT, USB_HID_PROTO_KEYBOARD, 0,
		/* HID Descriptor */
		9, USB_DESC_HID, 0x11, 0x01, 0, 1, 0x22, 63, 0,
		/* Endpoint 0x81 Interrupt IN, MPS=8, interval=8 */
		7, USB_DESC_ENDPOINT, 0x81, 0x03, 8, 0, 8,
	};
	struct usb_hid_kbd_endpoint ep = usb_parse_hid_keyboard_config(cfg, sizeof(cfg));
	assert(ep.found);
	assert(ep.is_boot_kbd);
	assert(ep.config_value == 1u);
	assert(ep.interface_num == 1u);
	assert(ep.ep_addr == 0x81u);
	assert(ep.max_packet_size == 8u);
	assert(ep.interval == 8u);

	/* Exact 116-byte Configuration Descriptor from Xiaomi Pad 5 (nabu) 3206:3ffc MCU. */
	static const uint8_t nabu_cfg[] = {
		0x09, 0x02, 0x74, 0x00, 0x04, 0x01, 0x00, 0xa0, 0x08,
		0x09, 0x04, 0x00, 0x00, 0x01, 0x03, 0x01, 0x01, 0x00,
		0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x75, 0x00,
		0x07, 0x05, 0x82, 0x03, 0x10, 0x00, 0x02,
		0x09, 0x04, 0x01, 0x00, 0x01, 0x03, 0x01, 0x02, 0x00,
		0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x04, 0x01,
		0x07, 0x05, 0x83, 0x03, 0x20, 0x00, 0x03,
		0x09, 0x04, 0x02, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00,
		0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x4c, 0x00,
		0x07, 0x05, 0x84, 0x03, 0x40, 0x00, 0x01,
		0x07, 0x05, 0x04, 0x03, 0x40, 0x00, 0x01,
		0x09, 0x04, 0x03, 0x00, 0x01, 0x03, 0x00, 0x00, 0x00,
		0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x19, 0x00,
		0x07, 0x05, 0x85, 0x03, 0x40, 0x00, 0x02,
	};
	struct usb_hid_kbd_endpoint nep = usb_parse_hid_keyboard_config(nabu_cfg, sizeof(nabu_cfg));
	assert(nep.found && nep.is_boot_kbd && nep.interface_num == 0u &&
	    nep.ep_addr == 0x82u && nep.max_packet_size == 16u && nep.interval == 2u);

	struct usb_hid_iface ifaces[8];
	size_t n = usb_parse_hid_interfaces(nabu_cfg, sizeof(nabu_cfg), ifaces, 8u);
	assert(n == 4u);
	assert(ifaces[0].interface_num == 0u && ifaces[0].report_desc_len == 117u);
	assert(ifaces[1].interface_num == 1u && ifaces[1].report_desc_len == 260u);
	assert(ifaces[2].interface_num == 2u && ifaces[2].report_desc_len == 76u);
	assert(ifaces[3].interface_num == 3u && ifaces[3].report_desc_len == 25u);

	/* Verify GET_DESCRIPTOR(HID_REPORT) Setup TRB uses bmRequestType=0x81 (Interface). */
	struct xhci_trb rtrb = xhci_trb_hid_get_report_desc(1u, 260u);
	assert((rtrb.param & 0xffu) == 0x81u);
	assert(((rtrb.param >> 8) & 0xffu) == 0x06u);
	assert(((rtrb.param >> 16) & 0xffffu) == 0x2200u);
	assert(((rtrb.param >> 32) & 0xffffu) == 1u);
	assert(((rtrb.param >> 48) & 0xffffu) == 260u);

	/* Exact 117-byte Interface 0 HID Report Descriptor from 3206:3ffc (Kbd ID=0x05, Mouse ID=0x02). */
	static const uint8_t nabu_rdesc0[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x05, 0x05, 0x07, 0x19, 0xe0,
		0x29, 0xe7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
		0x81, 0x03, 0x95, 0x05, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
		0x95, 0x01, 0x75, 0x03, 0x91, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00,
		0x26, 0xa4, 0x00, 0x05, 0x07, 0x19, 0x00, 0x2a, 0xa4, 0x00, 0x81, 0x00,
		0xc0, 0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x02, 0x09, 0x01, 0xa1,
		0x00, 0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95,
		0x05, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01, 0x05,
		0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x16, 0x00, 0x80, 0x26, 0xff,
		0x7f, 0x75, 0x10, 0x95, 0x03, 0x81, 0x06, 0xc0, 0xc0,
	};
	assert(usb_hid_find_kbd_report_id(nabu_rdesc0, sizeof(nabu_rdesc0)) == 0x05u);
	static const uint8_t std_kbd_rdesc[] = { 0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0xc0 };
	assert(usb_hid_find_kbd_report_id(std_kbd_rdesc, sizeof(std_kbd_rdesc)) == 0u);
}

struct key_event {
	uint16_t page;
	uint16_t usage;
	bool down;
};

struct key_log {
	struct key_event events[32];
	size_t count;
};

static void
record_key(void *ctx, uint16_t page, uint16_t usage, bool down)
{
	struct key_log *log = (struct key_log *)ctx;
	assert(log->count < 32u);
	log->events[log->count++] = (struct key_event){ .page = page, .usage = usage, .down = down };
}

static void
test_hid_report_diffing(void)
{
	struct usb_hid_kbd_state st = {0};
	struct key_log log = {0};

	/* 1. Press Left Shift (bit 1 -> 0xE1) + 'a' (0x04). */
	const uint8_t r1[8] = { 0x02, 0x00, 0x04, 0, 0, 0, 0, 0 };
	usb_hid_kbd_process_report(&st, r1, sizeof(r1), record_key, &log);
	assert(log.count == 2u);
	assert(log.events[0].page == 0x07 && log.events[0].usage == 0xe1 && log.events[0].down);
	assert(log.events[1].page == 0x07 && log.events[1].usage == 0x04 && log.events[1].down);

	/* 2. Phantom rollover error (all 0x01) must be ignored without releasing keys. */
	const uint8_t rollover[8] = { 0x02, 0x00, 1, 1, 1, 1, 1, 1 };
	usb_hid_kbd_process_report(&st, rollover, sizeof(rollover), record_key, &log);
	assert(log.count == 2u);

	/* 3. Release 'a', keep Left Shift, press 'b' (0x05). */
	const uint8_t r2[8] = { 0x02, 0x00, 0x05, 0, 0, 0, 0, 0 };
	usb_hid_kbd_process_report(&st, r2, sizeof(r2), record_key, &log);
	assert(log.count == 4u);
	assert(log.events[2].usage == 0x04 && !log.events[2].down);
	assert(log.events[3].usage == 0x05 && log.events[3].down);

	/* 4. 9-byte Report-ID-prefixed report releasing 'b' and pressing 'c' (0x06). */
	const uint8_t r3[9] = { 0x01, 0x02, 0x00, 0x06, 0, 0, 0, 0, 0 };
	usb_hid_kbd_process_report(&st, r3, sizeof(r3), record_key, &log);
	assert(log.count == 6u);
	assert(log.events[4].usage == 0x05 && !log.events[4].down);
	assert(log.events[5].usage == 0x06 && log.events[5].down);

	/* 5. Disconnect releases all held keys ('c' and Left Shift). */
	usb_hid_kbd_release_all(&st, record_key, &log);
	assert(log.count == 8u);
	assert(log.events[6].usage == 0x06 && !log.events[6].down);
	assert(log.events[7].usage == 0xe1 && !log.events[7].down);
	assert(st.modifiers == 0 && st.keys[0] == 0);

	/* 6. Xiaomi Pad 5 (3206:3ffc) Report ID 0x05 keyboard vs Report ID 0x02 mouse filtering. */
	const uint8_t mouse_pkt[8] = { 0x02, 0x01, 0x10, 0x00, 0x20, 0x00, 0x00, 0x00 };
	usb_hid_kbd_process_report_id(&st, mouse_pkt, sizeof(mouse_pkt), 0x05u, record_key, &log);
	assert(log.count == 8u); /* Mouse report must be ignored! */

	const uint8_t nabu_key[9] = { 0x05, 0x01, 0x00, 0x07, 0, 0, 0, 0, 0 }; /* Left Ctrl + 'd' */
	usb_hid_kbd_process_report_id(&st, nabu_key, sizeof(nabu_key), 0x05u, record_key, &log);
	assert(log.count == 10u);
	assert(log.events[8].usage == 0xe0 && log.events[8].down);
	assert(log.events[9].usage == 0x07 && log.events[9].down);

	/* 7. Partial rollover (0x01 in first slot only) must not release held keys. */
	const uint8_t partial_rollover[9] = { 0x05, 0x01, 0x00, 0x01, 0, 0, 0, 0, 0 };
	usb_hid_kbd_process_report_id(&st, partial_rollover, sizeof(partial_rollover), 0x05u, record_key, &log);
	assert(log.count == 10u);

	/* 8. 16-byte padded no-Report-ID packet with Left Ctrl (0x01) alone must NOT strip byte 0. */
	struct usb_hid_kbd_state st2 = {0};
	struct key_log log2 = {0};
	const uint8_t padded_lctrl[16] = { 0x01, 0x00, 0x00, 0x00, 0, 0, 0, 0 };
	usb_hid_kbd_process_report(&st2, padded_lctrl, sizeof(padded_lctrl), record_key, &log2);
	assert(log2.count == 1u);
	assert(log2.events[0].usage == 0xe0 && log2.events[0].down);
}

static void
test_hid_kbd_layout_and_consumer(void)
{
	/* 1. Report-ID keyboard WITHOUT reserved byte (1B ID + 1B mods + 6B keys = 8 bytes). */
	static const uint8_t no_rsvd_rdesc[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x85, 0x01,
		0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
		0x75, 0x08, 0x95, 0x06, 0x15, 0x00, 0x25, 0x65, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
		0xc0,
	};
	struct usb_hid_kbd_layout kl = usb_hid_parse_kbd_layout(no_rsvd_rdesc, sizeof(no_rsvd_rdesc));
	assert(kl.found && kl.report_id == 1u && kl.mod_bit_off == 0u && kl.key_bit_off == 8u && kl.key_count == 6u);

	struct usb_hid_kbd_state st = {0};
	struct key_log log = {0};
	const uint8_t pkt8[8] = { 0x01, 0x02, 0x04, 0, 0, 0, 0, 0 }; /* ID=1, LShift, 'a' */
	usb_hid_kbd_process_report_layout(&st, &kl, pkt8, sizeof(pkt8), record_key, &log);
	assert(log.count == 2u);
	assert(log.events[0].usage == 0xe1 && log.events[0].down);
	assert(log.events[1].usage == 0x04 && log.events[1].down);

	/* 2. Feature Report ID (0x0A) before Keyboard Input Report ID (0x01). */
	static const uint8_t feat_first_rdesc[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x85, 0x0a, 0x06, 0x00, 0xff, 0x09, 0x01, 0x75, 0x08, 0x95, 0x04, 0xb1, 0x02,
		0x85, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
		0x75, 0x08, 0x95, 0x01, 0x81, 0x01,
		0x75, 0x08, 0x95, 0x06, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
		0xc0,
	};
	assert(usb_hid_find_kbd_report_id(feat_first_rdesc, sizeof(feat_first_rdesc)) == 0x01u);

	/* 3. NKRO bitmap keyboard (1B mods + 120-bit key bitmap starting at usage 0x00). */
	static const uint8_t nkro_rdesc[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
		0x19, 0x00, 0x29, 0x77, 0x75, 0x01, 0x95, 0x78, 0x81, 0x02,
		0xc0,
	};
	struct usb_hid_kbd_layout nk = usb_hid_parse_kbd_layout(nkro_rdesc, sizeof(nkro_rdesc));
	assert(nk.found && nk.key_is_bitmap && nk.key_bit_off == 8u && nk.key_count == 120u);
	struct usb_hid_kbd_state nkst = {0};
	struct key_log nklog = {0};
	uint8_t nkpkt[16] = {0};
	nkpkt[0] = 0x04;        /* Left Alt (0xE2) */
	nkpkt[1] = (1u << 4);   /* Usage 0x04 ('a') */
	usb_hid_kbd_process_report_layout(&nkst, &nk, nkpkt, sizeof(nkpkt), record_key, &nklog);
	assert(nklog.count == 2u);
	assert(nklog.events[0].usage == 0xe2 && nklog.events[0].down);
	assert(nklog.events[1].usage == 0x04 && nklog.events[1].down);

	/* 4. Consumer Control (Variable bitfield + Report ID 3). */
	static const uint8_t cons_var_rdesc[] = {
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x85, 0x03,
		0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03,
		0x09, 0xe9, 0x09, 0xea, 0x09, 0xcd, 0x81, 0x02,
		0x75, 0x05, 0x95, 0x01, 0x81, 0x01,
		0xc0,
	};
	struct usb_hid_consumer_layout cl = usb_hid_parse_consumer_layout(cons_var_rdesc, sizeof(cons_var_rdesc));
	assert(cl.found && cl.report_id == 3u && cl.is_variable && cl.usage_count == 3u);
	struct usb_hid_consumer_state cst = {0};
	struct key_log clog = {0};
	const uint8_t c_down[2] = { 0x03, 0x05 }; /* VolUp (0xE9) + Play/Pause (0xCD) */
	usb_hid_consumer_process_report(&cst, &cl, c_down, sizeof(c_down), record_key, &clog);
	assert(clog.count == 2u);
	assert(clog.events[0].page == USB_HID_PAGE_CONSUMER && clog.events[0].usage == 0xe9 && clog.events[0].down);
	assert(clog.events[1].page == USB_HID_PAGE_CONSUMER && clog.events[1].usage == 0xcd && clog.events[1].down);
	usb_hid_consumer_release_all(&cst, record_key, &clog);
	assert(clog.count == 4u && !clog.events[2].down && !clog.events[3].down);

	/* 5. Consumer Control (16-bit Array + Report ID 4). */
	static const uint8_t cons_arr_rdesc[] = {
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x85, 0x04,
		0x15, 0x00, 0x26, 0xff, 0x03,
		0x19, 0x00, 0x2a, 0xff, 0x03,
		0x75, 0x10, 0x95, 0x01, 0x81, 0x00,
		0xc0,
	};
	struct usb_hid_consumer_layout cla = usb_hid_parse_consumer_layout(cons_arr_rdesc, sizeof(cons_arr_rdesc));
	assert(cla.found && cla.report_id == 4u && !cla.is_variable && cla.bit_size == 16u);
	struct usb_hid_consumer_state csta = {0};
	struct key_log cloga = {0};
	const uint8_t ca_down[3] = { 0x04, 0xe2, 0x00 }; /* Mute (0x00E2) */
	usb_hid_consumer_process_report(&csta, &cla, ca_down, sizeof(ca_down), record_key, &cloga);
	assert(cloga.count == 1u && cloga.events[0].page == USB_HID_PAGE_CONSUMER &&
	    cloga.events[0].usage == 0xe2 && cloga.events[0].down);
	const uint8_t ca_up[3] = { 0x04, 0x00, 0x00 };
	usb_hid_consumer_process_report(&csta, &cla, ca_up, sizeof(ca_up), record_key, &cloga);
	assert(cloga.count == 2u && cloga.events[1].usage == 0xe2 && !cloga.events[1].down);

	const uint8_t ca_invalid[3] = { 0x04, 0xe9, 0xff };
	usb_hid_consumer_process_report(&csta, &cla, ca_invalid, sizeof(ca_invalid), record_key, &cloga);
	assert(cloga.count == 2u);

	static const uint8_t cons_list_rdesc[] = {
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x85, 0x05,
		0x15, 0x02, 0x25, 0x03,
		0x09, 0xe9, 0x09, 0xea,
		0x75, 0x08, 0x95, 0x01,
		0x81, 0x00,
		0xc0,
	};
	struct usb_hid_consumer_layout list = usb_hid_parse_consumer_layout(cons_list_rdesc, sizeof(cons_list_rdesc));
	struct usb_hid_consumer_state lst = {0};
	struct key_log llog = {0};
	const uint8_t list_up[] = { 0x05, 0x02 };
	const uint8_t list_down[] = { 0x05, 0x03 };
	const uint8_t list_wrong_report[] = { 0x06, 0x02 };
	const uint8_t list_invalid[] = { 0x05, 0x04 };
	assert(list.found);
	usb_hid_consumer_process_report(&lst, &list, list_up, sizeof(list_up), record_key, &llog);
	assert(llog.count == 1u && llog.events[0].usage == 0xe9 && llog.events[0].down);
	usb_hid_consumer_process_report(&lst, &list, list_wrong_report, sizeof(list_wrong_report), record_key, &llog);
	assert(llog.count == 1u);
	usb_hid_consumer_process_report(&lst, &list, list_down, sizeof(list_down), record_key, &llog);
	assert(llog.count == 3u && !llog.events[1].down && llog.events[2].usage == 0xea && llog.events[2].down);
	usb_hid_consumer_process_report(&lst, &list, list_invalid, sizeof(list_invalid), record_key, &llog);
	assert(llog.count == 4u && !llog.events[3].down);

	static const uint8_t cons_relative_rdesc[] = {
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x09, 0xe0, 0x15, 0xff, 0x25, 0x01, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
		0xc0,
	};
	assert(!usb_hid_parse_consumer_layout(cons_relative_rdesc, sizeof(cons_relative_rdesc)).found);
	static const uint8_t cons_foreign_rdesc[] = {
		0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01,
		0x0b, 0xe9, 0x00, 0x00, 0xff, 0x15, 0x00, 0x25, 0x01,
		0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
		0xc0,
	};
	assert(!usb_hid_parse_consumer_layout(cons_foreign_rdesc, sizeof(cons_foreign_rdesc)).found);
}

static void
test_hid_led_output_reports(void)
{
	/* 1. Standard USB Boot Keyboard descriptor (no Report ID, 5 LEDs + 3-bit padding). */
	const uint8_t std_rdesc[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x05, 0x08, 0x19, 0x01, 0x29, 0x05,
		0x95, 0x05, 0x75, 0x01, 0x91, 0x02,
		0x95, 0x01, 0x75, 0x03, 0x91, 0x03,
		0xc0,
	};
	struct usb_hid_led_desc d1 = usb_hid_parse_led_output(std_rdesc, sizeof(std_rdesc));
	assert(d1.found && d1.report_id == 0u);
	assert(d1.num_bit == 0u && d1.caps_bit == 1u && d1.scroll_bit == 2u && d1.report_bytes == 1u);
	uint8_t out[9];
	assert(usb_hid_build_led_report(&d1, USB_HID_LED_MASK_CAPS, out) == 1u);
	assert(out[0] == 0x02u);
	assert(usb_hid_build_led_report(&d1, 0u, out) == 1u);
	assert(out[0] == 0x00u);

	/* 2. Report ID 0x05 (Xiaomi Pad 5 / Nanosic WN8030 style) with standard Num/Caps/Scroll. */
	const uint8_t nabu_rdesc[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x85, 0x05,
		0x05, 0x08, 0x19, 0x01, 0x29, 0x05,
		0x95, 0x05, 0x75, 0x01, 0x91, 0x02,
		0x95, 0x01, 0x75, 0x03, 0x91, 0x03,
		0xc0,
	};
	struct usb_hid_led_desc d2 = usb_hid_parse_led_output(nabu_rdesc, sizeof(nabu_rdesc));
	assert(d2.found && d2.report_id == 0x05u && d2.caps_bit == 1u && d2.report_bytes == 1u);
	assert(usb_hid_build_led_report(&d2, USB_HID_LED_MASK_CAPS, out) == 2u);
	assert(out[0] == 0x05u && out[1] == 0x02u);
	assert(usb_hid_build_led_report(&d2, 0u, out) == 2u);
	assert(out[0] == 0x05u && out[1] == 0x00u);

	/* 3. Caps-Lock-only descriptor (bit 0 = Caps Lock) with Report ID 0x05. */
	const uint8_t caps_only_rdesc[] = {
		0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,
		0x85, 0x05,
		0x05, 0x08, 0x09, 0x02,
		0x95, 0x01, 0x75, 0x01, 0x91, 0x02,
		0x95, 0x01, 0x75, 0x07, 0x91, 0x03,
		0xc0,
	};
	struct usb_hid_led_desc d3 = usb_hid_parse_led_output(caps_only_rdesc, sizeof(caps_only_rdesc));
	assert(d3.found && d3.report_id == 0x05u && d3.caps_bit == 0u && d3.num_bit == 0xffu && d3.report_bytes == 1u);
	assert(usb_hid_build_led_report(&d3, USB_HID_LED_MASK_CAPS, out) == 2u);
	assert(out[0] == 0x05u && out[1] == 0x01u);

	/* 4. SET_REPORT Setup TRB encoding. */
	struct xhci_trb sr = xhci_trb_hid_set_report(0u, USB_HID_REPORT_TYPE_OUTPUT, 0x05u, 2u);
	assert((sr.param & 0xffu) == 0x21u);
	assert(((sr.param >> 8) & 0xffu) == USB_HID_REQ_SET_REPORT);
	assert(((sr.param >> 16) & 0xffffu) == 0x0205u);
	assert(((sr.param >> 32) & 0xffffu) == 0u);
	assert(((sr.param >> 48) & 0xffffu) == 2u);

	/* 5. Config descriptor with Interrupt IN (0x82) + Interrupt OUT (0x02) on Boot Keyboard interface. */
	const uint8_t cfg_inout[] = {
		9, 2, 41, 0, 1, 1, 0, 0xa0, 50,
		9, 4, 0, 0, 2, 3, 1, 1, 0,
		9, 0x21, 0x11, 0x01, 0, 1, 0x22, 65, 0,
		7, 5, 0x82, 0x03, 16, 0, 10,
		7, 5, 0x02, 0x03, 16, 0, 10,
	};
	struct usb_hid_kbd_endpoint ep = usb_parse_hid_keyboard_config(cfg_inout, sizeof(cfg_inout));
	assert(ep.found && ep.is_boot_kbd && ep.ep_addr == 0x82u && ep.out_ep_addr == 0x02u);
	assert(ep.out_max_packet_size == 16u && ep.out_interval == 10u);

	uint8_t ctx[33 * 64];
	assert(xhci_build_configure_int_in_out_ctx(ctx, true, 1u, XHCI_SPEED_FULL,
	    ep.ep_addr, 16u, 10u, 0x80004400ull,
	    ep.out_ep_addr, 16u, 10u, 0x80004800ull));
	uint32_t *icc = (uint32_t *)(void *)ctx;
	uint32_t *slot = (uint32_t *)(void *)(ctx + 64u);
	uint8_t in_dci = xhci_ep_dci(0x82u);   /* 5 */
	uint8_t out_dci = xhci_ep_dci(0x02u);  /* 4 */
	assert(icc[1] == ((1u << 0) | (1u << in_dci) | (1u << out_dci)));
	assert((slot[0] >> 27) == in_dci);
	uint32_t *out_ep = (uint32_t *)(void *)(ctx + (size_t)(1u + out_dci) * 64u);
	assert(((out_ep[1] >> 3) & 0x7u) == XHCI_EP_TYPE_INT_OUT);
}

static void
pogo_checksum(uint8_t *report)
{
	report[19] = 0;
	for (size_t i = 0; i < 19u; i++) {
		report[19] += report[i];
	}
}

static void
test_pogo_handshake(void)
{
	uint8_t report[KB_POGO_FRAME_SIZE] = {0x24, 0x31, 0x38, 0x80, 0xa2, 13, 1, 0, 0, 0x01};
	pogo_checksum(report);
	struct kb_pogo_gate gate = {0};
	assert(kb_pogo_parse(NULL, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_INVALID);
	assert(kb_pogo_parse(report, 10, KB_POGO_REPLY_ID) == KB_POGO_INVALID);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_NOTIFY_ID) == KB_POGO_INVALID);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_FAULT);
	for (uint64_t t = 0; t < 2000u; t += KB_POGO_DEBOUNCE_MS) {
		report[9] = (t / KB_POGO_DEBOUNCE_MS) % 2u;
		pogo_checksum(report);
		enum kb_pogo_status status = kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID);
		assert(status == (report[9] == 0 ? KB_POGO_ABSENT : KB_POGO_FAULT));
		assert(!kb_pogo_confirm(&gate, status, t) && !gate.attached);
	}

	report[9] = 0x23;
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_INVALID);
	pogo_checksum(report);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_READY);
	assert(!kb_pogo_confirm(&gate, KB_POGO_READY, 2000) && !gate.attached);
	assert(!kb_pogo_confirm(&gate, KB_POGO_READY, 2099) && !gate.attached);
	assert(!kb_pogo_confirm(&gate, KB_POGO_FAULT, 2100) && !gate.attached);
	assert(!kb_pogo_confirm(&gate, KB_POGO_READY, 2200) && !gate.attached);
	assert(kb_pogo_confirm(&gate, KB_POGO_READY, 2300) && gate.attached);
	assert(!kb_pogo_confirm(&gate, KB_POGO_ABSENT, 2400) && gate.attached);
	assert(!kb_pogo_confirm(&gate, KB_POGO_READY, 2500) && gate.attached);
	assert(!kb_pogo_confirm(&gate, KB_POGO_INVALID, 2600) && gate.attached);
	assert(kb_pogo_confirm(&gate, KB_POGO_ABSENT, 2700) && !gate.attached);

	report[18] = 1;
	pogo_checksum(report);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_FAULT);
	report[18] = 0;
	report[9] = 0x43;
	pogo_checksum(report);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_FAULT);
	report[0] = KB_POGO_NOTIFY_ID;
	report[9] = 0x23;
	pogo_checksum(report);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_REPLY_ID) == KB_POGO_INVALID);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_NOTIFY_ID) == KB_POGO_READY);
	report[3] = 0x38;
	pogo_checksum(report);
	assert(kb_pogo_parse(report, sizeof(report), KB_POGO_NOTIFY_ID) == KB_POGO_INVALID);
}

static void
test_pogo_query_context(void)
{
	for (size_t stride = 32; stride <= 64; stride *= 2) {
		uint32_t ctx[33 * 64 / sizeof(uint32_t)];
		bool csz = stride == 64;
		assert(xhci_build_configure_int_in_out_ctx(ctx, csz, 1u, XHCI_SPEED_FULL,
		    0x82, 16, 10, 0x80004400, 0, 0, 0, 0));
		assert(xhci_add_int_ep_to_ctx(ctx, csz, XHCI_SPEED_FULL, 0x84, 64, 10, 0x80006400));
		assert(xhci_add_int_ep_to_ctx(ctx, csz, XHCI_SPEED_FULL, 0x04, 32, 10, 0x80004c00));
		assert(!xhci_add_int_ep_to_ctx(ctx, csz, XHCI_SPEED_FULL, 0x04, 32, 10, 0x80004800));
		assert(ctx[1] == ((1u << 0) | (1u << 5) | (1u << 8) | (1u << 9)));
		assert((ctx[stride / 4] >> 27) == 9u);
		assert((ctx[9 * stride / 4 + 1] >> 3 & 7u) == XHCI_EP_TYPE_INT_OUT);
		assert(ctx[9 * stride / 4 + 2] == 0x80004c01u);
		assert((ctx[10 * stride / 4 + 1] >> 3 & 7u) == XHCI_EP_TYPE_INT_IN);
	}
	uint8_t checksum = 0;
	for (size_t i = 0; i < 7; i++) {
		checksum += kb_pogo_query[i];
	}
	assert(sizeof(kb_pogo_query) == 32 && kb_pogo_query[7] == checksum);
}

int
main(void)
{
	assert(sizeof(struct hakios_touch) == 24u);
	assert(HAKIOS_KEY_DOWN == 7u && HAKIOS_KEY_UP == 8u && HAKIOS_DEVICE_STATE == 11u);
	assert(HAKIOS_DEV_KEYBOARD > HAKIOS_BUTTON_HOME && HAKIOS_DEV_MOUSE > HAKIOS_BUTTON_HOME);

	test_gcc_usb30_sec();
	test_snps_hsphy();
	test_xhci_contexts();
	test_usb_hid_config_parser();
	test_hid_report_diffing();
	test_hid_kbd_layout_and_consumer();
	test_hid_led_output_reports();
	test_pogo_handshake();
	test_pogo_query_context();

	printf("xiaomi_kb_test: all tests passed\n");
	return 0;
}
