/*
 * Keeping the phone from getting hot, for any device of the Qualcomm kind: one driver; what differs
 * between devices is the board's data (board/board.h: thermal { } of devices/NAME/board.dts, thermal { } and
 * cpufreq { } of its SoC's file), and the arithmetic is board/thermal_core.h (tested on the host:
 * workbench/thermal_test.c, and the driver itself: workbench/thermal_driver_test.c).
 *
 * Every second the SoC's temperature sensors are read (every TSENS controller, every sensor that has a
 * reading: Linux's tsens-v2.c; read only, never written), and from the hottest of them:
 *
 *   - the processors: each group's frequency ceiling drops one row a second at or above th_trip,
 *     rises one row a second at or below th_clear, and drops to its floor at th_critical. Governed
 *     groups choose their own requests under the ceiling. Other groups are requested directly;
 *   - the panel's light: hakios_backlight_set_cap(), from full when nothing is held back down to 60%
 *     when everything is (an AMOLED at full white is heat as well), as an iPhone dims when hot.
 *
 * At the run's end the rows are given back, so the loader is not left slow.
 *
 * And every look a line, "tl: h at US hottest TENTHS sensor N limit MHz,... asked MHz,... gpu MHz gpu_asked MHz": the
 * hottest sensor; each group's frequency as the hardware allows it now (EPSS DOMAIN_STATE or OSM CURRENT_VOTE: the rate its
 * own LMh, the SoC's limits-management hardware, sets when hot -- below the row asked for when it throttles,
 * whatever this driver does) and as asked (PERF_STATE's row); and the GPU's core clock as the SoC's frequency
 * counter measures it (0 when unavailable), beside its requested rate. A frame rate that drops as the
 * phone warms is then told apart from one that is slow by itself (darwin/tools/frames.py shows them per gesture).
 *
 * Boot-args:
 *   thermal=0          off: nothing read
 *   thermal=1          (the default) looking only: a "tl: h" line a look, the hottest reading logged every
 *                      ten seconds, nothing written
 *   thermal=2          held back as above
 *   th_trip=N th_clear=N th_critical=N   in tenths of a degree (default the board's trip-tenths, else 700, 620, 950)
 *   th_period_ms=N     how often it looks (default 1000)
 *
 * iPadOS's Low Power Mode (sysctl kern.hakios.low_power, components/power/sb_lowpower.c) holds the processors and the
 * GPU back halfway whatever the temperature. The backlight is left alone.
 *
 * sysctl hw.thermal: hottest (tenths of a degree), step and most (how far held back, of how far it can
 * be), trip, clear, critical (root may change them while it runs: tuning without a new kernel).
 *
 * Adding a device: the TSENS controllers ("tsens_tm_physical") and the EPSS/OSM blocks ("cpufreq-hw") in its
 * SoC's file, the floors in its board file. GPU frequency is not touched here: the GPU's speed belongs to
 * its GMU (bsd/dev/board/adreno.c, boot-arg adreno_speed); hakios_thermal_step() tells it how far to go.
 */
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/sysctl.h>
#include <sys/systm.h>

#include "kernel.h"
#include "board.h"
#include "display_power.h"
#include "thermal_core.h"
#include "log.h"

extern void hakios_backlight_set_cap(uint32_t level);
extern void hakios_tl(const char *format, ...) __printflike(1, 2);
extern uint32_t hakios_adreno_core_mhz(void);
extern uint32_t hakios_adreno_requested_mhz(void);

#define say hakios_say

/* ---- what differs between devices: the board's data (board/board.h) -------------------------------- */

#define TH_CONTROLLERS          HAKIOS_TSENS_MAX
#define TH_SENSORS              16
#define TH_DOMAINS              HAKIOS_CPU_GROUPS

#define TSENS_STATUS(sensor)    (0xa0 + 4 * (sensor))
#define EPSS_DOMAIN_STATE       0x20
#define EPSS_FREQ_TABLE         0x100
#define EPSS_TABLE_ROWS         40
#define OSM_FREQ_TABLE          0x110
#define OSM_CURRENT_VOTE        0x704
#define OSM_PERF_STATE          0x920
#define EPSS_PERF_STATE         0x320
#define XO_KHZ                  19200
#define ALTERNATE_KHZ           300000

