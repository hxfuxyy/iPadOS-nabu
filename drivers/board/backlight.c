/*
 * The panel's light, for any device: one driver; what differs between devices is the board's data
 * (board/board.h, from devices/NAME/board.dts), and the arithmetic is board/backlight_core.h
 * (tested on the host: workbench/backlight_test.c, and the driver itself: workbench/backlight_driver_test.c).
 *
 * What Darwin sees: the sysctls hw.backlight.* (any user may write the first four; the injected library
 * components/brightness/inject_brightness.c is who does, for the slider of Control Center and Settings and
 * for the switch of automatic brightness):
 *
 *   level      0 to 1000: the slider (Darwin's DisplayBrightness times 1000). Written while the brightness
 *              is automatic, it moves the automatic curve by the difference, as on an iPhone
 *   auto       0 or 1: automatic brightness (Darwin's DisplayBrightnessAuto)
 *   power      the display: 1 on, 0 off (the panel dark), 2 dimmed (at most level 150); written by
 *              components/brightness/inject_backlight.c from Darwin's display modes (the side button, the idle timer)
 *   lux        the ambient light in thousandths of a lux. Written: a reading of the "virtual" sensor
 *              (QEMU, tests, or user space with a sensor of its own); read: the light in use
 *   cap        the most it may show while the phone is hot (bsd/dev/board/thermal.c), 1000 otherwise
 *   shown      what is on the panel now, 0 to 1000 (it moves towards the level, see bl_step())
 *   raw        the last number the panel was given (backend dcs or ktz8866)
 *   offset     the user's move of the automatic curve
 *   backend    "dcs", "soft", "ktz8866" or "none"; als: where the light readings come from
 *
 * A driver of a real light sensor reports with hakios_als_report(millilux, name).
 *
 * The backends:
 *
 *   dcs    MIPI DCS set_display_brightness (0x51) to a DSI panel, through a Qualcomm DSI controller
 *          (2.2 or later: SM7325, SM7350, SM8x50 ...) in its command FIFO -- the controller's "test
 *          pattern" store, which Linux's display driver uses where it may not use memory. The
 *          controller is the one the firmware set the panel going with; nothing of its setup is
 *          changed, only a command added. Every read and write is behind the same checks of clocks as
 *          the display scan (bsd/dev/board/adreno.c): the display block's power switch and the bus
 *          clock of its registers. A command the controller does not report sent within 20 ms stops
 *          this backend for the run.
 *   ktz8866  11-bit LCD light through GPIO I2C, retaining firmware bias, sinks and ramps.
 *          Only brightness registers 0x04/0x05 are written; Off is zero with sleep_key=1, otherwise raw_min.
 *   soft   no panel to tell: the display driver (MiniIOMobileFramebuffer.cpp) darkens every pixel on
 *          its way to the panel, from a copy in memory, so a new level is shown at once even when no
 *          new frame comes. Works anywhere (QEMU); costs a copy of each frame.
 *   none   nothing (the default where nothing is known and backlight=0).
 *
 * Boot-args (each overrides the profile of the board, so another device can be tried without a new
 * kernel):
 *
 *   sleep_key=1       follow display power: true KTZ8866 off, input/frame suppression; default off
 *   backlight=0        off (default): nothing touched, no sysctls answer anything but "none"
 *   backlight=1        inspect DSI state or KTZ8866 registers; no brightness/control register writes
 *   backlight=2        the profile's backend in use
 *   bl_backend=dcs|soft|ktz8866|none
 *   bl_dsi=ADDRESS     the DSI controller's registers (physical)
 *   bl_min= bl_max=    the panel's numbers for the lowest and the highest brightness
 *   bl_bytes=1|2       how many bytes the panel's 0x51 takes; bl_le=1: least significant first
 *   bl_level=N         the boot level (KTZ8866 inherits firmware brightness, otherwise 600)
 *   bl_auto=1          automatic brightness from the start
 *   bl_floor=N         backend soft: what is kept of a pixel at level 0, of 256 (default 24)
 *
 * Adding a device: backlight { } in its devices/NAME/board.dts -- the panel's
 * qcom,mdss-dsi-bl-min-level / -max-level, qcom,mdss-dsi-bl-inverted-dbv (MSB first), the panel's mode --
 * and in its SoC's file the DSI controller (mdss_dsi0 "dsi_ctrl") and the display clock controller's
 * offsets (Linux dispcc-*.c). `tools/boards.py new --dts` reads most of it from the device tree. Until
 * then the boot-args above do the same, and a board not described at all gets backend soft.
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#ifndef HAKIOS_MMIO_TEST
#include <sys/fcntl.h>
#include <sys/vnode.h>
#include <sys/vnode_internal.h>
#endif

#include "kernel.h"
#include "backlight_core.h"
#include "board.h"
#include "display_power.h"
#include "log.h"

#define say hakios_say

static bool (*display_changed)(void);
void hakios_display_set_callback(bool (*changed)(void)) { display_changed = changed; }

bool hakios_sleep_key_enabled(void);
void hakios_display_set_power(uint32_t state);
extern void hakios_ddr_set_screen_off(bool off);
__attribute__((weak)) extern void hakios_gpu_park_for_sleep(void);
__attribute__((weak)) extern void hakios_psci_idle_counts(uint64_t *ok, uint64_t *fail, uint64_t *wfi);
__attribute__((weak)) extern bool hakios_ddr_sleep_floor_active(void);
__attribute__((weak)) extern bool hakios_ddr_sleep_tcs_active(void);
__attribute__((weak)) extern bool hakios_battery_sleep_snapshot(struct hakios_sleep_battery *out);

int hakios_display_wake_event;
static LCK_GRP_DECLARE(display_power_group, "hakios-display-power");
static LCK_MTX_DECLARE(display_power_lock, &display_power_group);
static bool display_dark_flag;
static bool display_scanout_suspended;
static bool display_worker_running;
static uint32_t display_sleep_generation;
static int display_scanout_event;
static struct hakios_sleep_stats sleep_stats;
static char sleep_log_pending_line[384];
static bool sleep_log_pending;

/* ---- what differs between devices ----------------------------------------------------------------- */

