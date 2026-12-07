#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <vm/memory_types.h>
#include <sys/systm.h>
#include <sys/conf.h>
#include <sys/uio.h>
#include <miscfs/devfs/devfs.h>
#include <sys/board/audio.h>
#include <sys/board/camera.h>
#include <sys/board/input.h>

#include "kernel.h"
#include "smmu.h"
#include "cache.h"
#include "board.h"
#include "log.h"

static bool broken, leaving, nabu_camera;
static uint32_t nabu_camera_mode;

HAKIOS_DEFINE_SAY(!leaving && ml_get_interrupts_enabled())

#include "mmio.h"
#include "time.h"

#define wait_ms(ms)             hakios_wait_ms((ms), leaving)

static void
give_up(const char *why)
{
	if (!broken) {
		broken = true;
		say("camera: %s: nothing more is written in this run\n", why);
	}
}

/* ---- pins ------------------------------------------------------------------------------------------ */

#define TLMM_PHYS               (hakios_board()->pins.tlmm)
static vm_offset_t tlmm;
#define HAKIOS_TLMM             tlmm
#include "tlmm.h"

/*
 * The sensors come from the board (camera { } and its sensor@N { } in board.dts): where each is wired
 * -- its CCI master's pins (taken by hand), the reset, which MCLK (its pin, function 1, cam_mclk, at 4 mA),
 * the CSIPHY, and how the module file's power sequence switches its supplies (a PM8008 LDO at the device
 * tree's voltage, or a GPIO that switches a fixed regulator). What a sensor is -- its module file, how its
 * exposure registers are laid out, its colour order and gains -- is its chip's, in chips[] below. Boot-arg
 * cam_sensor=NAME picks one by its name in the board (the start of it, up to a dash, will do: "ultra");
 * without it, the board's test-sensor, and for cam=5 its darwin-sensor (the back camera; darwin-front, the front one).
 */
enum {
	REGS_OV_PAGED,
	REGS_SMIA,
	REGS_OV16,
};
/* a sensor as the rest of this file works on it: the board's wiring, its chip's ways, its clocks' registers */
struct sensor_hw {
	char            name[40];
	const char *    tab;
	char            bus_name[24];
	unsigned        sda, scl, reset;
	uint32_t        mclk_cmd, mclk_cbcr;
	unsigned        mclk_pin;
	struct hakios_camera_supply vana, vdig, vio;
	unsigned        csiphy;
	uint32_t        phy_cbcr, timer_cmd, timer_cbcr;
	uint8_t         regs, bayer, pattern_bayer;
	bool            exposure, focus_motor;
	const char *    chip;
	unsigned        mclk_drive;
	uint16_t        gain_unity, gain_max;
};
static struct sensor_hw sensors[4];
static unsigned sensor_count;
static const struct sensor_hw *hw = &sensors[0];


/* The pins written while powered up, as they were found, to be put back: the reset pin, MCLK's, a supply's. */
static bool pins_found;
static uint32_t found_reset_cfg, found_reset_io, found_mclk_cfg;

/* the sensor's reset and MCLK pins as they are now (to be put back when it is powered down) */
static void
find_pins(void)
{
	found_reset_cfg = rd(GPIO_CFG(hw->reset));
	found_reset_io = rd(GPIO_IO(hw->reset));
	found_mclk_cfg = rd(GPIO_CFG(hw->mclk_pin));
	pins_found = true;
}

/* ---- I2C by hand (as in board/haptic.c) ---------------------------------------------------------- */

#include "i2c_gpio.h"

struct bus {
	const char *    name;
	struct i2c_gpio pins;
};

static void
i2c_start(struct bus *b)
{
	i2c_gpio_start(&b->pins);
}

static void
i2c_stop(struct bus *b)
{
	i2c_gpio_stop(&b->pins);
}

static bool
i2c_write(struct bus *b, uint8_t byte)
{
	return i2c_gpio_write(&b->pins, byte);
}

static uint8_t
i2c_read(struct bus *b, bool more)
{
	return i2c_gpio_read(&b->pins, more);
}

static void
bus_give_back(struct bus *b)
{
	i2c_gpio_give_back(&b->pins);
}

/*
 * The bus taken for a transaction. A sensor stopped in the middle of a byte -- the camera switched
 * away from it between frames, its digital rail left on because the driver found it on -- goes on
 * holding the data line down: it is clocked out of that byte (board/i2c_gpio.h). This is what kept
 * the wide camera's bus (CCI 0 master 1) for the rest of a session once Camera.app had switched to
 * the front camera and back.
 */
static bool
bus_take(struct bus *b)
{
	unsigned clocks = 0;

	if (i2c_gpio_take(&b->pins)) {
		return true;
	}
	if (i2c_gpio_unwedge(&b->pins, &clocks)) {
		say("camera: %s: the data line was held down and came back after %u clock(s)\n", b->name, clocks);
		return true;
	}
	say("camera: %s is not at rest (gpio%u reads %u, gpio%u reads %u): not touched\n", b->name, b->pins.sda,
	    i2c_gpio_level(b->pins.sda), b->pins.scl, i2c_gpio_level(b->pins.scl));
	return false;
}

/*
 * A transaction: `out' (the register's address, and for a write the data) written, then for a read
 * `in_count' bytes read after a repeated start. False if anybody did not acknowledge.
 */
static bool
i2c_transfer(struct bus *b, uint8_t address, const uint8_t *out, unsigned out_count, uint8_t *in, unsigned in_count)
{
	bool answered;

	if (!bus_take(b)) {
		return false;
	}
	i2c_start(b);
	answered = i2c_write(b, (uint8_t)(address << 1));
	for (unsigned i = 0; answered && i < out_count; i++) {
		answered = i2c_write(b, out[i]);
	}
	if (answered && in_count != 0) {
		i2c_start(b);
		answered = i2c_write(b, (uint8_t)(address << 1 | 1));
		for (unsigned i = 0; answered && i < in_count; i++) {
			in[i] = i2c_read(b, i + 1 < in_count);
		}
	}
	i2c_stop(b);
	bus_give_back(b);
	return answered && !b->pins.clock_timeout;
}

/* ---- the PMIC arbiter (version 5), for the PMIC GPIO of the PM8008i's reset: as in board/torch.c ------ */

/* Where its blocks are: the SoC file's spmi { } (board/board.h). */
#include "spmi.h"

#define PGPIO_ID                0x4c2
#define PGPIO_NAME              "PM8150L camera VDIG enable"
#define PGPIO_TYPE              0x04    /* 0x10: a GPIO */
#define PGPIO_SUBTYPE           0x05
#define PGPIO_MODE_CTL          0x40    /* LV/MV: [1:0] direction (1 output) */
#define PGPIO_DIG_VIN_CTL       0x41    /* [2:0] which supply: 0 = VIN0 ("power-source 0") */
#define PGPIO_DIG_PULL_CTL      0x42    /* [2:0] 5 = no pull */
#define PGPIO_OUT_SOURCE_CTL    0x44    /* LV/MV: [7] the level (inverted "normal"), [3:0] the function: 0 normal */
#define PGPIO_EN_CTL            0x46    /* [7] enabled */

static struct hakios_spmi arb;
static vm_offset_t pgpio_write;
static uint16_t pgpio_channel;
static bool pgpio_found, pgpio_writable;

static void
lock(void)
{
	if (!leaving) {
		hakios_spmi_lock();
	}
}

static void
unlock(void)
{
	if (!leaving) {
		hakios_spmi_unlock();
	}
}

static const char *
pgpio_read(uint8_t reg, uint8_t *value)
{
	const char *problem = "no channel";

	for (int tries = 0; pgpio_found && tries < 3; tries++) {
		lock();
		problem = hakios_spmi_read(hakios_spmi_observer(&arb, pgpio_channel), reg, value, 1);
		unlock();
		if (problem == NULL || strcmp(problem, SPMI_SAYS_DROPPED) != 0) {
			break;
		}
	}
	return problem;
}

/* One of GPIO 3's five registers above written and read back (when `force', also after something went wrong). */
static bool
pgpio_put(uint8_t reg, uint8_t value, bool force)
{
	const char *problem = NULL;
	uint8_t back = 0xff;

	if ((broken && !force) || !pgpio_writable || pgpio_write == 0 || (reg != PGPIO_MODE_CTL && reg != PGPIO_DIG_VIN_CTL &&
	    reg != PGPIO_DIG_PULL_CTL && reg != PGPIO_OUT_SOURCE_CTL && reg != PGPIO_EN_CTL)) {
		give_up("a write to the PMIC that may not be made");
		return false;
	}
	if (SPMI_ID_OF(hakios_spmi_channel_map(&arb, pgpio_channel)) != PGPIO_ID) {
		give_up("the arbiter channel no longer matches the PM8150L camera GPIO");
		return false;
	}
	for (int tries = 0; tries < 3; tries++) {
		lock();
		problem = hakios_spmi_write(pgpio_write, reg, value);
		unlock();
		if (problem == NULL || strcmp(problem, SPMI_SAYS_DROPPED) != 0) {
			break;
		}
	}
	if (problem != NULL || (problem = pgpio_read(reg, &back)) != NULL || back != value) {
		say("camera: %s GPIO 0x%02x <- 0x%02x: %s (reads 0x%02x)\n", PGPIO_NAME, reg, value,
		    problem ? problem : "does not read back", back);
		give_up("a write to the PMIC that failed");
		return false;
	}
	return true;
}

