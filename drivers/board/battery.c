/*
 * The battery, as the phone's resident UEFI reports it (feature battery-uefi).
 *
 * When the charger sits behind the audio DSP (qcom,battery-charger over PMIC GLINK), the resident
 * UEFI carries Qualcomm's charger drivers. xnuloader owns that firmware on core 0, polls it, and
 * publishes a read-only cache that XNU only reads. Charger limits and JEITA protection stay with
 * the firmware.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/sysctl.h>
#include <sys/systm.h>

#include "kernel.h"
#include "board.h"
#include "battery_core.h"
#include "display_power.h"
/* what is said goes to the loader's log as it is said, and to the kernel's (board/log.h) */
#include "log.h"
#define printf hakios_say

#define LOADER_BATTERY_MAGIC            0x2154544142574452ULL
#define LOADER_BATTERY_VERSION          1
#define LOADER_BATTERY_VALID            (1u << 0)
#define LOADER_BATTERY_PRESENT          (1u << 1)
#define LOADER_BATTERY_CHARGER_PRESENT  (1u << 2)
#define LOADER_BATTERY_VOLTAGE_VALID    (1u << 3)
#define LOADER_BATTERY_CHARGING         (1u << 4)
#define LOADER_BATTERY_SOC_ESTIMATED    (1u << 5)
#define LOADER_PAGE_SIZE                0x4000UL

struct loader_battery {
	uint64_t magic;
	uint32_t version, size;
	volatile uint32_t sequence;
	uint32_t flags;
	int32_t soc_percent, voltage_mv, current_ma, temperature_c;
	uint32_t charger_action, polls, failures, reserved;
};

static volatile struct loader_battery *shared_battery;
static int battery_soc_percent = -1, battery_voltage_mv = -1, battery_current_ma;
static int battery_temperature_c = -273, battery_present, battery_charger_present;
static int battery_charging, battery_soc_estimated, battery_charger_action = -1;
static int fastcharge_cp_active, fastcharge_vbus_mv, fastcharge_ibus_ma, fastcharge_ibat_ma;
static uint64_t battery_updates, battery_failures;
static uint64_t uefi_charge_sample, dsp_charge_sample, fastcharge_bus;

static uint64_t
battery_seconds(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_SEC;
}

static void
battery_publish_charge(uint64_t *slot, bool valid, int mv, int soc, int temp)
{
	uint64_t sample = 1;
	if (valid && mv > 0 && mv <= 5000 && soc >= 0 && soc <= 100 && temp >= 0 && temp <= 100) {
		sample = (battery_seconds() << 32) | ((uint64_t)mv << 16) | ((unsigned)soc << 8) | (unsigned)temp;
	}
	__atomic_store_n(slot, sample, __ATOMIC_RELEASE);
}

bool
hakios_battery_charge_sample(int *mv, int *soc, int *temp)
{
	uint64_t sample = __atomic_load_n(&dsp_charge_sample, __ATOMIC_ACQUIRE);
	if (!sample) {
		sample = __atomic_load_n(&uefi_charge_sample, __ATOMIC_ACQUIRE);
	}
	if (sample <= 1 || battery_seconds() - (sample >> 32) >= 20) {
		return false;
	}
	*mv = (sample >> 16) & 0xffffu;
	*soc = (sample >> 8) & 0xffu;
	*temp = sample & 0xffu;
	return true;
}

static void
battery_apply_fastcharge(struct hakios_battery_state *state)
{
	uint64_t bus = __atomic_load_n(&fastcharge_bus, __ATOMIC_ACQUIRE);
	if (state->external && bus) {
		state->usb_type = 8;
		state->usb_voltage_uv = (int)(bus >> 32) * 1000;
		state->usb_current_ua = (int)(uint32_t)bus * 1000;
	}
}

/* for others in the kernel (the flashlight's thermal guard): -273 while it is not known */
int
hakios_battery_temperature(void)
{
	return battery_temperature_c;
}

int
hakios_battery_voltage_mv(void)
{
	return battery_voltage_mv;
}

int
hakios_battery_soc(void)
{
	return battery_soc_percent;
}

bool
hakios_battery_present(void)
{
	return battery_present != 0;
}

