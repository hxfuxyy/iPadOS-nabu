#ifndef HAKIOS_DWC3_SM8150_H
#define HAKIOS_DWC3_SM8150_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SM8150_USB0_BASE            0x0a600000UL
#define SM8150_USB0_SIZE            0x00100000UL
#define SM8150_USB0_DWC3_OFFSET     0x0000c100u
#define SM8150_USB0_QSCRATCH_BASE   0x0a6f8800UL
#define SM8150_QUSB2_PHY_BASE       0x088e2000UL
#define SM8150_QUSB2_PHY_SIZE       0x00001000UL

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

#define QUSB2PHY_PLL_STATUS         0x38u
#define QUSB2PHY_PLL_LOCK           (1u << 5)
#define QUSB2PHY_PORT_TUNE1         0x80u
#define QUSB2PHY_PORT_TUNE2         0x84u
#define QUSB2PHY_PORT_TUNE3         0x88u
#define QUSB2PHY_PORT_TUNE4         0x8cu
#define QUSB2PHY_PORT_TUNE5         0x90u
#define QUSB2PHY_PWR_CTRL1          0x210u
#define QUSB2PHY_PWR_CTRL1_PWR_DOWN (1u << 0)
#define QUSB2PHY_INTR_CTRL          0x230u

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

#endif