static void
pgpio_find(void)
{
	for (uint32_t n = 0; n < arb.channels; n++) {
		uint32_t map = hakios_spmi_channel_map(&arb, n), owner;

		if (map == 0 || SPMI_ID_OF(map) != PGPIO_ID) {
			continue;
		}
		owner = hakios_spmi_channel_owner(&arb, n);
		say("camera: channel %u is %s GPIO (%#x); written by system %u%s\n", n, PGPIO_NAME, map, owner,
		    owner == arb.system ? ", which is us" : "");
		if (!pgpio_found || owner == arb.system) {
			pgpio_found = true;
			pgpio_channel = (uint16_t)n;
			pgpio_writable = owner == arb.system;
		}
	}
	if (pgpio_found && pgpio_writable) {
		pgpio_write = hakios_spmi_map_write(pgpio_channel);
	}
}

/* GPIO 3 as Android's "pm8008i_active" has it: enabled, an output of the normal function, high, VIN0, no pull. */
static uint8_t pgpio_found_regs[5];             /* DIG_VIN_CTL, DIG_PULL_CTL, MODE_CTL, OUT_SOURCE_CTL, EN_CTL as found */

static bool
pgpio_active(uint8_t *regs)
{
	return (regs[0] & 7) == 0 && (regs[1] & 7) == 5 && (regs[2] & 3) == 1 && regs[3] == 0x80 && (regs[4] & 0x80);
}

static const uint8_t pgpio_which[5] = { PGPIO_DIG_VIN_CTL, PGPIO_DIG_PULL_CTL, PGPIO_MODE_CTL, PGPIO_OUT_SOURCE_CTL, PGPIO_EN_CTL };

static bool
pgpio_read_all(uint8_t *regs)
{
	for (int i = 0; i < 5; i++) {
		if (pgpio_read(pgpio_which[i], &regs[i]) != NULL) {
			return false;
		}
	}
	return true;
}

/* ---- the PM8008i ----------------------------------------------------------------------------------- */

/*
 * The PM8008i's I2C is bit-banged, on a bus whose lines the phone's own firmware holds as well, and
 * a transfer now and then goes unanswered -- more often the longer the run, and most often right
 * after the camera has been switched off and on again. Taken for a fault the first time, the camera
 * was gone for the rest of the run (give_up: nothing more is written); asked again, the chip
 * answers. The number of goes that were needed is said at the end of the run.
 */

/*
 * An LDO on as Android's regulator framework puts it on (set point, load -> normal mode, enable),
 * then ready within 10 tries of the driver's wait, and not over its current.
 */

/* ---- the camera's clocks: camcc --------------------------------------------------------------------- */

#define GCC_PHYS                (hakios_board()->clocks.gcc)    /* the SoC file's clocks { } */
#define CAMERA                  (hakios_board()->camera)        /* the SoC file's camera { } */
#define MCLK_CMD_RCGR           (hw->mclk_cmd)          /* [0] update, [31] the root is off */
#define MCLK_CFG_RCGR           (hw->mclk_cmd + 4)      /* [4:0] divider (2n - 1), [10:8] source (0: the crystal), [13:12] M/N mode */
#define MCLK_M                  (hw->mclk_cmd + 8)
#define MCLK_N                  (hw->mclk_cmd + 12)
#define MCLK_D                  (hw->mclk_cmd + 16)
#define MCLK_CBCR               (hw->mclk_cbcr)         /* [0] enable, [31] the clock is off */
#define TITAN_TOP_GDSCR         0xc1bc       /* [0] collapse, [11] keep the registers, [31] on */
#define CBCR_OFF                (1u << 31)
#define CMD_UPDATE              1u
#define GDSC_COLLAPSE           1u
#define GDSC_ON                 (1u << 31)

static vm_offset_t gcc, camcc;
static uint32_t found_mclk_cfg_rcgr, found_mclk_cbcr, found_gdscr, found_mclk_mnd[3];
static bool gdsc_switched, mclk_switched, pll2_switched;

/*
 * camcc's PLL2 (Zonda), for the 24 MHz MCLK the ultra-wide sensor's module file asks for. Where it is and
 * how it is configured are the SoC file's camera { } (pll2, pll2-config: camcc-CODENAME.c's cam_cc_pll2_config;
 * on an SM7325 its "1440MHz Configuration"); it is set as clk_zonda_pll_configure() and started as
 * clk_zonda_pll_enable() do it. The MCLK RCG takes its early output (camera { } pll2-source) divided by 10 and
 * by M/N 1/n, n what makes 24 MHz of the PLL's rate (6 of 1440 MHz: ftbl_cam_cc_mclk0_clk_src's 24 MHz).
 * Taken down as clk_zonda_pll_disable() does, with the MCLK.
 */
#define PLL2_BASE               (CAMERA.pll2)
#define PLL2_MODE               0x00
#define PLL2_L_VAL              0x04
#define PLL2_USER_CTL           0x0c
#define PLL2_CONFIG_CTL         0x10
#define PLL2_CONFIG_CTL_U       0x14
#define PLL2_CONFIG_CTL_U1      0x18
#define PLL2_TEST_CTL           0x1c
#define PLL2_OPMODE             0x28
#define PLL2_STATUS             0x38
#define XO_KHZ                  19200

/* PLL2's rate: L times the crystal (a Zonda PLL here has no fraction) */
static uint32_t
pll2_khz(void)
{
	return CAMERA.pll2_config[0] * XO_KHZ;
}

/* n of the M/N 1/n that makes a 24 MHz MCLK of PLL2 after a divider of 10; 0 (and said why) when none does */
static uint32_t
mclk_24mhz_n(void)
{
	uint32_t n = pll2_khz() / 10 / 24000;

	if (n < 2 || n > 255 || n * 10 * 24000 != pll2_khz()) {
		say("camera: PLL2 at %u kHz (the SoC file's pll2-config) makes no 24 MHz by 10 and a whole 1/n\n", pll2_khz());
		return 0;
	}
	return n;
}

/* camcc's registers: only these, each read back (an RCG's update bit and a GDSC's status by waiting for them) */
static bool
camcc_put(uint32_t offset, uint32_t value, uint32_t check_mask)
{
	if (offset != TITAN_TOP_GDSCR && offset != MCLK_CFG_RCGR && offset != MCLK_CMD_RCGR && offset != MCLK_CBCR && offset != MCLK_M &&
	    offset != MCLK_N && offset != MCLK_D && !(offset >= PLL2_BASE && offset <= PLL2_BASE + PLL2_STATUS)) {
		give_up("a camcc register that is not to be written");
		return false;
	}
	wr(camcc + offset, value);
	if ((rd(camcc + offset) & check_mask) != (value & check_mask)) {
		say("camera: camcc %#x <- %#x, but it reads %#x\n", offset, value, rd(camcc + offset));
		give_up("a camcc register that did not read back");
		return false;
	}
	return true;
}

static bool
wait_bits(uint32_t offset, uint32_t mask, uint32_t want, uint32_t us)
{
	for (uint32_t waited = 0; waited <= us; waited += 10) {
		if ((rd(camcc + offset) & mask) == want) {
			return true;
		}
		spin_us(10);
	}
	return false;
}

static bool
gdsc_on(void)
{
	found_gdscr = rd(camcc + TITAN_TOP_GDSCR);
	if (!(found_gdscr & GDSC_COLLAPSE) && (found_gdscr & GDSC_ON)) {
		say("camera: the titan top power domain was on already\n");
		return true;
	}
	gdsc_switched = true;
	if (!camcc_put(TITAN_TOP_GDSCR, found_gdscr & ~GDSC_COLLAPSE, GDSC_COLLAPSE)) {
		return false;
	}
	spin_us(1);
	if (!wait_bits(TITAN_TOP_GDSCR, GDSC_ON, GDSC_ON, 100)) {
		say("camera: the titan top power domain does not come on (%#x)\n", rd(camcc + TITAN_TOP_GDSCR));
		give_up("a power domain that does not come on");
		return false;
	}
	say("camera: the titan top power domain on (%#x)\n", rd(camcc + TITAN_TOP_GDSCR));
	return true;
}

static void
gdsc_off(void)
{
	if (!gdsc_switched) {
		return;
	}
	uint32_t collapse = found_gdscr & GDSC_COLLAPSE;

	wr(camcc + TITAN_TOP_GDSCR, (rd(camcc + TITAN_TOP_GDSCR) & ~GDSC_COLLAPSE) | collapse);
	gdsc_switched = false;
	say("camera: the titan top power domain %s (%#x)\n", wait_bits(TITAN_TOP_GDSCR, GDSC_ON, 0, 100) ? "off" : "NOT OFF",
	    rd(camcc + TITAN_TOP_GDSCR));
}