void
hakios_battery_set_fastcharge(bool active, unsigned vbus_mv, unsigned ibus_ma, unsigned ibat_ma)
{
	__atomic_store_n(&fastcharge_bus, active ? ((uint64_t)vbus_mv << 32) | ibus_ma : 0, __ATOMIC_RELEASE);
	fastcharge_cp_active = active ? 1 : 0;
	fastcharge_vbus_mv = active ? (int)vbus_mv : 0;
	fastcharge_ibus_ma = active ? (int)ibus_ma : 0;
	fastcharge_ibat_ma = active ? (int)ibat_ma : 0;
}

SYSCTL_NODE(_kern, OID_AUTO, hakios, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "the values HakiOS' drivers keep");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_soc, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_percent, 0, "battery state of charge, 0..100 percent, or -1 if unknown");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_voltage_mv, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_voltage_mv, 0, "battery voltage in millivolts, or -1 if unknown");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_current_ma, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_current_ma, 0, "battery current reported by Qualcomm firmware, in milliamps");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_temperature_c, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_temperature_c, 0, "battery temperature reported by Qualcomm firmware, in Celsius");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_present, 0, "1 if Qualcomm firmware reports a battery");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charger_present, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_present, 0, "1 if Qualcomm firmware reports an attached charger");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charging, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charging, 0, "1 while an attached charger is charging a non-full battery");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_soc_estimated, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_soc_estimated, 0, "1 only when SOC had to be estimated from voltage");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_charger_action, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_charger_action, 0, "last Qualcomm charger action, for diagnostics");
SYSCTL_INT(_kern_hakios, OID_AUTO, fastcharge_active, CTLFLAG_RD | CTLFLAG_LOCKED,
    &fastcharge_cp_active, 0, "1 while BQ25970 charge pump is actively fast charging");
SYSCTL_INT(_kern_hakios, OID_AUTO, fastcharge_vbus_mv, CTLFLAG_RD | CTLFLAG_LOCKED,
    &fastcharge_vbus_mv, 0, "BQ25970 VBUS voltage in millivolts");
SYSCTL_INT(_kern_hakios, OID_AUTO, fastcharge_ibus_ma, CTLFLAG_RD | CTLFLAG_LOCKED,
    &fastcharge_ibus_ma, 0, "BQ25970 input bus current in milliamps");
SYSCTL_INT(_kern_hakios, OID_AUTO, fastcharge_ibat_ma, CTLFLAG_RD | CTLFLAG_LOCKED,
    &fastcharge_ibat_ma, 0, "BQ25970 battery charge current in milliamps");

/* what was loaded so far is loaded before what follows (the loader writes the cache on another core) */
static inline void
barrier(void)
{
#if defined(__arm64__) || defined(__aarch64__)
	__asm__ volatile ("dmb ishld" ::: "memory");
#else
	__asm__ volatile ("" ::: "memory");
#endif
}

static bool
battery_snapshot(struct loader_battery *out)
{
	uint32_t before, after;

	for (unsigned retry = 0; retry < 4; retry++) {
		before = shared_battery->sequence;
		if (before & 1) continue;
		barrier();
		memcpy(out, (const void *)(uintptr_t)shared_battery, sizeof(*out));
		barrier();
		after = shared_battery->sequence;
		if (before == after && !(after & 1)) return true;
	}
	return false;
}

static int battery_source_dsp;
static int battery_shown_tenths = -1;
static int battery_charge_uah = -1;
/*
 * Boot-arg battery_shown=N (a test): iOS is shown N percent whatever the cell says, the rest (voltage, current, the
 * charger, the temperature) as it is -- for iOS's own low-battery alert at 19, an alert to look at on purpose
 * (the Metal plug-in's binning once left one out of most frames while a finger moved on it). The log's battery lines say N
 * as well.
 */
static uint32_t battery_shown_override = ~0u;
static int battery_uefi_design_uah;

SYSCTL_INT(_kern_hakios, OID_AUTO, battery_shown, CTLFLAG_RD | CTLFLAG_LOCKED, &battery_shown_tenths, 0,
    "the charge iOS is shown, tenths of a percent: the firmware's when the voltage agrees, else the voltage's (-1 if none)");

