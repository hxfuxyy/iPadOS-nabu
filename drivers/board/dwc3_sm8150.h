#ifndef HAKIOS_DWC3_SM8150_H
#define HAKIOS_DWC3_SM8150_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SM8150_GCC_BASE             0x00100000UL
#define SM8150_GCC_SIZE             0x00020000UL
#define SM8150_USB0_BASE            0x0a600000UL
#define SM8150_USB0_SIZE            0x00100000UL
#define SM8150_USB0_DWC3_OFFSET     0x0000c100u
#define SM8150_USB0_QSCRATCH_BASE   0x0a6f8800UL
#define SM8150_QUSB2_PHY_BASE       0x088e2000UL
#define SM8150_QUSB2_PHY_SIZE       0x00001000UL
#define SM8150_USB0_PHY_RCAL        0x007801f8UL
#define SM8150_USB0_PHY_RCAL_MASK   0x01e00000u

/* Secondary USB3 controller (USB30_SEC) — dedicated to nabu magnetic pogo-pin keyboard. */
#define SM8150_USB1_BASE            0x0a800000UL
#define SM8150_USB1_SIZE            0x00100000UL
#define SM8150_USB1_QSCRATCH_BASE   0x0a8f8800UL
#define SM8150_HSPHY1_BASE          0x088e3000UL
#define SM8150_HSPHY1_SIZE          0x00001000UL

#define GCC_USB30_PRIM_BCR          0x0f000u
#define GCC_USB30_PRIM_GDSCR        0x0f004u
#define GCC_USB30_PRIM_MASTER_CBCR  0x0f010u
#define GCC_USB30_PRIM_SLEEP_CBCR   0x0f014u
#define GCC_USB30_PRIM_MOCK_UTMI_CBCR 0x0f018u
#define GCC_USB30_PRIM_MASTER_CMD_RCGR 0x0f01cu
#define GCC_USB30_PRIM_MASTER_CFG_RCGR 0x0f020u
#define GCC_USB30_PRIM_MASTER_M        0x0f024u
#define GCC_USB30_PRIM_MASTER_N        0x0f028u
#define GCC_USB30_PRIM_MASTER_D        0x0f02cu
#define GCC_USB30_PRIM_MOCK_UTMI_CMD_RCGR 0x0f034u
#define GCC_USB3_PRIM_PHY_AUX_CBCR  0x0f050u
#define GCC_USB3_PRIM_PHY_COM_AUX_CBCR 0x0f054u
#define GCC_USB3_PRIM_PHY_PIPE_CBCR 0x0f058u
#define GCC_USB3_PRIM_PHY_AUX_CMD_RCGR 0x0f05cu
#define GCC_CFG_NOC_USB3_PRIM_AXI_CBCR 0x0f078u
#define GCC_AGGRE_USB3_PRIM_AXI_CBCR 0x0f07cu
#define GCC_QUSB2PHY_PRIM_BCR       0x12000u
#define GCC_USB30_PRIM_MASTER_CFG_200MHZ 0x00000105u

/* SM8150 GCC_USB30_SEC offsets (exact +0x1000 stride from PRIM; verified against nabu boot.img). */
#define GCC_USB30_SEC_BCR           0x10000u
#define GCC_USB30_SEC_GDSCR         0x10004u
#define GCC_USB30_SEC_MASTER_CBCR   0x10010u
#define GCC_USB30_SEC_SLEEP_CBCR    0x10014u
#define GCC_USB30_SEC_MOCK_UTMI_CBCR 0x10018u
#define GCC_USB30_SEC_MASTER_CMD_RCGR 0x1001cu
#define GCC_USB30_SEC_MASTER_CFG_RCGR 0x10020u
#define GCC_USB30_SEC_MASTER_M        0x10024u
#define GCC_USB30_SEC_MASTER_N        0x10028u
#define GCC_USB30_SEC_MASTER_D        0x1002cu
#define GCC_RCGR_CMD_UPDATE           (1u << 0)
#define GCC_USB30_SEC_MOCK_UTMI_CMD_RCGR 0x10034u
#define GCC_USB3_SEC_PHY_AUX_CBCR   0x10050u
#define GCC_USB3_SEC_PHY_COM_AUX_CBCR 0x10054u
#define GCC_USB3_SEC_PHY_PIPE_CBCR  0x10058u
#define GCC_USB3_SEC_PHY_AUX_CMD_RCGR 0x1005cu

/* Qualcomm DWC3 QSCRATCH wrapper (0x0a6f8800 / 0x0a8f8800, offset 0xf8800 inside USBx). */
#define QSCRATCH_GENERAL_CFG        0xf8808u
#define QSCRATCH_HS_PHY_CTRL        0xf8810u
#define QSCRATCH_SS_PHY_CTRL        0xf8830u
#define QSCRATCH_HS_VBUS_OVERRIDE   ((1u << 20) | (1u << 28))
#define QSCRATCH_SS_PWR_PRESENT     (1u << 24)
#define QSCRATCH_PIPE_UTMI_CLK_SEL  (1u << 0)
#define QSCRATCH_PIPE3_PHYSTATUS_SW (1u << 3)
#define QSCRATCH_PIPE_UTMI_CLK_DIS  (1u << 8)
#define GCC_CFG_NOC_USB3_SEC_AXI_CBCR 0x10078u
#define GCC_AGGRE_USB3_SEC_AXI_CBCR 0x1007cu
#define GCC_QUSB2PHY_SEC_BCR        0x12004u

/* SNPS Femto V2 HS USB2 PHY (qcom,usb-hsphy-snps-femto at 0x088e2000 / 0x088e3000). */
#define SNPS_HSPHY_UTMI_CTRL0       0x3cu
#define SNPS_HSPHY_UTMI_CTRL5       0x50u
#define SNPS_HSPHY_CTRL_COMMON0     0x54u
#define SNPS_HSPHY_CTRL_COMMON1     0x58u
#define SNPS_HSPHY_CTRL_COMMON2     0x5cu
#define SNPS_HSPHY_CTRL1            0x60u
#define SNPS_HSPHY_CTRL2            0x64u
#define SNPS_HSPHY_PARAM_OVRD1      0x70u
#define SNPS_HSPHY_PARAM_OVRD2      0x74u
#define SNPS_HSPHY_CFG0             0x94u
#define SNPS_HSPHY_REFCLK_CTRL      0xa0u
#define SNPS_HSPHY_RTUNE_SEL        0xb4u
#define SNPS_HSPHY_RTUNE_EXTERNAL   (1u << 0)