enum bl_backend { BL_NONE, BL_DCS, BL_SOFT, BL_KTZ8866 };
static const char *const bl_backend_names[] = { "none", "dcs", "soft", "ktz8866" };

/*
 * What is used: the board's values (board/board.h: devices/NAME/board.dts backlight { }, and its SoC's
 * clocks { } and display { }) with the boot-args over them.
 */
struct bl_profile {
	const char *board;
	enum bl_backend backend;
	uint32_t i2c;
	uint8_t address, sda, scl;
	/* backend dcs */
	uint32_t dsi;
	uint32_t raw_min, raw_max;
	uint32_t raw_restore;
	uint8_t bytes;
	bool little_endian;
	bool video_mode;
	/* the clocks the DSI controller's registers need (the same chain as the display scan) */
	uint32_t gcc, gcc_disp_ahb_cbcr;
	uint32_t dispcc, dispcc_core_gdscr, dispcc_ahb_cbcr;
};

/* the profile in use: the board's, with the boot-args over it */
static struct bl_profile profile;
static uint32_t mode;                   /* backlight=: 0 off, 1 look only, 2 in use */
static bool chosen;

static void
bl_choose(void)
{
	const struct hakios_board *board = hakios_board();
	char backend[16];
	uint32_t value;

	if (chosen) {
		return;
	}
	chosen = true;
	bzero(&profile, sizeof(profile));
	if (board == NULL) {
		profile.backend = BL_SOFT;
		profile.board = "unknown";
	} else {
		profile.board = board->name;
		profile.backend = board->backlight.type == HAKIOS_BACKLIGHT_DCS ? BL_DCS :
		    board->backlight.type == HAKIOS_BACKLIGHT_SOFT ? BL_SOFT :
		    board->backlight.type == HAKIOS_BACKLIGHT_KTZ8866 ? BL_KTZ8866 : BL_NONE;
		profile.i2c = board->backlight.i2c;
		profile.address = board->backlight.address;
		profile.sda = board->backlight.sda;
		profile.scl = board->backlight.scl;
		profile.dsi = board->backlight.dsi;
		profile.raw_min = board->backlight.raw_min;
		profile.raw_max = board->backlight.raw_max;
		profile.raw_restore = board->backlight.raw_restore;
		profile.bytes = board->backlight.bytes;
		profile.little_endian = board->backlight.lsb_first != 0;
		profile.video_mode = board->backlight.video_mode != 0;
		profile.gcc = board->clocks.gcc;
		profile.gcc_disp_ahb_cbcr = board->clocks.gcc_disp_ahb_cbcr;
		profile.dispcc = board->clocks.dispcc;
		profile.dispcc_core_gdscr = board->clocks.dispcc_mdss_gdscr;
		profile.dispcc_ahb_cbcr = board->clocks.dispcc_mdss_ahb_cbcr;
	}
	if (!PE_parse_boot_argn("backlight", &mode, sizeof(mode))) {
		mode = 0;
	}
	mode = mode > 2 ? 2 : mode;
	if (PE_parse_boot_argn("bl_backend", backend, sizeof(backend))) {
		profile.backend = strcmp(backend, "dcs") == 0 ? BL_DCS : strcmp(backend, "soft") == 0 ? BL_SOFT :
		    strcmp(backend, "ktz8866") == 0 ? BL_KTZ8866 : BL_NONE;
	}
	if (PE_parse_boot_argn("bl_dsi", &value, sizeof(value))) {
		profile.dsi = value;
	}
	if (PE_parse_boot_argn("bl_min", &value, sizeof(value))) {
		profile.raw_min = value;
	}
	if (PE_parse_boot_argn("bl_max", &value, sizeof(value))) {
		profile.raw_max = value;
	}
	if (PE_parse_boot_argn("bl_bytes", &value, sizeof(value))) {
		profile.bytes = (uint8_t)value;
	}
	if (PE_parse_boot_argn("bl_le", &value, sizeof(value))) {
		profile.little_endian = value != 0;
	}
	if (mode == 0) {
		profile.backend = BL_NONE;
	}
	if (profile.backend == BL_KTZ8866 && (profile.i2c == 0 || profile.address < 8 || profile.address > 0x77 ||
	    profile.sda == profile.scl || profile.raw_min < 1 || profile.raw_max > 2047 || profile.raw_min >= profile.raw_max)) {
		say("backlight: %s: no complete/safe KTZ8866 profile: nothing done\n", profile.board);
		profile.backend = BL_NONE;
	}
	if (profile.backend == BL_DCS && (profile.dsi == 0 || profile.dispcc == 0 || profile.gcc == 0 ||
	    profile.raw_max <= profile.raw_min || (profile.bytes != 1 && profile.bytes != 2))) {
		say("backlight: %s: no complete DCS profile (DSI %#x, %u to %u, %u bytes): nothing done\n", profile.board,
		    profile.dsi, profile.raw_min, profile.raw_max, profile.bytes);
		profile.backend = BL_NONE;
	}
}

/* ---- state ------------------------------------------------------------------------------------- */

static volatile uint32_t user_level = 600;
static volatile uint32_t automatic;
static volatile uint32_t power = 1;
static volatile uint32_t thermal_cap = BL_LEVEL_MAX;
static volatile int32_t auto_offset;
static volatile uint32_t ambient_mlx = 300000;
static const char *ambient_source = "virtual";
static volatile uint32_t shown_level;
static volatile uint32_t shown_raw;
static volatile uint32_t soft_dim = 256;
static uint32_t soft_floor = 24;
static bool broken;
static int poke;
static void (*soft_redraw)(void);

static volatile uint32_t pokes;

static void
bl_poke(void)
{
	__atomic_add_fetch(&pokes, 1, __ATOMIC_RELEASE);
	thread_wakeup(&poke);
}

static uint64_t audio_until;
static uint32_t audio_sessions;

