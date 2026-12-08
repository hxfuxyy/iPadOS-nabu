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

#define GCC_USB30_PRIM_BCR          0x0f000u
#define GCC_USB30_PRIM_GDSCR        0x0f004u
#define GCC_USB30_PRIM_MASTER_CBCR  0x0f010u
#define GCC_USB30_PRIM_SLEEP_CBCR   0x0f014u
#define GCC_USB30_PRIM_MOCK_UTMI_CBCR 0x0f018u
#define GCC_USB30_PRIM_MASTER_CMD_RCGR 0x0f01cu
#define GCC_USB30_PRIM_MOCK_UTMI_CMD_RCGR 0x0f034u
#define GCC_USB3_PRIM_PHY_AUX_CBCR  0x0f050u
#define GCC_USB3_PRIM_PHY_COM_AUX_CBCR 0x0f054u
#define GCC_USB3_PRIM_PHY_PIPE_CBCR 0x0f058u
#define GCC_USB3_PRIM_PHY_AUX_CMD_RCGR 0x0f05cu
#define GCC_QUSB2PHY_PRIM_BCR       0x12000u

#define GCC_BCR_BLK_ARES            (1u << 0)
#define GCC_GDSCR_SW_COLLAPSE       (1u << 0)
#define GCC_GDSCR_PWR_ON            (1u << 31)
#define GCC_CBCR_CLK_ENABLE         (1u << 0)
#define GCC_CBCR_CLK_OFF            (1u << 31)

#define DWC3_GSBUSCFG0              0xc100u
#define DWC3_GSBUSCFG1              0xc104u
#define DWC3_GCTL                   0xc110u
#define DWC3_GSTS                   0xc118u
#define DWC3_GSNPSID                0xc120u
#define DWC3_GUSB2PHYCFG0           0xc200u
#define DWC3_GUSB3PIPECTL0          0xc2c0u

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

#define DWC3_GUSB2PHYCFG_SUSPHY     (1u << 6)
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

#define XHCI_HCC_AC64               (1u << 0)
#define XHCI_HCC_CSZ                (1u << 2)
#define XHCI_DBOFF_MASK             (~0x3u)
#define XHCI_RTSOFF_MASK            (~0x1fu)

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

#define XHCI_CRCR_RCS               (1u << 0)
#define XHCI_CRCR_CRR               (1u << 3)

#define XHCI_IR_BASE(n)             (0x20u + 0x20u * (n))
#define XHCI_IR_IMAN                0x00u
#define XHCI_IR_IMOD                0x04u
#define XHCI_IR_ERSTSZ              0x08u
#define XHCI_IR_ERSTBA_LO           0x10u
#define XHCI_IR_ERSTBA_HI           0x14u
#define XHCI_IR_ERDP_LO             0x18u
#define XHCI_IR_ERDP_HI             0x1cu

#define XHCI_IMAN_IP                (1u << 0)
#define XHCI_IMAN_IE                (1u << 1)
#define XHCI_ERDP_EHB               (1u << 3)
#define XHCI_DB_OFFSET(dboff, slot) ((dboff) + 4u * (uint32_t)(slot))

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
#define XHCI_PORTSC_PEC             (1u << 18)
#define XHCI_PORTSC_WRC             (1u << 19)
#define XHCI_PORTSC_OCC             (1u << 20)
#define XHCI_PORTSC_PRC             (1u << 21)
#define XHCI_PORTSC_PLC             (1u << 22)
#define XHCI_PORTSC_CEC             (1u << 23)
#define XHCI_PORTSC_CHANGE_MASK     (XHCI_PORTSC_CSC | XHCI_PORTSC_PEC | XHCI_PORTSC_WRC | \
                                     XHCI_PORTSC_OCC | XHCI_PORTSC_PRC | XHCI_PORTSC_PLC | XHCI_PORTSC_CEC)
#define XHCI_PORTSC_PRESERVE_MASK   (XHCI_PORTSC_PP)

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
	if ((snpsid & DWC3_GSNPSID_MASK) != DWC3_GSNPSID_DWC3) {
		return false;
	}
	uint32_t gctl = io->read32(io->ctx, DWC3_GCTL);
	uint32_t next = dwc3_gctl_with_prtcap(gctl, DWC3_GCTL_PRTCAP_HOST);
	io->write32(io->ctx, DWC3_GCTL, next);
	uint32_t check = io->read32(io->ctx, DWC3_GCTL);
	return dwc3_gctl_prtcap(check) == DWC3_GCTL_PRTCAP_HOST;
}