/* MCLK at 19.2 MHz: the RCG from the crystal, divider 1, no M/N; then the branch; then the pin. */
static bool
pll2_up(void)
{
	uint32_t mode = rd(camcc + PLL2_BASE + PLL2_MODE);

	if (mode & (1u | 1u << 20)) {
		give_up("camcc's PLL2 is running or voted for already (somebody else's)");
		return false;
	}
	pll2_switched = true;

	const uint32_t *config = CAMERA.pll2_config;

	if (!camcc_put(PLL2_BASE + PLL2_L_VAL, config[0], ~0u) || !camcc_put(PLL2_BASE + PLL2_CONFIG_CTL, config[1], ~0u) ||
	    !camcc_put(PLL2_BASE + PLL2_CONFIG_CTL_U, config[2], ~0u) || !camcc_put(PLL2_BASE + PLL2_CONFIG_CTL_U1, config[3], ~0u) ||
	    !camcc_put(PLL2_BASE + PLL2_USER_CTL, config[4], ~0u) ||
	    !camcc_put(PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) & ~2u, 2) ||
	    !camcc_put(PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) & ~1u, 1) ||
	    !camcc_put(PLL2_BASE + PLL2_OPMODE, 0, 1) ||
	    !camcc_put(PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) | 4u, 4)) {
		return false;
	}

	if (!camcc_put(PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) | 2u, 2)) {
		return false;
	}
	spin_us(1);
	if (!camcc_put(PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) | 4u, 4) || !camcc_put(PLL2_BASE + PLL2_OPMODE, 1, 1)) {
		return false;
	}
	uint32_t lock = rd(camcc + PLL2_BASE + PLL2_TEST_CTL) & (1u << 16) ? 1u << 29 : 1u << 31;

	if (!wait_bits(PLL2_BASE + PLL2_MODE, lock, lock, 1000)) {
		say("camera: camcc's PLL2 does not lock (mode %#x)\n", rd(camcc + PLL2_BASE + PLL2_MODE));
		give_up("a PLL that does not lock");
		return false;
	}
	if (!camcc_put(PLL2_BASE + PLL2_USER_CTL, rd(camcc + PLL2_BASE + PLL2_USER_CTL) | 0xf, 0xf) ||
	    !camcc_put(PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) | 1u, 1)) {
		return false;
	}
	say("camera: camcc's PLL2 locked at %u MHz (mode %#x, user_ctl %#x)\n", pll2_khz() / 1000, rd(camcc + PLL2_BASE + PLL2_MODE),
	    rd(camcc + PLL2_BASE + PLL2_USER_CTL));
	return true;
}

static void
pll2_down(void)
{
	if (!pll2_switched) {
		return;
	}
	wr(camcc + PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) & ~1u);
	wr(camcc + PLL2_BASE + PLL2_USER_CTL, rd(camcc + PLL2_BASE + PLL2_USER_CTL) & ~0xfu);
	wr(camcc + PLL2_BASE + PLL2_MODE, rd(camcc + PLL2_BASE + PLL2_MODE) & ~6u);
	wr(camcc + PLL2_BASE + PLL2_OPMODE, 0);
	pll2_switched = false;
	say("camera: camcc's PLL2 off (mode %#x)\n", rd(camcc + PLL2_BASE + PLL2_MODE));
}

/* MCLK at 19.2 MHz from the crystal itself, or at 24 MHz from PLL2 (khz: the module file's rate) */
static bool
mclk_on(uint32_t khz)
{
	bool pll = khz == 24000;
	uint32_t n = pll ? mclk_24mhz_n() : 0;

	if (pll && n == 0) {
		give_up("an MCLK the PLL cannot make");
		return false;
	}

	found_mclk_cfg_rcgr = rd(camcc + MCLK_CFG_RCGR);
	found_mclk_cbcr = rd(camcc + MCLK_CBCR);
	found_mclk_mnd[0] = rd(camcc + MCLK_M);
	found_mclk_mnd[1] = rd(camcc + MCLK_N);
	found_mclk_mnd[2] = rd(camcc + MCLK_D);
	if (found_mclk_cbcr & 1) {
		give_up("MCLK is on already (somebody else's)");
		return false;
	}
	if (pll) {
		if (!pll2_up() || !camcc_put(MCLK_M, (found_mclk_mnd[0] & ~0xffu) | 1, 0xff) ||
		    !camcc_put(MCLK_N, (found_mclk_mnd[1] & ~0xffu) | (~(n - 1) & 0xff), 0xff) ||
		    !camcc_put(MCLK_D, (found_mclk_mnd[2] & ~0xffu) | (~n & 0xff), 0xff)) {
			mclk_switched = true;
			return false;
		}
	}
	mclk_switched = true;
	if (!camcc_put(MCLK_CFG_RCGR, (found_mclk_cfg_rcgr & ~0x371fu) | (pll ? (uint32_t)CAMERA.pll2_source << 8 | 2u << 12 | 19u : 0u << 8 | 1u), 0x371f) ||
	    !camcc_put(MCLK_CMD_RCGR, rd(camcc + MCLK_CMD_RCGR) | CMD_UPDATE, 0)) {
		return false;
	}
	if (!wait_bits(MCLK_CMD_RCGR, CMD_UPDATE, 0, 500)) {
		say("camera: MCLK's RCG does not take its configuration (cmd %#x)\n", rd(camcc + MCLK_CMD_RCGR));
		give_up("an RCG that does not update");
		return false;
	}
	if (!camcc_put(MCLK_CBCR, found_mclk_cbcr | 1, 1)) {
		return false;
	}
	if (!wait_bits(MCLK_CBCR, CBCR_OFF, 0, 500)) {
		say("camera: MCLK's branch does not come on (%#x)\n", rd(camcc + MCLK_CBCR));
		give_up("a clock that does not come on");
		return false;
	}
	unsigned drive = hw->mclk_drive ? hw->mclk_drive : 4;
	uint32_t cfg = (found_mclk_cfg & ~CFG_GPIO_MASK) | sm8150_gpio_ownership(found_mclk_cfg);

	wr(GPIO_CFG(hw->mclk_pin), cfg | CFG_FUNCTION(1) | CFG_DRIVE_MA(drive));
	say("camera: MCLK on at %u.%u MHz (RCG cfg %#x, branch %#x)\n", khz / 1000, khz % 1000 / 100, rd(camcc + MCLK_CFG_RCGR),
	    rd(camcc + MCLK_CBCR));
	return true;
}

static void
mclk_off(void)
{
	if (!mclk_switched) {
		return;
	}
	if (pins_found) {
		wr(GPIO_CFG(hw->mclk_pin), found_mclk_cfg);
	}
	wr(camcc + MCLK_CBCR, rd(camcc + MCLK_CBCR) & ~1u);
	(void)wait_bits(MCLK_CBCR, CBCR_OFF, CBCR_OFF, 500);
	wr(camcc + MCLK_CFG_RCGR, found_mclk_cfg_rcgr);
	wr(camcc + MCLK_CMD_RCGR, rd(camcc + MCLK_CMD_RCGR) | CMD_UPDATE);
	(void)wait_bits(MCLK_CMD_RCGR, CMD_UPDATE, 0, 500);
	if (pll2_switched) {
		wr(camcc + MCLK_M, found_mclk_mnd[0]);
		wr(camcc + MCLK_N, found_mclk_mnd[1]);
		wr(camcc + MCLK_D, found_mclk_mnd[2]);
		pll2_down();
	}
	mclk_switched = false;
	say("camera: MCLK off (branch %#x, RCG cfg %#x as found)\n", rd(camcc + MCLK_CBCR), rd(camcc + MCLK_CFG_RCGR));
}

/* ---- the sensor's tables, its power and its ID ---------------------------------------------------------- */

/*
 * The sensor's tables are Android's, read at run time from fw/ of the small image, where
 * userland/build.sh puts what components/camera/tools/camsensor.py makes of the sensor's module file ("RWCTAB02"):
 * the slave address and the chip ID's read, the lane assignment, the modes, the power sequences
 * (Android's cam_sensor kinds: 0 MCLK, 1 VANA, 2 VDIG, 3 VIO, 8 RESET, with their delays) and the
 * register tables (init, res0.., on, off, ...).
 */
struct ctab_head {
	char            magic[8];
	uint32_t        slave, address_bytes, data_bytes, id_address, id, id_mask, lane_assign, modes;
};
struct ctab_mode {
	uint32_t        width, height, x, y, lanes, cphy, settle, pixel_clock, line_length, frame_length, fps_milli, data_type;
};
struct ctab_entry {
	uint16_t        address, data;
	uint8_t         address_bytes, data_bytes, operation, zero;
	uint32_t        delay_us;
};

/* ---- the camera subsystem's surroundings, read only: rails, the SMMU, camcc's PLLs ------------------- */

/*
 * What the camera's blocks need beyond the sensor (a look first, nothing written): the CX and MX
 * rails' levels (camcc's clocks at Android's rates want CX at SVS and, for PLL0's 1.2 GHz, MX at
 * SVS_L1), asked of RPMh by level positions from the boot loader's command database; what the
 * application processors' RPMh sequencer (DRV 2) holds for them; the two rails' set points in their
 * regulators (PM8350C S2 and S10); what the SMMU has for the IFEs' streams (dt: 0x800 and 0xc00 with
 * the mask 0x4e0); camcc's PLL0 and PLL6.
 */
#define CMD_DB_PHYS             (hakios_board()->rpmh.cmd_db)
#define CMD_DB_SIZE             (hakios_board()->rpmh.cmd_db_size)
#define RSC_PHYS                (hakios_board()->rpmh.rsc)
#define RSC_TCS_BASE            (hakios_board()->rpmh.tcs_offset)
#define RSC_TCS(n)              (RSC_TCS_BASE + 672 * (n))
#define TCS_CONTROL             0x14
#define TCS_STATUS              0x18
#define TCS_ENABLED             0x1c
#define TCS_COMMAND(c)          (0x30 + 20 * (c))       /* message id, address, value, status */

#include "cmd_db.h"