bool
hakios_audio_busy(void)
{
	return __atomic_load_n(&audio_sessions, __ATOMIC_ACQUIRE) != 0 ||
	    mach_absolute_time() < __atomic_load_n(&audio_until, __ATOMIC_ACQUIRE);
}

void
hakios_audio_session(unsigned route, bool running)
{
	if (running) {
		__atomic_fetch_or(&audio_sessions, 1u << route, __ATOMIC_RELEASE);
	} else {
		__atomic_fetch_and(&audio_sessions, ~(1u << route), __ATOMIC_RELEASE);
	}
}

void
hakios_audio_activity(void)
{
	uint64_t duration, now = mach_absolute_time();
	uint64_t previous = __atomic_load_n(&audio_until, __ATOMIC_ACQUIRE);

	nanoseconds_to_absolutetime(4000ull * NSEC_PER_MSEC, &duration);
	while (previous < now + duration &&
	    !__atomic_compare_exchange_n(&audio_until, &previous, now + duration, false,
	    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {}
	if (hakios_display_dark() && (previous <= now ||
	    (hakios_ddr_sleep_floor_active != NULL && hakios_ddr_sleep_floor_active()))) {
		hakios_ddr_set_screen_off(false);
		thread_wakeup(&hakios_display_wake_event);
		bl_poke();
	}
}

/* ---- backend dcs: a Qualcomm DSI controller (dsi_ctrl_reg.h, dsi_ctrl_hw_cmn.c of Linux's SDE driver) --- */

#define DSI_HW_VERSION                  0x000
#define DSI_CTRL                        0x004
#define   DSI_CTRL_ENABLE               (1u << 0)
#define   DSI_CTRL_VIDEO_MODE           (1u << 1)
#define   DSI_CTRL_CMD_MODE             (1u << 2)
#define DSI_STATUS                      0x008
#define   DSI_STATUS_CMD_MDP_BUSY       (1u << 2)
#define DSI_COMMAND_MODE_DMA_CTRL       0x03c
#define   DMA_CTRL_EMBEDDED             (1u << 28)
#define   DMA_CTRL_LOW_POWER            (1u << 26)
#define   DMA_CTRL_BROADCAST            (3u << 30)
#define DSI_DMA_CMD_LENGTH              0x04c
#define DSI_CMD_MODE_DMA_SW_TRIGGER     0x090
#define DSI_INT_CTRL                    0x110
#define   INT_CMD_DMA_DONE              (1u << 0)
#define   INT_VIDEO_DONE                (1u << 16)
#define   INT_ERROR                     (1u << 24)
/* the status bits of INT_CTRL (written 1: cleared); the others enable interrupts and are kept as they are */
#define   INT_STATUS_BITS               (0x1u | 0x100u | 0x400u | 0x1000u | 0x4000u | 0x10000u | 0x100000u | \
	                                 0x1000000u | 0x10000000u | 0x40000000u)
#define DSI_TEST_PATTERN_GEN_CTRL       0x15c
#define   TPG_CMD_DMA_FIFO              ((1u << 1) | (1u << 2) | (3u << 16))
#define DSI_TEST_PATTERN_GEN_CMD_DMA_INIT_VAL 0x17c
#define DSI_TPG_DMA_FIFO_RESET          0x1ec
#define DSI_SIZE                        0x400

#define CBCR_ENABLE                     (1u << 0)
#define CBCR_OFF                        (1u << 31)
#define GDSC_POWER_ON                   (1u << 31)

static vm_offset_t dsi, gcc, dispcc;

/* (each write has reached the controller before the next line runs: a command follows its payload) */
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "time.h"

/*
 * May the DSI controller's registers be touched now? The display block powered, the bus clock of its
 * registers running -- turned on if the firmware left it off, as the display scan does (the same two
 * writes, and only those). Every command looks again: whoever else might take the clock away.
 */
static bool
dsi_reachable(void)
{
	uint32_t clock;

	if (gcc == 0 || dispcc == 0 || dsi == 0) {
		return false;
	}
	clock = rd(gcc + profile.gcc_disp_ahb_cbcr);
	if (!(clock & CBCR_ENABLE)) {
		wr(gcc + profile.gcc_disp_ahb_cbcr, clock | CBCR_ENABLE);
		delay(10000);
		if (!(rd(gcc + profile.gcc_disp_ahb_cbcr) & CBCR_ENABLE)) {
			return false;
		}
	}
	if (!(rd(dispcc + profile.dispcc_core_gdscr) & GDSC_POWER_ON)) {
		return false;
	}
	clock = rd(dispcc + profile.dispcc_ahb_cbcr);
	if (clock & CBCR_OFF) {
		wr(dispcc + profile.dispcc_ahb_cbcr, clock | CBCR_ENABLE);
		delay(10000);
		if (rd(dispcc + profile.dispcc_ahb_cbcr) & CBCR_OFF) {
			return false;
		}
	}
	return true;
}

static bool
dcs_start(void)
{
	uint32_t version, control;

	gcc = ml_io_map(profile.gcc, 0x80000);
	dispcc = ml_io_map(profile.dispcc, 0x4000);
	dsi = ml_io_map(profile.dsi, DSI_SIZE);
	if (!dsi_reachable()) {
		say("backlight: dcs: the display block is off or its registers have no clock: nothing done\n");
		return false;
	}
	version = rd(dsi + DSI_HW_VERSION);
	control = rd(dsi + DSI_CTRL);
	say("backlight: dcs: DSI controller at %#x: version %u.%u (%#x), ctrl %#x (%s%s%s), status %#x, dma ctrl %#x, int %#x\n",
	    profile.dsi, version >> 28, version >> 16 & 0xfff, version, control, control & DSI_CTRL_ENABLE ? "on" : "OFF",
	    control & DSI_CTRL_VIDEO_MODE ? ", video" : "", control & DSI_CTRL_CMD_MODE ? ", command" : "", rd(dsi + DSI_STATUS),
	    rd(dsi + DSI_COMMAND_MODE_DMA_CTRL), rd(dsi + DSI_INT_CTRL));
	if (version >> 28 != 2 || (version >> 16 & 0xfff) < 2) {
		say("backlight: dcs: not a DSI controller of 2.2 or later (no command FIFO): nothing done\n");
		return false;
	}
	if (!(control & DSI_CTRL_ENABLE)) {
		say("backlight: dcs: the controller is off (the firmware did not leave the panel lit through it): nothing done\n");
		return false;
	}
	if (((control & DSI_CTRL_VIDEO_MODE) != 0) != profile.video_mode) {
		say("backlight: dcs: the controller runs a %s-mode panel, the profile says %s mode: going by the controller\n",
		    control & DSI_CTRL_VIDEO_MODE ? "video" : "command", profile.video_mode ? "video" : "command");
		profile.video_mode = (control & DSI_CTRL_VIDEO_MODE) != 0;
	}
	return true;
}

/* wait until `bit` of INT_CTRL is set, at most `us` microseconds */
static bool
int_wait(uint32_t bit, uint64_t us)
{
	uint64_t until = now_us() + us;

	while (!(rd(dsi + DSI_INT_CTRL) & bit)) {
		if (now_us() > until) {
			return false;
		}
		delay(20);
	}
	return true;
}

static void
int_clear(uint32_t bits)
{
	wr(dsi + DSI_INT_CTRL, (rd(dsi + DSI_INT_CTRL) & ~INT_STATUS_BITS) | bits);
}

static bool
dcs_send(uint32_t raw)
{
	uint32_t words[4], length = 0, control, dma_control;
	unsigned n = bl_dcs_brightness_words(raw, profile.bytes, profile.little_endian, 0, words, &length);
	bool sent;
	uint64_t began = now_us();

	if (broken || n == 0 || !dsi_reachable()) {
		return false;
	}
	control = rd(dsi + DSI_CTRL);
	if (!(control & DSI_CTRL_ENABLE)) {
		say("backlight: dcs: the controller has been switched off: no more commands this run\n");
		broken = true;
		return false;
	}
	if (profile.video_mode) {
		int_clear(INT_VIDEO_DONE);
		(void)int_wait(INT_VIDEO_DONE, 40000);
	} else {
		uint64_t until = now_us() + 20000;

		while ((rd(dsi + DSI_STATUS) & DSI_STATUS_CMD_MDP_BUSY) && now_us() < until) {
			delay(50);
		}
	}
	if (!(control & DSI_CTRL_CMD_MODE)) {
		wr(dsi + DSI_CTRL, control | DSI_CTRL_CMD_MODE);
	}
	int_clear(INT_CMD_DMA_DONE);

	wr(dsi + DSI_TEST_PATTERN_GEN_CTRL, TPG_CMD_DMA_FIFO);
	for (unsigned i = 0; i < n; i++) {
		wr(dsi + DSI_TEST_PATTERN_GEN_CMD_DMA_INIT_VAL, words[i]);
	}
	dma_control = rd(dsi + DSI_COMMAND_MODE_DMA_CTRL);
	wr(dsi + DSI_COMMAND_MODE_DMA_CTRL, (dma_control & ~(DMA_CTRL_BROADCAST | DMA_CTRL_LOW_POWER)) | DMA_CTRL_EMBEDDED);
	wr(dsi + DSI_DMA_CMD_LENGTH, length);
	wr(dsi + DSI_CMD_MODE_DMA_SW_TRIGGER, 1);
	sent = int_wait(INT_CMD_DMA_DONE, 20000);

	wr(dsi + DSI_TEST_PATTERN_GEN_CTRL, 0);
	wr(dsi + DSI_TPG_DMA_FIFO_RESET, 1);
	delay(1);
	wr(dsi + DSI_TPG_DMA_FIFO_RESET, 0);
	wr(dsi + DSI_COMMAND_MODE_DMA_CTRL, dma_control);
	if (!(control & DSI_CTRL_CMD_MODE)) {
		wr(dsi + DSI_CTRL, rd(dsi + DSI_CTRL) & ~DSI_CTRL_CMD_MODE);
	}
	int_clear(INT_CMD_DMA_DONE);
	if (!sent) {
		say("backlight: dcs: brightness %u NOT SENT in 20 ms (int %#x, status %#x): no more commands this run\n", raw,
		    rd(dsi + DSI_INT_CTRL), rd(dsi + DSI_STATUS));
		broken = true;
		return false;
	}
	if (rd(dsi + DSI_INT_CTRL) & INT_ERROR) {
		say("backlight: dcs: the controller reports an error after brightness %u (int %#x)\n", raw, rd(dsi + DSI_INT_CTRL));
	}
	(void)began;
	return true;
}

/* ---- backend ktz8866: preserve the lit panel that firmware handed us ------------------------------ */

static vm_offset_t bl_tlmm;
#define HAKIOS_TLMM bl_tlmm
#include "tlmm.h"
#include "i2c_gpio.h"

/* Register layout and LSB-before-MSB order: Linux drivers/video/backlight/ktz8866.c.
 * https://github.com/torvalds/linux/blob/master/drivers/video/backlight/ktz8866.c
 * BL_EN bit 6 enables the LEDs, bits 5:0 select the current sinks. BL_CFG2 (0x03)
 * is the current ramp, BL_DIMMING (0x14) the enable ramp. Neither is ours to change.
 * In particular, do not run Linux's cold-start/bias initialization over a live panel.
 */
#define KTZ_DEVICE_ID  0x01
#define KTZ_BL_CFG1    0x02
#define KTZ_BL_CFG2    0x03
#define KTZ_BRT_LSB    0x04
#define KTZ_BRT_MSB    0x05
#define KTZ_BL_EN      0x08
#define KTZ_DIMMING    0x14

static struct i2c_gpio bl_bus;
static uint8_t ktz_bl_en_saved;
static bool ktz_bl_disabled;

/* One register, with a repeated start for reads. Always restore the firmware's mux
 * and output latches, including on NACK. SE0 must have no other active owner.
 * Only the backlight thread uses this bus after initialization; sysctls just wake it.
 */
static bool
ktz_register(uint8_t reg, uint8_t *value, bool write)
{
	bool ok;

	if (!i2c_gpio_take(&bl_bus)) {
		return false;
	}
	i2c_gpio_start(&bl_bus);
	ok = i2c_gpio_write(&bl_bus, profile.address << 1) && i2c_gpio_write(&bl_bus, reg);
	if (ok && write) {
		ok = i2c_gpio_write(&bl_bus, *value);
	} else if (ok) {
		i2c_gpio_start(&bl_bus);
		ok = i2c_gpio_write(&bl_bus, profile.address << 1 | 1);
		if (ok) {
			*value = i2c_gpio_read(&bl_bus, false);
		}
	}
	i2c_gpio_stop(&bl_bus);
	i2c_gpio_give_back(&bl_bus);
	return ok && !bl_bus.clock_timeout;
}

static bool
ktz_set_enabled(bool on)
{
	uint8_t value = on ? ktz_bl_en_saved : 0;

	if (broken || mode < 2 || ktz_bl_en_saved == 0) {
		return false;
	}
	if (on != ktz_bl_disabled) {
		return true;
	}
	if (!ktz_register(KTZ_BL_EN, &value, true)) {
		broken = true;
		say("backlight: ktz8866: I2C failed setting BL_EN %#x; writes stopped\n", value);
		return false;
	}
	ktz_bl_disabled = !on;
	return true;
}

static bool
ktz_send(uint32_t raw)
{
	uint8_t lsb, msb;

	if (broken || mode < 2) {
		return false;
	}
	/* Only sleep_key=1 permits zero; slider zero keeps the usual floor. */
	raw = raw == 0 && hakios_sleep_key_enabled() ? 0 :
	    raw < profile.raw_min ? profile.raw_min : raw > profile.raw_max ? profile.raw_max : raw;
	if (raw > 0 && ktz_bl_disabled && !ktz_set_enabled(true)) {
		return false;
	}
	lsb = raw & 7;
	msb = raw >> 3;
	if (!ktz_register(KTZ_BRT_LSB, &lsb, true) || !ktz_register(KTZ_BRT_MSB, &msb, true)) {
		broken = true;
		say("backlight: ktz8866: I2C failed at raw %u; writes stopped (brightness may be partially updated)\n", raw);
		return false;
	}
	return true;
}

static bool
ktz_start(void)
{
	const struct hakios_board *board = hakios_board();
	uint8_t id, cfg1, cfg2, en, dimming, lsb, msb;

	if (board == NULL || board->pins.tlmm == 0) {
		return false;
	}
	bl_tlmm = ml_io_map(board->pins.tlmm, TLMM_SIZE);
	if (bl_tlmm == 0) {
		return false;
	}
	bl_bus.sda = profile.sda;
	bl_bus.scl = profile.scl;
	if (!ktz_register(KTZ_DEVICE_ID, &id, false) || !ktz_register(KTZ_BL_CFG1, &cfg1, false) ||
	    !ktz_register(KTZ_BL_CFG2, &cfg2, false) || !ktz_register(KTZ_BL_EN, &en, false) ||
	    !ktz_register(KTZ_DIMMING, &dimming, false) || !ktz_register(KTZ_BRT_LSB, &lsb, false) ||
	    !ktz_register(KTZ_BRT_MSB, &msb, false)) {
		say("backlight: ktz8866: probe failed (NACK or bus busy); panel left as found\n");
		return false;
	}
	shown_raw = (uint32_t)msb << 3 | (lsb & 7);
	say("backlight: ktz8866: SE %#x address %#x SDA %u SCL %u: id %#x, BL_EN %#x, cfg1 %#x, ramp %#x/%#x, raw %u\n",
	    profile.i2c, profile.address, profile.sda, profile.scl, id, en, cfg1, cfg2, dimming, shown_raw);

	if (id == 0xff || !(en & 0x40) || !(en & 0x3f) || shown_raw == 0) {
		say("backlight: ktz8866: no enabled firmware backlight; nothing written\n");
		return false;
	}
	ktz_bl_en_saved = en;
	profile.raw_restore = shown_raw;

	uint32_t best = 0, distance = UINT32_MAX;
	for (uint32_t level = 0; level <= BL_LEVEL_MAX; level++) {
		uint32_t raw = bl_level_to_raw(level, profile.raw_min, profile.raw_max);
		uint32_t delta = raw > shown_raw ? raw - shown_raw : shown_raw - raw;

		if (delta < distance) {
			best = level;
			distance = delta;
		}
	}
	shown_level = best;
	uint32_t value;
	if (!PE_parse_boot_argn("bl_level", &value, sizeof(value))) {
		user_level = best;
	}
	return true;
}

/* ---- the light, followed ------------------------------------------------------------------------- */

static void
apply(uint32_t level)
{
	shown_level = level;
	switch (profile.backend) {
	case BL_DCS: {
		uint32_t raw = bl_level_to_raw(level, profile.raw_min, profile.raw_max);

		if (raw != shown_raw && dcs_send(raw)) {
			shown_raw = raw;
		}
		break;
	}
	case BL_KTZ8866: {
		uint32_t raw = bl_level_to_raw(level, profile.raw_min, profile.raw_max);

		if (raw != shown_raw && ktz_send(raw)) {
			shown_raw = raw;
		}
		break;
	}
	case BL_SOFT: {
		uint32_t dim = bl_level_to_dim(level, soft_floor);

		if (dim != soft_dim) {
			soft_dim = dim;
			if (soft_redraw != NULL) {
				soft_redraw();
			}
		}
		break;
	}
	default:
		break;
	}
}

/*
 * The display off: the panel dark (a DSI panel at brightness 0: black, and back at once; the software light:
 * every pixel black). Not the panel's display-off command, which would need its power-on sequence again.
 */
static void
apply_dark(void)
{
	shown_level = 0;
	switch (profile.backend) {
	case BL_DCS:
		if (shown_raw != 0 && dcs_send(0)) {
			shown_raw = 0;
		}
		break;
	case BL_KTZ8866: {
		uint32_t off = hakios_sleep_key_enabled() ? 0 : profile.raw_min;

		if (shown_raw != off && ktz_send(off)) {
			shown_raw = off;
			if (hakios_sleep_key_enabled()) say("sleep_key: ktz8866 off raw %u (bias retained)\n", off);
		}
		if (off == 0) {
			(void)ktz_set_enabled(false);
		}
		break;
	}
	case BL_SOFT:
		if (soft_dim != 0) {
			soft_dim = 0;
			if (soft_redraw != NULL) {
				soft_redraw();
			}
		}
		break;
	default:
		break;
	}
}

/* dimmed (the idle timer's first step, or Darwin's dimmed display mode): at most this */
#define BL_DIMMED_MAX   150

static uint32_t
wanted_level(void)
{
	return automatic ? bl_auto_target(ambient_mlx, auto_offset) : user_level;
}

#define TICK_MS         50

static void
sleep_log_flush(void)
{
#ifndef HAKIOS_MMIO_TEST
	char line[sizeof(sleep_log_pending_line)];
	size_t len = 0;

	lck_mtx_lock(&display_power_lock);
	if (sleep_log_pending) {
		len = strlcpy(line, sleep_log_pending_line, sizeof(line));
		sleep_log_pending = false;
	}
	lck_mtx_unlock(&display_power_lock);
	if (len == 0 || rootvnode == NULLVP) {
		return;
	}
	if (len >= sizeof(line)) {
		len = sizeof(line) - 1;
	}
	vfs_context_t ctx = vfs_context_kernel();
	vnode_t vp = NULLVP;
	if (vnode_open("/private/var/log/hakios/sleep.log", FWRITE | O_CREAT | O_APPEND, 0644, 0, &vp, ctx) == 0 &&
	    vp != NULLVP) {
		int residual = 0;
		(void)vn_rdwr(UIO_WRITE, vp, (caddr_t)line, (int)len, 0, UIO_SYSSPACE, IO_APPEND | IO_UNIT,
		    vfs_context_ucred(ctx), &residual, vfs_context_proc(ctx));
		(void)vnode_close(vp, FWRITE, ctx);
	}
#endif
}

static void
bl_thread(__unused void *argument, __unused wait_result_t result)
{
	uint32_t now = (profile.backend == BL_KTZ8866 ? shown_level : user_level) << 10;
	uint32_t reference_mlx = ambient_mlx, target = wanted_level();

	bool dark = false, scanout_drained = false, gpu_parked = false;
	uint32_t resume_raw = shown_raw;

	if (profile.backend != BL_KTZ8866) {
		apply(user_level);
	}
	for (;;) {
		uint32_t seen = __atomic_load_n(&pokes, __ATOMIC_ACQUIRE), want = wanted_level(), goal;

		if (power == 0) {
			if (!dark) {
				resume_raw = shown_raw;
				scanout_drained = display_changed != NULL && hakios_sleep_key_enabled() && display_changed();
				if (power != 0) continue;
				apply_dark();
				dark = true;
			}
			bool audio = hakios_audio_busy();
			if (scanout_drained && hakios_display_dark()) {
				if (!gpu_parked && hakios_gpu_park_for_sleep != NULL) {
					hakios_gpu_park_for_sleep();
					gpu_parked = true;
				}
				hakios_ddr_set_screen_off(!audio);
			} else if (hakios_display_dark()) {
				hakios_ddr_set_screen_off(false);
			}
			if (audio) {
				assert_wait_timeout(&poke, THREAD_UNINT, 250, NSEC_PER_MSEC);
			} else {
				assert_wait(&poke, THREAD_UNINT);
			}
			if (__atomic_load_n(&pokes, __ATOMIC_ACQUIRE) != seen) {
				clear_wait(current_thread(), THREAD_AWAKENED);
				continue;
			}
			thread_block(THREAD_CONTINUE_NULL);
			continue;
		}
		if (hakios_display_scanout_suspended()) {
			hakios_ddr_set_screen_off(false);
			if (display_changed != NULL) display_changed();
			lck_mtx_lock(&display_power_lock);
			bool lit = power != 0;
			if (lit) {
				__atomic_store_n(&display_scanout_suspended, false, __ATOMIC_RELEASE);
				thread_wakeup(&display_scanout_event);
			}
			lck_mtx_unlock(&display_power_lock);
			if (!lit) continue;
		}
		if (dark) {
			dark = false;
			gpu_parked = false;
			if (profile.backend == BL_KTZ8866 && hakios_sleep_key_enabled() && resume_raw != 0 && ktz_send(resume_raw)) {
				shown_raw = resume_raw;
				shown_level = (now + 512) >> 10;
			} else {
				apply((now + 512) >> 10);
			}
			if (hakios_sleep_key_enabled()) {
				say("sleep_key: backlight wake raw %u level %u\n", shown_raw, shown_level);
			}
		}
		sleep_log_flush();

		if (!automatic) {
			target = want;
		} else if (bl_lux_moved(ambient_mlx, reference_mlx) || (want > target ? want - target : target - want) > 20) {
			reference_mlx = ambient_mlx;
			target = want;
		}
		goal = power == 2 && target > BL_DIMMED_MAX ? BL_DIMMED_MAX : target;
		goal = goal > thermal_cap ? thermal_cap : goal;
		if (now != goal << 10) {
			now = automatic ? bl_step(now, goal << 10) : (now < goal << 10 ?
			    now + ((goal << 10) - now + 3) / 4 : now - (now - (goal << 10) + 3) / 4);
			apply((now + 512) >> 10);
		}
		if (now == goal << 10 && !automatic) {
			assert_wait(&poke, THREAD_UNINT);
		} else {
			assert_wait_timeout(&poke, THREAD_UNINT, TICK_MS, NSEC_PER_MSEC);
		}

		if (__atomic_load_n(&pokes, __ATOMIC_ACQUIRE) != seen) {
			clear_wait(current_thread(), THREAD_AWAKENED);
			continue;
		}
		thread_block(THREAD_CONTINUE_NULL);
	}
}

/* ---- for other parts of the kernel -------------------------------------------------------------- */

/* Shared display intent. SpringBoard still owns locking; never toggle this on
 * a raw key edge (that would blank applications without locking them). */
bool
hakios_sleep_key_enabled(void)
{
	uint32_t enabled = 0;

	return PE_parse_boot_argn("sleep_key", &enabled, sizeof(enabled)) && enabled == 1;
}

static uint64_t
sleep_now_ns(void)
{
	uint64_t ns = 0;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns;
}

static void
sleep_read_psci(uint64_t *ok, uint64_t *fail, uint64_t *wfi)
{
	*ok = 0;
	*fail = 0;
	*wfi = 0;
	if (hakios_psci_idle_counts != NULL) {
		hakios_psci_idle_counts(ok, fail, wfi);
	}
}

void
hakios_sleep_note_current(int32_t ma)
{
	uint32_t generation = hakios_display_sleep_generation();
	if (!hakios_display_dark()) return;
	lck_mtx_lock(&display_power_lock);
	if (generation == hakios_display_sleep_generation())
		hakios_sleep_state_sample(&sleep_stats, ma);
	lck_mtx_unlock(&display_power_lock);
}

void
hakios_sleep_note_wake(uint32_t reason)
{
	if (!hakios_display_dark()) {
		return;
	}
	lck_mtx_lock(&display_power_lock);
	hakios_sleep_state_note_wake(&sleep_stats, reason, sleep_now_ns());
	lck_mtx_unlock(&display_power_lock);
}

bool
hakios_display_dark(void)
{
	return __atomic_load_n(&display_dark_flag, __ATOMIC_ACQUIRE);
}

bool
hakios_display_scanout_suspended(void)
{
	return __atomic_load_n(&display_scanout_suspended, __ATOMIC_ACQUIRE);
}

uint32_t
hakios_display_sleep_generation(void)
{
	return __atomic_load_n(&display_sleep_generation, __ATOMIC_ACQUIRE);
}

void
hakios_display_wait_scanout(void)
{
	while (hakios_display_scanout_suspended() && !hakios_display_dark()) {
		assert_wait(&display_scanout_event, THREAD_UNINT);
		if (!hakios_display_scanout_suspended() || hakios_display_dark()) {
			clear_wait(current_thread(), THREAD_AWAKENED);
			break;
		}
		thread_block(THREAD_CONTINUE_NULL);
	}
}

void
hakios_display_set_power(uint32_t state)
{
	if (!hakios_sleep_key_enabled() || state > 2) {
		return;
	}
	lck_mtx_lock(&display_power_lock);
	if (power != state) {
		bool waking = power == 0;
		struct hakios_sleep_summary summary;
		bool emit_summary = false;

		if (state == 0) {
			uint64_t psci_ok, psci_fail, wfi;
			struct hakios_sleep_battery bat = { .valid = false };

			sleep_read_psci(&psci_ok, &psci_fail, &wfi);
			if (hakios_battery_sleep_snapshot != NULL) {
				(void)hakios_battery_sleep_snapshot(&bat);
			}
			hakios_sleep_state_enter_bat(&sleep_stats, sleep_now_ns(), psci_ok, psci_fail, wfi, &bat);
			__atomic_store_n(&display_dark_flag, true, __ATOMIC_RELEASE);
			__atomic_store_n(&display_scanout_suspended, true, __ATOMIC_RELEASE);
			__atomic_add_fetch(&display_sleep_generation, 1, __ATOMIC_RELEASE);
		} else {
			__atomic_store_n(&display_dark_flag, false, __ATOMIC_RELEASE);
			if (!display_worker_running) {
				__atomic_store_n(&display_scanout_suspended, false, __ATOMIC_RELEASE);
			}
			if (waking) {
				uint64_t psci_ok, psci_fail, wfi;
				bool ddr_floor = hakios_ddr_sleep_floor_active != NULL && hakios_ddr_sleep_floor_active();
				bool tcs_ok = hakios_ddr_sleep_tcs_active != NULL && hakios_ddr_sleep_tcs_active();
				struct hakios_sleep_battery bat = { .valid = false };

				sleep_read_psci(&psci_ok, &psci_fail, &wfi);
				if (hakios_battery_sleep_snapshot != NULL) {
					(void)hakios_battery_sleep_snapshot(&bat);
				}
				emit_summary = hakios_sleep_state_exit_bat(&sleep_stats, sleep_now_ns(),
				    psci_ok, psci_fail, wfi, ddr_floor, tcs_ok, &bat,
				    &summary);
			}
		}
		say("sleep_key: display %s -> %s (brightness %u retained)\n",
		    power == 0 ? "off" : "lit", state == 0 ? "off" : "lit", user_level);
		if (emit_summary) {
			char line[sizeof(sleep_log_pending_line)];

			hakios_sleep_format_summary(&summary, line, sizeof(line));
			say("%s", line);
			strlcpy(sleep_log_pending_line, line, sizeof(sleep_log_pending_line));
			sleep_log_pending = true;
		}
		power = state;
		thread_wakeup(&display_scanout_event);
		bl_poke();
		if (waking) {
			thread_wakeup(&hakios_display_wake_event);
		}
	}
	lck_mtx_unlock(&display_power_lock);
}

/* the display driver: is the light made in software (then it keeps a copy of the frame to darken) */
bool
hakios_backlight_soft(void)
{
	bl_choose();
	return profile.backend == BL_SOFT;
}

/* ... how much of a pixel to keep (256: all), and whom to tell when that changes */
uint32_t
hakios_backlight_dim(void)
{
	return soft_dim;
}

void
hakios_backlight_set_redraw(void (*redraw)(void))
{
	soft_redraw = redraw;
}

/* the thermal limiter (bsd/dev/board/thermal.c): the most the panel may show, 0 to 1000 */
void
hakios_backlight_set_cap(uint32_t level)
{
	level = level > BL_LEVEL_MAX ? BL_LEVEL_MAX : level;
	if (level != thermal_cap) {
		thermal_cap = level;
		bl_poke();
	}
}

/* a light sensor's reading */
void
hakios_als_report(uint32_t millilux, const char *source)
{
	ambient_mlx = millilux;
	ambient_source = source;
	if (automatic) {
		bl_poke();
	}
}

/* ---- sysctl hw.backlight ------------------------------------------------------------------------ */

SYSCTL_NODE(_hw, OID_AUTO, backlight, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "the panel's light");

static int
sysctl_level SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg2)
	uint32_t value = *(volatile uint32_t *)arg1;
	int changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);

	if (error != 0 || !changed) {
		return error;
	}
	if (arg1 == &user_level) {
		value = value > BL_LEVEL_MAX ? BL_LEVEL_MAX : value;
		user_level = value;
		if (automatic) {
			auto_offset = (int32_t)value - (int32_t)bl_auto_level(ambient_mlx);
		}
	} else if (arg1 == &automatic) {
		value = value != 0;
		if (value != automatic) {
			auto_offset = 0;
		}
		automatic = value;
	} else if (arg1 == &power) {
		value = value > 2 ? 1 : value;
		if (hakios_sleep_key_enabled()) {
			hakios_display_set_power(value);
		} else {
			power = value;
		}
	} else if (arg1 == &ambient_mlx) {
		ambient_mlx = value;
		ambient_source = "virtual";
	}
	bl_poke();
	return 0;
}