static inline bool
dwc3_set_device_mode(const struct dwc3_mmio *io, bool usbnet_active, uint32_t *snpsid_out)
{
	if (io == NULL || io->read32 == NULL || io->write32 == NULL || usbnet_active) {
		return false;
	}
	uint32_t snpsid = io->read32(io->ctx, DWC3_GSNPSID);
	if (snpsid_out != NULL) {
		*snpsid_out = snpsid;
	}
	if ((snpsid & DWC3_GSNPSID_MASK) != DWC3_GSNPSID_DWC3) {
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
	out->dboff = io->read32(io->ctx, XHCI_CAP_DBOFF) & XHCI_DBOFF_MASK;
	out->rtsoff = io->read32(io->ctx, XHCI_CAP_RTSOFF) & XHCI_RTSOFF_MASK;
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
#define XHCI_TRB_CHAIN              (1u << 4)
#define XHCI_TRB_IOC                (1u << 5)
#define XHCI_TRB_IDT                (1u << 6)
#define XHCI_TRB_BSR                (1u << 9)
#define XHCI_TRB_DC                 (1u << 9)
#define XHCI_TRB_TSP                (1u << 9)
#define XHCI_TRB_TYPE_SHIFT         10u
#define XHCI_TRB_TYPE_MASK          (0x3fu << 10)
#define XHCI_TRB_DIR_IN             (1u << 16)
#define XHCI_TRB_TRT_SHIFT          16u
#define XHCI_TRB_TRT_NO_DATA        0u
#define XHCI_TRB_TRT_OUT_DATA       2u
#define XHCI_TRB_TRT_IN_DATA        3u
#define XHCI_TRB_EP_ID_SHIFT        16u
#define XHCI_TRB_EP_ID_MASK         (0x1fu << 16)
#define XHCI_TRB_SLOT_SHIFT         24u
#define XHCI_TRB_SLOT_MASK          (0xffu << 24)
#define XHCI_TRB_COMP_CODE_SHIFT    24u
#define XHCI_TRB_COMP_CODE_MASK     (0xffu << 24)
#define XHCI_TRB_XFER_LEN_MASK      0xffffffu

#define XHCI_TRB_TYPE_NORMAL        1u
#define XHCI_TRB_TYPE_SETUP_STAGE   2u
#define XHCI_TRB_TYPE_DATA_STAGE    3u
#define XHCI_TRB_TYPE_STATUS_STAGE  4u
#define XHCI_TRB_TYPE_LINK          6u
#define XHCI_TRB_TYPE_ENABLE_SLOT   9u
#define XHCI_TRB_TYPE_DISABLE_SLOT  10u
#define XHCI_TRB_TYPE_ADDRESS_DEVICE 11u
#define XHCI_TRB_TYPE_CONFIGURE_EP  12u
#define XHCI_TRB_TYPE_RESET_EP      14u
#define XHCI_TRB_TYPE_SET_TR_DEQUEUE 16u
#define XHCI_TRB_TYPE_NOOP_CMD      23u
#define XHCI_TRB_TYPE_TRANSFER_EVENT 32u
#define XHCI_TRB_TYPE_CMD_COMPLETION 33u
#define XHCI_TRB_TYPE_PORT_STATUS_CHG 34u

#define XHCI_TRB_COMP_SUCCESS       1u
#define XHCI_TRB_COMP_STALL         6u
#define XHCI_TRB_COMP_SHORT_PACKET  13u

#define XHCI_EP_TYPE_BULK_OUT       2u
#define XHCI_EP_TYPE_CONTROL        4u
#define XHCI_EP_TYPE_BULK_IN        6u
#define XHCI_EP_TYPE_INTR_IN        7u
#define XHCI_EP0_DCI                1u

#define XHCI_RING_TRBS              64u
#define XHCI_DMA_DCBAA_OFF          0x0000u
#define XHCI_DMA_ERST_OFF           0x0400u
#define XHCI_DMA_CMD_RING_OFF       0x0800u
#define XHCI_DMA_EV_RING_OFF        0x0c00u
#define XHCI_DMA_EP0_RING_OFF       0x1000u
#define XHCI_DMA_INPUT_CTX_OFF      0x1400u
#define XHCI_DMA_DEV_CTX_OFF        0x2400u
#define XHCI_DMA_INTR_RING_OFF      0x3000u
#define XHCI_DMA_INTR_BUF_OFF       0x3400u
#define XHCI_INTR_BUF_SIZE          64u
#define XHCI_DMA_BULK_OUT_RING_OFF  0x3800u
#define XHCI_DMA_BULK_IN_RING_OFF   0x3c00u
#define XHCI_DMA_XFER_BUF_OFF       0x4000u
#define XHCI_XFER_BUF_SIZE          4096u
#define XHCI_DMA_BULK_BUF_OFF       0x10000u
#define XHCI_BULK_BUF_SIZE          0x10000u
#define XHCI_DMA_POOL_SIZE          0x20000u

#define USB_DESC_TYPE_DEVICE        0x01u
#define USB_DESC_TYPE_CONFIGURATION 0x02u
#define USB_DESC_TYPE_INTERFACE     0x04u
#define USB_DESC_TYPE_ENDPOINT      0x05u
#define USB_DEVICE_DESC_LEN         18u
#define USB_CONFIG_DESC_LEN         9u
#define USB_INTERFACE_DESC_LEN      9u
#define USB_ENDPOINT_DESC_LEN       7u

#define USB_REQ_CLEAR_FEATURE       0x01u
#define USB_REQ_GET_DESCRIPTOR      0x06u
#define USB_REQ_SET_CONFIGURATION   0x09u
#define USB_HID_REQ_SET_IDLE        0x0au
#define USB_HID_REQ_SET_PROTOCOL    0x0bu
#define USB_FEATURE_ENDPOINT_HALT   0x00u

#define USB_CLASS_AUDIO             0x01u
#define USB_CLASS_HID               0x03u
#define USB_CLASS_MASS_STORAGE      0x08u
#define USB_HID_SUBCLASS_BOOT       0x01u
#define USB_HID_PROTO_KEYBOARD      0x01u
#define USB_HID_PROTO_MOUSE         0x02u
#define USB_MSC_SUBCLASS_SCSI       0x06u
#define USB_MSC_PROTO_BOT           0x50u

#define USB_EP_DIR_IN               0x80u
#define USB_EP_NUM_MASK             0x0fu
#define USB_EP_XFER_MASK            0x03u
#define USB_EP_XFER_BULK            0x02u
#define USB_EP_XFER_INTR            0x03u
#define USB_MAX_INTERFACES          16u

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
	return (uint8_t)((trb->control & XHCI_TRB_EP_ID_MASK) >> XHCI_TRB_EP_ID_SHIFT);
}

static inline uint32_t
xhci_trb_xfer_len(const struct xhci_trb *trb)
{
	return trb->status & XHCI_TRB_XFER_LEN_MASK;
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
xhci_trb_configure_endpoint(uint64_t input_ctx_phys, uint8_t slot_id, bool deconfigure)
{
	return (struct xhci_trb){
		.param = input_ctx_phys,
		.status = 0,
		.control = (XHCI_TRB_TYPE_CONFIGURE_EP << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT) |
		    (deconfigure ? XHCI_TRB_DC : 0u),
	};
}

static inline struct xhci_trb
xhci_trb_reset_endpoint(uint8_t slot_id, uint8_t dci, bool tsp)
{
	return (struct xhci_trb){
		.param = 0,
		.status = 0,
		.control = (XHCI_TRB_TYPE_RESET_EP << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)(dci & 0x1fu) << XHCI_TRB_EP_ID_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT) |
		    (tsp ? XHCI_TRB_TSP : 0u),
	};
}

static inline struct xhci_trb
xhci_trb_set_tr_dequeue(uint64_t dequeue_ptr, uint8_t dcs, uint8_t slot_id, uint8_t dci)
{
	return (struct xhci_trb){
		.param = (dequeue_ptr & ~0xfULL) | (uint64_t)(dcs & 1u),
		.status = 0,
		.control = (XHCI_TRB_TYPE_SET_TR_DEQUEUE << XHCI_TRB_TYPE_SHIFT) |
		    ((uint32_t)(dci & 0x1fu) << XHCI_TRB_EP_ID_SHIFT) |
		    ((uint32_t)slot_id << XHCI_TRB_SLOT_SHIFT),
	};
}

static inline struct xhci_trb
xhci_trb_normal(uint64_t buf_phys, uint32_t length, bool ioc, bool isp)
{
	return (struct xhci_trb){
		.param = buf_phys,
		.status = length & 0x1ffffu,
		.control = (XHCI_TRB_TYPE_NORMAL << XHCI_TRB_TYPE_SHIFT) |
		    (ioc ? XHCI_TRB_IOC : 0u) |
		    (isp ? XHCI_TRB_ISP : 0u),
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
	return xhci_trb_setup_stage(0x80u, USB_REQ_GET_DESCRIPTOR,
	    (uint16_t)(((uint16_t)desc_type << 8) | desc_index),
	    lang_id, length, XHCI_TRB_TRT_IN_DATA);
}

static inline struct xhci_trb
xhci_trb_set_configuration(uint8_t config_value)
{
	return xhci_trb_setup_stage(0x00u, USB_REQ_SET_CONFIGURATION,
	    config_value, 0u, 0u, XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_hid_set_protocol(uint8_t iface_num, uint8_t protocol)
{
	return xhci_trb_setup_stage(0x21u, USB_HID_REQ_SET_PROTOCOL,
	    protocol, iface_num, 0u, XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_hid_set_idle(uint8_t iface_num, uint8_t duration, uint8_t report_id)
{
	return xhci_trb_setup_stage(0x21u, USB_HID_REQ_SET_IDLE,
	    (uint16_t)(((uint16_t)duration << 8) | report_id),
	    iface_num, 0u, XHCI_TRB_TRT_NO_DATA);
}

static inline struct xhci_trb
xhci_trb_clear_feature_ep_halt(uint8_t ep_addr)
{
	return xhci_trb_setup_stage(0x02u, USB_REQ_CLEAR_FEATURE,
	    USB_FEATURE_ENDPOINT_HALT, ep_addr, 0u, XHCI_TRB_TRT_NO_DATA);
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

static inline uint32_t
xhci_context_size(uint32_t hccparams1)
{
	return (hccparams1 & XHCI_HCC_CSZ) != 0 ? 64u : 32u;
}

static inline uint16_t
xhci_ep0_max_packet_size(uint8_t speed)
{
	switch (speed) {
	case XHCI_SPEED_LOW:
	case XHCI_SPEED_FULL:
		return 8u;
	case XHCI_SPEED_HIGH:
		return 64u;
	case XHCI_SPEED_SUPER:
		return 512u;
	default:
		return 0u;
	}
}

typedef void (*xhci_cache_sync_fn)(void *ctx, uintptr_t va, size_t len, bool to_device);

struct xhci_ctrl {
	struct dwc3_mmio io;
	struct xhci_probe_info info;
	uint8_t *dma_va;
	uint64_t dma_pa;
	size_t dma_size;
	uint32_t ctx_size;
	uint8_t max_slots_en;
	bool running;
	struct xhci_dcbaa *dcbaa;
	uint64_t dcbaa_pa;
	struct xhci_erst_entry *erst;
	uint64_t erst_pa;
	struct xhci_ring cmd_ring;
	struct xhci_event_ring ev_ring;
	struct xhci_ring ep0_ring;
	struct xhci_ring intr_ring;
	struct xhci_ring bulk_out_ring;
	struct xhci_ring bulk_in_ring;
	uint8_t *input_ctx;
	uint64_t input_ctx_pa;
	uint8_t *dev_ctx;
	uint64_t dev_ctx_pa;
	uint8_t *xfer_buf;
	uint64_t xfer_buf_pa;
	uint8_t *intr_buf;
	uint64_t intr_buf_pa;
	uint8_t *bulk_buf;
	uint64_t bulk_buf_pa;
	uint8_t intr_slot_id;
	uint8_t intr_dci;
	uint16_t intr_max_packet;
	uint16_t intr_req_len;
	bool intr_configured;
	bool intr_pending;
	uint8_t bulk_slot_id;
	uint8_t bulk_out_dci;
	uint8_t bulk_in_dci;
	uint8_t bulk_out_ep_addr;
	uint8_t bulk_in_ep_addr;
	uint16_t bulk_out_max_packet;
	uint16_t bulk_in_max_packet;
	bool bulk_configured;
	xhci_cache_sync_fn cache_sync;
	void *cache_ctx;
};

struct usb_device_descriptor {
	uint8_t bLength;
	uint8_t bDescriptorType;
	uint16_t bcdUSB;
	uint8_t bDeviceClass;
	uint8_t bDeviceSubClass;
	uint8_t bDeviceProtocol;
	uint8_t bMaxPacketSize0;
	uint16_t idVendor;
	uint16_t idProduct;
	uint16_t bcdDevice;
	uint8_t iManufacturer;
	uint8_t iProduct;
	uint8_t iSerialNumber;
	uint8_t bNumConfigurations;
};

enum usb_iface_kind {
	USB_IFACE_OTHER = 0,
	USB_IFACE_HID_KEYBOARD,
	USB_IFACE_HID_MOUSE,
	USB_IFACE_MASS_STORAGE,
	USB_IFACE_AUDIO,
};

struct usb_endpoint_info {
	uint8_t ep_addr;
	uint8_t attributes;
	uint16_t max_packet;
	uint8_t interval;
};

struct usb_interface_info {
	uint8_t iface_num;
	uint8_t alt_setting;
	uint8_t iface_class;
	uint8_t iface_subclass;
	uint8_t iface_protocol;
	enum usb_iface_kind kind;
	bool has_intr_in;
	struct usb_endpoint_info intr_in;
	bool has_bulk_in;
	struct usb_endpoint_info bulk_in;
	bool has_bulk_out;
	struct usb_endpoint_info bulk_out;
};

struct usb_config_summary {
	uint8_t config_value;
	uint16_t total_length;
	uint8_t num_interfaces;
	uint8_t iface_count;
	struct usb_interface_info ifaces[USB_MAX_INTERFACES];
	int hid_kbd_index;
	int hid_mouse_index;
	int msc_index;
	bool has_mass_storage;
	bool has_audio;
};

enum xhci_enum_stage {
	XHCI_ENUM_OK = 0,
	XHCI_ENUM_NO_DEVICE,
	XHCI_ENUM_RESET_FAILED,
	XHCI_ENUM_ENABLE_SLOT_FAILED,
	XHCI_ENUM_ADDRESS_FAILED,
	XHCI_ENUM_DESCRIPTOR_FAILED,
	XHCI_ENUM_BAD_DESCRIPTOR,
};

struct xhci_enum_result {
	enum xhci_enum_stage stage;
	uint8_t port;
	uint8_t slot_id;
	uint8_t speed;
	uint8_t comp_code;
	struct usb_device_descriptor desc;
};

static inline void
xhci_sync_dma(const struct xhci_ctrl *ctrl, const void *va, size_t len, bool to_device)
{
	if (ctrl != NULL && ctrl->cache_sync != NULL && va != NULL && len != 0) {
		ctrl->cache_sync(ctrl->cache_ctx, (uintptr_t)va, len, to_device);
	}
}

static inline void
xhci_zero_mem(void *ptr, size_t len)
{
	uint8_t *p = (uint8_t *)ptr;
	for (size_t i = 0; i < len; i++) {
		p[i] = 0;
	}
}

static inline bool
xhci_ctrl_init(struct xhci_ctrl *ctrl, const struct dwc3_mmio *io,
    const struct xhci_probe_info *info, void *dma_va, uint64_t dma_pa, size_t dma_size,
    xhci_cache_sync_fn cache_sync, void *cache_ctx)
{
	if (ctrl == NULL || io == NULL || io->read32 == NULL || io->write32 == NULL ||
	    info == NULL || dma_va == NULL || dma_size < XHCI_DMA_POOL_SIZE ||
	    (dma_pa & 0x3fu) != 0 || info->max_slots == 0 || info->max_ports == 0) {
		return false;
	}
	*ctrl = (struct xhci_ctrl){0};
	xhci_zero_mem(dma_va, XHCI_DMA_POOL_SIZE);

	uint8_t *base = (uint8_t *)dma_va;
	ctrl->io = *io;
	ctrl->info = *info;
	ctrl->dma_va = base;
	ctrl->dma_pa = dma_pa;
	ctrl->dma_size = dma_size;
	ctrl->ctx_size = xhci_context_size(info->hccparams1);
	ctrl->max_slots_en = info->max_slots < XHCI_MAX_SLOTS ? info->max_slots : (uint8_t)XHCI_MAX_SLOTS;
	ctrl->cache_sync = cache_sync;
	ctrl->cache_ctx = cache_ctx;

	ctrl->dcbaa = (struct xhci_dcbaa *)(void *)(base + XHCI_DMA_DCBAA_OFF);
	ctrl->dcbaa_pa = dma_pa + XHCI_DMA_DCBAA_OFF;
	ctrl->erst = (struct xhci_erst_entry *)(void *)(base + XHCI_DMA_ERST_OFF);
	ctrl->erst_pa = dma_pa + XHCI_DMA_ERST_OFF;

	if (!xhci_ring_init(&ctrl->cmd_ring,
	    (struct xhci_trb *)(void *)(base + XHCI_DMA_CMD_RING_OFF),
	    dma_pa + XHCI_DMA_CMD_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	if (!xhci_event_ring_init(&ctrl->ev_ring,
	    (struct xhci_trb *)(void *)(base + XHCI_DMA_EV_RING_OFF),
	    dma_pa + XHCI_DMA_EV_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->ep0_ring,
	    (struct xhci_trb *)(void *)(base + XHCI_DMA_EP0_RING_OFF),
	    dma_pa + XHCI_DMA_EP0_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->intr_ring,
	    (struct xhci_trb *)(void *)(base + XHCI_DMA_INTR_RING_OFF),
	    dma_pa + XHCI_DMA_INTR_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->bulk_out_ring,
	    (struct xhci_trb *)(void *)(base + XHCI_DMA_BULK_OUT_RING_OFF),
	    dma_pa + XHCI_DMA_BULK_OUT_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->bulk_in_ring,
	    (struct xhci_trb *)(void *)(base + XHCI_DMA_BULK_IN_RING_OFF),
	    dma_pa + XHCI_DMA_BULK_IN_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}

	ctrl->input_ctx = base + XHCI_DMA_INPUT_CTX_OFF;
	ctrl->input_ctx_pa = dma_pa + XHCI_DMA_INPUT_CTX_OFF;
	ctrl->dev_ctx = base + XHCI_DMA_DEV_CTX_OFF;
	ctrl->dev_ctx_pa = dma_pa + XHCI_DMA_DEV_CTX_OFF;
	ctrl->xfer_buf = base + XHCI_DMA_XFER_BUF_OFF;
	ctrl->xfer_buf_pa = dma_pa + XHCI_DMA_XFER_BUF_OFF;
	ctrl->intr_buf = base + XHCI_DMA_INTR_BUF_OFF;
	ctrl->intr_buf_pa = dma_pa + XHCI_DMA_INTR_BUF_OFF;
	ctrl->bulk_buf = base + XHCI_DMA_BULK_BUF_OFF;
	ctrl->bulk_buf_pa = dma_pa + XHCI_DMA_BULK_BUF_OFF;

	ctrl->erst[0] = (struct xhci_erst_entry){
		.base = ctrl->ev_ring.phys_base,
		.size = ctrl->ev_ring.count,
		.rsvd = 0,
	};
	return true;
}

static inline bool
xhci_ctrl_start(struct xhci_ctrl *ctrl, bool usbnet_active, unsigned max_polls)
{
	if (ctrl == NULL || ctrl->dma_va == NULL || usbnet_active || max_polls == 0) {
		return false;
	}
	uint32_t op = ctrl->info.caplength;
	uint32_t ir0 = ctrl->info.rtsoff + XHCI_IR_BASE(0u);

	xhci_sync_dma(ctrl, ctrl->dma_va, XHCI_DMA_POOL_SIZE, true);

	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_CONFIG, ctrl->max_slots_en);
	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_DCBAAP_LO, (uint32_t)ctrl->dcbaa_pa);
	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_DCBAAP_HI, (uint32_t)(ctrl->dcbaa_pa >> 32));

	uint64_t crcr = ctrl->cmd_ring.phys_base | XHCI_CRCR_RCS;
	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_CRCR_LO, (uint32_t)crcr);
	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_CRCR_HI, (uint32_t)(crcr >> 32));

	uint64_t erdp = xhci_event_ring_erdp(&ctrl->ev_ring);
	ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERSTSZ, 1u);
	ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_LO, (uint32_t)erdp | XHCI_ERDP_EHB);
	ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_HI, (uint32_t)(erdp >> 32));
	ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERSTBA_LO, (uint32_t)ctrl->erst_pa);
	ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERSTBA_HI, (uint32_t)(ctrl->erst_pa >> 32));
	ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_IMAN, XHCI_IMAN_IP);

	uint32_t cmd = ctrl->io.read32(ctrl->io.ctx, op + XHCI_OP_USBCMD);
	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_USBCMD, cmd | XHCI_CMD_RUN);

	for (unsigned i = 0; i < max_polls; i++) {
		if ((ctrl->io.read32(ctrl->io.ctx, op + XHCI_OP_USBSTS) & XHCI_STS_HCH) == 0) {
			ctrl->running = true;
			return true;
		}
	}
	return false;
}

