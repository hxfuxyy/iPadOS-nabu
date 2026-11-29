/* SM8150 Titan 175: CSIPHY1 -> CSID0 RDI0 -> IFE0 WM0. Included by camera_nabu.h. */
#include "camera_ov8856.h"

#define NABU_CSIPHY1_PHYS       0x0ac66000
#define NABU_CSID0_PHYS         0x0acb3000
#define NABU_IFE0_PHYS          0x0acaf000
#define NABU_APPS_SMMU_PHYS     0x15000000
#define NABU_IFE_STREAM         0x840
#define NABU_IFE_STREAM_MASK    0x620
#define NABU_IFE0_GDSC          0xa004
#define NABU_PHY_COMMON         0x800
#define NABU_PHY_LANES          (NABU_PHY_COMMON + 5 * 4)
#define NABU_PHY_POWER          (NABU_PHY_COMMON + 6 * 4)
#define NABU_CSID_FULL_RDI      0x100   /* move the existing Lite RDI registers to the full CSID window */
#define NABU_CSID_FULL_IRQ      0x10
#define NABU_IFE_RESET_ACK      (1u << 31)
#define NABU_IFE_WM0_DONE       1
#define NABU_WIDTH              1640
#define NABU_HEIGHT             1232
#define NABU_STRIDE             RAW10_STRIDE(NABU_WIDTH)
#define NABU_FRAME_BYTES        (NABU_STRIDE * NABU_HEIGHT)
#define NABU_DMA_ALIGN          0x400000 /* one frame fits without crossing an SMMU L1 region */
#define NABU_LINK_HZ            360000000u
#define NABU_TIMER_HZ           300000000u
#define NABU_LANE_COUNT         2
#define NABU_PHY_SELECT         1
#define NABU_LANE_MAP           0x10    /* zero-based D0, D1, no swaps */
#define NABU_DMA_FILL           0xa5

static struct {
	uint32_t l3, mx, old_ife_gdsc, dma_address;
	bool l3_voted, mx_voted, ife_domain, phy_on, csid_ready, wm_armed, dma_uncertain;
} nabu_camss;

/* CAMCC v2 PLL0 (1200 MHz) and PLL3 (800 MHz), both Trion. */
static struct nabu_pll {
	uint32_t base, l, alpha, user;
	uint32_t saved[16];
	bool changed;
} nabu_plls[] = {
	{ .base = 0x0000, .l = 0x3e, .alpha = 0x8000, .user = 0x3100 },
	{ .base = 0x3000, .l = 0x29, .alpha = 0xaaaa, .user = 0x0100 },
};
static const uint8_t nabu_pll_regs[] = {
	PLL_MODE, PLL_L_VAL, PLL_CAL_L_VAL, PLL_USER_CTL, PLL_USER_CTL_U, PLL_USER_CTL_U1,
	PLL_CONFIG_CTL, PLL_CONFIG_CTL_U, PLL_CONFIG_CTL_U1, 0x24, 0x28, 0x2c, PLL_OPMODE, PLL_ALPHA_VAL,
};

static bool
nabu_pll_up(struct nabu_pll *p)
{
	vm_offset_t base = camcc + p->base;
	uint32_t mode = rd(base + PLL_MODE);
	const uint32_t config[] = {
		0, p->l, 0x44, p->user, 0x805, 0xd0, 0x20485699, 0x2267, 0x24, 0, 0, 0x20, 0, p->alpha,
	};

	_Static_assert(sizeof(config) / sizeof(config[0]) == sizeof(nabu_pll_regs), "Trion register list");
	if (mode & (1 | 1u << 20)) {
		bool usable = (mode & (1u << 31 | 1)) == (1u << 31 | 1) &&
		    rd(base + PLL_L_VAL) == p->l && (rd(base + PLL_ALPHA_VAL) & 0xffff) == p->alpha &&
		    (rd(base + PLL_USER_CTL) & 0xff00) == p->user;

		if (!usable) {
			say("camera: inherited CAMCC PLL at %#x has unexpected rate or state %#x\n", p->base, mode);
		}
		return usable;
	}
	for (unsigned i = 0; i < sizeof(nabu_pll_regs); i++) {
		p->saved[i] = rd(base + nabu_pll_regs[i]);
	}
	p->changed = true;
	wr(base + PLL_MODE, mode & ~5u);
	for (unsigned i = 1; i < sizeof(nabu_pll_regs); i++) {
		wr(base + nabu_pll_regs[i], config[i]);
	}
	wr(base + PLL_MODE, mode | 1u << 23 | 4);
	wr(base + PLL_OPMODE, 1);
	if (!wait_reg(base, PLL_MODE, 1u << 31, 1u << 31, 1000)) {
		say("camera: CAMCC PLL at %#x failed to lock (mode %#x)\n", p->base, rd(base));
		return false;
	}
	wr(base + PLL_USER_CTL, p->user | 7);
	wr(base + PLL_MODE, rd(base + PLL_MODE) | 1);
	return true;
}