#define SNPS_HSPHY_SLEEPM           (1u << 0)
#define SNPS_HSPHY_POR              (1u << 1)
#define SNPS_HSPHY_SIDDQ            (1u << 2)
#define SNPS_HSPHY_RETENABLEN       (1u << 3)
#define SNPS_HSPHY_FSEL_MASK        (7u << 4)
#define SNPS_HSPHY_FSEL_19P2MHZ     (0u << 4) /* SM8150 Femto V1 (verified from nabu boot.img 0x888334) */
#define SNPS_HSPHY_VBUSVLDEXTSEL0   (1u << 4)
#define SNPS_HSPHY_PLLBTUNE         (1u << 5)
#define SNPS_HSPHY_VREGBYPASS       (1u << 0)
#define SNPS_HSPHY_VBUSVLDEXT0      (1u << 0)
#define SNPS_HSPHY_USB2_SUSPEND_N   (1u << 2)
#define SNPS_HSPHY_USB2_SUSPEND_N_SEL (1u << 3)
#define SNPS_HSPHY_CMN_CTRL_OVRD_EN (1u << 1)
#define SNPS_HSPHY_REFCLK_MASK      0x3u
#define SNPS_HSPHY_CLKCORE          (1u << 1)

#define GCC_BCR_BLK_ARES            (1u << 0)
#define GCC_GDSCR_SW_COLLAPSE       (1u << 0)
#define GCC_GDSCR_PWR_ON            (1u << 31)
#define GCC_CBCR_CLK_ENABLE         (1u << 0)
#define GCC_CBCR_CLK_OFF            (1u << 31)

#define DWC3_GSBUSCFG0              0xc100u
#define DWC3_GSBUSCFG1              0xc104u
#define DWC3_GCTL                   0xc110u
#define DWC3_GSTS                   0xc118u
#define DWC3_GUCTL1                 0xc11cu
#define DWC3_GSNPSID                0xc120u
#define DWC3_VER_NUMBER             0xc1a0u
#define DWC3_VER_TYPE               0xc1a4u
#define DWC3_GUSB2PHYCFG0           0xc200u
#define DWC3_GUSB3PIPECTL0          0xc2c0u
#define DWC3_GFLADJ                 0xc630u
#define DWC3_GUCTL3                 0xc60cu
#define DWC3_GFLADJ_SM8150_DEFAULT  0x8c80c8a0u

#define DWC3_GCTL_DSBLCLKGTNG       (1u << 0)
#define DWC3_GCTL_SCALEDOWN_MASK    (3u << 4)
#define DWC3_GCTL_CORESOFTRESET     (1u << 11)
#define DWC3_GCTL_PRTCAPDIR_SHIFT   12u
#define DWC3_GCTL_PRTCAPDIR_MASK    (3u << 12)
#define DWC3_GCTL_PRTCAP_HOST       1u
#define DWC3_GCTL_PRTCAP_DEVICE     2u
#define DWC3_GCTL_PRTCAP_OTG        3u

#define DWC3_GSTS_CURMOD_MASK       0x3u
#define DWC3_GSTS_CURMOD_DEVICE     0u
#define DWC3_GSTS_CURMOD_HOST       1u

#define DWC3_GSNPSID_MASK           0xffff0000u
#define DWC3_GSNPSID_DWC3           0x55330000u
#define DWC3_GSNPSID_DWC31          0x33310000u
#define DWC3_GSNPSID_DWC32          0x33320000u
#define DWC31_REVISION_170A         0x3137302au
#define DWC31_VER_TYPE_GA           0x67612a2au
#define DWC31_GUCTL1_IP_GAP_ADD_ON  (1u << 21)
#define DWC31_GUCTL3_USB20_RETRY_DISABLE (1u << 16)

#define DWC3_GUSB2PHYCFG_PHYIF      (1u << 3)
#define DWC3_GUSB2PHYCFG_SUSPHY     (1u << 6)
#define DWC3_GUSB2PHYCFG_ENBLSLPM   (1u << 8)
#define DWC3_GUSB2PHYCFG_USBTRDTIM_SHIFT 10u
#define DWC3_GUSB2PHYCFG_USBTRDTIM_MASK  (0xfu << 10)
#define DWC3_GUSB2PHYCFG_PHYSOFTRST (1u << 31)
#define DWC3_GUSB3PIPECTL_SUSPHY    (1u << 17)
#define DWC3_GUSB3PIPECTL_PHYSOFTRST (1u << 31)

#define QUSB2PHY_PLL_ANALOG_CONTROLS_TWO 0x04u
#define QUSB2PHY_PLL_CMODE          0x2cu
#define QUSB2PHY_PLL_STATUS         0x38u
#define QUSB2PHY_PLL_LOCK           (1u << 5)
#define QUSB2PHY_PORT_TUNE1         0x80u
#define QUSB2PHY_PORT_TUNE2         0x84u
#define QUSB2PHY_PORT_TUNE3         0x88u
#define QUSB2PHY_PORT_TUNE4         0x8cu
#define QUSB2PHY_PORT_TUNE5         0x90u
#define QUSB2PHY_PLL_DIGITAL_TIMERS_TWO 0xb4u
#define QUSB2PHY_PLL_LOCK_DELAY     0x184u
#define QUSB2PHY_PLL_CLOCK_INVERTERS 0x18cu
#define QUSB2PHY_PLL_BIAS_CONTROL_1 0x194u
#define QUSB2PHY_PLL_BIAS_CONTROL_2 0x198u
#define QUSB2PHY_PWR_CTRL1          0x210u
#define QUSB2PHY_PWR_CTRL1_PWR_DOWN (1u << 0)
#define QUSB2PHY_PWR_CTRL2          0x214u
#define QUSB2PHY_IMP_CTRL1          0x220u
#define QUSB2PHY_IMP_CTRL2          0x224u
#define QUSB2PHY_INTR_CTRL          0x230u
#define QUSB2PHY_CHG_CTRL2          0x23cu

#define XHCI_CAP_CAPLENGTH          0x00u
#define XHCI_CAP_HCSPARAMS1         0x04u
#define XHCI_CAP_HCSPARAMS2         0x08u
#define XHCI_CAP_HCSPARAMS3         0x0cu
#define XHCI_CAP_HCCPARAMS1         0x10u
#define XHCI_CAP_DBOFF              0x14u
#define XHCI_CAP_RTSOFF             0x18u

#define XHCI_OP_USBCMD              0x00u
#define XHCI_OP_USBSTS              0x04u
#define XHCI_OP_PAGESIZE            0x08u
#define XHCI_OP_DNCTRL              0x14u
#define XHCI_OP_CRCR_LO             0x18u
#define XHCI_OP_CRCR_HI             0x1cu
#define XHCI_OP_DCBAAP_LO           0x30u
#define XHCI_OP_DCBAAP_HI           0x34u
#define XHCI_OP_CONFIG              0x38u
#define XHCI_OP_PORTSC(port)        (0x400u + 0x10u * (port))
#define XHCI_OP_PORTPMSC(port)      (XHCI_OP_PORTSC(port) + 4u)