extern void HakiosBatteryReport(const void *state, unsigned size);
extern void hakios_tl(const char *format, ...) __printflike(1, 2);

/*
 * The firmware's reading as iOS's power source wants it (iokit/Kernel/BoardBattery.cpp): charge as
 * judged by hakios_battery_core.h, current with the opposite sign (iOS: positive while charging),
 * and "charging" only while charge actually goes in (on a weak computer port the phone is on a
 * charger but not charging). Not used while the audio DSP's battery manager reports
 * (hakios_battery_report).
 */
static void
battery_tell_ios(const struct loader_battery *sample)
{
	const int mv = (sample->flags & LOADER_BATTERY_VOLTAGE_VALID) ? sample->voltage_mv : -1;
	const int external = (sample->flags & LOADER_BATTERY_CHARGER_PRESENT) != 0;
	const int gaining = external && sample->current_ma < BAT_GAINING_MA;
	struct hakios_battery_state state;

	if (battery_source_dsp) {
		return;
	}
	if (battery_uefi_design_uah > 0) {
		static struct bat_track track;
		static uint64_t last_look;
		uint64_t now = mach_absolute_time(), ns = 0;
		struct bat_look look = {
			.gauge_percent = sample->soc_percent,
			.gauge_estimated = (sample->flags & LOADER_BATTERY_SOC_ESTIMATED) != 0,
			.mv = mv,
			.discharge_ma = sample->current_ma,
			.external = external,
			.capacity_mah = battery_uefi_design_uah / 1000,
		};

		if (last_look != 0) {
			absolutetime_to_nanoseconds(now - last_look, &ns);
		}
		last_look = now;
		look.elapsed_ms = (uint32_t)(ns / NSEC_PER_MSEC);
		battery_shown_tenths = bat_track_tenths(&track, &look);
	} else {
		battery_shown_tenths = bat_shown_tenths(battery_shown_tenths,
		    bat_estimate_tenths(sample->soc_percent, (sample->flags & LOADER_BATTERY_SOC_ESTIMATED) != 0, mv, sample->current_ma), gaining);
	}
	if (battery_shown_override <= 100) {
		battery_shown_tenths = (int)battery_shown_override * 10;
	}
	memset(&state, 0, sizeof(state));
	state.size = sizeof(state);
	state.percent_hundredths = battery_shown_tenths * 10;
	state.voltage_uv = mv > 0 ? mv * 1000 : 0;
	state.current_ua = -sample->current_ma * 1000;
	state.temperature_hundredths = sample->temperature_c * 100;
	state.present = (sample->flags & LOADER_BATTERY_PRESENT) != 0;
	state.external = external;

	state.status = !external ? 2 : gaining ? 1 : battery_shown_tenths >= 1000 ? 4 : 3;
	battery_apply_fastcharge(&state);
	if (battery_uefi_design_uah > 0 && state.present) {
		state.design_uah = battery_uefi_design_uah;
		state.charge_uah = (int32_t)((int64_t)state.design_uah * battery_shown_tenths / 1000);
		__atomic_store_n(&battery_charge_uah, state.charge_uah, __ATOMIC_RELEASE);
	}
	HakiosBatteryReport(&state, sizeof(state));
	{
		static uint64_t last_tl_ns;
		static int last_tl_shown = -1;
		static bool last_tl_external;
		uint64_t now_ns;

		absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
		if (last_tl_shown < 0 || battery_shown_tenths != last_tl_shown || external != last_tl_external ||
		    now_ns - last_tl_ns >= 60ULL * NSEC_PER_SEC) {
			last_tl_ns = now_ns;
			last_tl_shown = battery_shown_tenths;
			last_tl_external = external;
			hakios_tl("tl: b at %llu shown %d mv %d ma %d c %d external %d\n", now_ns / 1000, battery_shown_tenths, mv,
			    -sample->current_ma, sample->temperature_c, external);
		}
	}
}