static const struct cmd_db_header *cmd_db;
static vm_offset_t rsc;

/* RPMh's address for a resource, and its levels (as many as `max'); 0: not there. */
static uint32_t
rpmh_resource(const char *name, uint16_t *levels, unsigned max, unsigned *count)
{
	if (cmd_db == NULL) {
		cmd_db = (const struct cmd_db_header *)ml_io_map_unmappable(CMD_DB_PHYS, CMD_DB_SIZE, VM_WIMG_WCOMB);
	}
	return hakios_cmd_db_levels(cmd_db, CMD_DB_SIZE, name, levels, max, count);
}

static vm_offset_t smmu;

/* ---- the camera subsystem (Titan 165): rails, PLL0, clocks ------------------------------------------- */

/*
 * cam=3: the path a picture takes, tried first with the CSID's own test pattern generator, so that
 * nothing outside the SoC is involved: CSID-lite 0 (0xacc8000, "csid-lite165": the register layout
 * of Android's cam_ife_csid_lite17x.h) makes RAW10 frames of a colour bar and sends them down its
 * RDI 0 path to IFE-lite 0 (0xacc4000, "vfe-lite165": cam_vfe_lite16x.h, the bus of
 * cam_vfe_bus_ver2.c), whose write master 0 writes each frame as it comes (Android's RDI frame mode)
 * to memory through the SMMU, as stream 0x800 with the mask 0x4e0 (dt: msm_cam_smmu_ife), into a
 * context of ours. The memory is one physically contiguous piece that the loader hands to the host
 * after the run ("the first generation's xl camera"; components/camera/tools/camraw.py makes pictures of it).
 *
 * What it takes, in Android's order and with Android's numbers (camcc-yupik.c, gcc-yupik.c, the
 * device tree's clock rates at the "svs" level of csid-lite 0, the sensor's csiphy and cpas):
 *   RPMh   CX at SVS (128) for camcc's clocks at 400 MHz, MX at SVS_L1 (192) for PLL0's 1.2 GHz --
 *          asked through DRV 2's second TCS for requests made at once, as camcc's vdd_cx and vdd_mx
 *          votes are, and given back (position 0) at the end: DRV 2 holds no other vote on them
 *          (cam=1 looks: none of its TCSs has a command for either)
 *   GCC    camera_hf_axi, camera_sf_axi (where each is: the SoC file's camera { }, as all the clocks below)
 *   camcc  PLL0 (Lucid, as the SoC file's pll0-config: 1200 MHz on an SM7325), then the RCGs
 *          slow_ahb 80 MHz, camnoc_axi 150, cphy_rx 400, csiNphytimer 300, ife_lite_0_csid 400,
 *          ife_lite_0 400 (all from PLL0's even (600) or odd (400) output) and the branches
 *          cpas_ahb, camnoc_axi, csiphyN, csiNphytimer, ife_lite_0_csid, ife_lite_0_cphy_rx,
 *          ife_lite_0 (the clocks the device tree gives cpas, the csiphy and csid-lite 0; N is the
 *          sensor's CSIPHY: 2 for the macro one and for the test pattern, 1 for the wide one)
 * Everything is taken back in the reverse order at the end, and on any fault.
 */
#define RSC_IRQ_STATUS          (RSC_TCS_BASE + 0x04)
#define RSC_IRQ_CLEAR           (RSC_TCS_BASE + 0x08)
#define TCS_WAIT_FOR_DONE       0x10
#define TCS_ACTIVE_MODE         (1u << 16)
#define TCS_TRIGGER             (1u << 24)
#define MSGID_WRITE_WAITED      (8u | 1u << 8 | 1u << 16)
#define CAMERA_TCS              1                       /* the second TCS for requests made at once (the audio DSP's driver takes the first) */
#define MX_LEVEL                192                     /* SVS_L1 */

/* The position of the first level at or above `level' in RPMh's list for that rail; -1: not there. */
static int
rail_position(const char *name, uint32_t level, uint32_t *address)
{
	uint16_t levels[16];
	unsigned count;

	*address = rpmh_resource(name, levels, 16, &count);
	for (unsigned l = 0; *address != 0 && l < count; l++) {
		if (levels[l] >= level) {
			return (int)l;
		}
	}
	return -1;
}

/* Up to three writes to RPMh's resources through the camera's TCS, waited for. True: RPMh has said done. */
static bool
rpmh_write(unsigned n, const uint32_t *addresses, const uint32_t *values)
{
	vm_offset_t tcs = rsc + RSC_TCS(CAMERA_TCS);
	uint32_t done = 0, all = (1u << n) - 1;

	if (rd(tcs + TCS_STATUS) == 0) {
		say("camera: TCS %u of the sequencer is busy (control %#x)\n", CAMERA_TCS, rd(tcs + TCS_CONTROL));
		return false;
	}
	wr(rsc + RSC_IRQ_CLEAR, 1u << CAMERA_TCS);
	for (unsigned r = 0; r < n; r++) {
		wr(tcs + TCS_COMMAND(r), MSGID_WRITE_WAITED);
		wr(tcs + TCS_COMMAND(r) + 4, addresses[r]);
		wr(tcs + TCS_COMMAND(r) + 8, values[r]);
	}
	wr(tcs + TCS_WAIT_FOR_DONE, all);
	wr(tcs + TCS_ENABLED, all);
	wr(tcs + TCS_CONTROL, rd(tcs + TCS_CONTROL) & ~TCS_TRIGGER);
	wr(tcs + TCS_CONTROL, rd(tcs + TCS_CONTROL) | TCS_ACTIVE_MODE);
	wr(tcs + TCS_CONTROL, rd(tcs + TCS_CONTROL) | TCS_TRIGGER);

	for (unsigned waited = 0; waited < 100000 && !done; waited += 50) {
		unsigned completed = 0;

		for (unsigned r = 0; r < n; r++) {
			completed += (rd(tcs + TCS_COMMAND(r) + 12) >> 16) & 1;
		}
		done = (rd(rsc + RSC_IRQ_STATUS) & (1u << CAMERA_TCS)) || completed == n;
		if (!done) {
			spin_us(50);
		}
	}
	say("camera: RPMh's TCS %u: interrupt status %#x (enabled %#x), the commands' status %#x %#x %#x\n", CAMERA_TCS,
	    rd(rsc + RSC_IRQ_STATUS), rd(rsc + RSC_TCS_BASE), rd(tcs + TCS_COMMAND(0) + 12), n > 1 ? rd(tcs + TCS_COMMAND(1) + 12) : 0,
	    n > 2 ? rd(tcs + TCS_COMMAND(2) + 12) : 0);
	wr(rsc + RSC_IRQ_CLEAR, 1u << CAMERA_TCS);
	wr(tcs + TCS_CONTROL, rd(tcs + TCS_CONTROL) & ~(TCS_TRIGGER | TCS_ACTIVE_MODE));
	wr(tcs + TCS_ENABLED, 0);
	return done != 0;
}

/* camcc's PLL0 (Lucid; where it is: the SoC file's camera { } pll0): the registers of clk-alpha-pll.c's Lucid layout */
#define PLL_MODE                0x00            /* [0] outputs, [2] out of reset, [23] update bypass, [31] locked */
#define PLL_L_VAL               0x04
#define PLL_CAL_L_VAL           0x08
#define PLL_USER_CTL            0x0c
#define PLL_USER_CTL_U          0x10
#define PLL_USER_CTL_U1         0x14
#define PLL_CONFIG_CTL          0x18
#define PLL_CONFIG_CTL_U        0x1c
#define PLL_CONFIG_CTL_U1       0x20
#define PLL_OPMODE              0x38
#define PLL_ALPHA_VAL           0x40

/* ---- the frames' memory, and the SMMU ---------------------------------------------------------------- */

#define CAM_HEADER_BYTES        4096
#define SMMU_SCTLR_ON           (1u << 0 | 1u << 1 | 1u << 2 | 1u << 5 | 1u << 8 | 1u << 12)
#define CAM_PTE                 (3ull | 1ull << 6 | 2ull << 8 | 1ull << 10 | 1ull << 11)

/* What the loader hands to the host (components/camera/tools/camraw.py reads it). */
struct cam_header {
	char            magic[8];
	uint32_t        width, height;
	uint32_t        stride;
	uint32_t        format;
	uint32_t        bayer;
	uint32_t        frames;
	uint32_t        frame_bytes;
	uint32_t        source;
	char            sensor[16];
	uint32_t        last;
};

extern uint64_t loader_recording[3];
extern lck_mtx_t hakios_smmu_lock;

static vm_offset_t frames, smmu_second, smmu_context, page_tables;
static vm_offset_t keep;
static uint64_t keep_bytes;
static uint64_t frames_bytes;
static uint32_t smmu_match = ~0u, smmu_context_n, smmu_old_smr, smmu_old_s2cr, smmu_pages_size, smmu_pages;
static bool smmu_on;
static const uint16_t camera_smmu_cb_regs[] = {
	SMMU_CB_SCTLR, SMMU_CB_TCR2, SMMU_CB_TCR, SMMU_CB_TTBR0, SMMU_CB_TTBR0 + 4,
	SMMU_CB_TTBR1, SMMU_CB_TTBR1 + 4, SMMU_CB_MAIR0, SMMU_CB_MAIR1,
};
static uint32_t camera_smmu_old_cb[sizeof(camera_smmu_cb_regs) / sizeof(camera_smmu_cb_regs[0])];
static uint32_t camera_smmu_old_cbar, camera_smmu_old_cba2r;
static bool camera_smmu_saved, camera_smmu_detach_failed;