#define XHCI_CMD_RUN                (1u << 0)
#define XHCI_CMD_HCRST              (1u << 1)
#define XHCI_CMD_INTE               (1u << 2)
#define XHCI_CMD_HSEE               (1u << 3)

#define XHCI_STS_HCH                (1u << 0)
#define XHCI_STS_HSE                (1u << 2)
#define XHCI_STS_EINT               (1u << 3)
#define XHCI_STS_PCD                (1u << 4)
#define XHCI_STS_CNR                (1u << 11)

#define XHCI_PORTSC_CCS             (1u << 0)
#define XHCI_PORTSC_PED             (1u << 1)
#define XHCI_PORTSC_OCA             (1u << 3)
#define XHCI_PORTSC_PR              (1u << 4)
#define XHCI_PORTSC_PLS_SHIFT       5u
#define XHCI_PORTSC_PLS_MASK        (0xfu << 5)
#define XHCI_PORTSC_PP              (1u << 9)
#define XHCI_PORTSC_SPEED_SHIFT     10u
#define XHCI_PORTSC_SPEED_MASK      (0xfu << 10)
#define XHCI_PORTSC_CSC             (1u << 17)
#define XHCI_PORTSC_PRC             (1u << 21)

#define XHCI_SPEED_FULL             1u
#define XHCI_SPEED_LOW              2u
#define XHCI_SPEED_HIGH             3u
#define XHCI_SPEED_SUPER            4u

typedef uint32_t (*dwc3_read32_fn)(void *ctx, uint32_t offset);
typedef void (*dwc3_write32_fn)(void *ctx, uint32_t offset, uint32_t value);

struct dwc3_mmio {
	dwc3_read32_fn read32;
	dwc3_write32_fn write32;
	void *ctx;
};

static inline uint32_t
sm8150_usb0_phy_rtune(uint32_t rtune, uint32_t rcal)
{
	if (rcal == UINT32_MAX) {
		return rtune;
	}
	return (rtune & ~SNPS_HSPHY_RTUNE_EXTERNAL) |
	    ((rcal & SM8150_USB0_PHY_RCAL_MASK) == 0 ? SNPS_HSPHY_RTUNE_EXTERNAL : 0u);
}

static inline uint32_t
dwc31_hs_host_guctl1(uint32_t guctl1, uint32_t revision)
{
	if (revision >= DWC31_REVISION_170A && revision != UINT32_MAX) {
		guctl1 |= DWC31_GUCTL1_IP_GAP_ADD_ON;
	}
	return guctl1;
}

static inline bool
dwc31_usb20_retry_quirk(uint32_t snpsid, uint32_t revision, uint32_t version_type)
{
	return (snpsid & DWC3_GSNPSID_MASK) == DWC3_GSNPSID_DWC31 &&
	    revision == DWC31_REVISION_170A && version_type == DWC31_VER_TYPE_GA;
}

struct xhci_probe_info {
	uint8_t caplength;
	uint16_t hciversion;
	uint8_t max_slots;
	uint16_t max_intrs;
	uint8_t max_ports;
	uint32_t hccparams1;
	uint32_t dboff;
	uint32_t rtsoff;
	uint32_t pagesize;
	uint32_t usbcmd;
	uint32_t usbsts;
};

struct xhci_port_status {
	bool connected;
	bool enabled;
	bool overcurrent;
	bool reset;
	bool powered;
	bool connect_change;
	bool reset_change;
	uint8_t link_state;
	uint8_t speed;
};

static inline uint32_t
dwc3_gctl_prtcap(uint32_t gctl)
{
	return (gctl & DWC3_GCTL_PRTCAPDIR_MASK) >> DWC3_GCTL_PRTCAPDIR_SHIFT;
}

static inline uint32_t
dwc3_gctl_with_prtcap(uint32_t gctl, uint32_t mode)
{
	return (gctl & ~DWC3_GCTL_PRTCAPDIR_MASK) |
	    ((mode & 0x3u) << DWC3_GCTL_PRTCAPDIR_SHIFT);
}

static inline uint8_t
xhci_caplength(uint32_t cap0)
{
	return (uint8_t)(cap0 & 0xffu);
}

static inline uint16_t
xhci_hciversion(uint32_t cap0)
{
	return (uint16_t)((cap0 >> 16) & 0xffffu);
}

static inline uint8_t
xhci_max_slots(uint32_t hcsparams1)
{
	return (uint8_t)(hcsparams1 & 0xffu);
}

static inline uint16_t
xhci_max_intrs(uint32_t hcsparams1)
{
	return (uint16_t)((hcsparams1 >> 8) & 0x7ffu);
}

static inline uint8_t
xhci_max_ports(uint32_t hcsparams1)
{
	return (uint8_t)((hcsparams1 >> 24) & 0xffu);
}

static inline struct xhci_port_status
xhci_decode_portsc(uint32_t portsc)
{
	struct xhci_port_status st = {
		.connected = (portsc & XHCI_PORTSC_CCS) != 0,
		.enabled = (portsc & XHCI_PORTSC_PED) != 0,
		.overcurrent = (portsc & XHCI_PORTSC_OCA) != 0,
		.reset = (portsc & XHCI_PORTSC_PR) != 0,
		.powered = (portsc & XHCI_PORTSC_PP) != 0,
		.connect_change = (portsc & XHCI_PORTSC_CSC) != 0,
		.reset_change = (portsc & XHCI_PORTSC_PRC) != 0,
		.link_state = (uint8_t)((portsc & XHCI_PORTSC_PLS_MASK) >> XHCI_PORTSC_PLS_SHIFT),
		.speed = (uint8_t)((portsc & XHCI_PORTSC_SPEED_MASK) >> XHCI_PORTSC_SPEED_SHIFT),
	};
	return st;
}

static inline bool
dwc3_set_host_mode(const struct dwc3_mmio *io, bool usbnet_active, uint32_t *snpsid_out)
{
	if (io == NULL || io->read32 == NULL || io->write32 == NULL || usbnet_active) {
		return false;
	}
	uint32_t snpsid = io->read32(io->ctx, DWC3_GSNPSID);
	if (snpsid_out != NULL) {
		*snpsid_out = snpsid;
	}
	uint32_t core_id = snpsid & DWC3_GSNPSID_MASK;
	if (core_id != DWC3_GSNPSID_DWC3 && core_id != DWC3_GSNPSID_DWC31 && core_id != DWC3_GSNPSID_DWC32) {
		return false;
	}
	uint32_t gctl = io->read32(io->ctx, DWC3_GCTL);
	uint32_t next = dwc3_gctl_with_prtcap(gctl, DWC3_GCTL_PRTCAP_HOST);
	io->write32(io->ctx, DWC3_GCTL, next);
	uint32_t check = io->read32(io->ctx, DWC3_GCTL);
	return dwc3_gctl_prtcap(check) == DWC3_GCTL_PRTCAP_HOST;
}

