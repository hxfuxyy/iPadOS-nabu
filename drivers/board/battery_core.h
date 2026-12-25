/*
 * Battery percentage from what Qualcomm's UEFI charger drivers report (bsd/dev/board/battery.c):
 * arithmetic only, tested on the host (workbench/battery_driver_test.c).
 *
 * The firmware's state of charge is not always right: it can stay pinned at its start-up value
 * while the cell is at 4.27-4.41 V, and its voltage is under load. So charge is also judged from
 * voltage: open-circuit voltage is the reading plus the current times the cell's resistance, and a
 * lithium-ion OCV table gives the charge. The firmware's figure is used when the two agree, the
 * voltage's when not. The shown value moves toward it a little each look, never down while charging
 * and never up while discharging.
 *
 * Currents use the firmware's sign: positive while discharging (e.g. +200 to +557 mA at 4.27 V
 * during boot, -340 to -400 mA at 4.39-4.41 V on a computer port).
 */
#ifndef HAKIOS_BATTERY_CORE_H
#define HAKIOS_BATTERY_CORE_H

#include <stdint.h>

#define BAT_R_MOHM              80
#define BAT_AGREE_TENTHS        150
#define BAT_GAINING_MA          (-20)
#define BAT_STEP_TENTHS         2
#define BAT_FAR_TENTHS          100
#define BAT_FAR_STEP_TENTHS     20

/* a cell of 4.4 to 4.45 V (Xiaomi's), its open-circuit voltage against its charge in tenths of a percent */
static const struct {
	int mv, tenths;
} bat_ocv_table[] = {
	{ 3400, 0 }, { 3500, 20 }, { 3600, 50 }, { 3680, 100 }, { 3730, 150 }, { 3760, 200 }, { 3790, 300 },
	{ 3830, 400 }, { 3880, 500 }, { 3940, 600 }, { 4010, 700 }, { 4090, 800 }, { 4180, 900 }, { 4280, 950 },
	{ 4380, 1000 },
};

/* the open-circuit voltage of a cell that reads MV with DISCHARGE_MA flowing out of it */
static inline int
bat_ocv_mv(int mv, int discharge_ma)
{
	return mv + discharge_ma * BAT_R_MOHM / 1000;
}

/* the charge at an open-circuit voltage, tenths of a percent */
static inline int
bat_tenths_at(int ocv_mv)
{
	const unsigned n = sizeof(bat_ocv_table) / sizeof(bat_ocv_table[0]);

	if (ocv_mv <= bat_ocv_table[0].mv) {
		return 0;
	}
	for (unsigned i = 1; i < n; i++) {
		if (ocv_mv < bat_ocv_table[i].mv) {
			const int dm = bat_ocv_table[i].mv - bat_ocv_table[i - 1].mv, dt = bat_ocv_table[i].tenths - bat_ocv_table[i - 1].tenths;

			return bat_ocv_table[i - 1].tenths + (ocv_mv - bat_ocv_table[i - 1].mv) * dt / dm;
		}
	}
	return 1000;
}

/*
 * The charge, tenths of a percent: the firmware's GAUGE_PERCENT (taken as an estimate of its own when it is one)
 * when it agrees with the voltage's, else the voltage's. MV < 0: no voltage, and the firmware's figure as it is.
 */
static inline int
bat_estimate_tenths(int gauge_percent, int gauge_estimated, int mv, int discharge_ma)
{
	int from_voltage;

	if (mv < 0) {
		return gauge_percent * 10;
	}
	from_voltage = bat_tenths_at(bat_ocv_mv(mv, discharge_ma));
	if (gauge_estimated || gauge_percent < 0) {
		return from_voltage;
	}
	return gauge_percent * 10 - from_voltage <= BAT_AGREE_TENTHS && from_voltage - gauge_percent * 10 <= BAT_AGREE_TENTHS ?
	       gauge_percent * 10 : from_voltage;
}

/*
 * What is shown after a look: SHOWN (< 0: nothing yet) toward ESTIMATE -- up only while GAINING, down only while not,
 * a little at a time; but either way, faster, when it is more than BAT_FAR_TENTHS off (a first look under a load the
 * resistance did not account for is not to be shown for an hour)
 */