SYSCTL_PROC(_hw_backlight, OID_AUTO, level, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &user_level), 0, sysctl_level, "IU", "the slider, 0 to 1000");
SYSCTL_PROC(_hw_backlight, OID_AUTO, auto, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &automatic), 0, sysctl_level, "IU", "automatic brightness");
SYSCTL_PROC(_hw_backlight, OID_AUTO, power, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &power), 0, sysctl_level, "IU", "the display: 0 off, 1 on, 2 dimmed");
SYSCTL_PROC(_hw_backlight, OID_AUTO, lux, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    __DEVOLATILE(void *, &ambient_mlx), 0, sysctl_level, "IU", "ambient light, thousandths of a lux");
SYSCTL_UINT(_hw_backlight, OID_AUTO, shown, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &shown_level), 0,
    "on the panel now, 0 to 1000");
SYSCTL_UINT(_hw_backlight, OID_AUTO, raw, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &shown_raw), 0,
    "the panel's number");
SYSCTL_UINT(_hw_backlight, OID_AUTO, cap, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &thermal_cap), 0,
    "the most the panel may show while the phone is hot");
SYSCTL_INT(_hw_backlight, OID_AUTO, offset, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int32_t *, &auto_offset), 0,
    "the user's move of the automatic curve");

static int
sysctl_names SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1, arg2)
	const char *name = arg2 == 0 ? bl_backend_names[profile.backend] : ambient_source;

	return SYSCTL_OUT(req, name, strlen(name) + 1);
}