static bool
smmu_find(uint64_t phys, uint32_t stream, uint32_t mask)
{
	bool used[256] = { false };
	uint32_t idr0 = rd(smmu + SMMU_IDR0), idr1 = rd(smmu + SMMU_IDR1);

	smmu_pages_size = idr1 >> 31 ? 0x10000 : 0x1000;
	smmu_pages = 2u << (idr1 >> 28 & 7);
	if (2 * smmu_pages * smmu_pages_size != 0x100000) {
		say("camera: the SMMU's layout is not the one known here\n");
		return false;
	}
	for (uint32_t n = 0; n < (idr0 & 0xff) && SMMU_SMR(n) < 0xc00; n++) {
		uint32_t smr = rd(smmu + SMMU_SMR(n)), s2cr = rd(smmu + SMMU_S2CR(n));

		if (smr >> 31) {
			used[s2cr & 0xff] = true;
			if ((((smr & 0x7fff) ^ stream) & ~((smr >> 16 & 0x7fff) | mask)) == 0) {
				say("camera: SMMU match register %u (%#x) is somebody's for the IFEs' streams: left alone\n", n, smr);
				return false;
			}
		} else if (smmu_match == ~0u) {
			smmu_match = n;
			smmu_old_smr = smr;
			smmu_old_s2cr = s2cr;
		}
	}
	for (smmu_context_n = 0; smmu_context_n < (idr1 & 0xff) && used[smmu_context_n]; smmu_context_n++) {
	}
	if (smmu_match == ~0u || smmu_context_n >= (idr1 & 0xff)) {
		say("camera: the SMMU has no match register or context left\n");
		return false;
	}
	smmu_second = ml_io_map(phys + smmu_pages_size, 0x1000);
	smmu_context = ml_io_map(phys + (uint64_t)(smmu_pages + smmu_context_n) * smmu_pages_size, 0x1000);
	if (!smmu_second || !smmu_context) {
		say("camera: could not map SMMU context registers\n");
		return false;
	}
	if (rd(smmu_context + SMMU_CB_SCTLR) & 1) {
		say("camera: SMMU context %u is switched on although no stream uses it: somebody's\n", smmu_context_n);
		return false;
	}
	return true;
}

static bool
smmu_put(vm_offset_t base, uint32_t offset, uint32_t value, uint32_t check)
{
	wr(base + offset, value);
	if ((rd(base + offset) & check) != (value & check)) {
		say("camera: SMMU %#x <- %#x, but it reads %#x\n", offset, value, rd(base + offset));
		give_up("an SMMU register that did not read back");
		return false;
	}
	return true;
}

static bool
camera_smmu_sync(void)
{
	wr(smmu_context + SMMU_CB_TLBIASID, smmu_context_n);
	wr(smmu_context + SMMU_CB_TLBSYNC, 1);
	for (unsigned i = 0; i < 1000; i++) {
		if (!(rd(smmu_context + SMMU_CB_TLBSTATUS) & 1)) {
			return true;
		}
		spin_us(10);
	}
	return false;
}

/* Called with the shared SMMU lock held during normal operation. */
static bool
camera_smmu_restore(void)
{
	wr(smmu + SMMU_SMR(smmu_match), smmu_old_smr);
	wr(smmu + SMMU_S2CR(smmu_match), smmu_old_s2cr);
	uint32_t smr = rd(smmu + SMMU_SMR(smmu_match));
	uint32_t s2cr = rd(smmu + SMMU_S2CR(smmu_match));
	if (hakios_smmu_retry_fault_restore(rd(smmu + SMMU_SCR0), smmu_old_smr, smr,
	    smmu_old_s2cr, s2cr, smmu_context_n)) {
		wr(smmu + SMMU_S2CR(smmu_match), SMMU_QCOM_FAULT_RETRY);
		s2cr = rd(smmu + SMMU_S2CR(smmu_match));
	}
	wr(smmu_context + SMMU_CB_SCTLR, 0);
	bool synced = camera_smmu_sync();
	if (smr != smmu_old_smr || s2cr != smmu_old_s2cr ||
	    (rd(smmu_context + SMMU_CB_SCTLR) & 1) || !synced) {
		say("camera: SMMU restore match %u context %u: SMR %#x expected %#x, S2CR %#x expected %#x, TLB sync %s\n",
		    smmu_match, smmu_context_n, smr, smmu_old_smr, s2cr, smmu_old_s2cr, synced ? "done" : "timed out");
		say("camera: SMMU detach failed, retaining the DMA mapping and allocations\n");
		camera_smmu_detach_failed = true;
		return false;
	}
	wr(smmu_second + SMMU_CBAR(smmu_context_n), camera_smmu_old_cbar);
	wr(smmu_second + SMMU_CBA2R(smmu_context_n), camera_smmu_old_cba2r);
	for (unsigned i = 1; i < sizeof(camera_smmu_cb_regs) / sizeof(camera_smmu_cb_regs[0]); i++) {
		wr(smmu_context + camera_smmu_cb_regs[i], camera_smmu_old_cb[i]);
	}
	wr(smmu_context + SMMU_CB_SCTLR, camera_smmu_old_cb[0]);
	camera_smmu_saved = smmu_on = false;
	smmu_match = ~0u;
	say("camera: SMMU match and context restored\n");
	return true;
}

/* Map frames at a 2 MiB-aligned IOVA within one 1 GiB region. */
static bool
camera_smmu_up(uint64_t phys, uint32_t stream, uint32_t mask, uint64_t iova)
{
	uint64_t *root, *second, table_root;
	uint32_t thirds = (uint32_t)((frames_bytes + 0x1fffff) >> 21), pages = (uint32_t)(frames_bytes >> 12);

	lck_mtx_lock(&hakios_smmu_lock);
	if (!smmu_find(phys, stream, mask)) {
		smmu_match = ~0u;
		lck_mtx_unlock(&hakios_smmu_lock);
		give_up("no place in the SMMU");
		return false;
	}
	if (kmem_alloc(kernel_map, &page_tables, (2 + thirds) * 4096, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) !=
	    KERN_SUCCESS) {
		smmu_match = ~0u;
		lck_mtx_unlock(&hakios_smmu_lock);
		give_up("no memory for page tables");
		return false;
	}
	root = (uint64_t *)page_tables;
	second = (uint64_t *)(page_tables + 4096);
	root[iova >> 30 & 0x1ff] = kvtophys((vm_offset_t)second) | 3;
	for (uint32_t t = 0; t < thirds; t++) {
		uint64_t *third = (uint64_t *)(page_tables + (2 + t) * 4096);

		second[(iova >> 21 & 0x1ff) + t] = kvtophys((vm_offset_t)third) | 3;
		for (uint32_t p = 0; p < 512 && t * 512 + p < pages; p++) {
			third[p] = kvtophys(frames + 4096ull * (t * 512 + p)) | CAM_PTE;
		}
	}
	hakios_cache_flush(page_tables, page_tables + (2 + thirds) * 4096);
	table_root = kvtophys(page_tables) | (uint64_t)smmu_context_n << 48;
	say("camera: SMMU: context %u gets our tables for %llu KB at %#llx; match register %u sends streams %#x/%#x through it\n",
	    smmu_context_n, frames_bytes >> 10, iova, smmu_match, stream, mask);
	camera_smmu_old_cbar = rd(smmu_second + SMMU_CBAR(smmu_context_n));
	camera_smmu_old_cba2r = rd(smmu_second + SMMU_CBA2R(smmu_context_n));
	for (unsigned i = 0; i < sizeof(camera_smmu_cb_regs) / sizeof(camera_smmu_cb_regs[0]); i++) {
		camera_smmu_old_cb[i] = rd(smmu_context + camera_smmu_cb_regs[i]);
	}
	camera_smmu_saved = true;
	if (!smmu_put(smmu_context, SMMU_CB_SCTLR, 0, ~0u) || !smmu_put(smmu_second, SMMU_CBA2R(smmu_context_n), 1, 1) ||
	    !smmu_put(smmu_second, SMMU_CBAR(smmu_context_n), SMMU_CBAR_STAGE_1, 0x30000) ||
	    !smmu_put(smmu_context, SMMU_CB_TCR2, SMMU_TCR2, 0) || !smmu_put(smmu_context, SMMU_CB_TCR, SMMU_TCR_39_BITS, ~0u) ||
	    !smmu_put(smmu_context, SMMU_CB_TTBR0, (uint32_t)table_root, ~0u) ||
	    !smmu_put(smmu_context, SMMU_CB_TTBR0 + 4, (uint32_t)(table_root >> 32), ~0u) ||
	    !smmu_put(smmu_context, SMMU_CB_TTBR1, 0, ~0u) || !smmu_put(smmu_context, SMMU_CB_TTBR1 + 4, 0, ~0u) ||
	    !smmu_put(smmu_context, SMMU_CB_MAIR0, SMMU_MAIR0, ~0u) || !smmu_put(smmu_context, SMMU_CB_MAIR1, 0, ~0u)) {
		goto fail;
	}
	wr(smmu_context + SMMU_CB_FSR, SMMU_FSR_ALL);
	if (!camera_smmu_sync()) {
		give_up("the SMMU does not finish forgetting");
		goto fail;
	}
	if (!smmu_put(smmu_context, SMMU_CB_SCTLR, SMMU_SCTLR_ON, 1)) {
		goto fail;
	}
	smmu_on = true;
	if (!smmu_put(smmu, SMMU_S2CR(smmu_match), smmu_context_n, 0x300ff) ||
	    !smmu_put(smmu, SMMU_SMR(smmu_match), 1u << 31 | mask << 16 | (stream & ~mask), ~0u)) {
		goto fail;
	}
	lck_mtx_unlock(&hakios_smmu_lock);
	return true;

fail:
	if (camera_smmu_saved) {
		(void)camera_smmu_restore();
	}
	lck_mtx_unlock(&hakios_smmu_lock);
	return false;
}