static struct nabu_clock {
	bool gcc, root;
	uint16_t offset;
	uint16_t cfg;                   /* RCG selector/HID or CBCR enable */
	uint32_t saved;
	bool changed;
} nabu_clocks[] = {
	{ true,  false, 0xb030, 1, 0, false },     /* GCC camera HF AXI */
	{ true,  false, 0xb034, 1, 0, false },     /* GCC camera SF AXI */
	{ false, true,  0x7058, 0x20e, 0, false }, /* Slow AHB 80 MHz, PLL0 even / 7.5 */
	{ false, true,  0xc170, 0x105, 0, false }, /* CAMNOC 400 MHz, PLL0 main / 3 */
	{ false, true,  0xa064, 0x301, 0, false }, /* PHY RX 400 MHz, PLL0 odd */
	{ false, true,  0x6028, 0x203, 0, false }, /* PHY1 timer 300 MHz, PLL0 even / 2 */
	{ false, true,  0xa03c, 0x301, 0, false }, /* CSID0 400 MHz, PLL0 odd */
	{ false, true,  0xa010, 0x601, 0, false }, /* IFE0 400 MHz, PLL3 even */
	{ false, false, 0xc168, 1, 0, false },     /* CPAS AHB */
	{ false, false, 0xc1c8, 1, 0, false },     /* CAMCC core AHB */
	{ false, false, 0xc18c, 1, 0, false },     /* CAMNOC AXI */
	{ false, false, 0x6040, 1, 0, false },     /* PHY1 timer */
	{ false, false, 0x6044, 1, 0, false },     /* PHY1 RX */
	{ false, false, 0xa080, 1, 0, false },     /* IFE0 AXI */
	{ false, false, 0xa028, 1, 0, false },     /* IFE0 core */
	{ false, false, 0xa07c, 1, 0, false },     /* IFE0 CPHY RX branch (also clocked in D-PHY) */
	{ false, false, 0xa054, 1, 0, false },     /* CSID0 */
};

static bool
nabu_camss_vote(bool on)
{
	uint32_t address[3], value[3];
	unsigned n = 0;

	if (on) {
		int mx = rail_position("mx.lvl", MX_LEVEL, &nabu_camss.mx);
		uint32_t l3 = rpmh_resource("ldoc3", NULL, 0, NULL);

		if (mx < 0 || !l3 || (l3 & 3)) {
			say("camera: CAMSS MX or PM8150L L3 is missing from command DB\n");
			return false;
		}
		nabu_camss.l3 = l3;
		address[n] = nabu_camss.mx;
		value[n++] = (uint32_t)mx;
		address[n] = l3 + VRM_VOLTAGE;
		value[n++] = 1200;
		address[n] = l3 + VRM_ENABLE;
		value[n++] = 1;
	} else {
		if (nabu_camss.l3_voted) {
			address[n] = nabu_camss.l3 + VRM_ENABLE;
			value[n++] = 0;
		}
		if (nabu_camss.mx_voted) {
			address[n] = nabu_camss.mx;
			value[n++] = 0;
		}
	}
	if (n == 0) {
		return true;
	}
	if (!leaving) {
		hakios_rpmh_lock();
	}
	if (on && rd(rsc + RSC_TCS(CAMERA_TCS) + TCS_STATUS)) {
		nabu_camss.l3_voted = nabu_camss.mx_voted = true;
	}
	bool ok = rpmh_write(n, address, value);

	if (!leaving) {
		hakios_rpmh_unlock();
	}
	if (!on && ok) {
		nabu_camss.l3_voted = nabu_camss.mx_voted = false;
	}
	say("camera: CAMSS MX and PM8150L L3 (PHY 1.2 V) %s%s\n", on ? "enable" : "release", ok ? "" : " failed");
	return ok;
}