static inline bool
xhci_ctrl_stop(struct xhci_ctrl *ctrl, unsigned max_polls)
{
	if (ctrl == NULL || ctrl->io.read32 == NULL || ctrl->io.write32 == NULL || max_polls == 0) {
		return false;
	}
	uint32_t op = ctrl->info.caplength;
	uint32_t cmd = ctrl->io.read32(ctrl->io.ctx, op + XHCI_OP_USBCMD);
	ctrl->io.write32(ctrl->io.ctx, op + XHCI_OP_USBCMD, cmd & ~XHCI_CMD_RUN);
	bool halted = false;
	for (unsigned i = 0; i < max_polls; i++) {
		if ((ctrl->io.read32(ctrl->io.ctx, op + XHCI_OP_USBSTS) & XHCI_STS_HCH) != 0) {
			halted = true;
			break;
		}
	}
	ctrl->running = false;
	ctrl->intr_configured = false;
	ctrl->intr_pending = false;
	ctrl->intr_slot_id = 0;
	ctrl->bulk_configured = false;
	ctrl->bulk_slot_id = 0;
	return halted;
}

static inline void
xhci_ring_doorbell(const struct xhci_ctrl *ctrl, uint8_t slot_id, uint32_t target)
{
	if (ctrl == NULL || ctrl->io.write32 == NULL) {
		return;
	}
	ctrl->io.write32(ctrl->io.ctx, XHCI_DB_OFFSET(ctrl->info.dboff, slot_id), target);
}

