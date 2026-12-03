/* SM8150 Titan 175: CSIPHY0/1 -> CSID0 RDI0 -> IFE0 WM0. Included by camera_nabu.h. */
#include "camera_ov8856.h"
#include "camera_ov13b10.h"

#define NABU_CSIPHY0_PHYS       0x0ac65000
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
#define NABU_DMA_ALIGN          0x400000
#define NABU_FRONT_PHY          1
#define NABU_REAR_PHY           0
#define NABU_REAR_WIDTH         2104
#define NABU_REAR_HEIGHT        1560
#define NABU_REAR_FRAME_BYTES   (RAW10_STRIDE(NABU_REAR_WIDTH) * NABU_REAR_HEIGHT)
#define NABU_FULL_WIDTH         4208
#define NABU_FULL_HEIGHT        3120
#define NABU_FULL_FRAME_BYTES   (RAW10_STRIDE(NABU_FULL_WIDTH) * NABU_FULL_HEIGHT)
#define NABU_VAF_GPIO           29
#define NABU_VCM_ADDRESS        0x0c
#define NABU_VCM_MAX            608
#define NABU_VCM_DEFAULT        253
#define NABU_DMA_FILL           0xa5
#define NABU_OV8856_TEST_PATTERN 0x5e00
#define NABU_OV13B10_TEST_PATTERN 0x5080
#define NABU_COLOR_BARS          (1u << 7)

static const struct nabu_capture_mode {
	const char *chip;
	const struct nabu_sensor_reg *init, *mode;
	unsigned init_count, mode_count, width, height, lanes, lane_map, settle;
	uint16_t pattern_reg;
	uint16_t frame_lines, gain_unity, gain_limit;
	uint8_t exposure_shift, minimum_lines, margin, bayer;
	uint32_t line_ns;
} nabu_capture_modes[] = {
	[NABU_REAR_PHY] = {
		"OV13B10", nabu_ov13b10_init, nabu_ov13b10_mode, sizeof(nabu_ov13b10_init) / sizeof(nabu_ov13b10_init[0]),
		sizeof(nabu_ov13b10_mode) / sizeof(nabu_ov13b10_mode[0]), NABU_REAR_WIDTH, NABU_REAR_HEIGHT, 4, 0x3210, 21,
		NABU_OV13B10_TEST_PATTERN, 0xc7c, 0x100, 0xf80, 0, 4, 8, 1, 10499,
	},
	[NABU_FRONT_PHY] = {
		"OV8856", nabu_ov8856_pll, nabu_ov8856_mode, sizeof(nabu_ov8856_pll) / sizeof(nabu_ov8856_pll[0]),
		sizeof(nabu_ov8856_mode) / sizeof(nabu_ov8856_mode[0]), NABU_WIDTH, NABU_HEIGHT, 2, 0x10, 22,
		NABU_OV8856_TEST_PATTERN, 0x5ea, 0x80, 0x7ff, 4, 6, 6, 1, 22130,
	},
};

static const struct nabu_capture_mode nabu_full_mode = {
	"OV13B10", nabu_ov13b10_init, nabu_ov13b10_full, sizeof(nabu_ov13b10_init) / sizeof(nabu_ov13b10_init[0]),
	sizeof(nabu_ov13b10_full) / sizeof(nabu_ov13b10_full[0]), NABU_FULL_WIDTH, NABU_FULL_HEIGHT, 4, 0x3210, 21,
	NABU_OV13B10_TEST_PATTERN, 0x18f8, 0x100, 0xf80, 0, 4, 8, 1, 10499,
};

static uint32_t nabu_focus_position = HAKIOS_CAMERA_NO_FOCUS;
static uint32_t nabu_vaf_cfg, nabu_vaf_io;
static bool nabu_vaf_on;