static inline bool
dwc3_set_device_mode(const struct dwc3_mmio *io)
{
	if (io == NULL || io->read32 == NULL || io->write32 == NULL) {
		return false;
	}
	uint32_t gctl = io->read32(io->ctx, DWC3_GCTL);
	uint32_t next = dwc3_gctl_with_prtcap(gctl, DWC3_GCTL_PRTCAP_DEVICE);
	io->write32(io->ctx, DWC3_GCTL, next);
	uint32_t check = io->read32(io->ctx, DWC3_GCTL);
	return dwc3_gctl_prtcap(check) == DWC3_GCTL_PRTCAP_DEVICE;
}

static inline bool
xhci_reset_and_probe(const struct dwc3_mmio *io, bool usbnet_active, unsigned max_polls,
    struct xhci_probe_info *out)
{
	if (io == NULL || io->read32 == NULL || io->write32 == NULL ||
	    out == NULL || usbnet_active || max_polls == 0) {
		return false;
	}
	*out = (struct xhci_probe_info){0};

	uint32_t cap0 = io->read32(io->ctx, XHCI_CAP_CAPLENGTH);
	uint8_t caplen = xhci_caplength(cap0);
	uint16_t hciver = xhci_hciversion(cap0);
	if (caplen < 0x20u || hciver < 0x0096u || hciver == 0xffffu) {
		return false;
	}
	uint32_t hcs1 = io->read32(io->ctx, XHCI_CAP_HCSPARAMS1);
	uint8_t max_ports = xhci_max_ports(hcs1);
	if (max_ports == 0) {
		return false;
	}

	uint32_t op = caplen;
	uint32_t cmd = io->read32(io->ctx, op + XHCI_OP_USBCMD);
	if ((cmd & XHCI_CMD_RUN) != 0) {
		io->write32(io->ctx, op + XHCI_OP_USBCMD, cmd & ~XHCI_CMD_RUN);
	}
	bool halted = false;
	for (unsigned i = 0; i < max_polls; i++) {
		if ((io->read32(io->ctx, op + XHCI_OP_USBSTS) & XHCI_STS_HCH) != 0) {
			halted = true;
			break;
		}
	}
	if (!halted) {
		return false;
	}

	io->write32(io->ctx, op + XHCI_OP_USBCMD, XHCI_CMD_HCRST);
	bool ready = false;
	uint32_t final_cmd = 0, final_sts = 0;
	for (unsigned i = 0; i < max_polls; i++) {
		final_cmd = io->read32(io->ctx, op + XHCI_OP_USBCMD);
		final_sts = io->read32(io->ctx, op + XHCI_OP_USBSTS);
		if ((final_cmd & XHCI_CMD_HCRST) == 0 && (final_sts & XHCI_STS_CNR) == 0) {
			ready = true;
			break;
		}
	}
	if (!ready) {
		return false;
	}

	out->caplength = caplen;
	out->hciversion = hciver;
	out->max_slots = xhci_max_slots(hcs1);
	out->max_intrs = xhci_max_intrs(hcs1);
	out->max_ports = max_ports;
	out->hccparams1 = io->read32(io->ctx, XHCI_CAP_HCCPARAMS1);
	out->dboff = io->read32(io->ctx, XHCI_CAP_DBOFF);
	out->rtsoff = io->read32(io->ctx, XHCI_CAP_RTSOFF);
	out->pagesize = io->read32(io->ctx, op + XHCI_OP_PAGESIZE);
	out->usbcmd = final_cmd;
	out->usbsts = final_sts;
	return true;
}

static inline bool
gcc_usb30_prim_powered(const struct dwc3_mmio *gcc_io, uint32_t *gdscr_out, uint32_t *master_cbcr_out)
{
	if (gcc_io == NULL || gcc_io->read32 == NULL) {
		return false;
	}
	uint32_t gdscr = gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_GDSCR);
	uint32_t master = gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_CBCR);
	if (gdscr_out != NULL) {
		*gdscr_out = gdscr;
	}
	if (master_cbcr_out != NULL) {
		*master_cbcr_out = master;
	}
	return (gdscr & GCC_GDSCR_PWR_ON) != 0 && (master & GCC_CBCR_CLK_OFF) == 0;
}

static inline bool
gcc_usb30_sec_powered(const struct dwc3_mmio *gcc_io, uint32_t *gdscr_out, uint32_t *master_cbcr_out)
{
	if (gcc_io == NULL || gcc_io->read32 == NULL) {
		return false;
	}
	uint32_t gdscr = gcc_io->read32(gcc_io->ctx, GCC_USB30_SEC_GDSCR);
	uint32_t master = gcc_io->read32(gcc_io->ctx, GCC_USB30_SEC_MASTER_CBCR);
	if (gdscr_out != NULL) {
		*gdscr_out = gdscr;
	}
	if (master_cbcr_out != NULL) {
		*master_cbcr_out = master;
	}
	return (gdscr & GCC_GDSCR_PWR_ON) != 0 && (master & GCC_CBCR_CLK_OFF) == 0;
}

static inline bool
gcc_cbcr_enable(const struct dwc3_mmio *gcc_io, uint32_t offset, unsigned max_polls)
{
	uint32_t v = gcc_io->read32(gcc_io->ctx, offset);
	if ((v & GCC_CBCR_CLK_ENABLE) == 0) {
		gcc_io->write32(gcc_io->ctx, offset, v | GCC_CBCR_CLK_ENABLE);
	}
	for (unsigned i = 0; i < max_polls; i++) {
		if ((gcc_io->read32(gcc_io->ctx, offset) & GCC_CBCR_CLK_OFF) == 0) {
			return true;
		}
	}
	return false;
}