static bool
nabu_camss_clocks_up(void)
{
	nabu_camss.old_ife_gdsc = rd(camcc + NABU_IFE0_GDSC);
	if (rd(camcc + 0xa028) & 1 || rd(camcc + 0xa054) & 1 || rd(camcc + 0x6044) & 1) {
		say("camera: CAMSS capture clocks already enabled\n");
		return false;
	}
	if (!nabu_camss_vote(true)) {
		return false;
	}
	nabu_camss.ife_domain = (nabu_camss.old_ife_gdsc & GDSC_COLLAPSE) != 0;
	wr(camcc + NABU_IFE0_GDSC, nabu_camss.old_ife_gdsc & ~GDSC_COLLAPSE);
	if (!wait_bits(NABU_IFE0_GDSC, GDSC_ON, GDSC_ON, 1000)) {
		say("camera: IFE0 GDSC did not power on (%#x)\n", rd(camcc + NABU_IFE0_GDSC));
		return false;
	}
	for (unsigned i = 0; i < sizeof(nabu_plls) / sizeof(nabu_plls[0]); i++) {
		if (!nabu_pll_up(&nabu_plls[i])) {
			return false;
		}
	}
	for (unsigned i = 0; i < sizeof(nabu_clocks) / sizeof(nabu_clocks[0]); i++) {
		struct nabu_clock *c = &nabu_clocks[i];
		vm_offset_t reg = (c->gcc ? gcc : camcc) + c->offset;
		uint32_t mask = c->root ? 0x371f : 1;

		c->saved = rd(reg + (c->root ? 4 : 0));
		c->changed = (c->saved & mask) != c->cfg;
		if (c->changed) {
			wr(reg + (c->root ? 4 : 0), (c->saved & ~mask) | c->cfg);
			if (c->root) {
				wr(reg, rd(reg) | CMD_UPDATE);
			}
		}
		if (!wait_reg(reg, 0, c->root ? CMD_UPDATE : CBCR_OFF | 1, c->root ? 0 : 1, 1000) ||
		    (rd(reg + (c->root ? 4 : 0)) & mask) != c->cfg) {
			say("camera: %s capture clock %#x failed, cmd/branch %#x\n",
			    c->gcc ? "GCC" : "CAMCC", c->offset, rd(reg));
			return false;
		}
	}
	say("camera: CSIPHY1 timer 300 MHz, CAMNOC/CSID0/IFE0 400 MHz\n");
	return true;
}

static void
nabu_camss_clocks_down(void)
{
	for (unsigned i = sizeof(nabu_clocks) / sizeof(nabu_clocks[0]); i-- != 0;) {
		struct nabu_clock *c = &nabu_clocks[i];
		vm_offset_t reg = (c->gcc ? gcc : camcc) + c->offset;

		if (c->changed) {
			wr(reg + (c->root ? 4 : 0), c->saved);
			if (c->root) {
				wr(reg, rd(reg) | CMD_UPDATE);
				if (!wait_reg(reg, 0, CMD_UPDATE, 0, 1000)) {
					say("camera: CAMCC RCG %#x restore timed out\n", c->offset);
				}
			}
			c->changed = false;
		}
	}
	for (unsigned i = sizeof(nabu_plls) / sizeof(nabu_plls[0]); i-- != 0;) {
		struct nabu_pll *p = &nabu_plls[i];
		vm_offset_t base = camcc + p->base;

		if (p->changed) {
			wr(base + PLL_MODE, rd(base + PLL_MODE) & ~5u);
			for (unsigned j = 1; j < sizeof(nabu_pll_regs); j++) {
				wr(base + nabu_pll_regs[j], p->saved[j]);
			}
			wr(base + PLL_MODE, p->saved[0]);
			p->changed = false;
		}
	}
	if (nabu_camss.ife_domain) {
		wr(camcc + NABU_IFE0_GDSC, rd(camcc + NABU_IFE0_GDSC) | GDSC_COLLAPSE);
		nabu_camss.ife_domain = false;
	}
}