static const struct hakios_board *this_board;
static uint32_t mode = 1;
static struct th_policy policy = { 700, 620, 950 };
static vm_offset_t tsens[TH_CONTROLLERS], epss[TH_DOMAINS];
static uint32_t top_row[TH_DOMAINS], floor_row[TH_DOMAINS], row_now[TH_DOMAINS];
static unsigned groups;
static bool osm;
static bool governed[TH_DOMAINS];
static uint32_t osm_index[TH_DOMAINS][EPSS_TABLE_ROWS]; /* usable rows -> hardware rows (skip intermediate turbo) */
static volatile int32_t hottest = TH_NONE;
static volatile uint32_t step, most, low_power;

#define HAKIOS_MMIO_SYNC
#include "mmio.h"

/* the rows of the board's groups, as text: "8 8 8" */
static const char *
rows_text(const uint32_t *rows, char *text, size_t size)
{
	size_t at = 0;

	text[0] = 0;
	for (unsigned d = 0; d < groups && at < size; d++) {
		at += (size_t)snprintf(text + at, size - at, "%s%u", d ? " " : "", rows[d]);
	}
	return text;
}

/* the hottest reading of every sensor of every controller, and which it is (controller * 16 + sensor) */
static int32_t
read_hottest(unsigned *which)
{
	int32_t readings[TH_CONTROLLERS * TH_SENSORS], hot;
	unsigned n = 0;

	for (unsigned c = 0; c < TH_CONTROLLERS; c++) {
		for (unsigned s = 0; s < TH_SENSORS; s++) {
			int32_t t = TH_NONE;

			for (unsigned again = 0; tsens[c] != 0 && again < 4 && t == TH_NONE; again++) {
				t = th_tsens_tenths(rd(tsens[c] + TSENS_STATUS(s)));
			}
			readings[n++] = t;
		}
	}
	hot = th_hottest(readings, n);
	*which = 0;
	for (unsigned i = 0; i < n && hot != TH_NONE; i++) {
		if (readings[i] == hot) {
			*which = i;
			break;
		}
	}
	return hot;
}

static uint32_t
perf_state(void)
{
	return osm ? OSM_PERF_STATE : EPSS_PERF_STATE;
}

static uint32_t
hardware_row(unsigned d, uint32_t row)
{
	return osm ? osm_index[d][row] : row;
}

/* a hardware row's frequency in a group's table, in MHz */
static uint32_t
row_mhz(unsigned d, uint32_t row)
{
	uint32_t bounded = row < EPSS_TABLE_ROWS ? row : EPSS_TABLE_ROWS - 1;
	uint32_t entry = rd(epss[d] + (osm ? OSM_FREQ_TABLE + 32 * bounded : EPSS_FREQ_TABLE + 4 * bounded));

	return ((entry >> 30) ? XO_KHZ * (entry & 0xff) : ALTERNATE_KHZ) / 1000;
}

/* the line of this look: the hottest, each group's frequency allowed and asked, the GPU's */
static void
tell_look(int32_t t, unsigned which)
{
	char limits[48] = "", asked[48] = "";
	size_t al = 0, aa = 0;
	uint64_t now_ns;

	for (unsigned d = 0; d < groups && (osm || epss[d] != 0); d++) {
		if (epss[d] == 0) {
			continue;
		}
		const uint32_t vote = osm ? (rd(epss[d] + OSM_CURRENT_VOTE) & 0x3ff)
		                          : (rd(epss[d] + EPSS_DOMAIN_STATE) & 0xff);
		al += (size_t)snprintf(limits + al, sizeof(limits) - al, "%s%u", al ? "," : "", XO_KHZ * vote / 1000);
		aa += (size_t)snprintf(asked + aa, sizeof(asked) - aa, "%s%u", aa ? "," : "", row_mhz(d, rd(epss[d] + perf_state())));
	}
	absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
	const uint32_t gpu_mhz = hakios_adreno_core_mhz();
	hakios_tl("tl: h at %llu hottest %d sensor %u limit %s asked %s gpu %u gpu_asked %u\n", (unsigned long long)(now_ns / 1000), t, which,
	    limits[0] ? limits : "-", asked[0] ? asked : "-", gpu_mhz, hakios_adreno_requested_mhz());
}