static inline bool
gcc_usb30_prim_enable(const struct dwc3_mmio *gcc_io, unsigned max_polls)
{
	if (gcc_io == NULL || gcc_io->read32 == NULL || gcc_io->write32 == NULL || max_polls == 0) {
		return false;
	}
	if ((gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_BCR) & GCC_BCR_BLK_ARES) != 0) {
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_BCR, 0);
	}
	uint32_t rcg = gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_CFG_RCGR);
	if (rcg == 0 || (rcg & 0x700u) == 0) {
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_CFG_RCGR, GCC_USB30_PRIM_MASTER_CFG_200MHZ);
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_M, 0);
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_N, 0);
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_D, 0);
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_CMD_RCGR,
		    gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_CMD_RCGR) | GCC_RCGR_CMD_UPDATE);
		for (unsigned i = 0; i < max_polls; i++) {
			if ((gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_MASTER_CMD_RCGR) & GCC_RCGR_CMD_UPDATE) == 0) {
				break;
			}
		}
	}
	uint32_t gdscr = gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_GDSCR);
	if ((gdscr & GCC_GDSCR_PWR_ON) == 0) {
		gcc_io->write32(gcc_io->ctx, GCC_USB30_PRIM_GDSCR, gdscr & ~GCC_GDSCR_SW_COLLAPSE);
		bool pwr_ok = false;
		for (unsigned i = 0; i < max_polls; i++) {
			if ((gcc_io->read32(gcc_io->ctx, GCC_USB30_PRIM_GDSCR) & GCC_GDSCR_PWR_ON) != 0) {
				pwr_ok = true;
				break;
			}
		}
		if (!pwr_ok) {
			return false;
		}
	}
	static const uint32_t cbcr_core[] = {
		GCC_CFG_NOC_USB3_PRIM_AXI_CBCR,
		GCC_AGGRE_USB3_PRIM_AXI_CBCR,
		GCC_USB30_PRIM_MASTER_CBCR,
		GCC_USB30_PRIM_SLEEP_CBCR,
		GCC_USB30_PRIM_MOCK_UTMI_CBCR,
	};
	for (size_t i = 0; i < sizeof(cbcr_core) / sizeof(cbcr_core[0]); i++) {
		if (!gcc_cbcr_enable(gcc_io, cbcr_core[i], max_polls)) {
			return false;
		}
	}
	(void)gcc_cbcr_enable(gcc_io, GCC_USB3_PRIM_PHY_AUX_CBCR, max_polls);
	(void)gcc_cbcr_enable(gcc_io, GCC_USB3_PRIM_PHY_COM_AUX_CBCR, max_polls);
	return true;
}

static inline bool
gcc_usb30_sec_enable(const struct dwc3_mmio *gcc_io, unsigned max_polls)
{
	if (gcc_io == NULL || gcc_io->read32 == NULL || gcc_io->write32 == NULL || max_polls == 0) {
		return false;
	}
	/* Ensure block reset is deasserted. */
	if ((gcc_io->read32(gcc_io->ctx, GCC_USB30_SEC_BCR) & GCC_BCR_BLK_ARES) != 0) {
		gcc_io->write32(gcc_io->ctx, GCC_USB30_SEC_BCR, 0);
	}
	uint32_t gdscr = gcc_io->read32(gcc_io->ctx, GCC_USB30_SEC_GDSCR);
	if ((gdscr & GCC_GDSCR_PWR_ON) == 0) {
		gcc_io->write32(gcc_io->ctx, GCC_USB30_SEC_GDSCR, gdscr & ~GCC_GDSCR_SW_COLLAPSE);
		bool pwr_ok = false;
		for (unsigned i = 0; i < max_polls; i++) {
			if ((gcc_io->read32(gcc_io->ctx, GCC_USB30_SEC_GDSCR) & GCC_GDSCR_PWR_ON) != 0) {
				pwr_ok = true;
				break;
			}
		}
		if (!pwr_ok) {
			return false;
		}
	}
	/* Core clocks required for USB30_SEC HS host mode. */
	static const uint32_t cbcr_core[] = {
		GCC_CFG_NOC_USB3_SEC_AXI_CBCR,
		GCC_AGGRE_USB3_SEC_AXI_CBCR,
		GCC_USB30_SEC_MASTER_CBCR,
		GCC_USB30_SEC_SLEEP_CBCR,
		GCC_USB30_SEC_MOCK_UTMI_CBCR,
	};
	for (size_t i = 0; i < sizeof(cbcr_core) / sizeof(cbcr_core[0]); i++) {
		if (!gcc_cbcr_enable(gcc_io, cbcr_core[i], max_polls)) {
			return false;
		}
	}
	/* Best-effort enable for QMP SS PHY AUX clocks (not required for HS-only USB2). */
	(void)gcc_cbcr_enable(gcc_io, GCC_USB3_SEC_PHY_AUX_CBCR, max_polls);
	(void)gcc_cbcr_enable(gcc_io, GCC_USB3_SEC_PHY_COM_AUX_CBCR, max_polls);
	return true;
}

static inline void
dwc3_qcom_select_utmi_clk(const struct dwc3_mmio *usb_io, void (*delay_ms)(unsigned))
{
	if (usb_io == NULL || usb_io->read32 == NULL || usb_io->write32 == NULL || delay_ms == NULL) {
		return;
	}
	uint32_t v = usb_io->read32(usb_io->ctx, QSCRATCH_GENERAL_CFG);
	v |= QSCRATCH_PIPE_UTMI_CLK_DIS;
	usb_io->write32(usb_io->ctx, QSCRATCH_GENERAL_CFG, v);
	(void)usb_io->read32(usb_io->ctx, QSCRATCH_GENERAL_CFG);
	delay_ms(1u);
	v |= QSCRATCH_PIPE_UTMI_CLK_SEL | QSCRATCH_PIPE3_PHYSTATUS_SW;
	usb_io->write32(usb_io->ctx, QSCRATCH_GENERAL_CFG, v);
	(void)usb_io->read32(usb_io->ctx, QSCRATCH_GENERAL_CFG);
	delay_ms(1u);
	v &= ~QSCRATCH_PIPE_UTMI_CLK_DIS;
	usb_io->write32(usb_io->ctx, QSCRATCH_GENERAL_CFG, v);
	(void)usb_io->read32(usb_io->ctx, QSCRATCH_GENERAL_CFG);
}