/* Linux csiphy_settle_cnt_calc(), with the stock DT's timer rate. */
#define NABU_SETTLE ((85000ull + 6 * (1000000000000ull / (2 * NABU_LINK_HZ))) / \
    (1000000000000ull / NABU_TIMER_HZ) - 6)

static void
nabu_csiphy_up(void)
{
	/* CSIPHY v1.1 D-PHY. Data lanes are 0x200 apart, clock lane at 0x700. */
	static const struct { uint8_t offset, value; } lane[] = {
		{ 0x04, 0x0c }, { 0x2c, 0x01 }, { 0x34, 0x0f }, { 0x1c, 0x0a },
		{ 0x14, 0x60 }, { 0x3c, 0xb8 }, { 0x10, 0x52 }, { 0x60, 0x00 }, { 0x64, 0x7f },
	};

	nabu_camss.phy_on = true;
	wr(csiphy + NABU_PHY_COMMON, 1);
	spin_us(5000);
	wr(csiphy + NABU_PHY_COMMON, 0);
	wr(csiphy + NABU_PHY_POWER, 1);
	wr(csiphy + NABU_PHY_COMMON + 7 * 4, 2);
	for (unsigned i = 0; i < NABU_LANE_COUNT + 1; i++) {
		bool clock = i == NABU_LANE_COUNT;
		vm_offset_t base = csiphy + (clock ? 0x700 : 0x200 * i);

		for (unsigned j = 0; j < sizeof(lane) / sizeof(lane[0]); j++) {
			wr(base + lane[j].offset, lane[j].value);
		}
		wr(base, clock ? 0x80 : 0x90);
		wr(base + 0x08, NABU_SETTLE);
		wr(base + 0x38, clock ? 0x1f : 0xfe);
		if (clock) {
			wr(base + 0x28, 4);
			wr(base + 0x0c, 0xa5);
		}
	}
	for (unsigned i = 11; i < 22; i++) {
		wr(csiphy + NABU_PHY_COMMON + i * 4, 0);
	}
	wr(csiphy + NABU_PHY_LANES, 0x85); /* Clock, D0 and D1 */
	say("camera: CSIPHY1 D-PHY %u lanes, map %#x, HS settle %u\n", NABU_LANE_COUNT, NABU_LANE_MAP,
	    (unsigned)NABU_SETTLE);
}

static bool
nabu_csid_up(void)
{
	const uint32_t cfg = (RAW10_DT << 16) | (0xfu << 12) | 7; /* VC0/DT ID0, packed payload */
	const vm_offset_t rdi = csid + NABU_CSID_FULL_RDI;

	wr(csid + CSID_TOP_IRQ_MASK, 1);
	wr(csid + CSID_TOP_IRQ_CLEAR, 1);
	wr(csid + CSID_IRQ_CMD, 1);
	wr(csid + CSID_RST_STROBES, 0x1e);
	if (!wait_reg(csid, CSID_TOP_IRQ_STATUS, 1, 1, 100000)) {
		wr(csid + CSID_TOP_IRQ_MASK, 0);
		say("camera: CSID0 reset timed out (version %#x)\n", rd(csid + CSID_HW_VERSION));
		return false;
	}
	nabu_camss.csid_ready = true;
	wr(csid + CSID_TOP_IRQ_CLEAR, ~0u);
	wr(csid + CSID_CSI2_RX_IRQ_CLEAR, ~0u);
	wr(csid + CSID_RDI0_IRQ_CLEAR + NABU_CSID_FULL_IRQ, ~0u);
	wr(csid + CSID_IRQ_CMD, 1);
	wr(csid + CSID_TOP_IRQ_MASK, 0);
	wr(csid + CSID_CSI2_RX_IRQ_MASK, 0);
	wr(csid + CSID_RDI0_IRQ_MASK + NABU_CSID_FULL_IRQ, 0);

	wr(csid + CSID_CSI2_RX_CFG0, NABU_PHY_SELECT << 20 | NABU_LANE_MAP << 4 | (NABU_LANE_COUNT - 1));
	wr(csid + CSID_CSI2_RX_CFG1, 1u << 6 | 1); /* MISR and packet ECC */
	wr(rdi + CSID_RDI0_CTRL, 0);
	wr(rdi + CSID_RDI0_CFG0, cfg);
	wr(rdi + CSID_RDI0_CFG1, 2); /* timestamp after IRQ */
	wr(rdi + CSID_RDI0_FRM_DROP_PATTERN, 0);
	wr(rdi + CSID_RDI0_FRM_DROP_PERIOD, 1);
	wr(rdi + CSID_RDI0_IRQ_SUB_PATTERN, 0);
	wr(rdi + CSID_RDI0_IRQ_SUB_PERIOD, 1);
	wr(rdi + CSID_RDI0_PIX_DROP_PATTERN, 0);
	wr(rdi + CSID_RDI0_PIX_DROP_PERIOD, 1);
	wr(rdi + CSID_RDI0_LINE_DROP_PATTERN, 0);
	wr(rdi + CSID_RDI0_LINE_DROP_PERIOD, 1);
	wr(rdi + CSID_RDI0_CFG0, cfg | 1u << 31);
	wr(rdi + CSID_RDI0_CTRL, 1); /* resume at the next frame boundary */
	return true;
}