static void
smmu_faults(void)
{
	uint32_t status, global;

	if (!smmu_on) {
		return;
	}
	status = rd(smmu_context + SMMU_CB_FSR);
	global = rd(smmu + SMMU_SGFSR);
	if ((status & SMMU_FSR_ALL) == 0 && global == 0) {
		say("camera: the SMMU has refused the IFE nothing (context %u)\n", smmu_context_n);
		return;
	}
	say("camera: THE SMMU HAS REFUSED A REQUEST: context %u status %#x, address %#llx, syndrome %#x; global status %#x, stream %#x\n",
	    smmu_context_n, status, (uint64_t)rd(smmu_context + SMMU_CB_FAR + 4) << 32 | rd(smmu_context + SMMU_CB_FAR),
	    rd(smmu_context + SMMU_CB_FSYNR0), global, rd(smmu + SMMU_SGFSYNR1));
}

/* ---- CSID-lite 0 and IFE-lite 0 ----------------------------------------------------------------------- */

#define CSID_HW_VERSION         0x000
#define CSID_RST_STROBES        0x010
#define CSID_CSI2_RX_IRQ_STATUS 0x020
#define CSID_CSI2_RX_IRQ_MASK   0x024
#define CSID_CSI2_RX_IRQ_CLEAR  0x028
#define CSID_RDI0_IRQ_STATUS    0x030
#define CSID_RDI0_IRQ_MASK      0x034
#define CSID_RDI0_IRQ_CLEAR     0x038
#define CSID_TOP_IRQ_STATUS     0x070
#define CSID_TOP_IRQ_MASK       0x074
#define CSID_TOP_IRQ_CLEAR      0x078
#define CSID_IRQ_CMD            0x080
#define CSID_CSI2_RX_CFG0       0x100
#define CSID_CSI2_RX_CFG1       0x104
#define CSID_CSI2_RX_PKTS       0x160
#define CSID_CSI2_RX_ECC        0x164
#define CSID_CSI2_RX_CRC        0x168
#define CSID_RDI0_CFG0          0x200
#define CSID_RDI0_CFG1          0x204
#define CSID_RDI0_CTRL          0x208
#define CSID_RDI0_FRM_DROP_PATTERN 0x20c
#define CSID_RDI0_FRM_DROP_PERIOD  0x210
#define CSID_RDI0_IRQ_SUB_PATTERN  0x214
#define CSID_RDI0_IRQ_SUB_PERIOD   0x218
#define CSID_RDI0_PIX_DROP_PATTERN 0x224
#define CSID_RDI0_PIX_DROP_PERIOD  0x228
#define CSID_RDI0_LINE_DROP_PATTERN 0x22c
#define CSID_RDI0_LINE_DROP_PERIOD  0x230
#define CSID_RDI0_STATUS        0x250
#define CSID_RDI0_BYTES_PING    0x2e0
#define CSID_RDI0_BYTES_PONG    0x2e4
#define RAW10_DT                0x2b
/*
 * A line's bytes as the write master lays them out: RAW10 (four pixels in five bytes), the line
 * rounded up to 16 bytes, the bus's width (a 4000-pixel line takes 5008, not 5000).
 */
#define RAW10_STRIDE(width)     (((width) * 10 / 8 + 15) & ~15u)

#define IFE_HW_VERSION          0x0000
#define IFE_GLOBAL_RESET        0x0018
#define IFE_IRQ_MASK0           0x005c
#define IFE_IRQ_MASK1           0x0060
#define IFE_IRQ_CLEAR0          0x0064
#define IFE_IRQ_CLEAR1          0x0068
#define IFE_IRQ_STATUS0         0x006c
#define IFE_IRQ_STATUS1         0x0070
#define IFE_IRQ_GLOBAL_CLEAR    0x0058
#define IFE_VIOLATION_STATUS    0x007c
#define IFE_REG_UPDATE          0x04ac
#define BUS_HW_VERSION          0x2000
#define BUS_CGC_OVD             0x200c
#define BUS_IRQ_MASK1           0x2048
#define BUS_IRQ_CLEAR0          0x2050
#define BUS_IRQ_CLEAR1          0x2054
#define BUS_IRQ_CLEAR2          0x2058
#define BUS_IRQ_STATUS0         0x205c
#define BUS_IRQ_STATUS1         0x2060
#define BUS_IRQ_STATUS2         0x2064
#define BUS_IRQ_GLOBAL_CLEAR    0x2068
#define BUS_COMP_ERROR          0x206c
#define BUS_ADDR_SYNC_FRAME_HDR 0x2080
#define BUS_ADDR_SYNC_NO_SYNC   0x2084
#define BUS_TEST_CTRL           0x211c
#define WM0_STATUS0             0x2200
#define WM0_STATUS1             0x2204
#define WM0_CFG                 0x2208
#define WM0_IMAGE_ADDR          0x2214
#define WM0_IMAGE_ADDR_OFFSET   0x2218
#define WM0_WIDTH               0x221c
#define WM0_HEIGHT              0x2220
#define WM0_PACKER              0x2224
#define WM0_STRIDE              0x2228
#define WM0_IRQ_SUB_PERIOD      0x2248
#define WM0_IRQ_SUB_PATTERN     0x224c
#define WM0_FRAMEDROP_PERIOD    0x2250
#define WM0_FRAMEDROP_PATTERN   0x2254
#define WM0_FRAME_INC           0x2258
#define WM0_BURST_LIMIT         0x225c

static vm_offset_t csid, ife, csiphy;

/* A register of the three camera blocks: written, and read back where it is one that keeps what it is given. */
static bool
blk_put(vm_offset_t base, const char *what, uint32_t offset, uint32_t value, bool check)
{
	wr(base + offset, value);
	hakios_barrier();
	if (check && rd(base + offset) != value) {
		say("camera: %s %#x <- %#x, but it reads %#x\n", what, offset, value, rd(base + offset));
		give_up("a camera register that did not read back");
		return false;
	}
	return true;
}

static bool
wait_reg(vm_offset_t base, uint32_t offset, uint32_t mask, uint32_t want, uint32_t us)
{
	for (uint32_t waited = 0; waited <= us; waited += 10) {
		if ((rd(base + offset) & mask) == want) {
			return true;
		}
		spin_us(10);
	}
	return false;
}

/* cam_vfe_top_reset(), cam_vfe_bus_init_hw(), cam_vfe_bus_start_wm() and update_wm() for RDI 0 in frame mode. */
static bool
ife_config(uint64_t address, uint32_t frame_bytes, uint32_t frame_inc)
{
	blk_put(ife, "IFE", IFE_IRQ_MASK0, 1u << 31, false);
	blk_put(ife, "IFE", IFE_GLOBAL_RESET, 0x3fff, false);
	if (!wait_reg(ife, IFE_IRQ_STATUS0, 1u << 31, 1u << 31, 100000)) {
		say("camera: the IFE does not reset (irq %#x)\n", rd(ife + IFE_IRQ_STATUS0));
		give_up("an IFE that does not reset");
		return false;
	}
	blk_put(ife, "IFE", IFE_IRQ_CLEAR0, 0xffffffff, false);
	blk_put(ife, "IFE", IFE_IRQ_CLEAR1, 0xffffffff, false);
	blk_put(ife, "IFE", IFE_IRQ_GLOBAL_CLEAR, 1, false);
	say("camera: %s reset (version %#x, bus %#x)\n", "IFE0",
	    rd(ife + IFE_HW_VERSION), rd(ife + BUS_HW_VERSION));
	if (!blk_put(ife, "IFE", BUS_ADDR_SYNC_FRAME_HDR, 0, true) || !blk_put(ife, "IFE", BUS_CGC_OVD, 0xfffff, false) ||
	    !blk_put(ife, "IFE", BUS_TEST_CTRL, 0, false) || !blk_put(ife, "IFE", BUS_ADDR_SYNC_NO_SYNC, 0xffffff, false) ||
	    !blk_put(ife, "IFE", WM0_BURST_LIMIT, 0xf, true) || !blk_put(ife, "IFE", WM0_WIDTH, 0xff01, true) ||
	    !blk_put(ife, "IFE", WM0_HEIGHT, 0, true) || !blk_put(ife, "IFE", WM0_PACKER, 0, true) ||
	    !blk_put(ife, "IFE", WM0_STRIDE, 0xff01, true) || !blk_put(ife, "IFE", WM0_FRAMEDROP_PERIOD, 0, true) ||
	    !blk_put(ife, "IFE", WM0_FRAMEDROP_PATTERN, 1, true) || !blk_put(ife, "IFE", WM0_IRQ_SUB_PERIOD, 0, true) ||
	    !blk_put(ife, "IFE", WM0_IRQ_SUB_PATTERN, 1, true) || !blk_put(ife, "IFE", BUS_IRQ_MASK1, 1, false) ||
	    !blk_put(ife, "IFE", WM0_IMAGE_ADDR, (uint32_t)address, false) || !blk_put(ife, "IFE", WM0_FRAME_INC, frame_inc, true) ||
	    !blk_put(ife, "IFE", WM0_CFG, 3, true)) {
		return false;
	}
	/* the RDI 0 resource's start: its register update */
	return blk_put(ife, "IFE", IFE_REG_UPDATE, 0x2, false);
}