static struct {
	uint32_t l3, mx, old_ife_gdsc, dma_address, dma_slot_bytes, dma_slots;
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
	uint8_t phy;                    /* 0 for shared clocks, otherwise CSIPHY index + 1 */
} nabu_clocks[] = {
	{ true,  false, 0xb030, 1, 0, false, 0 },     /* GCC camera HF AXI */
	{ true,  false, 0xb034, 1, 0, false, 0 },     /* GCC camera SF AXI */
	{ false, true,  0x7058, 0x20e, 0, false, 0 }, /* Slow AHB 80 MHz, PLL0 even / 7.5 */
	{ false, true,  0xc170, 0x105, 0, false, 0 }, /* CAMNOC 400 MHz, PLL0 main / 3 */
	{ false, true,  0xa064, 0x301, 0, false, 0 }, /* PHY RX 400 MHz, PLL0 odd */
	{ false, true,  0x6028, 0x203, 0, false, 2 }, /* PHY1 timer 300 MHz, PLL0 even / 2 */
	{ false, true,  0x6004, 0x203, 0, false, 1 }, /* PHY0 timer 300 MHz, PLL0 even / 2 */
	{ false, true,  0xa03c, 0x301, 0, false, 0 }, /* CSID0 400 MHz, PLL0 odd */
	{ false, true,  0xa010, 0x601, 0, false, 0 }, /* IFE0 400 MHz, PLL3 even */
	{ false, false, 0xc168, 1, 0, false, 0 },     /* CPAS AHB */
	{ false, false, 0xc18c, 1, 0, false, 0 },     /* CAMNOC AXI */
	{ false, false, 0x6040, 1, 0, false, 2 },     /* PHY1 timer */
	{ false, false, 0x6044, 1, 0, false, 2 },     /* PHY1 RX */
	{ false, false, 0x601c, 1, 0, false, 1 },     /* PHY0 timer */
	{ false, false, 0x6020, 1, 0, false, 1 },     /* PHY0 RX */
	{ false, false, 0xa080, 1, 0, false, 0 },     /* IFE0 AXI */
	{ false, false, 0xa028, 1, 0, false, 0 },     /* IFE0 core */
	{ false, false, 0xa07c, 1, 0, false, 0 },     /* IFE0 CPHY RX branch (also clocked in D-PHY) */
	{ false, false, 0xa054, 1, 0, false, 0 },     /* CSID0 */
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
	if (rd(camcc + 0xa028) & 1 || rd(camcc + 0xa054) & 1 || rd(camcc + (hw->csiphy == NABU_FRONT_PHY ? 0x6044 : 0x6020)) & 1) {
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
		if (c->phy && c->phy != hw->csiphy + 1) {
			continue;
		}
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
	say("camera: CSIPHY%u timer 300 MHz, CAMNOC/CSID0/IFE0 400 MHz\n", hw->csiphy);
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

static void
nabu_csiphy_up(const struct nabu_capture_mode *mode)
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
	uint32_t enabled = 1u << 7;
	for (unsigned i = 0; i <= mode->lanes; i++) {
		bool clock = i == mode->lanes;
		if (!clock) {
			enabled |= 1u << (2 * i);
		}
		vm_offset_t base = csiphy + (clock ? 0x700 : 0x200 * i);

		for (unsigned j = 0; j < sizeof(lane) / sizeof(lane[0]); j++) {
			wr(base + lane[j].offset, lane[j].value);
		}
		wr(base, clock ? 0x80 : 0x90);
		wr(base + 0x08, mode->settle);
		wr(base + 0x38, clock ? 0x1f : 0xfe);
		if (clock) {
			wr(base + 0x28, 4);
			wr(base + 0x0c, 0xa5);
		}
	}
	for (unsigned i = 11; i < 22; i++) {
		wr(csiphy + NABU_PHY_COMMON + i * 4, 0);
	}
	wr(csiphy + NABU_PHY_LANES, enabled);
	say("camera: CSIPHY%u D-PHY %u lanes, map %#x, HS settle %u\n", hw->csiphy, mode->lanes, mode->lane_map, mode->settle);
}

static bool
nabu_csid_up(const struct nabu_capture_mode *mode)
{
	/* Full Titan 175 has IPP and PPP in addition to the three RDI paths. */
	static const struct { uint16_t status, cfg; uint32_t clear, prepare; } paths[] = {
		{ 0x30, 0x200, 0x7fff, 1 },   /* IPP */
		{ 0x40, 0x300, 0x7fff, 2 },   /* RDI0 */
		{ 0x50, 0x400, 0x7fff, 2 },   /* RDI1 */
		{ 0x60, 0x500, 0x7fff, 2 },   /* RDI2 */
		{ 0xa0, 0x700, 0xffff, 1 },   /* PPP */
	};
	const uint32_t cfg = (RAW10_DT << 16) | (0xfu << 12) | 7; /* VC0/DT ID0, packed payload */
	const vm_offset_t rdi = csid + NABU_CSID_FULL_RDI;

	wr(csid + CSID_CSI2_RX_IRQ_MASK, 0);
	wr(csid + CSID_CSI2_RX_IRQ_CLEAR, 0xfffffff);
	for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		wr(csid + paths[i].status + 4, 0);
		wr(csid + paths[i].status + 8, paths[i].clear);
		wr(csid + paths[i].cfg, paths[i].prepare);
	}
	wr(csid + CSID_CSI2_RX_CFG1, 0x80);
	wr(csid + CSID_TOP_IRQ_MASK, 1);
	const uint32_t strobes[] = { 0x1e, 1 }; /* hardware, then software registers */
	for (unsigned i = 0; i < sizeof(strobes) / sizeof(strobes[0]); i++) {
		wr(csid + CSID_TOP_IRQ_CLEAR, 1);
		wr(csid + CSID_IRQ_CMD, 1);
		wr(csid + CSID_RST_STROBES, strobes[i]);
		if (!wait_reg(csid, CSID_TOP_IRQ_STATUS, 1, 1, 100000)) {
			wr(csid + CSID_TOP_IRQ_MASK, 0);
			say("camera: CSID0 reset strobe %#x timed out (version %#x)\n", strobes[i], rd(csid + CSID_HW_VERSION));
			return false;
		}
	}
	spin_us(3000);
	nabu_camss.csid_ready = true;
	wr(csid + CSID_TOP_IRQ_CLEAR, 1);
	wr(csid + CSID_CSI2_RX_IRQ_CLEAR, 0xfffffff);
	wr(csid + CSID_RDI0_IRQ_CLEAR + NABU_CSID_FULL_IRQ, 0x7fff);
	wr(csid + CSID_IRQ_CMD, 1);
	wr(csid + CSID_TOP_IRQ_MASK, 0);
	wr(csid + CSID_CSI2_RX_IRQ_MASK, 0);
	wr(csid + CSID_RDI0_IRQ_MASK + NABU_CSID_FULL_IRQ, 0);

	wr(csid + CSID_CSI2_RX_CFG0, hw->csiphy << 20 | mode->lane_map << 4 | (mode->lanes - 1));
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
nabu_sensor_write(struct bus *bus, uint8_t addr, uint16_t reg, uint8_t value)
{
	const uint8_t out[] = { reg >> 8, reg & 0xff, value };

	if (!i2c_transfer(bus, addr, out, sizeof(out), NULL, 0)) {
		say("camera: %s write %#06x <- %#04x failed\n", hw->name, reg, value);
		return false;
	}
	return true;
}

static bool
nabu_vcm_reg(struct bus *bus, uint8_t reg, uint8_t value)
{
	const uint8_t data[] = { reg, value };

	return i2c_transfer(bus, NABU_VCM_ADDRESS, data, sizeof(data), NULL, 0);
}

static bool
nabu_vcm_status(struct bus *bus, uint8_t *status)
{
	const uint8_t reg = 0x05;

	return i2c_transfer(bus, NABU_VCM_ADDRESS, &reg, 1, status, 1);
}

static bool
nabu_vcm_move(struct bus *bus, uint32_t position)
{
	const uint8_t data[] = { 0x03, position >> 8, position & 0xff };

	for (unsigned i = 0; i < 10 && !leaving; i++) {
		uint8_t status;

		if (!nabu_vcm_status(bus, &status)) {
			return false;
		}
		if (!(status & 1)) {
			if (!i2c_transfer(bus, NABU_VCM_ADDRESS, data, sizeof(data), NULL, 0)) {
				return false;
			}
			nabu_focus_position = position;
			return true;
		}
		wait_ms(1);
	}
	return false;
}

static void
nabu_vcm_power_off(void)
{
	wr(GPIO_IO(NABU_VAF_GPIO), nabu_vaf_io & IO_LATCH);
	wr(GPIO_CFG(NABU_VAF_GPIO), nabu_vaf_cfg);
	nabu_vaf_on = false;
	nabu_focus_position = HAKIOS_CAMERA_NO_FOCUS;
}

static void
nabu_vcm_down(struct bus *bus)
{
	if (!nabu_vaf_on) {
		return;
	}
	while (!leaving && nabu_focus_position != HAKIOS_CAMERA_NO_FOCUS && nabu_focus_position > 0) {
		if (!nabu_vcm_move(bus, nabu_focus_position > 48 ? nabu_focus_position - 48 : 0)) {
			break;
		}
		wait_ms(2);
	}
	if (!leaving) {
		(void)nabu_vcm_reg(bus, 0x02, 1);
	}
	nabu_vcm_power_off();
}

static void
nabu_vcm_up(struct bus *bus)
{
	uint8_t status;

	nabu_vaf_cfg = rd(GPIO_CFG(NABU_VAF_GPIO));
	nabu_vaf_io = rd(GPIO_IO(NABU_VAF_GPIO));
	nabu_gpio_output(NABU_VAF_GPIO, nabu_vaf_cfg, true);
	nabu_vaf_on = true;
	wait_ms(1);
	if (leaving || !nabu_vcm_status(bus, &status)) {
		say("camera: CN3927 status read at 0x0c failed\n");
		nabu_vcm_power_off();
		return;
	}
	if (!nabu_vcm_reg(bus, 0xed, 0xab) || !nabu_vcm_reg(bus, 0x02, 1) || !nabu_vcm_reg(bus, 0x02, 0)) {
		goto failed;
	}
	spin_us(100);
	if (nabu_vcm_reg(bus, 0x06, 0x84) && nabu_vcm_reg(bus, 0x07, 1) &&
	    nabu_vcm_reg(bus, 0x08, 0x59) && nabu_vcm_move(bus, NABU_VCM_DEFAULT)) {
		say("camera: CN3927 at CCI0 master 0 address 0x0c, GPIO29 VAF enabled, lens at %u\n", nabu_focus_position);
		return;
	}
failed:
	say("camera: CN3927 at 0x0c did not acknowledge initialization\n");
	nabu_vcm_down(bus);
}

static void
nabu_update_focus(struct bus *bus)
{
	lck_mtx_lock(&darwin_lock);
	bool pending = darwin_ask.focus_pending && !darwin_switch_to;
	uint32_t position = MIN(darwin_ask.focus, (uint32_t)NABU_VCM_MAX);
	darwin_ask.focus_pending = false;
	lck_mtx_unlock(&darwin_lock);

	if (pending && nabu_focus_position != HAKIOS_CAMERA_NO_FOCUS && position != nabu_focus_position &&
	    !nabu_vcm_move(bus, position)) {
		say("camera: CN3927 focus write failed\n");
		nabu_vcm_down(bus);
	}
}

static struct {
	uint32_t lines, gain;
} nabu_exposure[2] = {
	[NABU_REAR_PHY] = { 0x400, 0x100 },
	[NABU_FRONT_PHY] = { 0x4ce, 0x180 },
};

static bool
nabu_set_exposure(struct bus *bus, uint8_t addr, const struct nabu_capture_mode *mode, uint32_t lines, uint32_t gain)
{
	uint32_t exposure = lines << mode->exposure_shift;
	const uint8_t exposure_out[] = { 0x35, 0x00, exposure >> 16, exposure >> 8, exposure };
	const uint8_t gain_out[] = { 0x35, 0x08, gain >> 8, gain };

	return i2c_transfer(bus, addr, exposure_out, sizeof(exposure_out), NULL, 0) &&
	       i2c_transfer(bus, addr, gain_out, sizeof(gain_out), NULL, 0);
}

static void
nabu_update_exposure(struct bus *bus, uint8_t addr, const struct nabu_capture_mode *mode)
{
	lck_mtx_lock(&darwin_lock);
	bool pending = darwin_ask.pending && !darwin_switch_to;
	uint32_t lines = MIN(MAX(darwin_ask.lines, (uint32_t)mode->minimum_lines),
	    (uint32_t)(mode->frame_lines - mode->margin));
	uint32_t gain = MIN(MAX(darwin_ask.gain, (uint32_t)mode->gain_unity), (uint32_t)mode->gain_limit);
	darwin_ask.pending = false;
	lck_mtx_unlock(&darwin_lock);

	if (!pending || (lines == nabu_exposure[hw->csiphy].lines && gain == nabu_exposure[hw->csiphy].gain)) {
		return;
	}
	if (nabu_set_exposure(bus, addr, mode, lines, gain)) {
		nabu_exposure[hw->csiphy].lines = lines;
		nabu_exposure[hw->csiphy].gain = gain;
	} else {
		say("camera: %s exposure update did not acknowledge\n", mode->chip);
	}
}

static bool
nabu_sensor_program(struct bus *bus, uint8_t addr, const struct nabu_capture_mode *mode)
{
	if (!nabu_sensor_write(bus, addr, 0x0103, 1)) {
		return false;
	}
	wait_ms(5);
	for (unsigned i = 0; i < mode->init_count; i++) {
		if (leaving || !nabu_sensor_write(bus, addr, mode->init[i].address, mode->init[i].value)) {
			return false;
		}
	}
	for (unsigned i = 0; i < mode->mode_count; i++) {
		if (leaving || !nabu_sensor_write(bus, addr, mode->mode[i].address, mode->mode[i].value)) {
			return false;
		}
	}
	if (hw->csiphy == NABU_REAR_PHY &&
	    (!nabu_sensor_write(bus, addr, 0x3500, 0) || !nabu_sensor_write(bus, addr, 0x3501, 4) ||
	    !nabu_sensor_write(bus, addr, 0x3502, 0) || !nabu_sensor_write(bus, addr, 0x3508, 1) ||
	    !nabu_sensor_write(bus, addr, 0x3509, 0))) {
		return false;
	}
	const uint8_t size_reg[] = { 0x38, 0x08 };
	uint8_t size[4];

	if (!i2c_transfer(bus, addr, size_reg, sizeof(size_reg), size, sizeof(size)) ||
	    ((unsigned)size[0] << 8 | size[1]) != mode->width ||
	    ((unsigned)size[2] << 8 | size[3]) != mode->height) {
		say("camera: %s output size did not read back\n", mode->chip);
		return false;
	}
	return true;
}

static bool
nabu_dma_alloc(uint32_t frame_bytes)
{
	frames_bytes = round_page(frame_bytes);
	if (kmem_alloc_contig(kernel_map, &frames, frames_bytes, PAGE_MASK, UINT32_MAX / PAGE_SIZE,
	    (NABU_DMA_ALIGN - 1) / PAGE_SIZE, KMA_KOBJECT | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		say("camera: no contiguous low DMA memory for %u-byte frame\n", frame_bytes);
		return false;
	}
	uint64_t pa = kvtophys(frames);

	if (!pa || (pa & (NABU_DMA_ALIGN - 1)) || pa + frames_bytes > (1ull << 32) ||
	    (pa >> 30) != ((pa + frames_bytes - 1) >> 30) ||
	    kvtophys(frames + frames_bytes - PAGE_SIZE) != pa + frames_bytes - PAGE_SIZE) {
		say("camera: sensor DMA allocation is outside the supported range (%#llx)\n", pa);
		kmem_free(kernel_map, frames, frames_bytes);
		frames = 0;
		return false;
	}
	return true;
}

static bool
nabu_dma_up(uint32_t frame_bytes)
{
	if (frames == 0 && !nabu_dma_alloc(frame_bytes)) {
		return false;
	}
	if (frame_bytes > frames_bytes) {
		return false;
	}
	uint64_t pa = kvtophys(frames);
	memset((void *)frames, NABU_DMA_FILL, frames_bytes);
	hakios_cache_flush(frames, frames + frames_bytes);
	nabu_camss.dma_address = (uint32_t)pa;
	nabu_camss.dma_slot_bytes = (uint32_t)round_page(frame_bytes);
	nabu_camss.dma_slots = frames_bytes >= 2u * (uint64_t)nabu_camss.dma_slot_bytes ? 2u : 1u;
	smmu = ml_io_map(NABU_APPS_SMMU_PHYS, 0x1000);
	if (!smmu) {
		return false;
	}
	uint32_t scr0 = rd(smmu + SMMU_SCR0);

	say("camera: IFE0 DMA target %#x, %u bytes, apps SMMU SCR0 %#x\n",
	    nabu_camss.dma_address, frame_bytes, scr0);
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
	say("camera: CSID0 top %#x RX %#x RDI0 %#x status %#x packets %#x ECC %#x CRC %#x bytes %u/%u\n",
	    rd(csid + CSID_TOP_IRQ_STATUS), rd(csid + CSID_CSI2_RX_IRQ_STATUS),
	    rd(csid + CSID_RDI0_IRQ_STATUS + NABU_CSID_FULL_IRQ),
	    rd(csid + CSID_RDI0_STATUS + NABU_CSID_FULL_RDI),
	    rd(csid + CSID_CSI2_RX_PKTS), rd(csid + CSID_CSI2_RX_ECC), rd(csid + CSID_CSI2_RX_CRC),
	    rd(csid + CSID_RDI0_BYTES_PING + NABU_CSID_FULL_RDI),
	    rd(csid + CSID_RDI0_BYTES_PONG + NABU_CSID_FULL_RDI));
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
nabu_save_frame(const uint8_t *data, const struct nabu_capture_mode *mode, uint32_t stride, uint32_t frame_bytes)
{
	if (keep == 0) {
		return;
	}
	struct cam_header *h = (struct cam_header *)keep;
	uint64_t pa = kvtophys(keep);

	if (pa == 0) {
		return;
	}
	memcpy(h->magic, "RWCAM001", sizeof(h->magic));
	h->width = mode->width;
	h->height = mode->height;
	h->stride = stride;
	h->format = 1;
	h->bayer = mode->bayer;
	h->frames = 1;
	h->frame_bytes = frame_bytes;
	h->source = 1;
	strlcpy(h->sensor, mode->chip, sizeof(h->sensor));
	memcpy((void *)(keep + CAM_HEADER_BYTES), data, frame_bytes);
	hakios_cache_clean(keep, keep + keep_bytes);
	loader_recording[0] = pa;
	loader_recording[1] = keep_bytes;
	loader_recording[2] = keep;
	say("camera: %s RAW10 frame retained for loader recording\n", mode->chip);
}

static void
nabu_frame_log(const struct nabu_capture_mode *mode, uint32_t stride, uint32_t frame_bytes)
{
	const uint8_t *data = (const void *)frames;
	uint32_t checksum = 2166136261u; /* FNV-1a */

	hakios_cache_invalidate(frames, frames + frames_bytes);
	if (!nabu_frame_changed(data, 0) || !nabu_frame_changed(data, (mode->height - 1) * stride)) {
		say("camera: WM0 completed but DMA still has its initial fill at the start or last line\n");
		return;
	}
	for (unsigned i = 0; i < frame_bytes; i++) {
		checksum = (checksum ^ data[i]) * 16777619u;
	}
	say("camera: %s RAW10 frame %ux%u stride %u, %u bytes, FNV-1a %08x\n",
	    mode->chip, mode->width, mode->height, stride, frame_bytes, checksum);
	say("camera: first 16 bytes %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
	    data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7],
	    data[8], data[9], data[10], data[11], data[12], data[13], data[14], data[15]);
	nabu_save_frame(data, mode, stride, frame_bytes);
}

static bool
nabu_arm_write_master(uint32_t frame_bytes)
{
	nabu_camss.wm_armed = true;   /* Reset the write path after partial configuration too. */
	/* The sensor can produce another frame before we stop it. Reuse the single DMA buffer. */
	return ife_config(nabu_camss.dma_address, frame_bytes, 0);
}

static bool
nabu_session_active(void)
{
	return !leaving && darwin_open && !darwin_switch_to &&
	       __atomic_load_n(&nabu_camera_session, __ATOMIC_RELAXED) == nabu_capture_session;
}

static bool
nabu_still_requested(void)
{
	lck_mtx_lock(&darwin_lock);
	bool requested = nabu_still_pending;
	lck_mtx_unlock(&darwin_lock);
	return requested;
}

static bool
nabu_stream_mode(struct bus *bus, uint8_t address, const struct nabu_capture_mode *mode, uint32_t pattern, uint32_t target, uint64_t idle_grace)
{
	const uint32_t stride = RAW10_STRIDE(mode->width);
	const uint32_t frame_bytes = stride * mode->height;
	const bool serve = nabu_camera_mode == 3, full = mode == &nabu_full_mode;
	unsigned completed = 0;
	uint64_t frame_time = 0;

	if (!nabu_sensor_program(bus, address, mode)) {
		return false;
	}
	if (nabu_camera_mode == 3 && pattern == 0 &&
	    !nabu_set_exposure(bus, address, mode, nabu_exposure[hw->csiphy].lines, nabu_exposure[hw->csiphy].gain)) {
		say("camera: %s initial exposure did not acknowledge\n", mode->chip);
		return false;
	}
	if (pattern == 1) {
		if (!nabu_sensor_write(bus, address, mode->pattern_reg, NABU_COLOR_BARS)) {
			return false;
		}
		say("camera: %s sensor color bars enabled\n", mode->chip);
	}
	if (leaving) {
		return false;
	}
	if (full) {
		memset((void *)frames, NABU_DMA_FILL, frame_bytes);
		hakios_cache_flush(frames, frames + round_page(frame_bytes));
	}
	nabu_csiphy_up(mode);
	if (!nabu_csid_up(mode)) {
		nabu_camss_status();
		return false;
	}
	if (!nabu_arm_write_master(frame_bytes) || leaving) {
		nabu_camss_status();
		return false;
	}
	bool started = nabu_sensor_write(bus, address, 0x0100, 1);

	if (started) {
		say("camera: %s streaming, waiting for IFE0 WM0 frame done\n", mode->chip);
		if (serve) {
			lck_mtx_lock(&darwin_lock);
			darwin_streaming = true;
			lck_mtx_unlock(&darwin_lock);
		}
		uint64_t last_frame = darwin_ms();
		unsigned active_buf = 0;
		bool queued_next = false;
		for (unsigned i = 0; !leaving; i++) {
			uint64_t now = darwin_ms();
			if (serve ? (!nabu_session_active() || now - last_frame > FRAME_TIMEOUT_MS ||
			    (now > idle_grace && now - darwin_last_read > IDLE_MS)) : i >= (target == 1 ? 500u : 1500u)) {
				break;
			}
			if (serve && !full && nabu_camss.dma_slots > 1 && !queued_next &&
			    (rd(ife + IFE_REG_UPDATE) & 2) == 0) {
				wr(ife + WM0_IMAGE_ADDR,
				    nabu_camss.dma_address + (active_buf ^ 1u) * nabu_camss.dma_slot_bytes);
				wr(ife + IFE_REG_UPDATE, 2);
				queued_next = true;
			}
			if (rd(ife + BUS_IRQ_STATUS1) & NABU_IFE_WM0_DONE) {
				frame_time = mach_absolute_time();
				if (serve && !full && nabu_still_requested()) {
					break;
				}
				if ((!serve || full) && ++completed == target) {
					break;
				}
				wr(ife + BUS_IRQ_CLEAR1, NABU_IFE_WM0_DONE);
				wr(ife + BUS_IRQ_GLOBAL_CLEAR, 1);
				if (!wait_reg(ife, BUS_IRQ_STATUS1, NABU_IFE_WM0_DONE, 0, 1000)) {
					say("camera: %s WM0 completion did not clear\n", mode->chip);
					break;
				}
				unsigned done_buf = active_buf;
				if (serve && !full && nabu_camss.dma_slots > 1) {
					if (!queued_next) {
						wr(ife + WM0_IMAGE_ADDR,
						    nabu_camss.dma_address + (active_buf ^ 1u) * nabu_camss.dma_slot_bytes);
						wr(ife + IFE_REG_UPDATE, 2);
					}
					active_buf ^= 1u;
					queued_next = false;
				} else {
					wr(ife + WM0_IMAGE_ADDR, nabu_camss.dma_address);
					wr(ife + IFE_REG_UPDATE, 2);
				}
				if (full) {
					last_frame = now;
					continue;
				}
				if (serve) {
					last_frame = now;
					nabu_publish_frame(frames + (uint64_t)done_buf * nabu_camss.dma_slot_bytes, frame_bytes, false, frame_time);
					if (pattern == 0) {
						nabu_update_exposure(bus, address, mode);
						if (hw->csiphy == NABU_REAR_PHY) {
							nabu_update_focus(bus);
						}
					}
				}
			}
			wait_ms(1);
		}
	}
	if (!serve || !started || (full && completed != target)) {
		nabu_camss_status();
	}
	if (!serve && (completed != target || target > 1)) {
		say("camera: %s completed %u of %u requested frames\n", mode->chip, completed, target);
	}
	if (!leaving) {
		if (!nabu_sensor_write(bus, address, 0x0100, 0)) {
			gpio_set(hw->reset, false);
			return false;
		}
		if (nabu_camss_stop()) {
			if (!serve && completed == target) {
				nabu_frame_log(mode, stride, frame_bytes);
			}
			if (full && completed == target && nabu_session_active()) {
				hakios_cache_invalidate(frames, frames + round_page(frame_bytes));
				const uint8_t *raw = (const void *)frames;

				if (nabu_frame_changed(raw, 0) && nabu_frame_changed(raw, (mode->height - 1) * stride)) {
					return nabu_publish_frame(frames, frame_bytes, true, frame_time);
				}
			}
			return !full && started;
		}
	}
	return false;
}

static void
nabu_capture(struct bus *bus, uint8_t address)
{
	const struct nabu_capture_mode *mode = &nabu_capture_modes[hw->csiphy];
	uint32_t pattern = 0, target = 1;

	(void)PE_parse_boot_argn("cam_pattern", &pattern, sizeof(pattern));
	(void)PE_parse_boot_argn("cam_burst", &target, sizeof(target));
	target = MIN(16u, MAX(1u, target));

	csiphy = ml_io_map(NABU_CSIPHY0_PHYS + 0x1000 * hw->csiphy, 0x1000);
	csid = ml_io_map(NABU_CSID0_PHYS, 0x1000);
	ife = ml_io_map(NABU_IFE0_PHYS, 0x4000);
	if (!csiphy || !csid || !ife) {
		say("camera: could not map CSIPHY%u, CSID0 or IFE0\n", hw->csiphy);
		return;
	}
	if (!nabu_camss_clocks_up() || !nabu_dma_up(RAW10_STRIDE(mode->width) * mode->height) || leaving) {
		return;
	}
	if (nabu_camera_mode == 3 && hw->csiphy == NABU_REAR_PHY && pattern == 0) {
		nabu_vcm_up(bus);
	}
	uint64_t idle_grace = 0;

	while (nabu_stream_mode(bus, address, mode, pattern, target, idle_grace) &&
	    nabu_camera_mode == 3 && nabu_session_active()) {
		if (!nabu_still_requested()) {
			break;
		}
		say("camera: OV13B10 switching to %ux%u for still capture\n", NABU_FULL_WIDTH, NABU_FULL_HEIGHT);
		bool captured = nabu_stream_mode(bus, address, &nabu_full_mode, pattern, 3, idle_grace);

		idle_grace = darwin_ms() + 3 * IDLE_MS;

		lck_mtx_lock(&darwin_lock);
		nabu_still_pending = false;
		lck_mtx_unlock(&darwin_lock);
		if (!nabu_camss_stop() || !nabu_session_active()) {
			break;
		}
		say("camera: OV13B10 %s, restoring %ux%u preview\n", captured ? "still captured" : "still failed",
		    mode->width, mode->height);
	}
	nabu_vcm_down(bus);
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
		if (!leaving && frames && nabu_camera_mode != 3) {
			kmem_free(kernel_map, frames, frames_bytes);
			frames = 0;
		}
	}
	nabu_camss_clocks_down();
	return nabu_camss_vote(false) && idle;
}