static bool
nabu_ov8856_write(struct bus *bus, uint8_t addr, uint16_t reg, uint8_t value)
{
	const uint8_t out[] = { reg >> 8, reg & 0xff, value };

	if (!i2c_transfer(bus, addr, out, sizeof(out), NULL, 0)) {
		say("camera: OV8856 write %#06x <- %#04x failed\n", reg, value);
		return false;
	}
	return true;
}

static bool
nabu_ov8856_program(struct bus *bus, uint8_t addr)
{
	if (!nabu_ov8856_write(bus, addr, 0x0103, 1)) {
		return false;
	}
	wait_ms(5);
	for (unsigned i = 0; i < sizeof(nabu_ov8856_pll) / sizeof(nabu_ov8856_pll[0]); i++) {
		if (leaving || !nabu_ov8856_write(bus, addr, nabu_ov8856_pll[i].address, nabu_ov8856_pll[i].value)) {
			return false;
		}
	}
	for (unsigned i = 0; i < sizeof(nabu_ov8856_mode) / sizeof(nabu_ov8856_mode[0]); i++) {
		if (leaving || !nabu_ov8856_write(bus, addr, nabu_ov8856_mode[i].address, nabu_ov8856_mode[i].value)) {
			return false;
		}
	}
	const uint8_t size_reg[] = { 0x38, 0x08 };
	uint8_t size[4];

	if (!i2c_transfer(bus, addr, size_reg, sizeof(size_reg), size, sizeof(size)) ||
	    ((unsigned)size[0] << 8 | size[1]) != NABU_WIDTH ||
	    ((unsigned)size[2] << 8 | size[3]) != NABU_HEIGHT) {
		say("camera: OV8856 output size did not read back\n");
		return false;
	}
	return true;
}