static inline bool
xhci_poll_event(struct xhci_ctrl *ctrl, uint32_t want_type, uint8_t want_slot,
    unsigned max_polls, struct xhci_trb *out)
{
	if (ctrl == NULL || out == NULL || max_polls == 0) {
		return false;
	}
	uint32_t ir0 = ctrl->info.rtsoff + XHCI_IR_BASE(0u);
	size_t ev_bytes = (size_t)ctrl->ev_ring.count * sizeof(struct xhci_trb);
	for (unsigned i = 0; i < max_polls; i++) {
		xhci_sync_dma(ctrl, ctrl->ev_ring.trbs, ev_bytes, false);
		struct xhci_trb ev;
		if (xhci_event_pop(&ctrl->ev_ring, &ev)) {
			uint64_t erdp = xhci_event_ring_erdp(&ctrl->ev_ring);
			ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_LO,
			    (uint32_t)erdp | XHCI_ERDP_EHB);
			ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_HI,
			    (uint32_t)(erdp >> 32));
			if (xhci_trb_type(&ev) == want_type &&
			    (want_slot == 0 || xhci_trb_slot_id(&ev) == want_slot)) {
				*out = ev;
				return true;
			}
		}
	}
	return false;
}

static inline bool
xhci_port_reset(struct xhci_ctrl *ctrl, uint8_t port_index, unsigned max_polls,
    struct xhci_port_status *out_status)
{
	if (ctrl == NULL || port_index >= ctrl->info.max_ports || max_polls == 0) {
		return false;
	}
	uint32_t reg = ctrl->info.caplength + XHCI_OP_PORTSC(port_index);
	uint32_t portsc = ctrl->io.read32(ctrl->io.ctx, reg);
	if ((portsc & XHCI_PORTSC_CCS) == 0) {
		if (out_status != NULL) {
			*out_status = xhci_decode_portsc(portsc);
		}
		return false;
	}
	if ((portsc & XHCI_PORTSC_PP) == 0) {
		ctrl->io.write32(ctrl->io.ctx, reg, XHCI_PORTSC_PP);
		portsc = ctrl->io.read32(ctrl->io.ctx, reg);
	}
	uint32_t reset_val = (portsc & XHCI_PORTSC_PRESERVE_MASK) | XHCI_PORTSC_PP |
	    XHCI_PORTSC_PR | XHCI_PORTSC_CHANGE_MASK;
	ctrl->io.write32(ctrl->io.ctx, reg, reset_val);

	bool done = false;
	for (unsigned i = 0; i < max_polls; i++) {
		portsc = ctrl->io.read32(ctrl->io.ctx, reg);
		if ((portsc & XHCI_PORTSC_PR) == 0 &&
		    ((portsc & XHCI_PORTSC_PRC) != 0 || (portsc & XHCI_PORTSC_PED) != 0)) {
			done = true;
			break;
		}
	}
	if (!done) {
		if (out_status != NULL) {
			*out_status = xhci_decode_portsc(portsc);
		}
		return false;
	}
	ctrl->io.write32(ctrl->io.ctx, reg,
	    (portsc & XHCI_PORTSC_PRESERVE_MASK) | XHCI_PORTSC_PRC | XHCI_PORTSC_CSC);
	portsc = ctrl->io.read32(ctrl->io.ctx, reg);
	struct xhci_port_status st = xhci_decode_portsc(portsc);
	if (out_status != NULL) {
		*out_status = st;
	}
	return st.connected && st.enabled && st.speed != 0;
}

static inline bool
xhci_build_address_device_input_ctx(void *input_ctx, uint32_t ctx_size,
    uint8_t root_port_1based, uint8_t speed, uint64_t ep0_ring_pa)
{
	if (input_ctx == NULL || (ctx_size != 32u && ctx_size != 64u) ||
	    root_port_1based == 0 || (ep0_ring_pa & 0xfu) != 0) {
		return false;
	}
	uint16_t mps = xhci_ep0_max_packet_size(speed);
	if (mps == 0) {
		return false;
	}
	xhci_zero_mem(input_ctx, 33u * (size_t)ctx_size);

	uint8_t *base = (uint8_t *)input_ctx;
	uint32_t *icc = (uint32_t *)(void *)(base + 0u * (size_t)ctx_size);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * (size_t)ctx_size);
	uint32_t *ep0 = (uint32_t *)(void *)(base + 2u * (size_t)ctx_size);

	icc[0] = 0u;
	icc[1] = (1u << 0) | (1u << 1);

	slot[0] = (1u << 27) | ((uint32_t)(speed & 0xfu) << 20);
	slot[1] = ((uint32_t)root_port_1based << 16);

	ep0[1] = (3u << 1) | (XHCI_EP_TYPE_CONTROL << 3) | ((uint32_t)mps << 16);
	ep0[2] = (uint32_t)(ep0_ring_pa | 1u);
	ep0[3] = (uint32_t)(ep0_ring_pa >> 32);
	ep0[4] = 8u;
	return true;
}

static inline bool
xhci_enable_slot(struct xhci_ctrl *ctrl, unsigned max_polls, uint8_t *slot_id_out,
    uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id_out == NULL) {
		return false;
	}
	if (!xhci_ring_push(&ctrl->cmd_ring, xhci_trb_enable_slot(0u))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, 0u, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	uint8_t slot_id = xhci_trb_slot_id(&ev);
	if (comp != XHCI_TRB_COMP_SUCCESS || slot_id == 0 || slot_id > ctrl->max_slots_en) {
		return false;
	}
	*slot_id_out = slot_id;
	return true;
}

static inline bool
xhci_disable_slot(struct xhci_ctrl *ctrl, uint8_t slot_id, unsigned max_polls,
    uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    max_polls == 0) {
		return false;
	}
	if (ctrl->intr_slot_id == slot_id) {
		ctrl->intr_configured = false;
		ctrl->intr_pending = false;
		ctrl->intr_slot_id = 0;
	}
	if (ctrl->bulk_slot_id == slot_id) {
		ctrl->bulk_configured = false;
		ctrl->bulk_slot_id = 0;
	}
	if (!xhci_ring_push(&ctrl->cmd_ring, xhci_trb_disable_slot(slot_id))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	struct xhci_trb ev;
	bool got_ev = xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, slot_id, max_polls, &ev);
	ctrl->dcbaa->entries[slot_id] = 0;
	xhci_sync_dma(ctrl, ctrl->dcbaa, sizeof(*ctrl->dcbaa), true);
	if (!got_ev) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	return comp == XHCI_TRB_COMP_SUCCESS;
}

enum xhci_port_action {
	XHCI_PORT_ACTION_NONE = 0,
	XHCI_PORT_ACTION_ATTACH,
	XHCI_PORT_ACTION_DETACH,
	XHCI_PORT_ACTION_REATTACH,
	XHCI_PORT_ACTION_CLEAR_CHANGES,
};

static inline enum xhci_port_action
xhci_port_hotplug_action(uint32_t portsc, bool port_was_active, bool controller_has_active)
{
	struct xhci_port_status st = xhci_decode_portsc(portsc);
	bool has_changes = (portsc & XHCI_PORTSC_CHANGE_MASK) != 0;

	if (port_was_active) {
		if (st.overcurrent || !st.connected) {
			return XHCI_PORT_ACTION_DETACH;
		}
		if (st.connect_change || !st.enabled) {
			return XHCI_PORT_ACTION_REATTACH;
		}
		return has_changes ? XHCI_PORT_ACTION_CLEAR_CHANGES : XHCI_PORT_ACTION_NONE;
	}
	if (!controller_has_active && st.connected && !st.overcurrent) {
		return XHCI_PORT_ACTION_ATTACH;
	}
	return has_changes ? XHCI_PORT_ACTION_CLEAR_CHANGES : XHCI_PORT_ACTION_NONE;
}

static inline void
xhci_port_clear_changes(struct xhci_ctrl *ctrl, uint8_t port_index)
{
	if (ctrl == NULL || ctrl->io.read32 == NULL || ctrl->io.write32 == NULL ||
	    port_index >= ctrl->info.max_ports) {
		return;
	}
	uint32_t reg = ctrl->info.caplength + XHCI_OP_PORTSC(port_index);
	uint32_t portsc = ctrl->io.read32(ctrl->io.ctx, reg);
	if ((portsc & XHCI_PORTSC_CHANGE_MASK) != 0) {
		ctrl->io.write32(ctrl->io.ctx, reg,
		    (portsc & XHCI_PORTSC_PRESERVE_MASK) | (portsc & XHCI_PORTSC_CHANGE_MASK));
	}
}