static inline int
bat_shown_tenths(int shown, int estimate, int gaining)
{
	int gap;

	if (shown < 0) {
		return estimate;
	}
	gap = estimate - shown;
	if (gap > BAT_FAR_TENTHS || -gap > BAT_FAR_TENTHS) {
		return shown + (gap > 0 ? BAT_FAR_STEP_TENTHS : -BAT_FAR_STEP_TENTHS);
	}
	if (gap > 0 && gaining) {
		return shown + (gap < BAT_STEP_TENTHS ? gap : BAT_STEP_TENTHS);
	}
	if (gap < 0 && !gaining) {
		return shown - (-gap < BAT_STEP_TENTHS ? -gap : BAT_STEP_TENTHS);
	}
	return shown;
}

/*
 * The same from the charge that went in and out. The estimate jumps between the gauge's figure and the voltage's, so
 * it only pulls when it is BAT_TRACK_BAND off, slowly, and never against the way the charge is going.
 */
#define BAT_TRACK_UNIT          1000000LL
#define BAT_TRACK_BAND          50
#define BAT_TRACK_SETTLE_MS     120000
#define BAT_TRACK_EMPTY_MV      3600
#define BAT_TRACK_FULL_MV       4360

struct bat_track {
	int64_t charge;                 /* tenths of a percent, times BAT_TRACK_UNIT */
	uint32_t plug_ms, age_ms;       /* since the charger came or went, since the first look */
	int started, settled, external;
};

struct bat_look {
	int gauge_percent, gauge_estimated, mv, discharge_ma, external, capacity_mah;
	uint32_t elapsed_ms;
};

static inline int
bat_track_tenths(struct bat_track *t, const struct bat_look *look)
{
	const int estimate = bat_estimate_tenths(look->gauge_percent, look->gauge_estimated, look->mv, look->discharge_ma);
	const int ocv = bat_ocv_mv(look->mv, look->discharge_ma);
	const uint32_t elapsed = look->elapsed_ms < 300000 ? look->elapsed_ms : 300000;
	/* right after the plug is pulled the current is still the charger's */
	const int64_t flow = !look->external && look->discharge_ma < 0 ? 0 : -(int64_t)look->discharge_ma;
	int64_t move, gap, fix = 0, most;

	if (!t->started || (!t->settled && !look->gauge_estimated && look->mv > 0)) {
		t->charge = estimate * BAT_TRACK_UNIT;
		t->settled = !look->gauge_estimated && look->mv > 0;
		t->external = look->external;
		t->started = 1;
		return estimate;
	}
	t->age_ms += t->age_ms < BAT_TRACK_SETTLE_MS ? elapsed : 0;
	t->settled |= t->age_ms >= BAT_TRACK_SETTLE_MS;
	t->plug_ms = t->external != look->external ? 0 : t->plug_ms < 60000 ? t->plug_ms + elapsed : t->plug_ms;
	t->external = look->external;

	move = flow * elapsed * 2500 / (9 * look->capacity_mah);
	gap = estimate * BAT_TRACK_UNIT - (t->charge + move);
	if (look->mv > 0 && t->plug_ms >= 60000 && look->discharge_ma < 1500 && look->discharge_ma > -1500) {
		most = elapsed * (gap > 3 * BAT_TRACK_BAND * BAT_TRACK_UNIT || -gap > 3 * BAT_TRACK_BAND * BAT_TRACK_UNIT ? 200LL : 50LL);
		if (!look->external && ocv <= BAT_TRACK_EMPTY_MV && gap < 0) {
			fix = -gap < 2 * BAT_TRACK_UNIT ? gap : -2 * BAT_TRACK_UNIT;
		} else if (look->external && ocv >= BAT_TRACK_FULL_MV && gap > 0) {
			fix = gap < 2 * BAT_TRACK_UNIT ? gap : 2 * BAT_TRACK_UNIT;
		} else if (gap > BAT_TRACK_BAND * BAT_TRACK_UNIT) {
			fix = (!look->external || move < 0) && most > -move / 2 ? -move / 2 : most;
		} else if (-gap > BAT_TRACK_BAND * BAT_TRACK_UNIT) {
			fix = !look->external ? -most : move <= 0 ? 0 : most > move / 2 ? -move / 2 : -most;
		}
	}
	t->charge += move + fix;
	if (t->charge < 0) {
		t->charge = 0;
	} else if (t->charge > 1000 * BAT_TRACK_UNIT) {
		t->charge = 1000 * BAT_TRACK_UNIT;
	}
	return (int)((t->charge + BAT_TRACK_UNIT / 2) / BAT_TRACK_UNIT);
}

#endif