static bool
nabu_dma_up(void)
{
	frames_bytes = round_page(NABU_FRAME_BYTES);
	if (kmem_alloc_contig(kernel_map, &frames, frames_bytes, PAGE_MASK, UINT32_MAX / PAGE_SIZE,
	    (NABU_DMA_ALIGN - 1) / PAGE_SIZE, KMA_KOBJECT | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		say("camera: no contiguous low DMA memory for %u-byte OV8856 frame\n", NABU_FRAME_BYTES);
		return false;
	}
	uint64_t pa = kvtophys(frames);

	if (!pa || (pa & (NABU_DMA_ALIGN - 1)) || pa + frames_bytes > (1ull << 32) ||
	    kvtophys(frames + frames_bytes - PAGE_SIZE) != pa + frames_bytes - PAGE_SIZE) {
		say("camera: OV8856 DMA allocation is outside the supported range (%#llx)\n", pa);
		return false;
	}
	memset((void *)frames, NABU_DMA_FILL, frames_bytes);
	hakios_cache_flush(frames, frames + frames_bytes);
	nabu_camss.dma_address = (uint32_t)pa;
	smmu = ml_io_map(NABU_APPS_SMMU_PHYS, 0x1000);
	if (!smmu) {
		return false;
	}
	uint32_t scr0 = rd(smmu + SMMU_SCR0);

	say("camera: IFE0 DMA target %#x, %u bytes, apps SMMU SCR0 %#x\n",
	    nabu_camss.dma_address, NABU_FRAME_BYTES, scr0);
	if (scr0 & 1) { /* CLIENTPD: all clients bypass. */
		return true;
	}
	if ((scr0 & 8) || !(rd(smmu + SMMU_IDR0) & 1u << 27)) {
		say("camera: apps SMMU uses an unsupported stream match layout\n");
		return false;
	}
	return camera_smmu_up(NABU_APPS_SMMU_PHYS, NABU_IFE_STREAM, NABU_IFE_STREAM_MASK, pa);
}

static void
nabu_camss_status(void)
{
	say("camera: CSID0 top %#x RX %#x RDI0 %#x status %#x packets %#x ECC %#x CRC %#x\n",
	    rd(csid + CSID_TOP_IRQ_STATUS), rd(csid + CSID_CSI2_RX_IRQ_STATUS),
	    rd(csid + CSID_RDI0_IRQ_STATUS + NABU_CSID_FULL_IRQ),
	    rd(csid + CSID_RDI0_STATUS + NABU_CSID_FULL_RDI),
	    rd(csid + CSID_CSI2_RX_PKTS), rd(csid + CSID_CSI2_RX_ECC), rd(csid + CSID_CSI2_RX_CRC));
	say("camera: IFE0 IRQ %#x/%#x violation %#x BUS IRQ %#x/%#x/%#x comp error %#x WM0 %#x/%#x\n",
	    rd(ife + IFE_IRQ_STATUS0), rd(ife + IFE_IRQ_STATUS1), rd(ife + IFE_VIOLATION_STATUS),
	    rd(ife + BUS_IRQ_STATUS0), rd(ife + BUS_IRQ_STATUS1), rd(ife + BUS_IRQ_STATUS2),
	    rd(ife + BUS_COMP_ERROR), rd(ife + WM0_STATUS0), rd(ife + WM0_STATUS1));
	smmu_faults();
}

/* Stop the CSI source before resetting the write path and releasing its DMA target. */
static bool
nabu_camss_stop(void)
{
	if (nabu_camss.csid_ready) {
		wr(csid + CSID_RDI0_CTRL + NABU_CSID_FULL_RDI, 2); /* halt immediately */
		wr(csid + CSID_RDI0_CFG0 + NABU_CSID_FULL_RDI, 0);
		wr(csid + CSID_CSI2_RX_CFG1, 0);
		nabu_camss.csid_ready = false;
	}
	if (nabu_camss.phy_on) {
		wr(csiphy + NABU_PHY_LANES, 0);
		wr(csiphy + NABU_PHY_POWER, 0);
		nabu_camss.phy_on = false;
	}
	if (nabu_camss.wm_armed) {
		wr(ife + WM0_CFG, 0);
		wr(ife + IFE_REG_UPDATE, 2);
		wr(ife + IFE_IRQ_CLEAR0, NABU_IFE_RESET_ACK);
		wr(ife + IFE_IRQ_GLOBAL_CLEAR, 1);
		wr(ife + IFE_IRQ_MASK0, NABU_IFE_RESET_ACK);
		wr(ife + IFE_GLOBAL_RESET, 0x3fff);
		nabu_camss.dma_uncertain = !wait_reg(ife, IFE_IRQ_STATUS0, NABU_IFE_RESET_ACK, NABU_IFE_RESET_ACK, 100000);
		wr(ife + IFE_IRQ_MASK0, 0);
		wr(ife + BUS_IRQ_MASK1, 0);
		wr(ife + IFE_IRQ_CLEAR0, ~0u);
		wr(ife + IFE_IRQ_GLOBAL_CLEAR, 1);
		nabu_camss.wm_armed = false;
		ife_running = false;
		if (nabu_camss.dma_uncertain) {
			say("camera: IFE0 DMA reset did not acknowledge, retaining the DMA mapping and buffer\n");
		}
	}
	return !nabu_camss.dma_uncertain;
}

static bool
nabu_frame_changed(const uint8_t *data, unsigned start)
{
	for (unsigned i = start; i < start + 16; i++) {
		if (data[i] != NABU_DMA_FILL) {
			return true;
		}
	}
	return false;
}

static void
nabu_frame_log(void)
{
	const uint8_t *data = (const void *)frames;
	uint32_t checksum = 2166136261u; /* FNV-1a */

	hakios_cache_invalidate(frames, frames + frames_bytes);
	if (!nabu_frame_changed(data, 0) || !nabu_frame_changed(data, (NABU_HEIGHT - 1) * NABU_STRIDE)) {
		say("camera: WM0 completed but DMA still has its initial fill at the start or last line\n");
		return;
	}
	for (unsigned i = 0; i < NABU_FRAME_BYTES; i++) {
		checksum = (checksum ^ data[i]) * 16777619u;
	}
	say("camera: OV8856 RAW10 frame %ux%u stride %u, %u bytes, FNV-1a %08x\n",
	    NABU_WIDTH, NABU_HEIGHT, NABU_STRIDE, NABU_FRAME_BYTES, checksum);
	say("camera: first 16 bytes %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
	    data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7],
	    data[8], data[9], data[10], data[11], data[12], data[13], data[14], data[15]);
}