static inline bool
xhci_address_device(struct xhci_ctrl *ctrl, uint8_t slot_id, uint8_t root_port_1based,
    uint8_t speed, unsigned max_polls, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->ep0_ring,
	    (struct xhci_trb *)(void *)(ctrl->dma_va + XHCI_DMA_EP0_RING_OFF),
	    ctrl->dma_pa + XHCI_DMA_EP0_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	xhci_zero_mem(ctrl->dev_ctx, 32u * (size_t)ctrl->ctx_size);
	ctrl->dcbaa->entries[slot_id] = ctrl->dev_ctx_pa;

	if (!xhci_build_address_device_input_ctx(ctrl->input_ctx, ctrl->ctx_size,
	    root_port_1based, speed, ctrl->ep0_ring.phys_base)) {
		return false;
	}

	xhci_sync_dma(ctrl, ctrl->dcbaa, sizeof(*ctrl->dcbaa), true);
	xhci_sync_dma(ctrl, ctrl->dev_ctx, 32u * (size_t)ctrl->ctx_size, true);
	xhci_sync_dma(ctrl, ctrl->input_ctx, 33u * (size_t)ctrl->ctx_size, true);
	xhci_sync_dma(ctrl, ctrl->ep0_ring.trbs,
	    (size_t)ctrl->ep0_ring.count * sizeof(struct xhci_trb), true);

	if (!xhci_ring_push(&ctrl->cmd_ring,
	    xhci_trb_address_device(ctrl->input_ctx_pa, slot_id, false))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, slot_id, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	return comp == XHCI_TRB_COMP_SUCCESS;
}

static inline bool
xhci_control_in(struct xhci_ctrl *ctrl, uint8_t slot_id, struct xhci_trb setup,
    uint16_t length, unsigned max_polls, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    length == 0 || length > XHCI_XFER_BUF_SIZE) {
		return false;
	}
	xhci_zero_mem(ctrl->xfer_buf, length);
	xhci_sync_dma(ctrl, ctrl->xfer_buf, length, true);

	if (!xhci_ring_push(&ctrl->ep0_ring, setup) ||
	    !xhci_ring_push(&ctrl->ep0_ring, xhci_trb_data_stage(ctrl->xfer_buf_pa, length, true)) ||
	    !xhci_ring_push(&ctrl->ep0_ring, xhci_trb_status_stage(false, true))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->ep0_ring.trbs,
	    (size_t)ctrl->ep0_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, slot_id, XHCI_EP0_DCI);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_TRANSFER_EVENT, slot_id, max_polls, &ev)) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->xfer_buf, length, false);
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	return comp == XHCI_TRB_COMP_SUCCESS || comp == XHCI_TRB_COMP_SHORT_PACKET;
}

static inline bool
usb_parse_device_descriptor(const uint8_t *buf, size_t len, struct usb_device_descriptor *out)
{
	if (buf == NULL || out == NULL || len < USB_DEVICE_DESC_LEN) {
		return false;
	}
	if (buf[0] < USB_DEVICE_DESC_LEN || buf[1] != USB_DESC_TYPE_DEVICE) {
		return false;
	}
	out->bLength = buf[0];
	out->bDescriptorType = buf[1];
	out->bcdUSB = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
	out->bDeviceClass = buf[4];
	out->bDeviceSubClass = buf[5];
	out->bDeviceProtocol = buf[6];
	out->bMaxPacketSize0 = buf[7];
	out->idVendor = (uint16_t)buf[8] | ((uint16_t)buf[9] << 8);
	out->idProduct = (uint16_t)buf[10] | ((uint16_t)buf[11] << 8);
	out->bcdDevice = (uint16_t)buf[12] | ((uint16_t)buf[13] << 8);
	out->iManufacturer = buf[14];
	out->iProduct = buf[15];
	out->iSerialNumber = buf[16];
	out->bNumConfigurations = buf[17];
	return true;
}

static inline bool
xhci_enumerate_port(struct xhci_ctrl *ctrl, uint8_t port_index, unsigned max_polls,
    struct xhci_enum_result *out)
{
	if (ctrl == NULL || !ctrl->running || out == NULL || port_index >= ctrl->info.max_ports) {
		return false;
	}
	*out = (struct xhci_enum_result){
		.stage = XHCI_ENUM_NO_DEVICE,
		.port = (uint8_t)(port_index + 1u),
	};

	struct xhci_port_status pst;
	if (!xhci_port_reset(ctrl, port_index, max_polls, &pst)) {
		out->stage = pst.connected ? XHCI_ENUM_RESET_FAILED : XHCI_ENUM_NO_DEVICE;
		return false;
	}
	out->speed = pst.speed;

	uint8_t slot_id = 0, comp = 0;
	if (!xhci_enable_slot(ctrl, max_polls, &slot_id, &comp)) {
		out->stage = XHCI_ENUM_ENABLE_SLOT_FAILED;
		out->comp_code = comp;
		return false;
	}
	out->slot_id = slot_id;

	if (!xhci_address_device(ctrl, slot_id, (uint8_t)(port_index + 1u), pst.speed,
	    max_polls, &comp)) {
		out->stage = XHCI_ENUM_ADDRESS_FAILED;
		out->comp_code = comp;
		return false;
	}

	struct xhci_trb setup = xhci_trb_get_descriptor(USB_DESC_TYPE_DEVICE, 0u, 0u,
	    USB_DEVICE_DESC_LEN);
	if (!xhci_control_in(ctrl, slot_id, setup, USB_DEVICE_DESC_LEN, max_polls, &comp)) {
		out->stage = XHCI_ENUM_DESCRIPTOR_FAILED;
		out->comp_code = comp;
		return false;
	}
	out->comp_code = comp;

	if (!usb_parse_device_descriptor(ctrl->xfer_buf, USB_DEVICE_DESC_LEN, &out->desc)) {
		out->stage = XHCI_ENUM_BAD_DESCRIPTOR;
		return false;
	}
	out->stage = XHCI_ENUM_OK;
	return true;
}

static inline bool
xhci_control_no_data(struct xhci_ctrl *ctrl, uint8_t slot_id, struct xhci_trb setup,
    unsigned max_polls, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    max_polls == 0) {
		return false;
	}
	if (!xhci_ring_push(&ctrl->ep0_ring, setup) ||
	    !xhci_ring_push(&ctrl->ep0_ring, xhci_trb_status_stage(true, true))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->ep0_ring.trbs,
	    (size_t)ctrl->ep0_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, slot_id, XHCI_EP0_DCI);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_TRANSFER_EVENT, slot_id, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	return comp == XHCI_TRB_COMP_SUCCESS;
}

static inline bool
xhci_control_out(struct xhci_ctrl *ctrl, uint8_t slot_id, struct xhci_trb setup,
    const uint8_t *data, uint16_t length, unsigned max_polls, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    max_polls == 0 || length > XHCI_XFER_BUF_SIZE) {
		return false;
	}
	if (length == 0) {
		return xhci_control_no_data(ctrl, slot_id, setup, max_polls, comp_code_out);
	}
	if (data == NULL) {
		return false;
	}
	for (uint16_t i = 0; i < length; i++) {
		ctrl->xfer_buf[i] = data[i];
	}
	xhci_sync_dma(ctrl, ctrl->xfer_buf, length, true);

	if (!xhci_ring_push(&ctrl->ep0_ring, setup) ||
	    !xhci_ring_push(&ctrl->ep0_ring, xhci_trb_data_stage(ctrl->xfer_buf_pa, length, false)) ||
	    !xhci_ring_push(&ctrl->ep0_ring, xhci_trb_status_stage(true, true))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->ep0_ring.trbs,
	    (size_t)ctrl->ep0_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, slot_id, XHCI_EP0_DCI);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_TRANSFER_EVENT, slot_id, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	return comp == XHCI_TRB_COMP_SUCCESS;
}