static void
battery_poll(void)
{
	struct loader_battery sample;

	if (!battery_snapshot(&sample) || sample.magic != LOADER_BATTERY_MAGIC ||
	    sample.version != LOADER_BATTERY_VERSION || sample.size < sizeof(sample) ||
	    !(sample.flags & LOADER_BATTERY_VALID) || sample.soc_percent < 0 || sample.soc_percent > 100) {
		battery_publish_charge(&uefi_charge_sample, false, 0, 0, 0);
		battery_failures++;
		return;
	}
	static uint32_t last_sequence;
	static bool seen;
	bool fresh = seen && last_sequence != sample.sequence;
	if (fresh) {
		unsigned required = LOADER_BATTERY_PRESENT | LOADER_BATTERY_VOLTAGE_VALID | LOADER_BATTERY_CHARGER_PRESENT;
		battery_publish_charge(&uefi_charge_sample, (sample.flags & required) == required,
		    sample.voltage_mv, sample.soc_percent, sample.temperature_c);
	}
	last_sequence = sample.sequence;
	seen = true;
	if (__atomic_load_n(&dsp_charge_sample, __ATOMIC_ACQUIRE)) {
		return;
	}
	battery_soc_percent = sample.soc_percent;
	battery_voltage_mv = (sample.flags & LOADER_BATTERY_VOLTAGE_VALID) ? sample.voltage_mv : -1;
	battery_current_ma = sample.current_ma;
	battery_temperature_c = sample.temperature_c;
	battery_present = (sample.flags & LOADER_BATTERY_PRESENT) != 0;
	battery_charger_present = (sample.flags & LOADER_BATTERY_CHARGER_PRESENT) != 0;
	battery_charging = (sample.flags & LOADER_BATTERY_CHARGING) != 0;
	battery_soc_estimated = (sample.flags & LOADER_BATTERY_SOC_ESTIMATED) != 0;
	battery_charger_action = (int)sample.charger_action;
	if (fresh && battery_present) {
		hakios_sleep_note_current(-sample.current_ma);
		__atomic_add_fetch(&battery_updates, 1, __ATOMIC_RELEASE);
	}
	battery_tell_ios(&sample);
}

/*
 * What the audio DSP's battery manager says (bsd/dev/board/adsp.c, with adsp=1 unless battmgr=0):
 * the values that Android shows, from where Android takes them. They are kept here for the sysctls
 * and passed on to the power source that Darwin reads (iokit/Kernel/BoardBattery.cpp).
 */
static int battery_full_uah, battery_design_uah, battery_cycles;