static bool
nabu_arm_write_master(void)
{
	nabu_camss.wm_armed = true;   /* Reset the write path after partial configuration too. */
	/* The sensor can produce another frame before we stop it. Reuse the single DMA buffer. */
	return ife_config(nabu_camss.dma_address, NABU_FRAME_BYTES, 0);
}

static void
nabu_capture(struct bus *bus, uint8_t address)
{
	bool done = false;

	csiphy = ml_io_map(NABU_CSIPHY1_PHYS, 0x1000);
	csid = ml_io_map(NABU_CSID0_PHYS, 0x1000);
	ife = ml_io_map(NABU_IFE0_PHYS, 0x4000);
	if (!csiphy || !csid || !ife) {
		say("camera: could not map CSIPHY1, CSID0 or IFE0\n");
		return;
	}
	if (!nabu_ov8856_program(bus, address) || !nabu_camss_clocks_up() || !nabu_dma_up() || leaving) {
		return;
	}
	nabu_csiphy_up();
	if (!nabu_csid_up()) {
		nabu_camss_status();
		return;
	}
	if (!nabu_arm_write_master() || leaving) {
		nabu_camss_status();
		return;
	}
	bool started = nabu_ov8856_write(bus, address, 0x0100, 1);

	if (started) {
		say("camera: OV8856 streaming, waiting for IFE0 WM0 frame done\n");
		for (unsigned i = 0; i < 500 && !leaving; i++) {
			if (rd(ife + BUS_IRQ_STATUS1) & NABU_IFE_WM0_DONE) {
				done = true;
				break;
			}
			wait_ms(1);
		}
	}
	if (!done) {
		say("camera: no OV8856 frame done\n");
	}
	nabu_camss_status();
	if (!leaving) {
		/* Attempt standby even after a lost stream-on ACK. */
		if (!nabu_ov8856_write(bus, address, 0x0100, 0)) {
			gpio_set(hw->reset, false);
		}
		if (nabu_camss_stop() && done) {
			nabu_frame_log();
		}
	}
}

static bool
nabu_capture_down(void)
{
	bool idle = nabu_camss_stop() && !camera_smmu_detach_failed;

	if (idle && camera_smmu_saved) {
		if (!leaving) {
			lck_mtx_lock(&hakios_smmu_lock);
		}
		idle = camera_smmu_restore();
		if (!leaving) {
			lck_mtx_unlock(&hakios_smmu_lock);
		}
	}
	if (idle) {
		if (!leaving && page_tables) {
			vm_size_t table_bytes = (2 + ((frames_bytes + 0x1fffff) >> 21)) * 4096;

			kmem_free(kernel_map, page_tables, round_page(table_bytes));
			page_tables = 0;
		}
		if (!leaving && frames) {
			kmem_free(kernel_map, frames, frames_bytes);
			frames = 0;
		}
	}
	nabu_camss_clocks_down();
	return nabu_camss_vote(false) && idle;
}