static inline bool
usb_parse_config_descriptor(const uint8_t *buf, size_t len, struct usb_config_summary *out)
{
	if (buf == NULL || out == NULL || len < USB_CONFIG_DESC_LEN) {
		return false;
	}
	if (buf[0] < USB_CONFIG_DESC_LEN || buf[1] != USB_DESC_TYPE_CONFIGURATION) {
		return false;
	}
	uint16_t total_len = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
	if (total_len < USB_CONFIG_DESC_LEN) {
		return false;
	}
	*out = (struct usb_config_summary){
		.config_value = buf[5],
		.total_length = total_len,
		.num_interfaces = buf[4],
		.iface_count = 0,
		.hid_kbd_index = -1,
		.hid_mouse_index = -1,
		.msc_index = -1,
		.has_mass_storage = false,
		.has_audio = false,
	};

	size_t parse_len = len < total_len ? len : total_len;
	size_t off = buf[0];
	struct usb_interface_info *cur = NULL;

	while (off + 2u <= parse_len) {
		uint8_t dlen = buf[off];
		uint8_t dtype = buf[off + 1u];
		if (dlen < 2u || off + dlen > parse_len) {
			break;
		}
		if (dtype == USB_DESC_TYPE_INTERFACE && dlen >= USB_INTERFACE_DESC_LEN) {
			if (out->iface_count < USB_MAX_INTERFACES) {
				cur = &out->ifaces[out->iface_count];
				*cur = (struct usb_interface_info){
					.iface_num = buf[off + 2u],
					.alt_setting = buf[off + 3u],
					.iface_class = buf[off + 5u],
					.iface_subclass = buf[off + 6u],
					.iface_protocol = buf[off + 7u],
					.kind = USB_IFACE_OTHER,
				};
				if (cur->iface_class == USB_CLASS_HID &&
				    cur->iface_subclass == USB_HID_SUBCLASS_BOOT &&
				    cur->iface_protocol == USB_HID_PROTO_KEYBOARD) {
					cur->kind = USB_IFACE_HID_KEYBOARD;
					if (out->hid_kbd_index < 0) {
						out->hid_kbd_index = (int)out->iface_count;
					}
				} else if (cur->iface_class == USB_CLASS_HID &&
				    cur->iface_subclass == USB_HID_SUBCLASS_BOOT &&
				    cur->iface_protocol == USB_HID_PROTO_MOUSE) {
					cur->kind = USB_IFACE_HID_MOUSE;
					if (out->hid_mouse_index < 0) {
						out->hid_mouse_index = (int)out->iface_count;
					}
				} else if (cur->iface_class == USB_CLASS_MASS_STORAGE) {
					cur->kind = USB_IFACE_MASS_STORAGE;
					out->has_mass_storage = true;
					if (cur->iface_subclass == USB_MSC_SUBCLASS_SCSI &&
					    cur->iface_protocol == USB_MSC_PROTO_BOT &&
					    out->msc_index < 0) {
						out->msc_index = (int)out->iface_count;
					}
				} else if (cur->iface_class == USB_CLASS_AUDIO) {
					cur->kind = USB_IFACE_AUDIO;
					out->has_audio = true;
				}
				out->iface_count++;
			} else {
				cur = NULL;
			}
		} else if (dtype == USB_DESC_TYPE_ENDPOINT && dlen >= USB_ENDPOINT_DESC_LEN &&
		    cur != NULL) {
			uint8_t ep_addr = buf[off + 2u];
			uint8_t bm_attr = buf[off + 3u];
			uint16_t max_pkt = (uint16_t)((uint16_t)buf[off + 4u] |
			    ((uint16_t)buf[off + 5u] << 8)) & 0x07ffu;
			uint8_t interval = buf[off + 6u];
			struct usb_endpoint_info ep = {
				.ep_addr = ep_addr,
				.attributes = bm_attr,
				.max_packet = max_pkt,
				.interval = interval,
			};
			uint8_t xfer = bm_attr & USB_EP_XFER_MASK;
			bool is_in = (ep_addr & USB_EP_DIR_IN) != 0;
			if (xfer == USB_EP_XFER_INTR && is_in && !cur->has_intr_in) {
				cur->intr_in = ep;
				cur->has_intr_in = true;
			} else if (xfer == USB_EP_XFER_BULK && is_in && !cur->has_bulk_in) {
				cur->bulk_in = ep;
				cur->has_bulk_in = true;
			} else if (xfer == USB_EP_XFER_BULK && !is_in && !cur->has_bulk_out) {
				cur->bulk_out = ep;
				cur->has_bulk_out = true;
			}
		}
		off += dlen;
	}
	return true;
}

static inline bool
xhci_get_config_descriptor(struct xhci_ctrl *ctrl, uint8_t slot_id, uint8_t config_index,
    unsigned max_polls, struct usb_config_summary *out, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || out == NULL ||
	    slot_id == 0 || slot_id > ctrl->max_slots_en || max_polls == 0) {
		return false;
	}
	struct xhci_trb hdr_setup = xhci_trb_get_descriptor(USB_DESC_TYPE_CONFIGURATION,
	    config_index, 0u, USB_CONFIG_DESC_LEN);
	if (!xhci_control_in(ctrl, slot_id, hdr_setup, USB_CONFIG_DESC_LEN, max_polls, comp_code_out)) {
		return false;
	}
	if (ctrl->xfer_buf[0] < USB_CONFIG_DESC_LEN ||
	    ctrl->xfer_buf[1] != USB_DESC_TYPE_CONFIGURATION) {
		return false;
	}
	uint16_t total_len = (uint16_t)ctrl->xfer_buf[2] | ((uint16_t)ctrl->xfer_buf[3] << 8);
	if (total_len < USB_CONFIG_DESC_LEN) {
		return false;
	}
	uint16_t read_len = total_len > XHCI_XFER_BUF_SIZE ? XHCI_XFER_BUF_SIZE : total_len;
	struct xhci_trb full_setup = xhci_trb_get_descriptor(USB_DESC_TYPE_CONFIGURATION,
	    config_index, 0u, read_len);
	if (!xhci_control_in(ctrl, slot_id, full_setup, read_len, max_polls, comp_code_out)) {
		return false;
	}
	return usb_parse_config_descriptor(ctrl->xfer_buf, read_len, out);
}

static inline uint8_t
xhci_ep_dci(uint8_t ep_addr)
{
	uint8_t ep_num = ep_addr & USB_EP_NUM_MASK;
	if (ep_num == 0) {
		return XHCI_EP0_DCI;
	}
	return (uint8_t)(ep_num * 2u + ((ep_addr & USB_EP_DIR_IN) != 0 ? 1u : 0u));
}

static inline uint8_t
xhci_intr_interval(uint8_t speed, uint8_t b_interval)
{
	if (speed == XHCI_SPEED_LOW || speed == XHCI_SPEED_FULL) {
		if (b_interval == 0) {
			return 3u;
		}
		uint8_t exp = 0;
		uint8_t v = b_interval;
		while (v > 1u) {
			v >>= 1;
			exp++;
		}
		uint8_t iv = (uint8_t)(exp + 3u);
		return iv > 10u ? 10u : iv;
	}
	if (b_interval == 0) {
		return 0u;
	}
	uint8_t iv = (uint8_t)(b_interval - 1u);
	return iv > 15u ? 15u : iv;
}

static inline bool
xhci_build_configure_intr_in_input_ctx(void *input_ctx, const void *dev_ctx, uint32_t ctx_size,
    uint8_t root_port_1based, uint8_t speed, const struct usb_endpoint_info *ep_info,
    uint64_t intr_ring_pa, uint8_t *dci_out)
{
	if (input_ctx == NULL || (ctx_size != 32u && ctx_size != 64u) ||
	    root_port_1based == 0 || speed == 0 || ep_info == NULL ||
	    (ep_info->ep_addr & USB_EP_DIR_IN) == 0 ||
	    (ep_info->ep_addr & USB_EP_NUM_MASK) == 0 ||
	    ep_info->max_packet == 0 || (intr_ring_pa & 0xfu) != 0) {
		return false;
	}
	uint8_t dci = xhci_ep_dci(ep_info->ep_addr);
	if (dci < 3u || dci > 31u) {
		return false;
	}
	xhci_zero_mem(input_ctx, 33u * (size_t)ctx_size);

	uint8_t *base = (uint8_t *)input_ctx;
	uint32_t *icc = (uint32_t *)(void *)(base + 0u * (size_t)ctx_size);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * (size_t)ctx_size);
	uint32_t *ep = (uint32_t *)(void *)(base + (1u + (size_t)dci) * (size_t)ctx_size);

	icc[0] = 0u;
	icc[1] = (1u << 0) | (1u << dci);

	if (dev_ctx != NULL) {
		const uint8_t *src = (const uint8_t *)dev_ctx;
		uint8_t *dst = (uint8_t *)slot;
		for (size_t i = 0; i < (size_t)ctx_size; i++) {
			dst[i] = src[i];
		}
	}
	if (((slot[0] >> 20) & 0xfu) == 0) {
		slot[0] = (slot[0] & ~(0xfu << 20)) | ((uint32_t)(speed & 0xfu) << 20);
		slot[1] = (slot[1] & ~(0xffu << 16)) | ((uint32_t)root_port_1based << 16);
	}
	uint32_t entries = (slot[0] >> 27) & 0x1fu;
	if (dci > entries) {
		slot[0] = (slot[0] & ~(0x1fu << 27)) | ((uint32_t)dci << 27);
	}

	uint8_t interval = xhci_intr_interval(speed, ep_info->interval);
	ep[0] = ((uint32_t)interval << 16);
	ep[1] = (3u << 1) | (XHCI_EP_TYPE_INTR_IN << 3) | ((uint32_t)ep_info->max_packet << 16);
	ep[2] = (uint32_t)(intr_ring_pa | 1u);
	ep[3] = (uint32_t)(intr_ring_pa >> 32);
	ep[4] = (uint32_t)ep_info->max_packet | ((uint32_t)ep_info->max_packet << 16);

	if (dci_out != NULL) {
		*dci_out = dci;
	}
	return true;
}

