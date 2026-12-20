/*
 * Xiaomi Pad 5 (nabu) magnetic pogo-pin keyboard driver.
 *
 * Hardware (verified from nabu dtbo.img, nabu.dts, and Android boot.img xiaomi_keyboard.c):
 *   - Dedicated secondary USB 3.0 / 2.0 controller: USB30_SEC at 0x0a800000 (completely independent
 *     of primary Type-C USB30_PRIM at 0x0a600000, so it does not conflict with usbnet or charging).
 *   - Secondary SNPS Femto V2 HS USB2 PHY: hsphy@88e3000 (reset GCC_QUSB2PHY_SEC_BCR = 0x12004).
 *   - Keyboard MCU GPIOs on SM8150 TLMM:
 *       GPIO 82 (0x52): xiaomi-keyboard,vdd-gpio  (output HIGH to power keyboard MCU)
 *       GPIO 49 (0x31): xiaomi-keyboard,rst-gpio  (active-low reset pulse, then HIGH)
 *       GPIO 41 (0x29): xiaomi-keyboard,in-irq-gpio (rising-edge wake/presence IRQ)
 *       GPIO  4 (0x04): pm_kb_active (8 mA, pull-up)
 *
 * The keyboard enumerates as a standard USB HID keyboard on USB30_SEC.  Key press/release events
 * are posted to /dev/hakios-touch as HAKIOS_KEY_DOWN / HAKIOS_KEY_UP (finger = HID usage page,
 * x = HID usage ID), where backboardd's inject26/inject dispatches them through a virtual HID
 * Keyboard service.
 *
 * Enabled by default on nabu; pass boot-arg xiaomi_kb=0 to disable.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/sysctl.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "board.h"
#include "display_power.h"
#include "dwc3_sm8150.h"
#include "kernel.h"
#include "log.h"
#include "mmio.h"
#include "time.h"
#include "xhci_hid.h"
#include "xiaomi_kb_pogo.h"

static vm_offset_t kb_tlmm;
#define HAKIOS_TLMM kb_tlmm
#include "tlmm.h"

/* Xiaomi Pad 5 (nabu) keyboard MCU TLMM GPIOs. */
#define KB_GPIO_PM_ACTIVE       4u
#define KB_GPIO_IN_IRQ          41u
#define KB_GPIO_RST             49u
#define KB_GPIO_VDD             82u

/* xHCI runtime interrupter 0 register offsets relative to RTSOFF. */
#define XHCI_IR0_IMAN           0x20u
#define XHCI_IR0_IMOD           0x24u
#define XHCI_IR0_ERSTSZ         0x28u
#define XHCI_IR0_ERSTBA_LO      0x30u
#define XHCI_IR0_ERSTBA_HI      0x34u
#define XHCI_IR0_ERDP_LO        0x38u
#define XHCI_IR0_ERDP_HI        0x3cu

/* DMA arena layout (all offsets 64-byte or 4096-byte aligned). */
#define KB_DMA_DCBAA_OFF        0x0000u
#define KB_DMA_CMD_RING_OFF     0x0800u
#define KB_DMA_EVT_RING_OFF     0x0c00u
#define KB_DMA_ERST_OFF         0x1000u
#define KB_DMA_INPUT_CTX_OFF    0x2000u
#define KB_DMA_DEV_CTX_OFF      0x3000u
#define KB_DMA_EP0_RING_OFF     0x4000u
#define KB_DMA_INT_RING_OFF     0x4400u
#define KB_DMA_INT_OUT_RING_OFF 0x4800u
#define KB_DMA_QUERY_RING_OFF   0x4c00u
#define KB_DMA_CTRL_BUF_OFF     0x5000u
#define KB_DMA_CTRL_BUF_SIZE    1024u
#define KB_DMA_HID_BUF_OFF      0x5400u
#define KB_DMA_LED_BUF_OFF      0x5500u
#define KB_DMA_QUERY_BUF_OFF    0x5580u
#define KB_MAX_AUX_EPS          3u
#define KB_DMA_AUX_RING_OFF(i)  (0x6000u + (uint32_t)(i) * 0x400u)
#define KB_DMA_AUX_BUF_OFF(i)   (0x7000u + (uint32_t)(i) * 0x80u)
#define KB_DMA_SIZE             0x8000u

#define KB_RING_TRBS            64u
#define KB_POLL_IDLE_MS         250u
#define KB_POLL_ACTIVE_MS       8u
#define KB_CMD_TIMEOUT_MS       1000u
#define KB_XFER_TIMEOUT_MS      500u

static vm_offset_t kb_gcc;
static vm_offset_t kb_phy;
static vm_offset_t kb_phy0;
static vm_offset_t kb_usb0;
static vm_offset_t kb_usb1;

static vm_offset_t kb_dma_va;
static uint64_t kb_dma_pa;
static vm_offset_t kb_scratch_va;
static uint64_t kb_scratch_pa;
static uint32_t kb_scratch_pages;

static struct xhci_probe_info kb_xhci;
static struct xhci_ring kb_cmd_ring;
static struct xhci_event_ring kb_evt_ring;
static struct xhci_ring kb_ep0_ring;
static struct xhci_ring kb_int_ring;
static struct xhci_ring kb_int_out_ring;
static struct xhci_ring kb_query_ring;
static struct xhci_ring kb_aux_rings[KB_MAX_AUX_EPS];

static unsigned int kb_connected;
static unsigned kb_pogo_log_budget = 24u;
static bool kb_slot_teardown_failed;
static bool kb_transfer_timed_out;
SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios, OID_AUTO, xiaomi_kb, CTLFLAG_RD | CTLFLAG_LOCKED,
    &kb_connected, 0, "Xiaomi pogo-pin keyboard connected (1 = yes, 0 = no)");

static uint32_t
kb_mmio_read32(void *ctx, uint32_t offset)
{
	vm_offset_t base = *(const vm_offset_t *)ctx;
	return rd(base + offset);
}

static void
kb_mmio_write32(void *ctx, uint32_t offset, uint32_t value)
{
	vm_offset_t base = *(const vm_offset_t *)ctx;
	wr(base + offset, value);
}

static inline void
kb_dma_sync(uint32_t off, size_t len)
{
	FlushPoC_DcacheRegion(kb_dma_va + off, len);
}

static inline void
kb_ring_doorbell(uint8_t slot, uint32_t target)
{
	__asm__ volatile("dsb sy" ::: "memory");
	wr(kb_usb1 + kb_xhci.dboff + (uint32_t)slot * 4u, target);
}

static void
kb_update_erdp(void)
{
	uint64_t erdp = xhci_event_ring_erdp(&kb_evt_ring);
	uint32_t rt = kb_xhci.rtsoff;
	wr(kb_usb1 + rt + XHCI_IR0_ERDP_LO, (uint32_t)(erdp & 0xffffffffu) | (uint32_t)XHCI_ERDP_EHB);
	wr(kb_usb1 + rt + XHCI_IR0_ERDP_HI, (uint32_t)(erdp >> 32));
	wr(kb_usb1 + rt + XHCI_IR0_IMAN, XHCI_IMAN_IP | XHCI_IMAN_IE);
}