SYSCTL_PROC(_hw_backlight, OID_AUTO, backend, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 0, sysctl_names, "A",
    "dcs, soft, ktz8866 or none");
SYSCTL_PROC(_hw_backlight, OID_AUTO, als, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 1, sysctl_names, "A",
    "where the light readings come from");

/* ---- start and end ------------------------------------------------------------------------------- */

void
hakios_backlight_init(void)
{
	thread_t thread;
	uint32_t value;

	bl_choose();
	if (PE_parse_boot_argn("bl_level", &value, sizeof(value))) {
		user_level = value > BL_LEVEL_MAX ? BL_LEVEL_MAX : value;
	}
	if (PE_parse_boot_argn("bl_auto", &value, sizeof(value))) {
		automatic = value != 0;
	}
	if (PE_parse_boot_argn("bl_floor", &value, sizeof(value))) {
		soft_floor = value > 256 ? 256 : value;
	}
	say("backlight: board %s, backend %s%s, level %u%s\n", profile.board, bl_backend_names[profile.backend],
	    mode == 1 ? " (backlight=1: looking only)" : "", user_level, automatic ? ", automatic" : "");
	if (profile.backend == BL_DCS) {
		if (!dcs_start() || mode < 2) {
			profile.backend = BL_NONE;
			return;
		}
		say("backlight: dcs: the panel's brightness is ours: %u to %u, %u byte%s%s, %s mode\n", profile.raw_min,
		    profile.raw_max, profile.bytes, profile.bytes == 1 ? "" : "s", profile.bytes == 2 ?
		    (profile.little_endian ? " LSB first" : " MSB first") : "", profile.video_mode ? "video" : "command");
	}
	if (profile.backend == BL_KTZ8866) {
		if (!ktz_start() || mode < 2) {
			profile.backend = BL_NONE;
			return;
		}
		say("backlight: ktz8866: brightness is ours: %u to %u, inherited raw %u (level %u); bias/sinks/ramps preserved\n",
		    profile.raw_min, profile.raw_max, shown_raw, shown_level);
	}
	if (profile.backend == BL_NONE) {
		return;
	}
	lck_mtx_lock(&display_power_lock);
	kern_return_t kr = kernel_thread_start(bl_thread, NULL, &thread);
	display_worker_running = kr == KERN_SUCCESS;
	lck_mtx_unlock(&display_power_lock);
	if (kr == KERN_SUCCESS) {
		thread_set_thread_name(thread, "backlight");
		thread_deallocate(thread);
	}
}

/* At the run's end (and on a panic's way out): the panel left lit for the loader and whatever comes next (also when it was dark). */
void
hakios_backlight_quiesce(void)
{
	if (profile.backend == BL_KTZ8866) {
		if (profile.raw_restore != 0 && ktz_send(profile.raw_restore)) {
			say("backlight: ktz8866: restored firmware brightness %u\n", profile.raw_restore);
		}
		return;
	}
	if (profile.backend != BL_DCS || broken || profile.raw_restore == 0) {
		return;
	}
	if (dcs_send(profile.raw_restore)) {
		say("backlight: at the run's end: the panel back at %u\n", profile.raw_restore);
	}
}