static inline bool
xhci_configure_intr_in_ep(struct xhci_ctrl *ctrl, uint8_t slot_id, uint8_t root_port_1based,
    uint8_t speed, const struct usb_endpoint_info *ep_info, unsigned max_polls,
    uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    ep_info == NULL || max_polls == 0) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->intr_ring,
	    (struct xhci_trb *)(void *)(ctrl->dma_va + XHCI_DMA_INTR_RING_OFF),
	    ctrl->dma_pa + XHCI_DMA_INTR_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->dev_ctx, (size_t)ctrl->ctx_size, false);

	uint8_t dci = 0;
	if (!xhci_build_configure_intr_in_input_ctx(ctrl->input_ctx, ctrl->dev_ctx, ctrl->ctx_size,
	    root_port_1based, speed, ep_info, ctrl->intr_ring.phys_base, &dci)) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->input_ctx, 33u * (size_t)ctrl->ctx_size, true);
	xhci_sync_dma(ctrl, ctrl->intr_ring.trbs,
	    (size_t)ctrl->intr_ring.count * sizeof(struct xhci_trb), true);

	if (!xhci_ring_push(&ctrl->cmd_ring,
	    xhci_trb_configure_endpoint(ctrl->input_ctx_pa, slot_id, false))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, slot_id, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	if (comp != XHCI_TRB_COMP_SUCCESS) {
		return false;
	}
	ctrl->intr_slot_id = slot_id;
	ctrl->intr_dci = dci;
	ctrl->intr_max_packet = ep_info->max_packet;
	ctrl->intr_req_len = 0;
	ctrl->intr_configured = true;
	ctrl->intr_pending = false;
	return true;
}

static inline int
xhci_poll_intr_in(struct xhci_ctrl *ctrl, uint8_t *out_buf, uint16_t buf_len,
    uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || !ctrl->intr_configured ||
	    out_buf == NULL || buf_len == 0) {
		return -1;
	}
	uint16_t xfer_len = buf_len > XHCI_INTR_BUF_SIZE ? XHCI_INTR_BUF_SIZE : buf_len;
	if (!ctrl->intr_pending) {
		xhci_zero_mem(ctrl->intr_buf, xfer_len);
		xhci_sync_dma(ctrl, ctrl->intr_buf, xfer_len, true);
		if (!xhci_ring_push(&ctrl->intr_ring,
		    xhci_trb_normal(ctrl->intr_buf_pa, xfer_len, true, true))) {
			return -1;
		}
		xhci_sync_dma(ctrl, ctrl->intr_ring.trbs,
		    (size_t)ctrl->intr_ring.count * sizeof(struct xhci_trb), true);
		xhci_ring_doorbell(ctrl, ctrl->intr_slot_id, ctrl->intr_dci);
		ctrl->intr_pending = true;
		ctrl->intr_req_len = xfer_len;
	}

	uint32_t ir0 = ctrl->info.rtsoff + XHCI_IR_BASE(0u);
	size_t ev_bytes = (size_t)ctrl->ev_ring.count * sizeof(struct xhci_trb);
	xhci_sync_dma(ctrl, ctrl->ev_ring.trbs, ev_bytes, false);

	struct xhci_trb ev;
	while (xhci_event_pop(&ctrl->ev_ring, &ev)) {
		uint64_t erdp = xhci_event_ring_erdp(&ctrl->ev_ring);
		ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_LO,
		    (uint32_t)erdp | XHCI_ERDP_EHB);
		ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_HI,
		    (uint32_t)(erdp >> 32));
		if (xhci_trb_type(&ev) == XHCI_TRB_TYPE_TRANSFER_EVENT &&
		    xhci_trb_slot_id(&ev) == ctrl->intr_slot_id &&
		    xhci_trb_ep_id(&ev) == ctrl->intr_dci) {
			ctrl->intr_pending = false;
			uint8_t comp = xhci_trb_comp_code(&ev);
			if (comp_code_out != NULL) {
				*comp_code_out = comp;
			}
			if (comp != XHCI_TRB_COMP_SUCCESS && comp != XHCI_TRB_COMP_SHORT_PACKET) {
				return -1;
			}
			xhci_sync_dma(ctrl, ctrl->intr_buf, ctrl->intr_req_len, false);
			uint32_t residual = xhci_trb_xfer_len(&ev);
			uint16_t got = residual >= ctrl->intr_req_len ?
			    0u : (uint16_t)(ctrl->intr_req_len - residual);
			if (got > buf_len) {
				got = buf_len;
			}
			for (uint16_t i = 0; i < got; i++) {
				out_buf[i] = ctrl->intr_buf[i];
			}
			return (int)got;
		}
	}
	return 0;
}

static inline bool
xhci_poll_xfer_event(struct xhci_ctrl *ctrl, uint8_t want_slot, uint8_t want_dci,
    unsigned max_polls, struct xhci_trb *out)
{
	if (ctrl == NULL || out == NULL || want_slot == 0 || want_dci == 0 || max_polls == 0) {
		return false;
	}
	uint32_t ir0 = ctrl->info.rtsoff + XHCI_IR_BASE(0u);
	size_t ev_bytes = (size_t)ctrl->ev_ring.count * sizeof(struct xhci_trb);
	for (unsigned i = 0; i < max_polls; i++) {
		xhci_sync_dma(ctrl, ctrl->ev_ring.trbs, ev_bytes, false);
		struct xhci_trb ev;
		if (xhci_event_pop(&ctrl->ev_ring, &ev)) {
			uint64_t erdp = xhci_event_ring_erdp(&ctrl->ev_ring);
			ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_LO,
			    (uint32_t)erdp | XHCI_ERDP_EHB);
			ctrl->io.write32(ctrl->io.ctx, ir0 + XHCI_IR_ERDP_HI,
			    (uint32_t)(erdp >> 32));
			if (xhci_trb_type(&ev) == XHCI_TRB_TYPE_TRANSFER_EVENT) {
				uint8_t slot = xhci_trb_slot_id(&ev);
				uint8_t dci = xhci_trb_ep_id(&ev);
				if (slot == want_slot && dci == want_dci) {
					*out = ev;
					return true;
				}
				if (ctrl->intr_pending && slot == ctrl->intr_slot_id &&
				    dci == ctrl->intr_dci) {
					ctrl->intr_pending = false;
				}
			}
		}
	}
	return false;
}

static inline bool
xhci_build_configure_bulk_input_ctx(void *input_ctx, const void *dev_ctx, uint32_t ctx_size,
    uint8_t root_port_1based, uint8_t speed, const struct usb_endpoint_info *bulk_out,
    const struct usb_endpoint_info *bulk_in, uint64_t out_ring_pa, uint64_t in_ring_pa,
    uint8_t *out_dci_out, uint8_t *in_dci_out)
{
	if (input_ctx == NULL || (ctx_size != 32u && ctx_size != 64u) ||
	    root_port_1based == 0 || speed == 0 || bulk_out == NULL || bulk_in == NULL ||
	    (bulk_out->ep_addr & USB_EP_DIR_IN) != 0 ||
	    (bulk_out->ep_addr & USB_EP_NUM_MASK) == 0 || bulk_out->max_packet == 0 ||
	    (bulk_in->ep_addr & USB_EP_DIR_IN) == 0 ||
	    (bulk_in->ep_addr & USB_EP_NUM_MASK) == 0 || bulk_in->max_packet == 0 ||
	    (out_ring_pa & 0xfu) != 0 || (in_ring_pa & 0xfu) != 0) {
		return false;
	}
	uint8_t out_dci = xhci_ep_dci(bulk_out->ep_addr);
	uint8_t in_dci = xhci_ep_dci(bulk_in->ep_addr);
	if (out_dci < 2u || out_dci > 30u || in_dci < 3u || in_dci > 31u || out_dci == in_dci) {
		return false;
	}
	xhci_zero_mem(input_ctx, 33u * (size_t)ctx_size);

	uint8_t *base = (uint8_t *)input_ctx;
	uint32_t *icc = (uint32_t *)(void *)(base + 0u * (size_t)ctx_size);
	uint32_t *slot = (uint32_t *)(void *)(base + 1u * (size_t)ctx_size);
	uint32_t *ep_out = (uint32_t *)(void *)(base + (1u + (size_t)out_dci) * (size_t)ctx_size);
	uint32_t *ep_in = (uint32_t *)(void *)(base + (1u + (size_t)in_dci) * (size_t)ctx_size);

	icc[0] = 0u;
	icc[1] = (1u << 0) | (1u << out_dci) | (1u << in_dci);

	if (dev_ctx != NULL) {
		const uint8_t *src = (const uint8_t *)dev_ctx;
		uint8_t *dst = (uint8_t *)slot;
		for (size_t i = 0; i < (size_t)ctx_size; i++) {
			dst[i] = src[i];
		}
	}
	if (((slot[0] >> 20) & 0xfu) == 0) {
		slot[0] = (slot[0] & ~(0xfu << 20)) | ((uint32_t)(speed & 0xfu) << 20);
		slot[1] = (slot[1] & ~(0xffu << 16)) | ((uint32_t)root_port_1based << 16);
	}
	uint8_t max_dci = out_dci > in_dci ? out_dci : in_dci;
	uint32_t entries = (slot[0] >> 27) & 0x1fu;
	if (max_dci > entries) {
		slot[0] = (slot[0] & ~(0x1fu << 27)) | ((uint32_t)max_dci << 27);
	}

	ep_out[0] = 0u;
	ep_out[1] = (3u << 1) | (XHCI_EP_TYPE_BULK_OUT << 3) | ((uint32_t)bulk_out->max_packet << 16);
	ep_out[2] = (uint32_t)(out_ring_pa | 1u);
	ep_out[3] = (uint32_t)(out_ring_pa >> 32);
	ep_out[4] = 3072u;

	ep_in[0] = 0u;
	ep_in[1] = (3u << 1) | (XHCI_EP_TYPE_BULK_IN << 3) | ((uint32_t)bulk_in->max_packet << 16);
	ep_in[2] = (uint32_t)(in_ring_pa | 1u);
	ep_in[3] = (uint32_t)(in_ring_pa >> 32);
	ep_in[4] = 3072u;

	if (out_dci_out != NULL) {
		*out_dci_out = out_dci;
	}
	if (in_dci_out != NULL) {
		*in_dci_out = in_dci;
	}
	return true;
}