static bool
kb_pop_event(struct xhci_trb *out)
{
	kb_dma_sync(KB_DMA_EVT_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
	if (!xhci_event_pop(&kb_evt_ring, out)) {
		return false;
	}
	kb_update_erdp();
	return true;
}

static bool
kb_wait_command(uint64_t expected, unsigned timeout_ms, struct xhci_trb *out)
{
	for (unsigned elapsed = 0; elapsed < timeout_ms; elapsed += 2u) {
		struct xhci_trb ev;
		while (kb_pop_event(&ev)) {
			uint32_t type = (ev.control & XHCI_TRB_TYPE_MASK) >> XHCI_TRB_TYPE_SHIFT;
			if (type == XHCI_TRB_TYPE_CMD_COMPLETION && ev.param == expected) {
				*out = ev;
				return true;
			}
		}
		delay_for_interval(2u, NSEC_PER_MSEC);
	}
	return false;
}

static bool
kb_send_command(struct xhci_trb cmd, struct xhci_trb *comp_out)
{
	uint64_t expected = xhci_ring_enqueue_phys(&kb_cmd_ring);
	if (kb_slot_teardown_failed || !xhci_ring_push(&kb_cmd_ring, cmd)) {
		return false;
	}
	kb_dma_sync(KB_DMA_CMD_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
	kb_ring_doorbell(0u, 0u);

	struct xhci_trb ev;
	if (!kb_wait_command(expected, KB_CMD_TIMEOUT_MS, &ev)) {
		kb_slot_teardown_failed = true;
		return false;
	}
	if (comp_out != NULL) {
		*comp_out = ev;
	}
	uint32_t cc = (ev.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
	return cc == XHCI_TRB_COMP_SUCCESS;
}

struct kb_deferred {
	struct xhci_trb event[1u + KB_MAX_AUX_EPS];
	size_t count;
};

static bool
kb_wait_transfer(uint8_t want_slot, uint8_t want_dci, unsigned timeout_ms,
    struct xhci_trb *out, struct kb_deferred *deferred)
{
	for (unsigned elapsed = 0; elapsed < timeout_ms; elapsed += 2u) {
		struct xhci_trb ev;
		while (kb_pop_event(&ev)) {
			uint32_t type = (ev.control & XHCI_TRB_TYPE_MASK) >> XHCI_TRB_TYPE_SHIFT;
			uint8_t ev_slot = (uint8_t)((ev.control & XHCI_TRB_SLOT_MASK) >> XHCI_TRB_SLOT_SHIFT);
			if (type != XHCI_TRB_TYPE_TRANSFER_EVENT || ev_slot != want_slot) {
				continue;
			}
			uint8_t ev_dci = (uint8_t)((ev.control >> 16) & 0x1fu);
			if (ev_dci == want_dci) {
				*out = ev;
				return true;
			}
			if ((ev_dci & 1u) != 0 && ev_dci != 1u && deferred != NULL &&
			    deferred->count < sizeof(deferred->event) / sizeof(deferred->event[0])) {
				deferred->event[deferred->count++] = ev;
			}
		}
		delay_for_interval(2u, NSEC_PER_MSEC);
	}
	return false;
}

static bool
kb_control_transfer_ex(uint8_t slot_id, struct xhci_trb setup, void *data_buf,
    uint16_t data_len, bool dir_in, struct kb_deferred *deferred)
{
	if (kb_slot_teardown_failed || kb_transfer_timed_out || !xhci_ring_push(&kb_ep0_ring, setup)) {
		return false;
	}
	if (data_len > 0 && data_buf != NULL) {
		if (!dir_in) {
			memcpy((void *)(kb_dma_va + KB_DMA_CTRL_BUF_OFF), data_buf, data_len);
			kb_dma_sync(KB_DMA_CTRL_BUF_OFF, data_len);
		} else {
			memset((void *)(kb_dma_va + KB_DMA_CTRL_BUF_OFF), 0, data_len);
			kb_dma_sync(KB_DMA_CTRL_BUF_OFF, data_len);
		}
		struct xhci_trb data_trb = xhci_trb_data_stage(
		    kb_dma_pa + KB_DMA_CTRL_BUF_OFF, data_len, dir_in);
		if (!xhci_ring_push(&kb_ep0_ring, data_trb)) {
			return false;
		}
		/* Status stage direction is opposite to data stage. */
		if (!xhci_ring_push(&kb_ep0_ring, xhci_trb_status_stage(!dir_in, true))) {
			return false;
		}
	} else {
		/* No-data control transfer: Status stage is IN. */
		if (!xhci_ring_push(&kb_ep0_ring, xhci_trb_status_stage(true, true))) {
			return false;
		}
	}

	kb_dma_sync(KB_DMA_EP0_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
	kb_ring_doorbell(slot_id, 1u);

	struct xhci_trb ev;
	if (!kb_wait_transfer(slot_id, 1u, KB_XFER_TIMEOUT_MS, &ev, deferred)) {
		kb_transfer_timed_out = true;
		hakios_say("xiaomi_kb: ctrl xfer timeout (slot=%u)\n", slot_id);
		return false;
	}
	uint32_t cc = (ev.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
	if (cc != XHCI_TRB_COMP_SUCCESS && cc != XHCI_TRB_COMP_SHORT_PACKET) {
		hakios_say("xiaomi_kb: ctrl xfer failed (slot=%u cc=%u)\n", slot_id, cc);
		return false;
	}
	if (data_len > 0 && data_buf != NULL && dir_in) {
		kb_dma_sync(KB_DMA_CTRL_BUF_OFF, data_len);
		memcpy(data_buf, (const void *)(kb_dma_va + KB_DMA_CTRL_BUF_OFF), data_len);
	}
	return true;
}

static bool
kb_control_transfer(uint8_t slot_id, struct xhci_trb setup, void *data_buf,
    uint16_t data_len, bool dir_in)
{
	return kb_control_transfer_ex(slot_id, setup, data_buf, data_len, dir_in, NULL);
}

static bool
kb_int_out_transfer(uint8_t slot_id, uint8_t dci, struct xhci_ring *ring,
    uint32_t ring_off, uint32_t buf_off, const uint8_t *data, size_t len,
    struct kb_deferred *deferred)
{
	if (kb_transfer_timed_out || dci == 0 || data == NULL || len == 0 || len > 64u) {
		return false;
	}
	memcpy((void *)(kb_dma_va + buf_off), data, len);
	kb_dma_sync(buf_off, len);
	if (!xhci_ring_push(ring, xhci_trb_normal(kb_dma_pa + buf_off, (uint32_t)len, true))) {
		return false;
	}
	kb_dma_sync(ring_off, KB_RING_TRBS * sizeof(struct xhci_trb));
	kb_ring_doorbell(slot_id, dci);

	struct xhci_trb ev;
	if (!kb_wait_transfer(slot_id, dci, KB_XFER_TIMEOUT_MS, &ev, deferred)) {
		kb_transfer_timed_out = true;
		return false;
	}
	uint32_t cc = (ev.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
	return cc == XHCI_TRB_COMP_SUCCESS && (ev.status & 0xffffffu) == 0;
}

static void
kb_power_on_gpios(void)
{
	/* Configure pm_kb_active (GPIO 4): 8 mA, pull-up. */
	gpio_configure(KB_GPIO_PM_ACTIVE, 0, PULL_UP, 8, false);
	/* Configure in-irq-gpio (GPIO 41): input, pull-down. */
	gpio_configure(KB_GPIO_IN_IRQ, 0, PULL_DOWN, 2, false);
	/* Configure vdd-gpio (GPIO 82): output HIGH to power keyboard MCU. */
	gpio_configure(KB_GPIO_VDD, 0, PULL_NONE, 2, true);
	gpio_set(KB_GPIO_VDD, true);
	delay_for_interval(2u, NSEC_PER_MSEC);
	/* Configure rst-gpio (GPIO 49): pulse LOW 2 ms then HIGH. */
	gpio_configure(KB_GPIO_RST, 0, PULL_NONE, 2, true);
	gpio_set(KB_GPIO_RST, false);
	delay_for_interval(2u, NSEC_PER_MSEC);
	gpio_set(KB_GPIO_RST, true);
	delay_for_interval(10u, NSEC_PER_MSEC);
	hakios_say("xiaomi_kb: gpios powered: vdd82=%u rst49=%u irq41=%u pm4=%u\n",
	    (unsigned)gpio_get(KB_GPIO_VDD), (unsigned)gpio_get(KB_GPIO_RST),
	    (unsigned)gpio_get(KB_GPIO_IN_IRQ), (unsigned)gpio_get(KB_GPIO_PM_ACTIVE));
}

static void
kb_phy_delay_ms(unsigned ms)
{
	delay_for_interval(ms, NSEC_PER_MSEC);
}

static bool
kb_init_controller(void)
{
	struct dwc3_mmio gcc_io = { .read32 = kb_mmio_read32, .write32 = kb_mmio_write32, .ctx = &kb_gcc };
	struct dwc3_mmio phy_io = { .read32 = kb_mmio_read32, .write32 = kb_mmio_write32, .ctx = &kb_phy };
	struct dwc3_mmio usb_io = { .read32 = kb_mmio_read32, .write32 = kb_mmio_write32, .ctx = &kb_usb1 };

	/* Configure USB30_SEC master RCG to match UEFI-configured USB30_PRIM (200 MHz, not 19.2 MHz XO). */
	uint32_t prim_cfg = rd(kb_gcc + GCC_USB30_PRIM_MASTER_CFG_RCGR);
	uint32_t sec_cfg_before = rd(kb_gcc + GCC_USB30_SEC_MASTER_CFG_RCGR);
	if (prim_cfg != 0 && sec_cfg_before != prim_cfg) {
		wr(kb_gcc + GCC_USB30_SEC_MASTER_CFG_RCGR, prim_cfg);
		wr(kb_gcc + GCC_USB30_SEC_MASTER_M, rd(kb_gcc + GCC_USB30_PRIM_MASTER_M));
		wr(kb_gcc + GCC_USB30_SEC_MASTER_N, rd(kb_gcc + GCC_USB30_PRIM_MASTER_N));
		wr(kb_gcc + GCC_USB30_SEC_MASTER_D, rd(kb_gcc + GCC_USB30_PRIM_MASTER_D));
		wr(kb_gcc + GCC_USB30_SEC_MASTER_CMD_RCGR,
		    rd(kb_gcc + GCC_USB30_SEC_MASTER_CMD_RCGR) | GCC_RCGR_CMD_UPDATE);
		for (unsigned i = 0; i < 1000u; i++) {
			if ((rd(kb_gcc + GCC_USB30_SEC_MASTER_CMD_RCGR) & GCC_RCGR_CMD_UPDATE) == 0) {
				break;
			}
		}
	}

	bool clk_ok = gcc_usb30_sec_enable(&gcc_io, 10000u);
	hakios_say("xiaomi_kb: GCC %s gdscr=0x%08x master=0x%08x rcg(prim=0x%08x sec=0x%08x->0x%08x)\n",
	    clk_ok ? "ok" : "FAIL",
	    rd(kb_gcc + GCC_USB30_SEC_GDSCR),
	    rd(kb_gcc + GCC_USB30_SEC_MASTER_CBCR),
	    prim_cfg, sec_cfg_before, rd(kb_gcc + GCC_USB30_SEC_MASTER_CFG_RCGR));
	if (!clk_ok) {
		return false;
	}

	/* Reset secondary HS USB2 PHY via GCC_QUSB2PHY_SEC_BCR, then initialize SNPS Femto V1 PHY (nabu boot.img 0x888300). */
	wr(kb_gcc + GCC_QUSB2PHY_SEC_BCR, GCC_BCR_BLK_ARES);
	delay_for_interval(1u, NSEC_PER_MSEC);
	wr(kb_gcc + GCC_QUSB2PHY_SEC_BCR, 0);
	delay_for_interval(1u, NSEC_PER_MSEC);

	wr(kb_phy + SNPS_HSPHY_CFG0, SNPS_HSPHY_CMN_CTRL_OVRD_EN);
	wr(kb_phy + SNPS_HSPHY_UTMI_CTRL5, rd(kb_phy + SNPS_HSPHY_UTMI_CTRL5) | SNPS_HSPHY_POR);
	delay_for_interval(1u, NSEC_PER_MSEC);
	uint32_t c0 = rd(kb_phy + SNPS_HSPHY_CTRL_COMMON0);
	c0 = (c0 & ~(SNPS_HSPHY_FSEL_MASK | SNPS_HSPHY_SIDDQ)) | SNPS_HSPHY_FSEL_19P2MHZ | SNPS_HSPHY_RETENABLEN;
	wr(kb_phy + SNPS_HSPHY_CTRL_COMMON0, c0);
	wr(kb_phy + SNPS_HSPHY_CTRL_COMMON1,
	    rd(kb_phy + SNPS_HSPHY_CTRL_COMMON1) | SNPS_HSPHY_PLLBTUNE | SNPS_HSPHY_VBUSVLDEXTSEL0);
	wr(kb_phy + SNPS_HSPHY_REFCLK_CTRL,
	    (rd(kb_phy + SNPS_HSPHY_REFCLK_CTRL) & ~SNPS_HSPHY_REFCLK_MASK) | SNPS_HSPHY_CLKCORE);
	wr(kb_phy + SNPS_HSPHY_CTRL1, rd(kb_phy + SNPS_HSPHY_CTRL1) | SNPS_HSPHY_VBUSVLDEXT0);
	/* 0xb4 bit 0 (RCAL override, from nabu boot.img 0x888498). */
	wr(kb_phy + 0xb4u, rd(kb_phy + 0xb4u) | 1u);
	wr(kb_phy + SNPS_HSPHY_CTRL_COMMON2, rd(kb_phy + SNPS_HSPHY_CTRL_COMMON2) | SNPS_HSPHY_VREGBYPASS);
	wr(kb_phy + SNPS_HSPHY_CTRL2,
	    rd(kb_phy + SNPS_HSPHY_CTRL2) | SNPS_HSPHY_USB2_SUSPEND_N | SNPS_HSPHY_USB2_SUSPEND_N_SEL);
	wr(kb_phy + SNPS_HSPHY_UTMI_CTRL0, rd(kb_phy + SNPS_HSPHY_UTMI_CTRL0) | SNPS_HSPHY_SLEEPM);
	delay_for_interval(1u, NSEC_PER_MSEC);
	wr(kb_phy + SNPS_HSPHY_UTMI_CTRL5, rd(kb_phy + SNPS_HSPHY_UTMI_CTRL5) & ~SNPS_HSPHY_POR);
	delay_for_interval(1u, NSEC_PER_MSEC);
	wr(kb_phy + SNPS_HSPHY_CTRL2,
	    (rd(kb_phy + SNPS_HSPHY_CTRL2) | SNPS_HSPHY_USB2_SUSPEND_N) & ~SNPS_HSPHY_USB2_SUSPEND_N_SEL);
	wr(kb_phy + SNPS_HSPHY_CFG0, 0);
	delay_for_interval(2u, NSEC_PER_MSEC);
	(void)phy_io;

	/* Route UTMI clock to DWC3 PIPE3 so HS-only host mode works without QMP SS PHY. */
	dwc3_qcom_select_utmi_clk(&usb_io, kb_phy_delay_ms);
	delay_for_interval(1u, NSEC_PER_MSEC);

	/* Proper DWC3 core soft reset (Linux dwc3_core_soft_reset) after PHY init. */
	wr(kb_usb1 + DWC3_GCTL, rd(kb_usb1 + DWC3_GCTL) | DWC3_GCTL_CORESOFTRESET);
	wr(kb_usb1 + DWC3_GUSB2PHYCFG0, rd(kb_usb1 + DWC3_GUSB2PHYCFG0) | DWC3_GUSB2PHYCFG_PHYSOFTRST);
	wr(kb_usb1 + DWC3_GUSB3PIPECTL0, rd(kb_usb1 + DWC3_GUSB3PIPECTL0) | DWC3_GUSB3PIPECTL_PHYSOFTRST);
	delay_for_interval(5u, NSEC_PER_MSEC);
	wr(kb_usb1 + DWC3_GUSB2PHYCFG0, rd(kb_usb1 + DWC3_GUSB2PHYCFG0) & ~DWC3_GUSB2PHYCFG_PHYSOFTRST);
	wr(kb_usb1 + DWC3_GUSB3PIPECTL0, rd(kb_usb1 + DWC3_GUSB3PIPECTL0) & ~DWC3_GUSB3PIPECTL_PHYSOFTRST);
	delay_for_interval(5u, NSEC_PER_MSEC);
	wr(kb_usb1 + DWC3_GCTL, rd(kb_usb1 + DWC3_GCTL) & ~DWC3_GCTL_CORESOFTRESET);
	delay_for_interval(2u, NSEC_PER_MSEC);

	uint32_t snpsid = 0;
	if (!dwc3_set_host_mode(&usb_io, false, &snpsid)) {
		hakios_say("xiaomi_kb: DWC3@0x%lx host mode failed (GSNPSID=0x%08x)\n",
		    (unsigned long)SM8150_USB1_BASE, snpsid);
		return false;
	}
	/* Match working USB0 (0x0a600000) GFLADJ (0xc630) and PHYIF/USBTRDTIM if mapped. */
	uint32_t gctl = rd(kb_usb1 + DWC3_GCTL);
	wr(kb_usb1 + DWC3_GCTL, gctl | DWC3_GCTL_DSBLCLKGTNG);
	uint32_t phycfg = rd(kb_usb1 + DWC3_GUSB2PHYCFG0);
	uint32_t usb0_phycfg = kb_usb0 ? rd(kb_usb0 + DWC3_GUSB2PHYCFG0) : 0;
	uint32_t usb0_gfladj = kb_usb0 ? rd(kb_usb0 + 0xc630u) : 0;
	if (usb0_gfladj != 0) {
		wr(kb_usb1 + 0xc630u, usb0_gfladj);
	}
	phycfg &= ~(DWC3_GUSB2PHYCFG_SUSPHY | DWC3_GUSB2PHYCFG_ENBLSLPM |
	    DWC3_GUSB2PHYCFG_PHYIF | DWC3_GUSB2PHYCFG_USBTRDTIM_MASK);
	if (usb0_phycfg != 0) {
		phycfg |= usb0_phycfg & (DWC3_GUSB2PHYCFG_PHYIF | DWC3_GUSB2PHYCFG_USBTRDTIM_MASK);
	} else {
		phycfg |= (9u << DWC3_GUSB2PHYCFG_USBTRDTIM_SHIFT);
	}
	wr(kb_usb1 + DWC3_GUSB2PHYCFG0, phycfg);
	delay_for_interval(1u, NSEC_PER_MSEC);
	hakios_say("xiaomi_kb: DWC3 GSNPSID=0x%08x GCTL=0x%08x GUSB2PHYCFG0=0x%08x (usb0=0x%08x) GFLADJ=0x%08x (usb0=0x%08x)\n",
	    snpsid, rd(kb_usb1 + DWC3_GCTL), rd(kb_usb1 + DWC3_GUSB2PHYCFG0), usb0_phycfg,
	    rd(kb_usb1 + 0xc630u), usb0_gfladj);
	if (kb_phy0 != 0) {
		hakios_say("xiaomi_kb: PHY0 vs PHY1: c0=%02x/%02x c1=%02x/%02x c2=%02x/%02x h1=%02x/%02x h2=%02x/%02x u0=%02x/%02x u5=%02x/%02x rc=%02x/%02x b4=%02x/%02x\n",
		    rd(kb_phy0 + 0x54u), rd(kb_phy + 0x54u),
		    rd(kb_phy0 + 0x58u), rd(kb_phy + 0x58u),
		    rd(kb_phy0 + 0x5cu), rd(kb_phy + 0x5cu),
		    rd(kb_phy0 + 0x60u), rd(kb_phy + 0x60u),
		    rd(kb_phy0 + 0x64u), rd(kb_phy + 0x64u),
		    rd(kb_phy0 + 0x3cu), rd(kb_phy + 0x3cu),
		    rd(kb_phy0 + 0x50u), rd(kb_phy + 0x50u),
		    rd(kb_phy0 + 0xa0u), rd(kb_phy + 0xa0u),
		    rd(kb_phy0 + 0xb4u), rd(kb_phy + 0xb4u));
	}

	if (!xhci_reset_and_probe(&usb_io, false, 10000u, &kb_xhci)) {
		hakios_say("xiaomi_kb: xHCI reset/probe failed on USB30_SEC\n");
		return false;
	}

	/* Allocate 24 KiB contiguous DMA arena below 4 GiB. */
	if (kb_dma_va == 0) {
		if (kmem_alloc_contig(kernel_map, &kb_dma_va, KB_DMA_SIZE, PAGE_MASK,
		    (0xffffffffull >> PAGE_SHIFT), 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
		    VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
			hakios_say("xiaomi_kb: DMA arena allocation failed\n");
			return false;
		}
		kb_dma_pa = kvtophys(kb_dma_va);
	} else {
		memset((void *)kb_dma_va, 0, KB_DMA_SIZE);
	}

	/* Allocate xHCI scratchpad buffers if requested by HCSPARAMS2. */
	uint32_t hcs2 = rd(kb_usb1 + XHCI_CAP_HCSPARAMS2);
	uint32_t sp_hi = (hcs2 >> 21) & 0x1fu;
	uint32_t sp_lo = (hcs2 >> 27) & 0x1fu;
	uint32_t max_sp = (sp_hi << 5) | sp_lo;
	if (max_sp > 0 && kb_scratch_va == 0) {
		size_t sp_bytes = (size_t)(max_sp + 1u) * PAGE_SIZE;
		if (kmem_alloc_contig(kernel_map, &kb_scratch_va, sp_bytes, PAGE_MASK,
		    (0xffffffffull >> PAGE_SHIFT), 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
		    VM_KERN_MEMORY_IOKIT) == KERN_SUCCESS) {
			kb_scratch_pa = kvtophys(kb_scratch_va);
			kb_scratch_pages = max_sp;
			uint64_t *arr = (uint64_t *)kb_scratch_va;
			for (uint32_t i = 0; i < max_sp; i++) {
				arr[i] = kb_scratch_pa + (uint64_t)(i + 1u) * PAGE_SIZE;
			}
			FlushPoC_DcacheRegion(kb_scratch_va, sp_bytes);
		}
	}
	uint64_t *dcbaa = (uint64_t *)(kb_dma_va + KB_DMA_DCBAA_OFF);
	if (kb_scratch_pages > 0) {
		dcbaa[0] = kb_scratch_pa;
	}

	/* Initialize Command Ring, Event Ring, and ERST. */
	xhci_ring_init(&kb_cmd_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_CMD_RING_OFF),
	    kb_dma_pa + KB_DMA_CMD_RING_OFF, KB_RING_TRBS);
	xhci_event_ring_init(&kb_evt_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_EVT_RING_OFF),
	    kb_dma_pa + KB_DMA_EVT_RING_OFF, KB_RING_TRBS);

	struct xhci_erst_entry *erst = (struct xhci_erst_entry *)(kb_dma_va + KB_DMA_ERST_OFF);
	erst[0].base = kb_dma_pa + KB_DMA_EVT_RING_OFF;
	erst[0].size = KB_RING_TRBS;
	erst[0].rsvd = 0;

	kb_dma_sync(0, KB_DMA_SIZE);

	uint32_t op = kb_xhci.caplength;
	uint32_t rt = kb_xhci.rtsoff;
	uint32_t max_slots = kb_xhci.max_slots > 8u ? 8u : kb_xhci.max_slots;
	wr(kb_usb1 + op + XHCI_OP_CONFIG, max_slots);
	wr(kb_usb1 + op + XHCI_OP_DCBAAP_LO, (uint32_t)(kb_dma_pa + KB_DMA_DCBAA_OFF));
	wr(kb_usb1 + op + XHCI_OP_DCBAAP_HI, (uint32_t)((kb_dma_pa + KB_DMA_DCBAA_OFF) >> 32));

	uint64_t crcr = (kb_dma_pa + KB_DMA_CMD_RING_OFF) | 1ull;
	wr(kb_usb1 + op + XHCI_OP_CRCR_LO, (uint32_t)crcr);
	wr(kb_usb1 + op + XHCI_OP_CRCR_HI, (uint32_t)(crcr >> 32));

	wr(kb_usb1 + rt + XHCI_IR0_ERSTSZ, 1u);
	uint64_t erdp = kb_dma_pa + KB_DMA_EVT_RING_OFF;
	wr(kb_usb1 + rt + XHCI_IR0_ERDP_LO, (uint32_t)erdp);
	wr(kb_usb1 + rt + XHCI_IR0_ERDP_HI, (uint32_t)(erdp >> 32));
	uint64_t erstba = kb_dma_pa + KB_DMA_ERST_OFF;
	wr(kb_usb1 + rt + XHCI_IR0_ERSTBA_LO, (uint32_t)erstba);
	wr(kb_usb1 + rt + XHCI_IR0_ERSTBA_HI, (uint32_t)(erstba >> 32));
	wr(kb_usb1 + rt + XHCI_IR0_IMAN, XHCI_IMAN_IP | XHCI_IMAN_IE);

	/* Start the xHCI controller. */
	wr(kb_usb1 + op + XHCI_OP_USBCMD, XHCI_CMD_RUN | XHCI_CMD_INTE);
	for (unsigned i = 0; i < 1000u; i++) {
		if ((rd(kb_usb1 + op + XHCI_OP_USBSTS) & XHCI_STS_HCH) == 0) {
			break;
		}
		delay_for_interval(1u, NSEC_PER_MSEC);
	}
	if ((rd(kb_usb1 + op + XHCI_OP_USBSTS) & XHCI_STS_HCH) != 0) {
		hakios_say("xiaomi_kb: xHCI failed to leave halted state\n");
		return false;
	}

	/* Ensure port power is enabled on all root hub ports and log initial PORTSC. */
	for (uint8_t p = 0; p < kb_xhci.max_ports; p++) {
		uint32_t portsc = rd(kb_usb1 + op + XHCI_OP_PORTSC(p));
		if ((portsc & XHCI_PORTSC_PP) == 0) {
			wr(kb_usb1 + op + XHCI_OP_PORTSC(p),
			    xhci_portsc_neutral(portsc) | XHCI_PORTSC_PP);
			portsc = rd(kb_usb1 + op + XHCI_OP_PORTSC(p));
		}
		struct xhci_port_status st = xhci_decode_portsc(portsc);
		hakios_say("xiaomi_kb: init port %u PORTSC=0x%08x (CCS=%u PED=%u PP=%u PLS=%u SPD=%u)\n",
		    p + 1u, portsc, (unsigned)st.connected, (unsigned)st.enabled,
		    (unsigned)st.powered, st.link_state, st.speed);
	}

	hakios_say("xiaomi_kb: USB30_SEC xHCI ready (v%x.%02x, %u ports, %u slots, csz=%u, sp=%u, qscratch=0x%08x)\n",
	    kb_xhci.hciversion >> 8, kb_xhci.hciversion & 0xffu,
	    kb_xhci.max_ports, max_slots,
	    (kb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) ? 64u : 32u,
	    kb_scratch_pages, rd(kb_usb1 + QSCRATCH_GENERAL_CFG));
	return true;
}

static bool
kb_reset_port(uint8_t port_idx, uint8_t *speed_out)
{
	uint32_t op = kb_xhci.caplength;
	uint32_t reg = op + XHCI_OP_PORTSC(port_idx);
	uint32_t portsc = rd(kb_usb1 + reg);

	/* Assert Port Reset (PR) without writing 1 to RW1CS bits (especially PED!). */
	wr(kb_usb1 + reg, xhci_portsc_neutral(portsc) | XHCI_PORTSC_PR);
	for (unsigned elapsed = 0; elapsed < 500u; elapsed += 5u) {
		delay_for_interval(5u, NSEC_PER_MSEC);
		portsc = rd(kb_usb1 + reg);
		if ((portsc & XHCI_PORTSC_PR) == 0 && (portsc & XHCI_PORTSC_PED) != 0) {
			/* Clear CSC / PRC while keeping PED=0 in the write value (PED is RW1CS!). */
			wr(kb_usb1 + reg, xhci_portsc_neutral(portsc) |
			    XHCI_PORTSC_CSC | XHCI_PORTSC_PRC);
			uint32_t after = rd(kb_usb1 + reg);
			struct xhci_port_status st = xhci_decode_portsc(after);
			hakios_say("xiaomi_kb: port %u reset ok PORTSC=0x%08x (CCS=%u PED=%u PP=%u PLS=%u SPD=%u)\n",
			    port_idx + 1u, after, (unsigned)st.connected, (unsigned)st.enabled,
			    (unsigned)st.powered, st.link_state, st.speed);
			if (speed_out != NULL) {
				*speed_out = st.speed;
			}
			return st.enabled;
		}
	}
	return false;
}

static void
kb_post_key_cb(void *ctx __unused, uint16_t usage_page, uint16_t usage, bool down)
{
	if (down && usage_page == USB_HID_PAGE_KEYBOARD && usage == USB_HID_KEY_CAPS_LOCK) {
		(void)hakios_kbd_leds_toggle_caps();
	}
	hakios_touch_post(down ? HAKIOS_KEY_DOWN : HAKIOS_KEY_UP,
	    (uint32_t)usage_page, (uint32_t)usage, 0u);
}

static void
kb_publish_pogo(bool attached, struct usb_hid_kbd_state *kbd, const char *reason,
    uint8_t flags)
{
	if (!attached) {
		usb_hid_kbd_release_all(kbd, kb_post_key_cb, NULL);
	}
	kb_connected = attached ? 1u : 0u;
	hakios_touch_post(HAKIOS_DEVICE_STATE, HAKIOS_DEV_KEYBOARD, kb_connected, 0u);
	if (kb_pogo_log_budget != 0) {
		kb_pogo_log_budget--;
		hakios_say("xiaomi_kb: pogo %s (%s flags=0x%02x)\n",
		    attached ? "attached" : "detached", reason, flags);
	}
}

enum kb_led_transport {
	KB_LED_XPORT_AUTO = 0,
	KB_LED_XPORT_INT_OUT = 1,
	KB_LED_XPORT_EP0_ID = 2,
	KB_LED_XPORT_EP0_NOID = 3,
};

static bool
kb_send_led_report(uint8_t slot_id, uint8_t led_iface, const struct usb_hid_led_desc *led_desc,
    uint8_t out_dci, uint8_t led_mask, enum kb_led_transport *xport,
    struct kb_deferred *deferred, unsigned *log_budget)
{
	uint8_t payload[9];
	size_t plen = usb_hid_build_led_report(led_desc, led_mask, payload);
	if (plen == 0) {
		return false;
	}
	bool ok = false;
	const char *via = "none";

	if (*xport == KB_LED_XPORT_INT_OUT || (*xport == KB_LED_XPORT_AUTO && out_dci != 0)) {
		ok = kb_int_out_transfer(slot_id, out_dci, &kb_int_out_ring,
		    KB_DMA_INT_OUT_RING_OFF, KB_DMA_LED_BUF_OFF, payload, plen, deferred);
		if (ok) {
			*xport = KB_LED_XPORT_INT_OUT;
			via = "int-out";
		}
	}
	if (!ok && (*xport == KB_LED_XPORT_EP0_ID || *xport == KB_LED_XPORT_AUTO)) {
		ok = kb_control_transfer_ex(slot_id,
		    xhci_trb_hid_set_report(led_iface, USB_HID_REPORT_TYPE_OUTPUT,
		        led_desc->report_id, (uint16_t)plen),
		    payload, (uint16_t)plen, false, deferred);
		if (ok) {
			*xport = KB_LED_XPORT_EP0_ID;
			via = "ep0";
		}
	}
	if (!ok && led_desc->report_id != 0 && plen > 1u &&
	    (*xport == KB_LED_XPORT_EP0_NOID || *xport == KB_LED_XPORT_AUTO)) {
		ok = kb_control_transfer_ex(slot_id,
		    xhci_trb_hid_set_report(led_iface, USB_HID_REPORT_TYPE_OUTPUT,
		        0u, (uint16_t)(plen - 1u)),
		    payload + 1, (uint16_t)(plen - 1u), false, deferred);
		if (ok) {
			*xport = KB_LED_XPORT_EP0_NOID;
			via = "ep0-noid";
		}
	}
	if (!ok && *xport != KB_LED_XPORT_AUTO) {
		/* Reset transport choice so a future retry can probe alternatives. */
		*xport = KB_LED_XPORT_AUTO;
	}
	if (log_budget != NULL && *log_budget > 0) {
		(*log_budget)--;
		hakios_say("xiaomi_kb: LED mask=0x%02x (caps=%u) via=%s %s (bytes=%u: %02x %02x)\n",
		    (unsigned)led_mask, (unsigned)!!(led_mask & USB_HID_LED_MASK_CAPS),
		    via, ok ? "ok" : "FAIL", (unsigned)plen,
		    (unsigned)payload[0], plen > 1u ? (unsigned)payload[1] : 0u);
	}
	return ok;
}

static void
kb_disable_slot(uint8_t slot_id)
{
	if (slot_id == 0) {
		return;
	}
	struct xhci_trb cmd = {
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_DISABLE_SLOT << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
	if (!kb_send_command(cmd, NULL)) {
		kb_slot_teardown_failed = true;
	}
}

static uint8_t kb_cfg_buf[512];
static uint8_t kb_rdesc_buf[512];

static bool
kb_run_connected_session(uint8_t port_idx)
{
	kb_transfer_timed_out = false;
	uint8_t speed = 0;
	if (!kb_reset_port(port_idx, &speed)) {
		hakios_say("xiaomi_kb: port %u reset failed\n", port_idx + 1u);
		return false;
	}
	/* USB 2.0 TRSTRCY: wait 25 ms after port reset before sending SET_ADDRESS. */
	delay_for_interval(25u, NSEC_PER_MSEC);

	struct xhci_trb comp = {0};
	if (!kb_send_command(xhci_trb_enable_slot(0u), &comp)) {
		uint32_t cc = (comp.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
		hakios_say("xiaomi_kb: ENABLE_SLOT failed (port=%u speed=%u cc=%u)\n",
		    port_idx + 1u, speed, cc);
		return false;
	}
	uint8_t slot_id = (uint8_t)((comp.control & XHCI_TRB_SLOT_MASK) >> XHCI_TRB_SLOT_SHIFT);
	if (slot_id == 0) {
		return false;
	}

	/* Prepare Device Context and EP0 Ring. */
	memset((void *)(kb_dma_va + KB_DMA_DEV_CTX_OFF), 0, 4096u);
	uint64_t *dcbaa = (uint64_t *)(kb_dma_va + KB_DMA_DCBAA_OFF);
	dcbaa[slot_id] = kb_dma_pa + KB_DMA_DEV_CTX_OFF;

	xhci_ring_init(&kb_ep0_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_EP0_RING_OFF),
	    kb_dma_pa + KB_DMA_EP0_RING_OFF, KB_RING_TRBS);

	bool csz = (kb_xhci.hccparams1 & XHCI_HCCPARAMS1_CSZ) != 0;
	uint32_t ep0_mps = xhci_default_ep0_mps(speed);
	xhci_build_address_input_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF), csz,
	    (uint8_t)(port_idx + 1u), speed, ep0_mps, kb_dma_pa + KB_DMA_EP0_RING_OFF);

	kb_dma_sync(KB_DMA_DCBAA_OFF, 2048u);
	kb_dma_sync(KB_DMA_INPUT_CTX_OFF, 4096u);
	kb_dma_sync(KB_DMA_DEV_CTX_OFF, 4096u);
	kb_dma_sync(KB_DMA_EP0_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));

	if (!kb_send_command(xhci_trb_address_device(kb_dma_pa + KB_DMA_INPUT_CTX_OFF, slot_id, false), &comp)) {
		uint32_t cc = (comp.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
		hakios_say("xiaomi_kb: ADDRESS_DEVICE(bsr=0) failed (port=%u speed=%u mps=%u slot=%u cc=%u), trying 2-phase\n",
		    port_idx + 1u, speed, ep0_mps, slot_id, cc);
		/* Fallback: disable slot, re-reset port, then 2-phase (BSR=1 -> GET_DESC(8) -> BSR=0). */
		kb_disable_slot(slot_id);
		if (kb_slot_teardown_failed || !kb_reset_port(port_idx, &speed)) {
			return false;
		}
		delay_for_interval(25u, NSEC_PER_MSEC);
		comp = (struct xhci_trb){0};
		if (!kb_send_command(xhci_trb_enable_slot(0u), &comp)) {
			return false;
		}
		slot_id = (uint8_t)((comp.control & XHCI_TRB_SLOT_MASK) >> XHCI_TRB_SLOT_SHIFT);
		if (slot_id == 0) {
			return false;
		}
		memset((void *)(kb_dma_va + KB_DMA_DEV_CTX_OFF), 0, 4096u);
		dcbaa[slot_id] = kb_dma_pa + KB_DMA_DEV_CTX_OFF;
		xhci_ring_init(&kb_ep0_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_EP0_RING_OFF),
		    kb_dma_pa + KB_DMA_EP0_RING_OFF, KB_RING_TRBS);
		ep0_mps = xhci_default_ep0_mps(speed);
		xhci_build_address_input_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF), csz,
		    (uint8_t)(port_idx + 1u), speed, ep0_mps, kb_dma_pa + KB_DMA_EP0_RING_OFF);
		kb_dma_sync(KB_DMA_DCBAA_OFF, 2048u);
		kb_dma_sync(KB_DMA_INPUT_CTX_OFF, 4096u);
		kb_dma_sync(KB_DMA_DEV_CTX_OFF, 4096u);
		kb_dma_sync(KB_DMA_EP0_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));

		uint8_t dev8[8] = {0};
		comp = (struct xhci_trb){0};
		if (!kb_send_command(xhci_trb_address_device(kb_dma_pa + KB_DMA_INPUT_CTX_OFF, slot_id, true), &comp) ||
		    !kb_control_transfer(slot_id, xhci_trb_get_descriptor(USB_DESC_DEVICE, 0u, 0u, 8u), dev8, sizeof(dev8), true)) {
			uint32_t cc2 = (comp.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
			hakios_say("xiaomi_kb: ADDRESS_DEVICE 2-phase failed (slot=%u cc=%u dev8[7]=%u)\n",
			    slot_id, cc2, (unsigned)dev8[7]);
			kb_disable_slot(slot_id);
			return false;
		}
		if (speed == XHCI_SPEED_FULL && (dev8[7] == 8u || dev8[7] == 16u || dev8[7] == 32u || dev8[7] == 64u) &&
		    dev8[7] != ep0_mps) {
			ep0_mps = dev8[7];
			xhci_build_address_input_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF), csz,
			    (uint8_t)(port_idx + 1u), speed, ep0_mps, kb_dma_pa + KB_DMA_EP0_RING_OFF);
			kb_dma_sync(KB_DMA_INPUT_CTX_OFF, 4096u);
		}
		comp = (struct xhci_trb){0};
		if (!kb_send_command(xhci_trb_address_device(kb_dma_pa + KB_DMA_INPUT_CTX_OFF, slot_id, false), &comp)) {
			uint32_t cc2 = (comp.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
			hakios_say("xiaomi_kb: ADDRESS_DEVICE 2-phase bsr=0 failed (slot=%u cc=%u mps=%u)\n",
			    slot_id, cc2, ep0_mps);
			kb_disable_slot(slot_id);
			return false;
		}
	}

	/*
	 * For Full-Speed devices, read first 8 bytes of Device Descriptor to check bMaxPacketSize0
	 * and update EP0 MaxPacketSize via EVALUATE_CONTEXT before multi-packet transfers.
	 */
	if (speed == XHCI_SPEED_FULL) {
		uint8_t dev8[8] = {0};
		if (kb_control_transfer(slot_id, xhci_trb_get_descriptor(USB_DESC_DEVICE, 0u, 0u, 8u),
		    dev8, sizeof(dev8), true)) {
			uint8_t real_mps = dev8[7];
			if ((real_mps == 8u || real_mps == 16u || real_mps == 32u || real_mps == 64u) &&
			    real_mps != ep0_mps) {
				ep0_mps = real_mps;
				xhci_build_eval_ep0_mps_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF),
				    csz, ep0_mps);
				kb_dma_sync(KB_DMA_INPUT_CTX_OFF, 4096u);
				if (!kb_send_command(xhci_trb_evaluate_ctx(kb_dma_pa + KB_DMA_INPUT_CTX_OFF, slot_id), &comp)) {
					hakios_say("xiaomi_kb: EVALUATE_CONTEXT(mps=%u) failed\n", ep0_mps);
					kb_disable_slot(slot_id);
					return false;
				}
			}
		}
	}

	/* GET_DESCRIPTOR (Device, 18 bytes). */
	uint8_t dev_desc[18] = {0};
	if (!kb_control_transfer(slot_id, xhci_trb_get_descriptor(USB_DESC_DEVICE, 0u, 0u, 18u),
	    dev_desc, sizeof(dev_desc), true)) {
		hakios_say("xiaomi_kb: GET_DESCRIPTOR(Device) failed\n");
		kb_disable_slot(slot_id);
		return false;
	}
	uint16_t vid = (uint16_t)dev_desc[8] | ((uint16_t)dev_desc[9] << 8);
	uint16_t pid = (uint16_t)dev_desc[10] | ((uint16_t)dev_desc[11] << 8);

	if (dev_desc[0] != sizeof(dev_desc) || dev_desc[1] != USB_DESC_DEVICE ||
	    vid != 0x3206u || pid != 0x3ffcu) {
		kb_disable_slot(slot_id);
		return false;
	}

	/* GET_DESCRIPTOR (Configuration header 9 bytes, then full configuration). */
	uint8_t cfg_hdr[9] = {0};
	if (!kb_control_transfer(slot_id, xhci_trb_get_descriptor(USB_DESC_CONFIGURATION, 0u, 0u, 9u),
	    cfg_hdr, sizeof(cfg_hdr), true)) {
		hakios_say("xiaomi_kb: GET_DESCRIPTOR(Config hdr) failed\n");
		kb_disable_slot(slot_id);
		return false;
	}
	uint16_t total_len = (uint16_t)cfg_hdr[2] | ((uint16_t)cfg_hdr[3] << 8);
	if (total_len < 9u || total_len > 512u) {
		total_len = total_len > 512u ? 512u : 9u;
	}
	memset(kb_cfg_buf, 0, sizeof(kb_cfg_buf));
	if (!kb_control_transfer(slot_id, xhci_trb_get_descriptor(USB_DESC_CONFIGURATION, 0u, 0u, total_len),
	    kb_cfg_buf, total_len, true)) {
		hakios_say("xiaomi_kb: GET_DESCRIPTOR(Config %u bytes) failed\n", total_len);
		kb_disable_slot(slot_id);
		return false;
	}

	struct usb_hid_kbd_endpoint ep = usb_parse_hid_keyboard_config(kb_cfg_buf, total_len);
	if (!ep.found || !ep.is_boot_kbd || ep.interface_num != 0u) {
		hakios_say("xiaomi_kb: USB %04x:%04x has no HID Interrupt IN endpoint\n", vid, pid);
		kb_disable_slot(slot_id);
		return false;
	}

	/* SET_CONFIGURATION. */
	if (!kb_control_transfer(slot_id, xhci_trb_set_configuration(ep.config_value), NULL, 0u, false)) {
		hakios_say("xiaomi_kb: SET_CONFIGURATION(%u) failed\n", ep.config_value);
		kb_disable_slot(slot_id);
		return false;
	}

	/*
	 * Match Linux usbhid / Windows HID enumeration: send SET_IDLE(0) and fetch the HID Report
	 * Descriptor (GET_DESCRIPTOR 0x22) for EVERY HID interface, staying in Report Protocol (do
	 * NOT force Boot Protocol).  Nanosic WN8030 MCU (3206:3ffc) verifies that all 4 HID Report
	 * Descriptors were fetched (enum mask 0x9e07) before enabling input reports and stopping its
	 * 7.5s reconnect watchdog.
	 */
	struct usb_hid_iface hid_ifaces[8];
	size_t hid_iface_count = usb_parse_hid_interfaces(kb_cfg_buf, total_len, hid_ifaces, 8u);
	unsigned rdesc_mask = 0;
	bool have_kbd_layout = false;
	uint8_t query_ep = 0, query_interval = 0;
	uint16_t query_mps = 0;
	uint8_t kbd_report_id = 0;
	struct usb_hid_led_desc led_desc = {0};
	uint8_t led_iface = ep.interface_num;
	uint8_t led_out_ep = ep.out_ep_addr;
	uint16_t led_out_mps = ep.out_max_packet_size;
	uint8_t led_out_iv = ep.out_interval;
	for (size_t i = 0; i < hid_iface_count; i++) {
		uint8_t ifn = hid_ifaces[i].interface_num;
		uint16_t rlen = hid_ifaces[i].report_desc_len;
		if (rlen == 0) {
			rlen = 64u;
		}
		if (rlen > sizeof(kb_rdesc_buf)) {
			rlen = (uint16_t)sizeof(kb_rdesc_buf);
		}
		if (rlen > KB_DMA_CTRL_BUF_SIZE) {
			rlen = KB_DMA_CTRL_BUF_SIZE;
		}
		(void)kb_control_transfer(slot_id, xhci_trb_hid_set_idle(ifn, 0u, 0u), NULL, 0u, false);
		memset(kb_rdesc_buf, 0, rlen);
		if (kb_control_transfer(slot_id, xhci_trb_hid_get_report_desc(ifn, rlen), kb_rdesc_buf, rlen, true)) {
			if (ifn <= KB_POGO_NOTIFY_IF && kb_rdesc_buf[0] != 0 && kb_rdesc_buf[rlen - 1u] == 0xc0u) {
				rdesc_mask |= 1u << ifn;
			}
			if (ifn == KB_POGO_COMMAND_IF) {
				query_ep = hid_ifaces[i].out_ep_addr;
				query_interval = hid_ifaces[i].out_interval;
				query_mps = hid_ifaces[i].out_max_packet_size;
			}
			struct usb_hid_led_desc parsed_led = usb_hid_parse_led_output(kb_rdesc_buf, rlen);
			if (ifn == ep.interface_num) {
				struct usb_hid_kbd_layout layout = usb_hid_parse_kbd_layout(kb_rdesc_buf, rlen);
				have_kbd_layout = layout.found;
				kbd_report_id = layout.report_id;
				if (parsed_led.found) {
					led_desc = parsed_led;
					led_iface = ifn;
					led_out_ep = hid_ifaces[i].out_ep_addr;
					led_out_mps = hid_ifaces[i].out_max_packet_size;
					led_out_iv = hid_ifaces[i].out_interval;
				} else {
					hakios_say("xiaomi_kb: kbd rdesc iface=%u (%uB): %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
					    ifn, rlen,
					    rlen > 0 ? kb_rdesc_buf[0] : 0u, rlen > 1 ? kb_rdesc_buf[1] : 0u,
					    rlen > 2 ? kb_rdesc_buf[2] : 0u, rlen > 3 ? kb_rdesc_buf[3] : 0u,
					    rlen > 4 ? kb_rdesc_buf[4] : 0u, rlen > 5 ? kb_rdesc_buf[5] : 0u,
					    rlen > 6 ? kb_rdesc_buf[6] : 0u, rlen > 7 ? kb_rdesc_buf[7] : 0u,
					    rlen > 8 ? kb_rdesc_buf[8] : 0u, rlen > 9 ? kb_rdesc_buf[9] : 0u,
					    rlen > 10 ? kb_rdesc_buf[10] : 0u, rlen > 11 ? kb_rdesc_buf[11] : 0u,
					    rlen > 12 ? kb_rdesc_buf[12] : 0u, rlen > 13 ? kb_rdesc_buf[13] : 0u,
					    rlen > 14 ? kb_rdesc_buf[14] : 0u, rlen > 15 ? kb_rdesc_buf[15] : 0u);
				}
			} else if (ifn < KB_POGO_COMMAND_IF && parsed_led.found && !led_desc.found) {
				led_desc = parsed_led;
				led_iface = ifn;
				led_out_ep = hid_ifaces[i].out_ep_addr;
				led_out_mps = hid_ifaces[i].out_max_packet_size;
				led_out_iv = hid_ifaces[i].out_interval;
			}
		} else {
			hakios_say("xiaomi_kb: GET_DESCRIPTOR(HID Report iface=%u len=%u) failed\n", ifn, rlen);
		}
	}
	if (kb_transfer_timed_out || rdesc_mask != 0x0fu || !have_kbd_layout || query_ep == 0 ||
	    query_mps < sizeof(kb_pogo_query) || query_mps > 64u) {
		hakios_say("xiaomi_kb: MCU descriptors unsupported (mask=0x%02x query_ep=0x%02x mps=%u)\n",
		    rdesc_mask, query_ep, query_mps);
		kb_disable_slot(slot_id);
		return false;
	}
	if (!led_desc.found) {
		led_desc.report_id = kbd_report_id;
		led_desc.num_bit = 0u;
		led_desc.caps_bit = 1u;
		led_desc.scroll_bit = 2u;
		led_desc.report_bytes = 1u;
	}

	/* Configure Interrupt IN endpoint (and Interrupt OUT if present for LED output reports). */
	xhci_ring_init(&kb_int_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_INT_RING_OFF),
	    kb_dma_pa + KB_DMA_INT_RING_OFF, KB_RING_TRBS);
	uint16_t report_len = ep.max_packet_size > 64u ? 64u : ep.max_packet_size;
	uint16_t out_mps = led_out_mps > 64u ? 64u : led_out_mps;
	uint8_t out_dci = 0;
	if (led_out_ep != 0 && out_mps > 0) {
		xhci_ring_init(&kb_int_out_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_INT_OUT_RING_OFF),
		    kb_dma_pa + KB_DMA_INT_OUT_RING_OFF, KB_RING_TRBS);
		out_dci = xhci_ep_dci(led_out_ep);
		if (out_dci < 2u || out_dci == xhci_ep_dci(ep.ep_addr)) {
			out_dci = 0;
			led_out_ep = 0;
		}
	}
	if (!xhci_build_configure_int_in_out_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF), csz,
	    (uint8_t)(port_idx + 1u), speed,
	    ep.ep_addr, report_len, ep.interval, kb_dma_pa + KB_DMA_INT_RING_OFF,
	    led_out_ep, out_mps, led_out_iv, out_dci ? (kb_dma_pa + KB_DMA_INT_OUT_RING_OFF) : 0ull)) {
		kb_disable_slot(slot_id);
		return false;
	}
	struct {
		uint8_t iface;
		uint8_t ep_addr;
		uint8_t dci;
		uint16_t mps;
		bool pending;
		bool dead;
	} aux_eps[KB_MAX_AUX_EPS];
	size_t aux_count = 0;
	bool have_reply_ep = false;
	for (size_t i = 0; i < hid_iface_count && aux_count < KB_MAX_AUX_EPS; i++) {
		uint8_t aep = hid_ifaces[i].in_ep_addr;
		uint16_t amps = hid_ifaces[i].in_max_packet_size;
		if (aep == 0 || aep == ep.ep_addr || amps == 0) {
			continue;
		}
		if (amps > 64u) {
			amps = 64u;
		}
		xhci_ring_init(&kb_aux_rings[aux_count],
		    (struct xhci_trb *)(kb_dma_va + KB_DMA_AUX_RING_OFF(aux_count)),
		    kb_dma_pa + KB_DMA_AUX_RING_OFF(aux_count), KB_RING_TRBS);
		if (xhci_add_int_ep_to_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF), csz, speed,
		    aep, amps, hid_ifaces[i].in_interval, kb_dma_pa + KB_DMA_AUX_RING_OFF(aux_count))) {
			aux_eps[aux_count].iface = hid_ifaces[i].interface_num;
			if (aux_eps[aux_count].iface == KB_POGO_COMMAND_IF && amps == KB_POGO_FRAME_SIZE) {
				have_reply_ep = true;
			}
			aux_eps[aux_count].ep_addr = aep;
			aux_eps[aux_count].dci = xhci_ep_dci(aep);
			aux_eps[aux_count].mps = amps;
			aux_eps[aux_count].pending = false;
			aux_eps[aux_count].dead = false;
			kb_dma_sync(KB_DMA_AUX_RING_OFF(aux_count), KB_RING_TRBS * sizeof(struct xhci_trb));
			aux_count++;
		}
	}
	xhci_ring_init(&kb_query_ring, (struct xhci_trb *)(kb_dma_va + KB_DMA_QUERY_RING_OFF),
	    kb_dma_pa + KB_DMA_QUERY_RING_OFF, KB_RING_TRBS);
	if (!have_reply_ep ||
	    !xhci_add_int_ep_to_ctx((void *)(kb_dma_va + KB_DMA_INPUT_CTX_OFF), csz, speed,
	    query_ep, query_mps, query_interval, kb_dma_pa + KB_DMA_QUERY_RING_OFF)) {
		hakios_say("xiaomi_kb: MCU query endpoints unavailable\n");
		kb_disable_slot(slot_id);
		return false;
	}
	kb_dma_sync(KB_DMA_INPUT_CTX_OFF, 4096u);
	kb_dma_sync(KB_DMA_INT_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
	kb_dma_sync(KB_DMA_QUERY_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
	if (out_dci != 0) {
		kb_dma_sync(KB_DMA_INT_OUT_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
	}

	if (!kb_send_command(xhci_trb_configure_ep(kb_dma_pa + KB_DMA_INPUT_CTX_OFF, slot_id), &comp)) {
		hakios_say("xiaomi_kb: CONFIGURE_ENDPOINT(0x%02x/0x%02x aux=%u) failed\n",
		    ep.ep_addr, led_out_ep, (unsigned)aux_count);
		kb_disable_slot(slot_id);
		return false;
	}

	uint8_t dci = xhci_ep_dci(ep.ep_addr);
	hakios_say("xiaomi_kb: connected %04x:%04x (slot=%u iface=%u ep=0x%02x mps=%u boot=%u rdesc=0x%02x rptid=0x%02x aux=%u)\n",
	    vid, pid, slot_id, ep.interface_num, ep.ep_addr, report_len, (unsigned)ep.is_boot_kbd,
	    rdesc_mask, kbd_report_id, (unsigned)aux_count);
	hakios_say("xiaomi_kb: LED desc found=%u iface=%u rptid=0x%02x caps_bit=%u bytes=%u out_ep=0x%02x\n",
	    (unsigned)led_desc.found, led_iface, led_desc.report_id, led_desc.caps_bit,
	    led_desc.report_bytes, led_out_ep);

	struct kb_pogo_gate gate = {0};
	struct kb_deferred deferred = {0};
	enum kb_pogo_status notification = KB_POGO_INVALID;
	uint64_t next_query = 0;
	uint64_t reply_by = 0;
	bool query_obsolete = false;
	unsigned logged_rejections = 0;
	struct usb_hid_kbd_state kbd_state = {0};
	uint32_t op = kb_xhci.caplength;
	bool pending_trb = false;
	unsigned led_log_budget = 12u;
	enum kb_led_transport led_xport = KB_LED_XPORT_AUTO;
	uint32_t applied_leds = 0xffffffffu;
	const char *disc_reason = "port detached";
	uint32_t disc_info = 0;

	for (;;) {
		/* Check if USB30_SEC bridge is still enumerated on root port. */
		uint32_t portsc = rd(kb_usb1 + op + XHCI_OP_PORTSC(port_idx));
		if ((portsc & XHCI_PORTSC_CCS) == 0) {
			disc_reason = "CCS=0";
			disc_info = portsc;
			break;
		}

		if (!pending_trb) {
			memset((void *)(kb_dma_va + KB_DMA_HID_BUF_OFF), 0, report_len);
			kb_dma_sync(KB_DMA_HID_BUF_OFF, report_len);
			if (!xhci_ring_push(&kb_int_ring,
			    xhci_trb_normal(kb_dma_pa + KB_DMA_HID_BUF_OFF, report_len, true))) {
				disc_reason = "ring push failed";
				break;
			}
			kb_dma_sync(KB_DMA_INT_RING_OFF, KB_RING_TRBS * sizeof(struct xhci_trb));
			kb_ring_doorbell(slot_id, dci);
			pending_trb = true;
		}
		for (size_t ai = 0; ai < aux_count; ai++) {
			if (!aux_eps[ai].pending && !aux_eps[ai].dead) {
				uint32_t boff = KB_DMA_AUX_BUF_OFF(ai);
				memset((void *)(kb_dma_va + boff), 0, aux_eps[ai].mps);
				kb_dma_sync(boff, aux_eps[ai].mps);
				if (xhci_ring_push(&kb_aux_rings[ai],
				    xhci_trb_normal(kb_dma_pa + boff, aux_eps[ai].mps, true))) {
					kb_dma_sync(KB_DMA_AUX_RING_OFF(ai), KB_RING_TRBS * sizeof(struct xhci_trb));
					kb_ring_doorbell(slot_id, aux_eps[ai].dci);
					aux_eps[ai].pending = true;
				}
			}
		}

		enum kb_pogo_status reply = KB_POGO_INVALID;
		uint8_t flags = 0;
		struct xhci_trb ev;
		size_t deferred_index = 0;
		for (;;) {
			if (deferred_index < deferred.count) {
				ev = deferred.event[deferred_index++];
			} else if (!kb_pop_event(&ev)) {
				break;
			}
			uint32_t type = (ev.control & XHCI_TRB_TYPE_MASK) >> XHCI_TRB_TYPE_SHIFT;
			if (type == XHCI_TRB_TYPE_TRANSFER_EVENT) {
				uint8_t ev_slot = (uint8_t)((ev.control & XHCI_TRB_SLOT_MASK) >> XHCI_TRB_SLOT_SHIFT);
				uint8_t ev_dci = (uint8_t)((ev.control >> 16) & 0x1fu);
				uint32_t cc = (ev.status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT;
				if (ev_slot == slot_id && ev_dci == dci) {
					pending_trb = false;
					if (cc == XHCI_TRB_COMP_SUCCESS || cc == XHCI_TRB_COMP_SHORT_PACKET) {
						uint32_t resid = ev.status & 0xffffffu;
						size_t got = resid <= report_len ? (size_t)(report_len - resid) : 0u;
						kb_dma_sync(KB_DMA_HID_BUF_OFF, report_len);
						const uint8_t *rep = (const uint8_t *)(kb_dma_va + KB_DMA_HID_BUF_OFF);
						if (gate.attached) {
							usb_hid_kbd_process_report_id(&kbd_state,
							    rep, got, kbd_report_id, kb_post_key_cb, NULL);
						}
					} else {
						/* Fatal transfer error / stall -> re-enumerate. */
						disc_reason = "xfer err";
						disc_info = cc;
						goto disconnected;
					}
				} else if (ev_slot == slot_id) {
					for (size_t ai = 0; ai < aux_count; ai++) {
						if (ev_dci == aux_eps[ai].dci) {
							aux_eps[ai].pending = false;
							if (cc != XHCI_TRB_COMP_SUCCESS && cc != XHCI_TRB_COMP_SHORT_PACKET) {
								if (aux_eps[ai].iface == KB_POGO_COMMAND_IF) {
									disc_reason = "MCU reply endpoint error";
									disc_info = cc;
									goto disconnected;
								}
								aux_eps[ai].dead = true;
								hakios_say("xiaomi_kb: aux iface=%u ep=0x%02x stopped (cc=%u)\n",
								    aux_eps[ai].iface, aux_eps[ai].ep_addr, cc);
							} else {
								uint32_t resid = ev.status & 0xffffffu;
								size_t got = resid <= aux_eps[ai].mps ? (size_t)(aux_eps[ai].mps - resid) : 0u;
								uint32_t boff = KB_DMA_AUX_BUF_OFF(ai);
								kb_dma_sync(boff, aux_eps[ai].mps);
								const uint8_t *rep = (const uint8_t *)(kb_dma_va + boff);
								if (aux_eps[ai].iface == KB_POGO_COMMAND_IF &&
								    reply_by != 0 && now_us() / 1000u < reply_by) {
									reply = kb_pogo_parse(rep, got, KB_POGO_REPLY_ID);
									if (reply != KB_POGO_INVALID) {
										flags = rep[9];
									}
								} else if (aux_eps[ai].iface == KB_POGO_NOTIFY_IF) {
									enum kb_pogo_status status = kb_pogo_parse(rep, got, KB_POGO_NOTIFY_ID);
									if (status != KB_POGO_INVALID && status != notification) {
										notification = status;
										if ((status == KB_POGO_READY) == gate.attached) {
											gate.confirming = false;
											query_obsolete = true;
										}
										uint64_t due = now_us() / 1000u + KB_POGO_DEBOUNCE_MS;
										if (due < next_query) {
											next_query = due;
										}
									}
								}
							}
							break;
						}
					}
				}
			}
		}

		deferred.count = 0;
		uint64_t now = now_us() / 1000u;
		if (reply_by != 0 && (reply != KB_POGO_INVALID || now >= reply_by)) {
			reply_by = 0;
			const char *reason = reply == KB_POGO_INVALID ? "MCU timeout" : "MCU A2";
			if (!query_obsolete || (reply == KB_POGO_READY) == gate.attached) {
				if (kb_pogo_confirm(&gate, reply, now)) {
					kb_publish_pogo(gate.attached, &kbd_state, reason, flags);
					applied_leds = 0xffffffffu;
				}
			}
			if (!gate.attached && reply != KB_POGO_READY &&
			    (logged_rejections & (1u << reply)) == 0 && kb_pogo_log_budget != 0) {
				logged_rejections |= 1u << reply;
				kb_pogo_log_budget--;
				hakios_say("xiaomi_kb: pogo withheld (%s flags=0x%02x)\n", reason, flags);
			}
			if (gate.confirming) {
				next_query = gate.confirm_at;
			}
		}

		uint32_t want_leds = hakios_kbd_leds_get();
		if (reply_by == 0 && now >= next_query) {
			query_obsolete = false;
			if (!kb_int_out_transfer(slot_id, xhci_ep_dci(query_ep), &kb_query_ring,
			    KB_DMA_QUERY_RING_OFF, KB_DMA_QUERY_BUF_OFF, kb_pogo_query,
			    sizeof(kb_pogo_query), &deferred)) {
				disc_reason = "MCU query transfer failed";
				break;
			}
			now = now_us() / 1000u;
			reply_by = now + KB_POGO_REPLY_MS;
			next_query = now + KB_POGO_POLL_MS;
		} else if (reply_by == 0 && gate.attached && want_leds != applied_leds) {
			(void)kb_send_led_report(slot_id, led_iface, &led_desc, out_dci,
			    (uint8_t)want_leds, &led_xport, &deferred, &led_log_budget);
			if (kb_transfer_timed_out) {
				disc_reason = "LED transfer timeout";
				break;
			}
			applied_leds = want_leds;
		}

		if (hakios_display_dark()) {
			hakios_display_sleep_ms(150u);
		} else {
			delay_for_interval(KB_POLL_ACTIVE_MS, NSEC_PER_MSEC);
		}
	}

disconnected:
	if (gate.attached) {
		kb_publish_pogo(false, &kbd_state, disc_reason, 0);
	}
	if (kb_pogo_log_budget != 0) {
		kb_pogo_log_budget--;
		hakios_say("xiaomi_kb: disconnected (slot=%u reason=%s info=0x%x)\n",
		    slot_id, disc_reason, disc_info);
	}
	kb_disable_slot(slot_id);
	return (rd(kb_usb1 + op + XHCI_OP_PORTSC(port_idx)) & XHCI_PORTSC_CCS) == 0;
}

static void
kb_thread(void *arg __unused, wait_result_t result __unused)
{
	thread_set_thread_name(current_thread(), "nabu xiaomi keyboard");

	kb_power_on_gpios();
	if (!kb_init_controller()) {
		return;
	}

	uint32_t op = kb_xhci.caplength;
	unsigned idle_ticks = 0;
	unsigned fail_streak = 0;
	for (;;) {
		bool found = false;
		for (uint8_t p = 0; p < kb_xhci.max_ports; p++) {
			uint32_t portsc = rd(kb_usb1 + op + XHCI_OP_PORTSC(p));
			if ((portsc & XHCI_PORTSC_CCS) != 0) {
				found = true;
				idle_ticks = 0;
				bool clean = kb_run_connected_session(p);
				if (kb_slot_teardown_failed) {
					hakios_say("xiaomi_kb: slot teardown failed; polling stopped\n");
					return;
				}
				if (clean) {
					fail_streak = 0;
					delay_for_interval(250u, NSEC_PER_MSEC);
				} else {
					if (fail_streak < 5u) {
						fail_streak++;
					}
					delay_for_interval(fail_streak * 1000u, NSEC_PER_MSEC);
				}
				break;
			}
		}
		if (!found) {
			fail_streak = 0;
			idle_ticks++;
			if (idle_ticks == 4u || idle_ticks == 20u) {
				for (uint8_t p = 0; p < kb_xhci.max_ports; p++) {
					uint32_t portsc = rd(kb_usb1 + op + XHCI_OP_PORTSC(p));
					struct xhci_port_status st = xhci_decode_portsc(portsc);
					hakios_say("xiaomi_kb: idle(%u) port %u PORTSC=0x%08x (CCS=%u PP=%u PLS=%u SPD=%u) irq41=%u\n",
					    idle_ticks, p + 1u, portsc, (unsigned)st.connected,
					    (unsigned)st.powered, st.link_state, st.speed,
					    (unsigned)gpio_get(KB_GPIO_IN_IRQ));
				}
			}
			if (hakios_display_dark()) {
				hakios_display_sleep_ms(2000u);
			} else {
				delay_for_interval(KB_POLL_IDLE_MS, NSEC_PER_MSEC);
			}
		}
	}
}

void
hakios_xiaomi_kb_init(void)
{
	uint32_t enabled = 1u;
	if (PE_parse_boot_argn("xiaomi_kb", &enabled, sizeof(enabled)) && enabled == 0) {
		hakios_say("xiaomi_kb: disabled by boot-arg xiaomi_kb=0\n");
		return;
	}
	const struct hakios_board *board = hakios_board();
	if (board == NULL || strcmp(board->name, "nabu") != 0) {
		return;
	}
	if (board->pins.tlmm == 0) {
		hakios_say("xiaomi_kb: TLMM base unavailable\n");
		return;
	}

	kb_tlmm = ml_io_map(board->pins.tlmm, TLMM_SIZE);
	kb_gcc = ml_io_map(SM8150_GCC_BASE, SM8150_GCC_SIZE);
	kb_phy = ml_io_map(SM8150_HSPHY1_BASE, SM8150_HSPHY1_SIZE);
	kb_phy0 = ml_io_map(SM8150_QUSB2_PHY_BASE, SM8150_QUSB2_PHY_SIZE);
	kb_usb0 = ml_io_map(SM8150_USB0_BASE, 0x10000u);
	kb_usb1 = ml_io_map(SM8150_USB1_BASE, SM8150_USB1_SIZE);
	if (kb_tlmm == 0 || kb_gcc == 0 || kb_phy == 0 || kb_usb1 == 0) {
		hakios_say("xiaomi_kb: MMIO map failed\n");
		return;
	}

	thread_t thread;
	if (kernel_thread_start(kb_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		hakios_say("xiaomi_kb: could not start keyboard thread\n");
	}
}