/* ---- cam=4: the sensor's own frames ------------------------------------------------------------------ */

/*
 * The sensor's tables are Android's, read at run time: components/camera/tools/camsensor.py makes camera-ov02b10.tab
 * and camera-s5khm2sd.tab out of the module files (userland/build.sh puts them into fw/ of the small
 * image). The sequence is Android's: power up, the chip ID, the initialisation ("init": the macro's
 * 108 writes, a soft reset and then its registers page by page; the wide one's 1441), the mode's own
 * table ("resN": boot-arg cam_mode=N, or the mode with the fewest pixels: the macro's 1600x1200 RAW10
 * on one lane at 665.6 Mbit/s, 30 frames a second; the wide one's 1920x1080 RAW10 on three C-PHY
 * trios at 3.11 Gbit/s each, 120 frames a second); the sensor's CSIPHY, CSID-lite 0's RX from that
 * PHY and RDI 0, IFE-lite 0's write master as for cam=3; then "on", the frames, "off" (and its 30 ms),
 * and everything down again. The sensor's writes are not read back (some of its registers start
 * something and clear themselves, a soft reset among them); each byte must be acknowledged.
 *
 * The CSIPHY ("qcom,csiphy-v1.2.1": Android's cam_csiphy_1_2_1_hwreg.h, cam_csiphy_core.c): its reset,
 * the common registers with the lanes to enable (from the module file's lane assignment: the macro's
 * data lane 0 and the clock lane; the wide one's three trios), then the two-phase (D-PHY) settings of
 * every lane position or the three-phase (C-PHY) ones of every trio with the row of the data rate's
 * table that covers the rate, the settle count among them, and its interrupts (status only, nothing
 * handled). The settle count is the module file's for the mode (the macro's 20, the wide one's 34,
 * in periods of the 300 MHz timer). Boot-arg cam_settle=N sets it instead.
 */

/*
 * The wide camera's lens: a voice-coil motor driven by a Dongwoon DW9800 on the sensor's own I2C at
 * 0x0c (the module file's actuatorDriver, "<phone>_sunny_s5khm2sd_dw9800_wide"), powered by the
 * PM8350C's L9 (the device tree's actuator0: cam_vaf at 2.8 V, a regulator the SD card's slot has as
 * its vdd too; RPMh's "ldoc9"). The module file's initialisation, as it is: 0x02 = 0x01 (power down),
 * 0x02 = 0x00 and 1 ms, 0x02 = 0x02 (ring control), 0x06 = 0x40 (SAC3), 0x07 = 0x07 (its timing), the
 * position 0x190 and 20 ms, then 0x12c. The position is ten bits, 0x03 (the high two) and 0x04 written
 * together (its registerParam). Those registers only are written. A sensor without focus-motor has a
 * fixed lens. When the motor does not answer, its supply (the sensor node's focus-supply) is switched
 * on (and back off at the end) and it is asked again; at the end the lens is let down to 0 and the chip
 * powered down.
 */
#define VRM_VOLTAGE             0x0             /* an RPMh VRM resource's registers (rpmh-regulator.c) */
#define VRM_ENABLE              0x4


/* ---- cam=5: the wide camera for Darwin (/dev/hakios-camera) ------------------------------------------- */

/*
 * The sensor's frames for a program (Darwin's camera stack in mediaserverd, libhakios-media.dylib), for
 * as long as it holds /dev/hakios-camera open (sys/board/camera.h): the sensor powered up and
 * streaming at the first read after the open, everything down again at the last close, after
 * IDLE_MS without a read, and on any fault (and then for the rest of the run). The sequence is
 * cam=4's. The frames go into three places in turn (kernel memory, mapped page by page through the
 * SMMU): one the IFE writes, one a read may be copying, one ready.
 *
 * Which place the IFE writes: at each start of frame (RDI 0's SOF, polled every millisecond) the
 * address of the place for the frame after it goes to the write master, which takes it at the next
 * SOF (the register update is latched there): a whole frame's time to give it in, not the blanking
 * between two frames. Should no address be waiting at an SOF (the write master's frame increment is
 * 0 here: it then writes the frame where the last one went, not past it), that frame is counted as
 * written over. The exposure the program asks for is written between two frames, after
 * the address, in the sensor's group hold; it counts from the second frame after.
 *
 * A picture for the host (HAKIOS_CAMERA_KEEP: what the program made of a frame) goes into one
 * piece of memory the loader hands over after the run, as cam=3 and cam=4's frames do (the first generation's xl camera).
 */
#define RING                    3
#define IDLE_MS                 3000
#define FRAME_TIMEOUT_MS        1500

enum { PLACE_FREE, PLACE_WRITING, PLACE_READY, PLACE_READING };

static LCK_GRP_DECLARE(darwin_lck_grp, "hakios-camera");
static LCK_MTX_DECLARE(darwin_lock, &darwin_lck_grp);
static struct {
	uint8_t         state, sensor;
	bool            full;
	uint64_t        sequence, time;
	uint32_t        exposure_lines, gain, frame_lines, focus;
} place[RING];
static vm_offset_t ring;
static uint64_t ring_bytes, ring_place_bytes;
static uint32_t ring_frame_bytes;
static volatile bool darwin_open, darwin_streaming, darwin_wanted;  /* open; frames coming; a read wants them */
#define DARWIN_OPEN_CHANNEL        ((void *)(uintptr_t)&darwin_open)  /* what a wait on darwin_open sleeps on: its address */
static uint64_t darwin_last_read, darwin_given, darwin_frames_done;
/*
 * Reads copying out of the ring now (camdev_read, which copies with darwin_lock let go): the ring is not freed
 * under them. Darwin 27's cameracaptured, asking for another sensor while a frame was being read, had the ring
 * taken away mid-copy and the kernel stopped on the cache maintenance of a page no longer there.
 */
static uint32_t darwin_readers;
static struct { uint32_t lines, gain, frame_lines; bool pending; uint32_t focus; bool focus_pending; } darwin_ask;
/*
 * What the frames are (boot-arg cam_pattern): 0 the sensor's picture; 1 colour bars -- the sensor's own,
 * where its module file has a table for them (Android's "testPatternData"), else the CSID's; 2 the
 * CSID's colour bars (no sensor at all). The wide camera's module file has no colour bars of the
 * sensor's (its one test pattern table is empty), so cam_pattern=1 gives it the CSID's.
 */
enum { SOURCE_SENSOR, SOURCE_SENSOR_PATTERN, SOURCE_CSID_TPG };
/* HAKIOS_CAMERA_SENSOR: the sensor (and mode) to change to, taken between sessions */
static volatile unsigned darwin_switch_to;         /* 1 + the sensor's index; 0: none asked for */
static uint32_t nabu_camera_session, nabu_capture_session;
static unsigned nabu_camera_failures;
static unsigned nabu_active_sensor;
static bool nabu_still_pending;
static uint64_t nabu_full_slot_bytes;

static uint64_t
darwin_ms(void)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

/*
 * cam_fake=1 (with cam=5): synthetic /dev/hakios-camera colour-chart frames without hardware camera access.
 * Sensors, modes and frame headers match cam=5 without touching physical camera hardware:
 * frames are a colour chart made here -- eight bars (white, beige, red, yellow, green,
 * cyan, blue, 18 % grey) over a grey ramp -- in RAW10 in the sensor's own Bayer order, as bright as the
 * exposure asked for makes them, so that everything above the kernel (the ISP of camera_test and of
 * the media library, the capture graph, Camera.app) has a known test chart.
 * cam_fake_fps: frames per second (default 5).
 */

/* the bars' linear reflectance, R, G, B in thousandths */

static int
camdev_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	if (broken) {
		return EIO;
	}
	darwin_open = true;
	return 0;
}

/* (the last close) */
static int
camdev_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	lck_mtx_lock(&darwin_lock);
	darwin_open = false;
	darwin_wanted = false;
	__atomic_add_fetch(&nabu_camera_session, 1, __ATOMIC_RELAXED);
	nabu_camera_failures = 0;
	nabu_still_pending = false;
	darwin_ask.focus_pending = false;
	darwin_given = darwin_frames_done;
	lck_mtx_unlock(&darwin_lock);
	wakeup(DARWIN_OPEN_CHANNEL);
	wakeup(&darwin_frames_done);
	return 0;
}

static void nabu_darwin_frame(struct hakios_camera_frame *f, unsigned sensor, bool full);

static vm_offset_t
nabu_ring_slot(unsigned slot)
{
	return ring + (slot == 0 ? 0 : nabu_full_slot_bytes + (slot - 1) * ring_place_bytes);
}