static inline bool
xhci_configure_bulk_eps(struct xhci_ctrl *ctrl, uint8_t slot_id, uint8_t root_port_1based,
    uint8_t speed, const struct usb_endpoint_info *bulk_out,
    const struct usb_endpoint_info *bulk_in, unsigned max_polls, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    bulk_out == NULL || bulk_in == NULL || max_polls == 0) {
		return false;
	}
	if (!xhci_ring_init(&ctrl->bulk_out_ring,
	    (struct xhci_trb *)(void *)(ctrl->dma_va + XHCI_DMA_BULK_OUT_RING_OFF),
	    ctrl->dma_pa + XHCI_DMA_BULK_OUT_RING_OFF, XHCI_RING_TRBS) ||
	    !xhci_ring_init(&ctrl->bulk_in_ring,
	    (struct xhci_trb *)(void *)(ctrl->dma_va + XHCI_DMA_BULK_IN_RING_OFF),
	    ctrl->dma_pa + XHCI_DMA_BULK_IN_RING_OFF, XHCI_RING_TRBS)) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->dev_ctx, (size_t)ctrl->ctx_size, false);

	uint8_t out_dci = 0, in_dci = 0;
	if (!xhci_build_configure_bulk_input_ctx(ctrl->input_ctx, ctrl->dev_ctx, ctrl->ctx_size,
	    root_port_1based, speed, bulk_out, bulk_in,
	    ctrl->bulk_out_ring.phys_base, ctrl->bulk_in_ring.phys_base,
	    &out_dci, &in_dci)) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->input_ctx, 33u * (size_t)ctrl->ctx_size, true);
	xhci_sync_dma(ctrl, ctrl->bulk_out_ring.trbs,
	    (size_t)ctrl->bulk_out_ring.count * sizeof(struct xhci_trb), true);
	xhci_sync_dma(ctrl, ctrl->bulk_in_ring.trbs,
	    (size_t)ctrl->bulk_in_ring.count * sizeof(struct xhci_trb), true);

	if (!xhci_ring_push(&ctrl->cmd_ring,
	    xhci_trb_configure_endpoint(ctrl->input_ctx_pa, slot_id, false))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, slot_id, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	if (comp != XHCI_TRB_COMP_SUCCESS) {
		return false;
	}
	ctrl->bulk_slot_id = slot_id;
	ctrl->bulk_out_dci = out_dci;
	ctrl->bulk_in_dci = in_dci;
	ctrl->bulk_out_ep_addr = bulk_out->ep_addr;
	ctrl->bulk_in_ep_addr = bulk_in->ep_addr;
	ctrl->bulk_out_max_packet = bulk_out->max_packet;
	ctrl->bulk_in_max_packet = bulk_in->max_packet;
	ctrl->bulk_configured = true;
	return true;
}

static inline bool
xhci_bulk_transfer(struct xhci_ctrl *ctrl, bool dir_in, void *buf, uint32_t len,
    unsigned max_polls, uint32_t *actual_out, uint8_t *comp_code_out)
{
	if (actual_out != NULL) {
		*actual_out = 0;
	}
	if (comp_code_out != NULL) {
		*comp_code_out = 0;
	}
	if (ctrl == NULL || !ctrl->running || !ctrl->bulk_configured ||
	    buf == NULL || len == 0 || len > XHCI_BULK_BUF_SIZE || max_polls == 0) {
		return false;
	}
	struct xhci_ring *ring = dir_in ? &ctrl->bulk_in_ring : &ctrl->bulk_out_ring;
	uint8_t dci = dir_in ? ctrl->bulk_in_dci : ctrl->bulk_out_dci;

	if (!dir_in) {
		const uint8_t *src = (const uint8_t *)buf;
		for (uint32_t i = 0; i < len; i++) {
			ctrl->bulk_buf[i] = src[i];
		}
	}
	xhci_sync_dma(ctrl, ctrl->bulk_buf, len, true);

	uint32_t offset_64k = (uint32_t)(ctrl->bulk_buf_pa & 0xffffu);
	if (offset_64k + len <= 0x10000u) {
		if (!xhci_ring_push(ring, xhci_trb_normal(ctrl->bulk_buf_pa, len, true, dir_in))) {
			return false;
		}
	} else {
		uint32_t first_len = 0x10000u - offset_64k;
		uint32_t second_len = len - first_len;
		struct xhci_trb first = xhci_trb_normal(ctrl->bulk_buf_pa, first_len, false, false);
		first.control |= XHCI_TRB_CHAIN;
		struct xhci_trb second = xhci_trb_normal(ctrl->bulk_buf_pa + first_len,
		    second_len, true, dir_in);
		if (!xhci_ring_push(ring, first) || !xhci_ring_push(ring, second)) {
			return false;
		}
	}
	xhci_sync_dma(ctrl, ring->trbs, (size_t)ring->count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, ctrl->bulk_slot_id, dci);

	struct xhci_trb ev;
	if (!xhci_poll_xfer_event(ctrl, ctrl->bulk_slot_id, dci, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	uint32_t residual = xhci_trb_xfer_len(&ev);
	uint32_t actual = residual >= len ? 0u : (len - residual);
	if (actual_out != NULL) {
		*actual_out = actual;
	}
	if (comp != XHCI_TRB_COMP_SUCCESS && comp != XHCI_TRB_COMP_SHORT_PACKET) {
		return false;
	}
	if (dir_in) {
		xhci_sync_dma(ctrl, ctrl->bulk_buf, len, false);
		uint8_t *dst = (uint8_t *)buf;
		for (uint32_t i = 0; i < actual; i++) {
			dst[i] = ctrl->bulk_buf[i];
		}
	}
	return true;
}

static inline bool
xhci_reset_endpoint_halt(struct xhci_ctrl *ctrl, uint8_t slot_id, uint8_t dci,
    uint8_t ep_addr, struct xhci_ring *ring, unsigned max_polls, uint8_t *comp_code_out)
{
	if (ctrl == NULL || !ctrl->running || slot_id == 0 || slot_id > ctrl->max_slots_en ||
	    dci < 2u || dci > 31u || ring == NULL || max_polls == 0) {
		return false;
	}
	if (!xhci_ring_push(&ctrl->cmd_ring, xhci_trb_reset_endpoint(slot_id, dci, false))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	struct xhci_trb ev;
	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, slot_id, max_polls, &ev)) {
		return false;
	}
	uint8_t comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	if (comp != XHCI_TRB_COMP_SUCCESS) {
		return false;
	}

	if (!xhci_control_no_data(ctrl, slot_id, xhci_trb_clear_feature_ep_halt(ep_addr),
	    max_polls, comp_code_out)) {
		return false;
	}

	uint64_t deq = ring->phys_base + (uint64_t)ring->index * sizeof(struct xhci_trb);
	if (!xhci_ring_push(&ctrl->cmd_ring,
	    xhci_trb_set_tr_dequeue(deq, ring->cycle, slot_id, dci))) {
		return false;
	}
	xhci_sync_dma(ctrl, ctrl->cmd_ring.trbs,
	    (size_t)ctrl->cmd_ring.count * sizeof(struct xhci_trb), true);
	xhci_ring_doorbell(ctrl, 0u, 0u);

	if (!xhci_poll_event(ctrl, XHCI_TRB_TYPE_CMD_COMPLETION, slot_id, max_polls, &ev)) {
		return false;
	}
	comp = xhci_trb_comp_code(&ev);
	if (comp_code_out != NULL) {
		*comp_code_out = comp;
	}
	return comp == XHCI_TRB_COMP_SUCCESS;
}

#endif