SYSCTL_INT(_kern_hakios, OID_AUTO, battery_full_uah, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_full_uah, 0, "the battery's full charge as the fuel gauge has learnt it, in uAh (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_design_uah, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_design_uah, 0, "the battery's charge as designed, in uAh (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_cycles, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_cycles, 0, "the battery's charge cycles (0 if unknown)");
SYSCTL_INT(_kern_hakios, OID_AUTO, battery_from_dsp, CTLFLAG_RD | CTLFLAG_LOCKED,
    &battery_source_dsp, 0, "1 when the values come from the audio DSP's battery manager");

void
hakios_battery_report(const struct hakios_battery_state *b)
{
	struct hakios_battery_state state = *b;
	int percent = (state.percent_hundredths + 50) / 100;

	battery_publish_charge(&dsp_charge_sample, state.present && state.external &&
	    state.percent_hundredths >= 0 && state.percent_hundredths <= 10000 &&
	    state.temperature_hundredths >= 0 && state.temperature_hundredths <= 4500,
	    state.voltage_uv / 1000, percent, (state.temperature_hundredths + 50) / 100);
	battery_apply_fastcharge(&state);
	battery_soc_percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
	battery_voltage_mv = state.voltage_uv / 1000;
	battery_current_ma = state.current_ua / 1000;
	battery_temperature_c = (state.temperature_hundredths + 50) / 100;
	battery_present = state.present != 0;
	battery_charger_present = state.external != 0;
	battery_charging = state.status == 1;
	battery_soc_estimated = 0;
	battery_charger_action = state.status;
	if (state.full_uah > 0) {
		battery_full_uah = state.full_uah;
	}
	if (state.design_uah > 0) {
		battery_design_uah = state.design_uah;
	}
	if (state.charge_uah > 0) {
		__atomic_store_n(&battery_charge_uah, state.charge_uah, __ATOMIC_RELEASE);
	} else if (battery_design_uah > 0 && state.percent_hundredths >= 0) {
		__atomic_store_n(&battery_charge_uah,
		    (int)((int64_t)battery_design_uah * state.percent_hundredths / 10000), __ATOMIC_RELEASE);
	}
	if (state.percent_hundredths >= 0 && state.percent_hundredths <= 10000) {
		battery_shown_tenths = (state.percent_hundredths + 5) / 10;
	}
	if (state.cycles > 0) {
		battery_cycles = state.cycles;
	}
	battery_source_dsp = 1;
	if (state.present) hakios_sleep_note_current(state.current_ua / 1000);
	__atomic_add_fetch(&battery_updates, 1, __ATOMIC_RELEASE);
	HakiosBatteryReport(&state, sizeof(state));
}

#define BATTERY_POLL_LIT_MS             5000
#define BATTERY_POLL_DARK_ACTIVE_MS     15000
#define BATTERY_POLL_DARK_IDLE_MS       30000

static uint32_t
battery_poll_interval_ms(void)
{
	if (!hakios_display_dark()) {
		return BATTERY_POLL_LIT_MS;
	}
	if (battery_charger_present || battery_charging ||
	    (battery_soc_percent >= 0 && battery_soc_percent <= 15) ||
	    battery_temperature_c >= 45) {
		return BATTERY_POLL_DARK_ACTIVE_MS;
	}
	return BATTERY_POLL_DARK_IDLE_MS;
}

bool
hakios_battery_sleep_snapshot(struct hakios_sleep_battery *out)
{
	int soc_tenths, charge_uah, mv, ma, ext;

	if (out == NULL) {
		return false;
	}
	if (!battery_present || (battery_soc_percent < 0 && battery_shown_tenths < 0 && battery_voltage_mv <= 0)) {
		out->valid = false;
		return false;
	}
	soc_tenths = battery_shown_tenths >= 0 ? battery_shown_tenths : battery_soc_percent * 10;
	charge_uah = __atomic_load_n(&battery_charge_uah, __ATOMIC_ACQUIRE);
	mv = battery_voltage_mv;
	ma = battery_source_dsp ? battery_current_ma : -battery_current_ma;
	ext = battery_charger_present != 0;

	out->valid = true;
	out->soc_tenths = soc_tenths;
	out->charge_mah = charge_uah >= 0 ? charge_uah / 1000 : -1;
	out->voltage_mv = mv;
	out->current_ma = ma;
	out->external = ext != 0;
	return true;
}

static uint32_t
battery_dark_note(bool dark, bool fresh)
{
	static bool was_dark;
	static uint64_t since, report_since;
	static uint32_t generation, drain_samples, external_samples;
	static int64_t drain_sum;
	static int64_t sum;
	static uint32_t samples;
	static int least, most, mv_first, mv_last;
	uint64_t now = mach_absolute_time(), ns;
	uint32_t report_wait_ms = 60000;

	uint32_t current_generation = hakios_display_sleep_generation();
	if (dark && (!was_dark || generation != current_generation)) {
		generation = current_generation;
		since = report_since = now;
		drain_sum = 0;
		drain_samples = external_samples = 0;
		sum = 0;
		samples = 0;
		mv_first = mv_last = battery_voltage_mv;
	}
	if (dark && fresh && battery_present) {
		int ma = battery_source_dsp ? battery_current_ma : -battery_current_ma;

		least = samples == 0 || ma < least ? ma : least;
		most = samples == 0 || ma > most ? ma : most;
		sum += ma;
		samples++;
		mv_last = battery_voltage_mv;
		if (battery_charger_present) {
			external_samples++;
		} else {
			drain_sum -= ma;
			drain_samples++;
		}
	}
	if (dark) {
		absolutetime_to_nanoseconds(now - report_since, &ns);
		if (ns >= 60ULL * NSEC_PER_SEC) {
			if (drain_samples != 0) {
				printf("battery: dark drain %llu s avg=%lld mA (positive=discharge), samples=%u external=%u\n",
				    ns / NSEC_PER_SEC, (long long)(drain_sum / drain_samples), drain_samples, external_samples);
			} else {
				printf("battery: dark drain %llu s avg=unavailable, samples=0 external=%u\n",
				    ns / NSEC_PER_SEC, external_samples);
			}
			report_since = now;
			drain_sum = 0;
			drain_samples = external_samples = 0;
		} else {
			report_wait_ms = (uint32_t)((60ULL * NSEC_PER_SEC - ns + NSEC_PER_MSEC - 1) / NSEC_PER_MSEC);
		}
	}
	if (!dark && was_dark) {
		absolutetime_to_nanoseconds(now - since, &ns);
		if (samples == 0) {
			printf("sleep_key: battery: dark %llu s, no reading\n", ns / NSEC_PER_SEC);
		} else {
			printf("sleep_key: battery: dark %llu s, %u readings, ma avg %lld range %d..%d, mv %d -> %d, external %d\n",
			    ns / NSEC_PER_SEC, samples, (long long)(sum / samples), least, most, mv_first, mv_last, battery_charger_present);
		}
	}
	was_dark = dark;
	return report_wait_ms;
}

static void
battery_thread(__unused void *parameter, __unused wait_result_t result)
{
	uint64_t previous = 0;
	for (unsigned tick = 0;; tick++) {

		battery_poll();
		uint64_t updates = __atomic_load_n(&battery_updates, __ATOMIC_ACQUIRE);
		uint32_t report_wait_ms = battery_dark_note(hakios_display_dark(), updates != previous);
		previous = updates;
		if (tick % 12 == 0) {
			printf("battery: SOC=%d%%%s, V=%d mV, I=%d mA, T=%d C, battery=%d charger=%d charging=%d "
			    "action=%d (%llu reads, %llu failed)\n", battery_soc_percent,
			    battery_soc_estimated ? " (voltage estimate)" : "", battery_voltage_mv,
			    battery_current_ma, battery_temperature_c, battery_present, battery_charger_present,
			    battery_charging, battery_charger_action, updates, battery_failures);
		}
		uint32_t poll_ms = battery_poll_interval_ms();
		hakios_display_sleep_ms(poll_ms < report_wait_ms ? poll_ms : report_wait_ms);
	}
}

void
hakios_battery_init(void)
{
	uint32_t enabled = 0;
	uint64_t shared_pa = 0;
	vm_offset_t page;
	thread_t thread;

	if (!hakios_board_has(HAKIOS_HAS_BATTERY_UEFI)) return;
	if (!PE_parse_boot_argn("battery", &enabled, sizeof(enabled)) || !enabled) return;
	PE_parse_boot_argn("battery_shown", &battery_shown_override, sizeof(battery_shown_override));
	/* battery_shared_pa=ADDRESS: the page the loader shares the charger's state in (the loader gives it) */
	if (!PE_parse_boot_argn("battery_shared_pa", &shared_pa, sizeof(shared_pa)) || shared_pa == 0) {
		printf("battery: xnuloader did not provide battery_shared_pa\n");
		return;
	}
	page = ml_io_map((vm_offset_t)(shared_pa & ~(LOADER_PAGE_SIZE - 1)), LOADER_PAGE_SIZE);
	shared_battery = (volatile struct loader_battery *)(page + (shared_pa & (LOADER_PAGE_SIZE - 1)));
	if (shared_battery->magic != LOADER_BATTERY_MAGIC || shared_battery->version != LOADER_BATTERY_VERSION ||
	    shared_battery->size < sizeof(struct loader_battery)) {
		printf("battery: bad xnuloader cache at %#llx (magic %#llx version %u size %u)\n", shared_pa,
		    shared_battery->magic, shared_battery->version, shared_battery->size);
		return;
	}
	if (strcmp(hakios_board()->name, "nabu") == 0) {
		battery_uefi_design_uah = battery_design_uah = 8720000;
	}
	printf("battery: Qualcomm UEFI cache at pa %#llx; polling every 5 seconds lit, 15/30 dark\n", shared_pa);
	if (kernel_thread_start(battery_thread, NULL, &thread) == KERN_SUCCESS) thread_deallocate(thread);
}