static inline bool
snps_femto_hsphy_init(const struct dwc3_mmio *phy_io)
{
	if (phy_io == NULL || phy_io->read32 == NULL || phy_io->write32 == NULL) {
		return false;
	}
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CFG0, SNPS_HSPHY_CMN_CTRL_OVRD_EN);
	uint32_t u5 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL5);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL5, u5 | SNPS_HSPHY_POR);

	uint32_t c0 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON0);
	c0 = (c0 & ~(SNPS_HSPHY_FSEL_MASK | SNPS_HSPHY_SIDDQ)) |
	    SNPS_HSPHY_FSEL_19P2MHZ | SNPS_HSPHY_RETENABLEN;
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON0, c0);

	uint32_t c1 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON1);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON1,
	    c1 | SNPS_HSPHY_VBUSVLDEXTSEL0 | SNPS_HSPHY_PLLBTUNE);

	uint32_t c2 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON2);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON2, c2 | SNPS_HSPHY_VREGBYPASS);

	uint32_t h1 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL1);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL1, h1 | SNPS_HSPHY_VBUSVLDEXT0);

	uint32_t h2 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL2);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL2,
	    h2 | SNPS_HSPHY_USB2_SUSPEND_N | SNPS_HSPHY_USB2_SUSPEND_N_SEL);

	uint32_t u0 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL0);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL0, u0 | SNPS_HSPHY_SLEEPM);

	uint32_t rc = phy_io->read32(phy_io->ctx, SNPS_HSPHY_REFCLK_CTRL);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_REFCLK_CTRL,
	    (rc & ~SNPS_HSPHY_REFCLK_MASK) | SNPS_HSPHY_CLKCORE);

	/* Release POR and hand suspend control back to DWC3. */
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL5, u5 & ~SNPS_HSPHY_POR);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL2,
	    (h2 | SNPS_HSPHY_USB2_SUSPEND_N) & ~SNPS_HSPHY_USB2_SUSPEND_N_SEL);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CFG0, 0);
	return true;
}

/*
 * Initialize SNPS Femto V1 HS USB2 PHY with board-specific DT parameter overrides
 * (e.g. nabu primary usb2_phy0: param-override-seq = <0x04 0x70 0x2c 0x74>).
 */
static inline bool
snps_femto_hsphy_init_ovrd(const struct dwc3_mmio *phy_io, uint32_t ovrd1, uint32_t ovrd2,
    uint32_t rcal, void (*delay_ms)(unsigned))
{
	if (phy_io == NULL || phy_io->read32 == NULL || phy_io->write32 == NULL || delay_ms == NULL) {
		return false;
	}
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CFG0, SNPS_HSPHY_CMN_CTRL_OVRD_EN);
	uint32_t u5 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL5);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL5, u5 | SNPS_HSPHY_POR);
	delay_ms(1u);

	uint32_t c0 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON0);
	c0 = (c0 & ~(SNPS_HSPHY_FSEL_MASK | SNPS_HSPHY_SIDDQ)) |
	    SNPS_HSPHY_FSEL_19P2MHZ | SNPS_HSPHY_RETENABLEN;
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON0, c0);

	uint32_t c1 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON1);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON1,
	    c1 | SNPS_HSPHY_PLLBTUNE | SNPS_HSPHY_VBUSVLDEXTSEL0);

	uint32_t rc = phy_io->read32(phy_io->ctx, SNPS_HSPHY_REFCLK_CTRL);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_REFCLK_CTRL,
	    (rc & ~SNPS_HSPHY_REFCLK_MASK) | SNPS_HSPHY_CLKCORE);

	uint32_t h1 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL1);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL1, h1 | SNPS_HSPHY_VBUSVLDEXT0);

	phy_io->write32(phy_io->ctx, SNPS_HSPHY_PARAM_OVRD1, ovrd1);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_PARAM_OVRD2, ovrd2);
	uint32_t rtune = phy_io->read32(phy_io->ctx, SNPS_HSPHY_RTUNE_SEL);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_RTUNE_SEL, sm8150_usb0_phy_rtune(rtune, rcal));

	uint32_t c2 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON2);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL_COMMON2, c2 | SNPS_HSPHY_VREGBYPASS);

	uint32_t h2 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_CTRL2);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL2,
	    h2 | SNPS_HSPHY_USB2_SUSPEND_N | SNPS_HSPHY_USB2_SUSPEND_N_SEL);

	uint32_t u0 = phy_io->read32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL0);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL0, u0 | SNPS_HSPHY_SLEEPM);
	delay_ms(1u);

	phy_io->write32(phy_io->ctx, SNPS_HSPHY_UTMI_CTRL5, u5 & ~SNPS_HSPHY_POR);
	delay_ms(1u);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CTRL2,
	    (h2 | SNPS_HSPHY_USB2_SUSPEND_N) & ~SNPS_HSPHY_USB2_SUSPEND_N_SEL);
	phy_io->write32(phy_io->ctx, SNPS_HSPHY_CFG0, 0);
	delay_ms(2u);
	return true;
}

static inline bool
qusb2_sm8150_init(const struct dwc3_mmio *phy_io, bool usbnet_active, unsigned max_polls)
{
	if (phy_io == NULL || phy_io->read32 == NULL || phy_io->write32 == NULL ||
	    usbnet_active || max_polls == 0) {
		return false;
	}
	static const struct {
		uint32_t offset;
		uint32_t value;
	} init_seq[] = {
		{ QUSB2PHY_PLL_ANALOG_CONTROLS_TWO, 0x03u },
		{ QUSB2PHY_PLL_CLOCK_INVERTERS,     0x7cu },
		{ QUSB2PHY_PLL_CMODE,               0x80u },
		{ QUSB2PHY_PLL_LOCK_DELAY,          0x0au },
		{ QUSB2PHY_PLL_DIGITAL_TIMERS_TWO,  0x19u },
		{ QUSB2PHY_PLL_BIAS_CONTROL_1,      0x40u },
		{ QUSB2PHY_PLL_BIAS_CONTROL_2,      0x20u },
		{ QUSB2PHY_PWR_CTRL2,               0x21u },
		{ QUSB2PHY_IMP_CTRL1,               0x00u },
		{ QUSB2PHY_IMP_CTRL2,               0x58u },
		{ QUSB2PHY_PORT_TUNE1,              0xc5u },
		{ QUSB2PHY_PORT_TUNE2,              0xb3u },
		{ QUSB2PHY_PORT_TUNE3,              0x83u },
		{ QUSB2PHY_PORT_TUNE4,              0xc0u },
		{ QUSB2PHY_PORT_TUNE5,              0x30u },
		{ QUSB2PHY_CHG_CTRL2,               0x03u },
		{ QUSB2PHY_INTR_CTRL,               0x00u },
	};

	uint32_t pwr = phy_io->read32(phy_io->ctx, QUSB2PHY_PWR_CTRL1);
	phy_io->write32(phy_io->ctx, QUSB2PHY_PWR_CTRL1, pwr | QUSB2PHY_PWR_CTRL1_PWR_DOWN);
	for (size_t i = 0; i < sizeof(init_seq) / sizeof(init_seq[0]); i++) {
		phy_io->write32(phy_io->ctx, init_seq[i].offset, init_seq[i].value);
	}
	phy_io->write32(phy_io->ctx, QUSB2PHY_PWR_CTRL1, pwr & ~QUSB2PHY_PWR_CTRL1_PWR_DOWN);

	for (unsigned i = 0; i < max_polls; i++) {
		if ((phy_io->read32(phy_io->ctx, QUSB2PHY_PLL_STATUS) & QUSB2PHY_PLL_LOCK) != 0) {
			return true;
		}
	}
	return false;
}