/* Only rows up to the starting request may be used. OSM's intermediate core-count-1
 * turbo rows are skipped, as in cpufreq.c; retain the starting row itself for exact restore
 * (including the final boost row). Policy steps count usable rows, not hardware indices.
 */
static void
read_osm_table(unsigned d)
{
	uint32_t found = rd(epss[d] + OSM_PERF_STATE), count = 0;

	if (found >= EPSS_TABLE_ROWS) {
		say("thermal: OSM group %u has invalid row %u: left alone\n", d, found);
		epss[d] = 0;
		return;
	}
	floor_row[d] = UINT32_MAX;
	for (uint32_t row = 0; row <= found; row++) {
		uint32_t entry = rd(epss[d] + OSM_FREQ_TABLE + 32 * row);

		if (((entry >> 16) & 7) == 1 && row != found) {
			continue;
		}
		osm_index[d][count] = row;
		if (floor_row[d] == UINT32_MAX && row_mhz(d, row) >= this_board->thermal.floor_mhz[d]) {
			floor_row[d] = count;
		}
		count++;
	}
	top_row[d] = row_now[d] = count - 1;
	if (floor_row[d] == UINT32_MAX) {
		floor_row[d] = top_row[d];
	}
}

/* a group's frequency table: its top row and the first row at or above its floor */
static void
read_table(unsigned d)
{
	uint32_t top_khz = 0;

	floor_row[d] = UINT32_MAX;
	for (uint32_t row = 0; row < EPSS_TABLE_ROWS; row++) {
		uint32_t entry = rd(epss[d] + EPSS_FREQ_TABLE + 4 * row);
		uint32_t khz = (entry >> 30) ? XO_KHZ * (entry & 0xff) : ALTERNATE_KHZ;

		if (row > 0 && khz <= top_khz) {
			break;
		}
		top_khz = khz;
		if (floor_row[d] == UINT32_MAX && khz >= this_board->thermal.floor_mhz[d] * 1000) {
			floor_row[d] = row;
		}
	}

	top_row[d] = row_now[d] = rd(epss[d] + EPSS_PERF_STATE);
	if (floor_row[d] == UINT32_MAX || floor_row[d] > top_row[d]) {
		floor_row[d] = top_row[d];
	}
}

static void
apply(uint32_t s)
{
	for (unsigned d = 0; d < TH_DOMAINS; d++) {
		uint32_t row = th_row(top_row[d], floor_row[d], s);

		if (governed[d]) {
			row_now[d] = row;
		} else if (epss[d] != 0 && row != row_now[d]) {
			wr(epss[d] + perf_state(), hardware_row(d, row));
			row_now[d] = row;
		}
	}
	hakios_backlight_set_cap(th_backlight_cap(s, most, 600));
}

#define PERIOD_MS            1000
#define DARK_PERIOD_MS       5000
#define DARK_COLD_PERIOD_MS  15000
#define DARK_COLD_TENTHS     500
#define DARK_COOL_TENTHS     650
static uint32_t period_ms = PERIOD_MS;

static uint32_t
thermal_poll_interval_ms(int32_t t)
{
	int32_t cool = policy.clear < DARK_COOL_TENTHS ? policy.clear : DARK_COOL_TENTHS;
	int32_t cold = cool < DARK_COLD_TENTHS ? cool : DARK_COLD_TENTHS;

	if (period_ms != PERIOD_MS || t <= 0 || step != 0 || !hakios_display_dark()) {
		return period_ms;
	}
	if (t < cold) {
		return DARK_COLD_PERIOD_MS;
	}
	if (t < cool) {
		return DARK_PERIOD_MS;
	}
	if (t < policy.clear) {
		return PERIOD_MS * 2;
	}
	return PERIOD_MS;
}