static int
camdev_read(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	struct hakios_camera_frame f;
	uint64_t since = darwin_ms();
	int b = -1, error = 0;
	vm_offset_t at;
	uint32_t frame_bytes;

	lck_mtx_lock(&darwin_lock);
	darwin_last_read = darwin_ms();
	if (!darwin_streaming && !darwin_wanted) {
		darwin_wanted = true;
		wakeup(DARWIN_OPEN_CHANNEL);
	}
	for (;;) {
		if (broken || nabu_camera_failures >= 2) {
			lck_mtx_unlock(&darwin_lock);
			return EIO;
		}
		b = -1;
		for (int i = 0; i < RING; i++) {
			if (place[i].state != PLACE_READY || place[i].sequence <= darwin_given) {
				continue;
			}
			if (place[i].full) {
				b = i;
				break;
			}
			if (b < 0 || place[i].sequence > place[b].sequence) {
				b = i;
			}
		}
		if (b >= 0) {
			break;
		}
		if (darwin_ms() - since > (darwin_streaming ? 3000u : 15000u)) {
			lck_mtx_unlock(&darwin_lock);
			return EAGAIN;
		}
		if (!darwin_streaming && !darwin_wanted) {
			darwin_wanted = true;
			wakeup(DARWIN_OPEN_CHANNEL);
		}
		struct timespec ts = { 0, 100 * NSEC_PER_MSEC };
		error = msleep(&darwin_frames_done, &darwin_lock, PZERO | PCATCH, "hakios-camera", &ts);
		if (error != 0 && error != EWOULDBLOCK) {
			lck_mtx_unlock(&darwin_lock);
			return error;
		}
		darwin_last_read = darwin_ms();
	}
	place[b].state = PLACE_READING;
	darwin_given = place[b].sequence;
	darwin_readers++;
	at = nabu_ring_slot((unsigned)b);
	frame_bytes = ring_frame_bytes;
	bzero(&f, sizeof(f));
	memcpy(f.magic, HAKIOS_CAMERA_MAGIC, 8);
	f.header_bytes = sizeof(f);
	nabu_darwin_frame(&f, place[b].sensor, place[b].full);
	f.focus = place[b].focus;
	f.exposure_lines = place[b].exposure_lines;
	f.gain = place[b].gain;
	frame_bytes = f.stride * f.height;
	f.sequence = place[b].sequence;
	f.time = place[b].time;
	lck_mtx_unlock(&darwin_lock);

	error = uiomove((caddr_t)&f, (int)MIN(sizeof(f), (size_t)uio_resid(uio)), uio);
	if (error == 0 && uio_resid(uio) > 0) {
		uint32_t n = (uint32_t)MIN((uint64_t)frame_bytes, (uint64_t)uio_resid(uio));

		uint64_t t0 = mach_absolute_time(), t1, t2;

		/* (what the IFE wrote went past the processor's caches) */
		t1 = mach_absolute_time();
		error = uiomove((caddr_t)at, (int)n, uio);
		t2 = mach_absolute_time();
		if (f.sequence <= 3 || f.sequence % 300 == 0) {
			uint64_t a, b;

			absolutetime_to_nanoseconds(t1 - t0, &a);
			absolutetime_to_nanoseconds(t2 - t1, &b);
			say("camera: frame %llu read: %u bytes, the caches' lines forgotten in %llu us, copied in %llu us\n", f.sequence, n,
			    a / 1000, b / 1000);
		}
	}
	lck_mtx_lock(&darwin_lock);
	if (place[b].state == PLACE_READING) {
		place[b].state = PLACE_READY;
	}
	darwin_last_read = darwin_ms();
	if (--darwin_readers == 0) {
		wakeup(&darwin_readers);
	}
	lck_mtx_unlock(&darwin_lock);
	return error;
}

/* HAKIOS_CAMERA_KEEP: a picture for the host, in one piece of memory the loader hands over. */
static int
keep_picture(const struct hakios_camera_command *c, struct uio *uio)
{
	struct cam_header *h;
	uint64_t want = round_page(CAM_HEADER_BYTES + (uint64_t)c->bytes);

	if (c->bytes == 0 || c->d < 1 || c->d > 3 || (uint64_t)c->c * c->b > (uint64_t)c->bytes * 2) {
		return EINVAL;
	}
	if (keep == 0 || keep_bytes < want) {
		return ENOSPC;
	}
	h = (struct cam_header *)keep;
	bzero(h, CAM_HEADER_BYTES);
	memcpy(h->magic, "RWCAM001", 8);
	h->width = c->a;
	h->height = c->b;
	h->stride = c->c;
	h->format = c->d;
	h->bayer = c->d == 1 ? hw->bayer : 0;
	h->frame_bytes = c->bytes;
	h->source = 2;
	strlcpy(h->sensor, "Darwin", sizeof(h->sensor));
	int error = uiomove((caddr_t)(keep + CAM_HEADER_BYTES), (int)MIN((uint64_t)c->bytes, (uint64_t)uio_resid(uio)), uio);
	h->frames = error == 0 ? 1 : 0;
	hakios_cache_clean(keep, keep + want);
	loader_recording[0] = kvtophys(keep);
	loader_recording[1] = want;
	loader_recording[2] = (uint64_t)keep;
	say("camera: a picture from Darwin for the host: %ux%u, format %u, %u bytes\n", c->a, c->b, c->d, c->bytes);
	return error;
}

static int
camdev_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	struct hakios_camera_command c;
	int error;

	if (uio_resid(uio) < (user_ssize_t)sizeof(c)) {
		return EINVAL;
	}
	if ((error = uiomove((caddr_t)&c, sizeof(c), uio)) != 0) {
		return error;
	}
	if (c.command == HAKIOS_CAMERA_SENSOR) {
		if (c.a >= 2) {
			return ENOTSUP;
		}
		lck_mtx_lock(&darwin_lock);
		if (c.a == 0 && c.b == 1) {
			if (nabu_full_slot_bytes == ring_place_bytes) {
				error = ENOSPC;
			} else if (!darwin_open || !darwin_streaming || darwin_switch_to || nabu_active_sensor != c.a) {
				error = EAGAIN;
			} else if (nabu_still_pending || place[0].state == PLACE_READING ||
			    (place[0].full && place[0].state == PLACE_READY && place[0].sequence > darwin_given)) {
				error = EBUSY;
			} else {
				nabu_still_pending = true;
				darwin_given = darwin_frames_done;
			}
		} else {
			nabu_still_pending = false;
			darwin_ask.focus_pending = false;
			darwin_switch_to = c.a + 1;
			darwin_given = darwin_frames_done;
		}
		lck_mtx_unlock(&darwin_lock);
		wakeup(DARWIN_OPEN_CHANNEL);
		return error;
	}
	if (c.command == HAKIOS_CAMERA_EXPOSURE) {
		lck_mtx_lock(&darwin_lock);
		darwin_ask.lines = c.a;
		darwin_ask.gain = c.b;
		darwin_ask.frame_lines = c.c;
		darwin_ask.pending = true;
		lck_mtx_unlock(&darwin_lock);
		return 0;
	}
	if (c.command == HAKIOS_CAMERA_KEEP) {
		return keep_picture(&c, uio);
	}
	if (c.command == HAKIOS_CAMERA_FOCUS) {
		lck_mtx_lock(&darwin_lock);
		if ((!darwin_open || !darwin_streaming || darwin_switch_to || nabu_active_sensor != 0)) {
			lck_mtx_unlock(&darwin_lock);
			return ENOTSUP;
		}
		darwin_ask.focus = c.a;
		darwin_ask.focus_pending = true;
		lck_mtx_unlock(&darwin_lock);
		return 0;
	}
	if (c.command == HAKIOS_CAMERA_SENSOR) {
		if (c.a >= sensor_count) {
			return EINVAL;
		}
		lck_mtx_lock(&darwin_lock);
		darwin_switch_to = c.a + 1;
		lck_mtx_unlock(&darwin_lock);
		wakeup(DARWIN_OPEN_CHANNEL);
		return 0;
	}
	return EINVAL;
}

static int
camdev_ioctl(__unused dev_t dev, u_long cmd, caddr_t arg, __unused int flags, __unused struct proc *p)
{
	if (cmd != HAKIOS_CAMERA_GET_PORTS) {
		return ENOTTY;
	}
	*(uint32_t *)arg = HAKIOS_CAMERA_PORT_BACK | HAKIOS_CAMERA_PORT_FRONT;
	return 0;
}

static const struct cdevsw camdev_cdevsw = {
	.d_open = camdev_open, .d_close = camdev_close, .d_read = camdev_read, .d_write = camdev_write,
	.d_ioctl = camdev_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

/*
 * The device node, made as the thread starts (before mediaserverd does: its capture stack looks for
 * cameras once, when it starts); reads wait until serve_darwin() is there to answer them.
 */
static bool camdev_made;

static void
camdev_make(void)
{
	int major = cdevsw_add(-1, &camdev_cdevsw);

	camdev_made = major >= 0 && devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-camera") != NULL;
}

/* ---- the look, and the thread ----------------------------------------------------------------------- */

#include "camera_nabu.h"

void
hakios_camera_init(void)
{
	const struct hakios_board *board = hakios_board();

	if (board != NULL && strcmp(board->name, "nabu") == 0 && strcmp(board->soc, "sm8150") == 0) {
		nabu_camera_init();
	}
}

/* At the run's end and on a panic's way out: whatever was switched on, off. */
void
hakios_camera_quiesce(void)
{
	if (nabu_camera) {
		leaving = true;
		nabu_torch_quiesce();
		(void)nabu_camera_down();
	}
}