#define XHCI_MAX_SLOTS              64u

#define XHCI_TRB_CYCLE              (1u << 0)
#define XHCI_TRB_LINK_TC            (1u << 1)
#define XHCI_TRB_ISP                (1u << 2)
#define XHCI_TRB_EVENT_DATA         (1u << 2)
#define XHCI_TRB_IOC                (1u << 5)
#define XHCI_TRB_IDT                (1u << 6)
#define XHCI_TRB_BSR                (1u << 9)
#define XHCI_TRB_TYPE_SHIFT         10u
#define XHCI_TRB_TYPE_MASK          (0x3fu << 10)
#define XHCI_TRB_DIR_IN             (1u << 16)
#define XHCI_TRB_TRT_SHIFT          16u
#define XHCI_TRB_TRT_NO_DATA        0u
#define XHCI_TRB_TRT_OUT_DATA       2u
#define XHCI_TRB_TRT_IN_DATA        3u
#define XHCI_TRB_SLOT_SHIFT         24u
#define XHCI_TRB_SLOT_MASK          (0xffu << 24)
#define XHCI_TRB_SIA                (1u << 31)
#define XHCI_TRB_COMP_CODE_SHIFT    24u
#define XHCI_TRB_COMP_CODE_MASK     (0xffu << 24)

#define XHCI_TRB_TYPE_NORMAL        1u
#define XHCI_TRB_TYPE_SETUP_STAGE   2u
#define XHCI_TRB_TYPE_DATA_STAGE    3u
#define XHCI_TRB_TYPE_STATUS_STAGE  4u
#define XHCI_TRB_TYPE_ISOCH         5u
#define XHCI_TRB_TYPE_LINK          6u
#define XHCI_TRB_TYPE_ENABLE_SLOT   9u
#define XHCI_TRB_TYPE_DISABLE_SLOT  10u
#define XHCI_TRB_TYPE_ADDRESS_DEVICE 11u
#define XHCI_TRB_TYPE_CONFIGURE_EP  12u
#define XHCI_TRB_TYPE_EVALUATE_CTX  13u
#define XHCI_TRB_TYPE_RESET_EP      14u
#define XHCI_TRB_TYPE_STOP_EP       15u
#define XHCI_TRB_TYPE_SET_TR_DEQ    16u
#define XHCI_TRB_TYPE_RESET_DEVICE  17u
#define XHCI_TRB_TYPE_NOOP_CMD      23u
#define XHCI_TRB_TYPE_TRANSFER_EVENT 32u
#define XHCI_TRB_TYPE_CMD_COMPLETION 33u
#define XHCI_TRB_TYPE_PORT_STATUS_CHG 34u
#define XHCI_TRB_TYPE_HOST_EVENT    37u

#define XHCI_TRB_COMP_SUCCESS       1u
#define XHCI_TRB_COMP_DATA_BUF_ERR  2u
#define XHCI_TRB_COMP_BABBLE_ERR    3u
#define XHCI_TRB_COMP_USB_XACT_ERR  4u
#define XHCI_TRB_COMP_TRB_ERR       5u
#define XHCI_TRB_COMP_STALL_ERR     6u
#define XHCI_TRB_COMP_SHORT_PACKET  13u
#define XHCI_TRB_COMP_RING_UNDERRUN 14u
#define XHCI_TRB_COMP_RING_OVERRUN  15u
#define XHCI_TRB_COMP_EVENT_RING_FULL 21u
#define XHCI_TRB_COMP_MISSED_SERVICE 23u
#define XHCI_TRB_COMP_STOPPED       26u
#define XHCI_TRB_COMP_STOPPED_SHORT_PACKET 28u

#define XHCI_HCCPARAMS1_CSZ         (1u << 2)
#define XHCI_PORTSC_W1C_MASK        (0x00fe0000u)
/* RWS bits preserved across PORTSC read-modify-write (PP | PIC | WCE | WDE | WOE); strips RW1CS (PED, W1C) & RW1S (PR, WPR). */
#define XHCI_PORTSC_RWS_MASK        (XHCI_PORTSC_PP | (0x3u << 14) | (0x7u << 25))
#define XHCI_ERDP_EHB               (1ull << 3)
#define XHCI_IMAN_IP                (1u << 0)
#define XHCI_IMAN_IE                (1u << 1)

static inline uint32_t
xhci_portsc_neutral(uint32_t portsc)
{
	return portsc & XHCI_PORTSC_RWS_MASK;
}

/* xHCI Endpoint Types (EP Context DW1 bits [5:3]). */
#define XHCI_EP_TYPE_ISOCH_OUT      1u
#define XHCI_EP_TYPE_BULK_OUT       2u
#define XHCI_EP_TYPE_INT_OUT        3u
#define XHCI_EP_TYPE_CONTROL        4u
#define XHCI_EP_TYPE_ISOCH_IN       5u
#define XHCI_EP_TYPE_BULK_IN        6u
#define XHCI_EP_TYPE_INT_IN         7u

struct xhci_trb {
	uint64_t param;
	uint32_t status;
	uint32_t control;
};

struct xhci_erst_entry {
	uint64_t base;
	uint32_t size;
	uint32_t rsvd;
};

struct xhci_dcbaa {
	uint64_t entries[XHCI_MAX_SLOTS + 1u];
};

struct xhci_ring {
	struct xhci_trb *trbs;
	uint64_t phys_base;
	uint32_t count;
	uint32_t index;
	uint8_t cycle;
};

struct xhci_event_ring {
	struct xhci_trb *trbs;
	uint64_t phys_base;
	uint32_t count;
	uint32_t index;
	uint8_t cycle;
};

static inline uint32_t
xhci_trb_type(const struct xhci_trb *trb)
{
	return (trb->control & XHCI_TRB_TYPE_MASK) >> XHCI_TRB_TYPE_SHIFT;
}

static inline uint8_t
xhci_trb_slot_id(const struct xhci_trb *trb)
{
	return (uint8_t)((trb->control & XHCI_TRB_SLOT_MASK) >> XHCI_TRB_SLOT_SHIFT);
}

static inline uint8_t
xhci_trb_comp_code(const struct xhci_trb *trb)
{
	return (uint8_t)((trb->status & XHCI_TRB_COMP_CODE_MASK) >> XHCI_TRB_COMP_CODE_SHIFT);
}

static inline uint8_t
xhci_trb_ep_id(const struct xhci_trb *trb)
{
	return (uint8_t)((trb->control >> 16) & 0x1fu);
}

static inline uint32_t
xhci_trb_xfer_len(const struct xhci_trb *trb)
{
	return trb->status & 0xffffffu;
}