static void
th_thread(__unused void *argument, __unused wait_result_t result)
{
	uint32_t looks = 0, said_step = 0;

	for (;;) {
		unsigned which = 0;
		int32_t t = read_hottest(&which);
		uint32_t next = 0;
		bool step_changed = false;

		hottest = t;
		if (mode >= 2) {
			uint32_t current = step;

			next = th_next_step(current, most, t, &policy);
			if (next != current) {
				__atomic_store_n(&step, next, __ATOMIC_RELAXED);
				apply(next);
				step_changed = true;
			}
			if (next != said_step) {
				char rows[48];

				say("thermal: %d.%d C: held back %u of %u (rows %s)\n", t / 10, t % 10 < 0 ? -(t % 10) : t % 10,
				    next, most, rows_text(row_now, rows, sizeof(rows)));
				said_step = next;
			}
		}
		if (step_changed || looks % 10 == 0) {
			tell_look(t, which);
		}
		if (looks % 60 == 0) {
			say("thermal: hottest sensor %d.%d C%s\n", t / 10, t % 10 < 0 ? -(t % 10) : t % 10,
			    mode >= 2 ? "" : " (thermal=1: looking only)");
		}
		looks++;
		hakios_display_sleep_ms(thermal_poll_interval_ms(t));
	}
}

uint32_t
hakios_thermal_step(uint32_t *of)
{
	if (of != NULL) {
		*of = most;
	}
	uint32_t held = __atomic_load_n(&step, __ATOMIC_RELAXED);

	return low_power != 0 && most != 0 ? MAX(held, most / 2 + 1) : held;
}

/* ---- sysctl hw.thermal ---------------------------------------------------------------------------- */

SYSCTL_NODE(_hw, OID_AUTO, thermal, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "keeping the phone from getting hot");
SYSCTL_INT(_hw_thermal, OID_AUTO, hottest, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int32_t *, &hottest), 0,
    "the hottest sensor, tenths of a degree");
SYSCTL_UINT(_hw_thermal, OID_AUTO, step, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &step), 0,
    "how far held back");
SYSCTL_UINT(_hw_thermal, OID_AUTO, most, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(uint32_t *, &most), 0,
    "how far it can be held back");
SYSCTL_INT(_hw_thermal, OID_AUTO, trip, CTLFLAG_RW | CTLFLAG_LOCKED, &policy.trip, 0, "held back from, tenths of a degree");
SYSCTL_INT(_hw_thermal, OID_AUTO, clear, CTLFLAG_RW | CTLFLAG_LOCKED, &policy.clear, 0, "given back at, tenths of a degree");
SYSCTL_INT(_hw_thermal, OID_AUTO, critical, CTLFLAG_RW | CTLFLAG_LOCKED, &policy.critical, 0,
    "all the way at once, tenths of a degree");

SYSCTL_DECL(_kern_hakios);
static int
sysctl_low_power SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp, arg1, arg2)
	int value = (int)low_power, changed = 0;
	int error = sysctl_io_number(req, value, sizeof(value), &value, &changed);

	if (error != 0 || !changed) {
		return error;
	}
	if (value != 0 && value != 1) {
		return EINVAL;
	}
	low_power = (uint32_t)value;
	say("thermal: Low Power Mode %s: held back at least %u of %u\n", value ? "on" : "off", value && most ? most / 2 + 1 : 0, most);
	return 0;
}
SYSCTL_PROC(_kern_hakios, OID_AUTO, low_power, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, NULL, 0,
    sysctl_low_power, "I", "iPadOS's Low Power Mode");

/* ---- start and end ------------------------------------------------------------------------------- */

void
hakios_thermal_init(void)
{
	thread_t thread;
	int32_t value;
	struct th_policy base;

	PE_parse_boot_argn("thermal", &mode, sizeof(mode));
	if (mode == 0) {
		return;
	}
	this_board = hakios_board();
	if (this_board == NULL || this_board->thermal.tsens[0] == 0) {
		say("thermal: this board's file has no thermal { } (devices/NAME/board.dts): nothing read\n");
		mode = 0;
		return;
	}
	osm = this_board->cpufreq.osm[0] != 0;
	if (mode >= 2 && this_board->cpufreq.epss == 0 && !osm) {
		say("thermal: this board's SoC file has no cpufreq { }: looking only\n");
		mode = 1;
	}
	if (this_board->thermal.trip_tenths[0] != 0) {
		policy = (struct th_policy){ this_board->thermal.trip_tenths[0], this_board->thermal.trip_tenths[1],
			                     this_board->thermal.trip_tenths[2] };
	}
	base = policy;
	if (PE_parse_boot_argn("th_trip", &value, sizeof(value))) {
		policy.trip = value;
	}
	if (PE_parse_boot_argn("th_clear", &value, sizeof(value))) {
		policy.clear = value;
	}
	if (PE_parse_boot_argn("th_critical", &value, sizeof(value))) {
		policy.critical = value;
	}
	if (PE_parse_boot_argn("th_period_ms", &value, sizeof(value)) && value >= 100 && value <= 10000) {
		period_ms = (uint32_t)value;
	}
	if (policy.clear >= policy.trip || policy.trip >= policy.critical) {
		say("thermal: th_clear < th_trip < th_critical does not hold (%d, %d, %d): the defaults\n", policy.clear,
		    policy.trip, policy.critical);
		policy = base;
	}
	for (unsigned c = 0; c < TH_CONTROLLERS; c++) {
		tsens[c] = this_board->thermal.tsens[c] ? ml_io_map(this_board->thermal.tsens[c], 0x200) : 0;
	}
	most = 0;
	groups = hakios_board_cpu_groups();
	/* (looking only, the groups' registers are read and never written: what the hardware allows, in tell_look) */
	for (unsigned d = 0; d < groups && (this_board->cpufreq.epss != 0 || osm); d++) {
#ifdef HAKIOS_MMIO_TEST
		if (hakios_cpufreq_thermal_range != NULL)
#endif
		{
			governed[d] = hakios_cpufreq_thermal_range(d, &top_row[d], &floor_row[d]);
		}
		if (osm) {
			epss[d] = this_board->cpufreq.osm[d] ? ml_io_map(this_board->cpufreq.osm[d], 0x1400) : 0;
			if (epss[d] == 0 || !(rd(epss[d]) & 1)) {
				epss[d] = 0;
				continue;
			}
		} else {
			epss[d] = ml_io_map(this_board->cpufreq.epss + d * this_board->cpufreq.epss_domain_size, this_board->cpufreq.epss_domain_size);
		}
		if (governed[d]) {
			row_now[d] = top_row[d];
		} else if (osm) {
			read_osm_table(d);
		} else {
			read_table(d);
		}
		if (mode >= 2) {
			most = top_row[d] - floor_row[d] > most ? top_row[d] - floor_row[d] : most;
		}
	}
	{
		char tops[48], floors[48];

		say("thermal: %s: trip %d.%d C, clear %d.%d C, critical %d.%d C; the groups at rows %s, floors %s%s\n",
		    this_board->name, policy.trip / 10, policy.trip % 10, policy.clear / 10, policy.clear % 10,
		    policy.critical / 10, policy.critical % 10, rows_text(top_row, tops, sizeof(tops)),
		    rows_text(floor_row, floors, sizeof(floors)), mode >= 2 ? "" : " (thermal=1: looking only)");
	}
	if (kernel_thread_start(th_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "thermal");
		thread_deallocate(thread);
	}
}

/* At the run's end: the groups back where they were found. */
void
hakios_thermal_quiesce(void)
{
	if (mode < 2 || step == 0) {
		return;
	}
	for (unsigned d = 0; d < TH_DOMAINS; d++) {
		if (!governed[d] && epss[d] != 0 && row_now[d] != top_row[d]) {
			wr(epss[d] + perf_state(), hardware_row(d, top_row[d]));
			row_now[d] = top_row[d];
		}
	}
	{
		char rows[48];

		say("thermal: at the run's end: the groups back at rows %s\n", rows_text(top_row, rows, sizeof(rows)));
	}
}