static inline struct xhci_trb
xhci_trb_disable_slot(uint8_t slot_id)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_DISABLE_SLOT << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_reset_ep(uint8_t slot_id, uint8_t dci, bool tsp)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_RESET_EP << XHCI_TRB_TYPE_SHIFT) |
		    (tsp ? (1u << 9) : 0u) |
		    ((uint32_t)(dci & 0x1fu) << 16) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_stop_ep(uint8_t slot_id, uint8_t dci)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_STOP_EP << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)(dci & 0x1fu) << 16) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_set_tr_deq(uint8_t slot_id, uint8_t dci, uint64_t deq_phys, uint8_t dcs)
{
	return (struct xhci_trb){
		.param = (deq_phys & ~0xfull) | (uint64_t)(dcs & 1u),
		.status = 0,
		.control = (XHCI_TRB_TYPE_SET_TR_DEQ << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)(dci & 0x1fu) << 16) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline uint64_t
xhci_ring_enqueue_phys(const struct xhci_ring *ring)
{
	if (ring == NULL) {
		return 0;
	}
	return ring->phys_base + (uint64_t)ring->index * sizeof(struct xhci_trb);
}

static inline struct xhci_trb
xhci_trb_noop(void)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_NOOP_CMD << XHCI_TRB_TYPE_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_enable_slot(uint8_t slot_type)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_ENABLE_SLOT << XHCI_TRB_TYPE_SHIFT) |
		    (((uint32_t)(slot_type & 0x1fu)) << 16),
	};
}

static inline struct xhci_trb
xhci_trb_address_device(uint64_t input_ctx_phys, uint8_t slot_id, bool bsr)
{
	return (struct xhci_trb){
		.param = input_ctx_phys,
		.status = 0,
		.control = (XHCI_TRB_TYPE_ADDRESS_DEVICE << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT) |
		    (bsr ? XHCI_TRB_BSR : 0u),
	};
}

static inline struct xhci_trb
xhci_trb_setup_stage(uint8_t bm_request_type, uint8_t b_request, uint16_t w_value,
    uint16_t w_index, uint16_t w_length, uint32_t trt)
{
	uint64_t setup = (uint64_t)bm_request_type |
	    ((uint64_t)b_request << 8) |
	    ((uint64_t)w_value << 16) |
	    ((uint64_t)w_index << 32) |
	    ((uint64_t)w_length << 48);
	return (struct xhci_trb){
		.param = setup,
		.status = 8u,
		.control = (XHCI_TRB_TYPE_SETUP_STAGE << XHCI_TRB_TYPE_SHIFT) |
		    XHCI_TRB_IDT |
		    ((trt & 0x3u) << XHCI_TRB_TRT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_get_descriptor(uint8_t desc_type, uint8_t desc_index, uint16_t lang_id, uint16_t length)
{
	return xhci_trb_setup_stage(0x80u, 0x06u,
	    (uint16_t)(((uint16_t)desc_type << 8) | desc_index),
	    lang_id, length, XHCI_TRB_TRT_IN_DATA);
}

static inline struct xhci_trb
xhci_trb_data_stage(uint64_t buf_phys, uint32_t length, bool dir_in)
{
	return (struct xhci_trb){
		.param = buf_phys,
		.status = length & 0x1ffffu,
		.control = (XHCI_TRB_TYPE_DATA_STAGE << XHCI_TRB_TYPE_SHIFT) |
		    (dir_in ? XHCI_TRB_DIR_IN : 0u),
	};
}

static inline struct xhci_trb
xhci_trb_status_stage(bool dir_in, bool ioc)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_STATUS_STAGE << XHCI_TRB_TYPE_SHIFT) |
		    (dir_in ? XHCI_TRB_DIR_IN : 0u) |
		    (ioc ? XHCI_TRB_IOC : 0u),
	};
}

static inline bool
xhci_ring_init(struct xhci_ring *ring, struct xhci_trb *trbs, uint64_t phys_base, uint32_t count)
{
	if (ring == NULL || trbs == NULL || count < 2u) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++) {
		trbs[i] = (struct xhci_trb){0};
	}
	trbs[count - 1u] = (struct xhci_trb){
		.param = phys_base,
		.status = 0,
		.control = (XHCI_TRB_TYPE_LINK << XHCI_TRB_TYPE_SHIFT) | XHCI_TRB_LINK_TC,
	};
	ring->trbs = trbs;
	ring->phys_base = phys_base;
	ring->count = count;
	ring->index = 0;
	ring->cycle = 1u;
	return true;
}

static inline bool
xhci_ring_push(struct xhci_ring *ring, struct xhci_trb trb)
{
	if (ring == NULL || ring->trbs == NULL || ring->count < 2u ||
	    ring->index >= ring->count - 1u) {
		return false;
	}
	trb.control = (trb.control & ~XHCI_TRB_CYCLE) | (ring->cycle & 1u);
	ring->trbs[ring->index] = trb;
	ring->index++;
	if (ring->index == ring->count - 1u) {
		ring->trbs[ring->count - 1u] = (struct xhci_trb){
			.param = ring->phys_base,
			.status = 0,
			.control = (XHCI_TRB_TYPE_LINK << XHCI_TRB_TYPE_SHIFT) |
			    XHCI_TRB_LINK_TC | (ring->cycle & 1u),
		};
		ring->cycle ^= 1u;
		ring->index = 0;
	}
	return true;
}

static inline bool
xhci_event_ring_init(struct xhci_event_ring *ring, struct xhci_trb *trbs,
    uint64_t phys_base, uint32_t count)
{
	if (ring == NULL || trbs == NULL || count == 0) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++) {
		trbs[i] = (struct xhci_trb){0};
	}
	ring->trbs = trbs;
	ring->phys_base = phys_base;
	ring->count = count;
	ring->index = 0;
	ring->cycle = 1u;
	return true;
}

static inline bool
xhci_event_pop(struct xhci_event_ring *ring, struct xhci_trb *out)
{
	if (ring == NULL || ring->trbs == NULL || ring->count == 0 ||
	    ring->index >= ring->count || out == NULL) {
		return false;
	}
	struct xhci_trb trb = ring->trbs[ring->index];
	if ((trb.control & XHCI_TRB_CYCLE) != (ring->cycle & 1u)) {
		return false;
	}
	*out = trb;
	ring->index++;
	if (ring->index == ring->count) {
		ring->index = 0;
		ring->cycle ^= 1u;
	}
	return true;
}

static inline uint64_t
xhci_event_ring_erdp(const struct xhci_event_ring *ring)
{
	if (ring == NULL) {
		return 0;
	}
	return ring->phys_base + (uint64_t)ring->index * sizeof(struct xhci_trb);
}

#endif
