/*
 * Host test of drivers/board/battery.c. The loader publishes the charger state in a memory page the
 * kernel only reads; the model is that page: whole, mid-update, with impossible values, or missing.
 *
 * battery_driver_test SCENARIO: one scenario a process, the driver keeps its state in statics
 */
#include <time.h>
#include <unistd.h>

#include "fakekernel.h"

extern char log_text[];
extern bool fake_display_dark;

void hakios_sleep_note_current(int ma) { (void)ma; }
uint32_t hakios_display_sleep_generation(void) { return 0; }

/* ---- the loader's page -------------------------------------------------------------------------- */

#define PAGE            0x4000ul
#define CACHE_PA        0x9f6c0140ull
#define MAGIC           0x2154544142574452ull
#define VALID           (1u << 0)
#define PRESENT         (1u << 1)
#define CHARGER         (1u << 2)
#define VOLTAGE_VALID   (1u << 3)
#define CHARGING        (1u << 4)
#define ESTIMATED       (1u << 5)

struct cache {
	uint64_t magic;
	uint32_t version, size;
	volatile uint32_t sequence;
	uint32_t flags;
	int32_t soc_percent, voltage_mv, current_ma, temperature_c;
	uint32_t charger_action, polls, failures, reserved;
};

static _Alignas(16) uint8_t page[PAGE];
static struct cache *const cache = (struct cache *)(void *)(page + (CACHE_PA & (PAGE - 1)));
static unsigned mapped, mapped_elsewhere;

vm_offset_t
ml_io_map(vm_offset_t phys, vm_size_t size)
{
	if (phys == (CACHE_PA & ~(PAGE - 1)) && size == PAGE) {
		mapped++;
		return (vm_offset_t)page;
	}
	mapped_elsewhere++;
	fprintf(stderr, "MODEL: %#lx mapped, which is not the page of the loader's cache\n", (unsigned long)phys);
	return (vm_offset_t)page;
}

/* a whole update, as the loader makes it: the sequence odd while it is written */
static void
publish(uint32_t flags, int soc, int mv, int ma, int c)
{
	cache->sequence++;
	cache->flags = flags;
	cache->soc_percent = soc;
	cache->voltage_mv = mv;
	cache->current_ma = ma;
	cache->temperature_c = c;
	cache->charger_action = 7;
	cache->polls++;
	cache->sequence++;
}

/* what the kernel's power source would be handed (iokit/Kernel/BoardBattery.cpp) */
static unsigned reported, reported_size;
static unsigned char last_report[256];
void
HakiosBatteryReport(const void *state, unsigned size)
{
	reported++;
	reported_size = size;
	memcpy(last_report, state, size < sizeof(last_report) ? size : sizeof(last_report));
}

void hakios_tl(const char *format __unused, ...) {}

/*
 * The driver's copy of the cache, which a test can have the loader write into while it is made: half of it
 * copied, then a whole update made (the sequence even before and after it), then the rest. What is copied
 * is then half of one update and half of the next.
 */
static int race_soc = -1, race_mv;
static void *
copy_while_updated(void *to, const void *from, size_t size)
{
	memcpy(to, from, size / 2);
	if (race_soc >= 0) {
		publish(VALID | PRESENT | VOLTAGE_VALID, race_soc, race_mv, 0, 28);
		race_soc = -1;
	}
	return memcpy((uint8_t *)to + size / 2, (const uint8_t *)from + size / 2, size - size / 2), to;
}

/* the driver's includes are the kernel's: the fake kernel answers for them */
#pragma GCC diagnostic ignored "-Wformat"
#define KERNEL 1
#include "board/board.c"
#define memcpy copy_while_updated
#include "board/battery.c"
#undef memcpy
#undef printf

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)
#define WAIT_FOR(cond, ms) do { for (int waited = 0; !(cond) && waited < (ms); waited += 5) usleep(5000); } while (0)

static int s(const char *name) { return (int)get(name); }

static void
phone(const char *name)
{
	static char arguments[96];

	board = name;
	fake_delay_divisor = 100;
	snprintf(arguments, sizeof(arguments), "battery=1 battery_shared_pa=%#llx", CACHE_PA);
	boot_args = arguments;
	cache->magic = MAGIC;
	cache->version = 1;
	cache->size = sizeof(*cache);
}

/* ---- scenarios ---------------------------------------------------------------------------------- */

/* what the firmware says is what the sysctls say, and a change is followed */
static void
read_and_followed(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | CHARGER | VOLTAGE_VALID | CHARGING, 73, 4012, 850, 31);
	CHECK(hakios_battery_temperature() == -273, "the temperature is not known before the first look");
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 73 && s("battery_temperature_c") == 31 && s("battery_charger_action") == 7, 2000);
	CHECK(s("battery_soc") == 73 && s("battery_voltage_mv") == 4012 && s("battery_current_ma") == 850 &&
	    s("battery_temperature_c") == 31, "charge %d, %d mV, %d mA, %d C", s("battery_soc"), s("battery_voltage_mv"),
	    s("battery_current_ma"), s("battery_temperature_c"));
	CHECK(s("battery_present") == 1 && s("battery_charger_present") == 1 && s("battery_charging") == 1 &&
	    s("battery_soc_estimated") == 0 && s("battery_charger_action") == 7, "the flags, one a sysctl");
	CHECK(hakios_battery_temperature() == 31, "... and for the flashlight's guard: %d C", hakios_battery_temperature());
	CHECK(mapped == 1 && mapped_elsewhere == 0, "the cache's page is mapped once, and nothing else");
	CHECK(logged("battery: Qualcomm UEFI cache at pa") && logged("polling every 5 seconds"), "said where a run can be watched: %s", log_text);
	EVENTUALLY(logged("battery: SOC=73%, V=4012 mV, I=850 mA, T=31 C"), 2000, "the first reading too: %s", log_text);
	publish(VALID | PRESENT | VOLTAGE_VALID, 72, 3987, -410, 33);
	WAIT_FOR(s("battery_soc") == 72 && s("battery_current_ma") == -410 && s("battery_charging") == 0 && s("battery_charger_present") == 0, 2000);
	CHECK(s("battery_soc") == 72 && s("battery_current_ma") == -410 && s("battery_charging") == 0 &&
	    s("battery_charger_present") == 0, "the next look has the change: %d%%, %d mA", s("battery_soc"), s("battery_current_ma"));
	CHECK(s("battery_from_dsp") == 0, "from the firmware, not the audio DSP");
}

/* a charge the firmware could only estimate from the voltage, and one without a voltage */
static void
estimated_and_without_voltage(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | ESTIMATED, 40, 3700, 0, 25);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 40, 2000);
	CHECK(s("battery_soc_estimated") == 1, "an estimate is said to be one");
	CHECK(s("battery_voltage_mv") == -1, "a voltage the firmware does not vouch for is not passed on: %d", s("battery_voltage_mv"));
}

/* the loader in the middle of an update: what is half written is not taken */
static void
torn_update(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 55, 3800, -200, 28);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 55, 2000);
	cache->sequence++;
	cache->soc_percent = 99;
	cache->voltage_mv = 1;
	usleep(300 * 1000);
	CHECK(s("battery_soc") == 55 && s("battery_voltage_mv") == 3800, "the last whole values stand: %d%%, %d mV",
	    s("battery_soc"), s("battery_voltage_mv"));
	cache->voltage_mv = 4100;
	cache->sequence++;
	WAIT_FOR(s("battery_soc") == 99 && s("battery_voltage_mv") == 4100, 2000);
	CHECK(s("battery_soc") == 99 && s("battery_voltage_mv") == 4100, "and the whole update is taken once it is whole");
}

/* an update made from start to end while the driver copies the cache: what it copied is not taken, the next copy is */
static void
updated_while_copied(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 30, 3500, 0, 28);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 30, 2000);
	race_mv = 4200;
	race_soc = 90;
	WAIT_FOR(race_soc == -1, 2000);
	usleep(15 * 1000);
	CHECK(s("battery_soc") == 90 && s("battery_voltage_mv") == 4200, "the whole new update, not half of each: %d%%, %d mV",
	    s("battery_soc"), s("battery_voltage_mv"));
}

/* empty and full are values like any other */
static void
empty_and_full(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 0, 3300, 0, 20);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 0, 2000);
	CHECK(s("battery_soc") == 0, "0%% is taken: %d", s("battery_soc"));
	publish(VALID | PRESENT | VOLTAGE_VALID, 100, 4400, 0, 20);
	WAIT_FOR(s("battery_soc") == 100, 2000);
	CHECK(s("battery_soc") == 100, "100%% is taken: %d", s("battery_soc"));
}

/* values that cannot be are not passed on */
static void
impossible_values(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 61, 3900, 0, 27);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 61, 2000);
	publish(VALID | PRESENT | VOLTAGE_VALID, 150, 3900, 0, 27);
	usleep(250 * 1000);
	CHECK(s("battery_soc") == 61, "a charge of 150%% is not believed: %d", s("battery_soc"));
	publish(PRESENT | VOLTAGE_VALID, 20, 3500, 0, 27);
	usleep(250 * 1000);
	CHECK(s("battery_soc") == 61, "nor what the loader has not marked valid: %d", s("battery_soc"));
	publish(VALID | PRESENT | VOLTAGE_VALID, -1, 3500, 0, 27);
	usleep(250 * 1000);
	CHECK(s("battery_soc") == 61, "nor a charge below nothing: %d", s("battery_soc"));
}

/* a page that is not the loader's cache: nothing of it is used */
static void
not_a_cache(void)
{
	phone("phone-cmd");
	cache->magic = 0x1122334455667788ull;
	cache->soc_percent = 50;
	cache->flags = VALID;
	hakios_battery_init();
	usleep(250 * 1000);
	CHECK(s("battery_soc") == -1 && s("battery_temperature_c") == -273, "unknown stays unknown: %d%%, %d C", s("battery_soc"),
	    s("battery_temperature_c"));
	CHECK(logged("battery: bad xnuloader cache at") && !logged("polling every 5 seconds"), "said, and not watched: %s", log_text);
}

/* a page shorter than the layout this driver reads: the same */
static void
shorter_cache(void)
{
	phone("phone-cmd");
	cache->size = sizeof(*cache) - 4;
	publish(VALID, 50, 0, 0, 20);
	hakios_battery_init();
	usleep(250 * 1000);
	CHECK(s("battery_soc") == -1, "not read: %d", s("battery_soc"));
	CHECK(logged("battery: bad xnuloader cache at") && !logged("polling every 5 seconds"), "said, and not watched: %s", log_text);
}

/*
 * A page that was good when the driver started and is not any more (a loader that stopped, memory written
 * over): every look checks it again, and the last good values stand.
 */
static void
goes_bad_later(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 61, 3900, 0, 27);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 61, 2000);
	cache->magic ^= 1;
	publish(VALID | PRESENT | VOLTAGE_VALID, 11, 3400, 0, 27);
	usleep(250 * 1000);
	CHECK(s("battery_soc") == 61, "another magic: %d", s("battery_soc"));
	cache->magic ^= 1;
	cache->version = 9;
	publish(VALID | PRESENT | VOLTAGE_VALID, 12, 3400, 0, 27);
	usleep(250 * 1000);
	CHECK(s("battery_soc") == 61, "another version: %d", s("battery_soc"));
	cache->version = 1;
	cache->size = 8;
	publish(VALID | PRESENT | VOLTAGE_VALID, 13, 3400, 0, 27);
	usleep(250 * 1000);
	CHECK(s("battery_soc") == 61, "a size that leaves out what is read: %d", s("battery_soc"));
	cache->size = sizeof(*cache);
	publish(VALID | PRESENT | VOLTAGE_VALID, 14, 3400, 0, 27);
	WAIT_FOR(s("battery_soc") == 14 && s("battery_voltage_mv") == 3400, 2000);
	CHECK(s("battery_soc") == 14 && s("battery_voltage_mv") == 3400, "whole again, it is read again: %d", s("battery_soc"));
}

static void
another_version(void)
{
	phone("phone-cmd");
	cache->version = 2;
	publish(VALID, 50, 0, 0, 20);
	hakios_battery_init();
	usleep(250 * 1000);
	CHECK(s("battery_soc") == -1, "a cache of a layout this driver does not know is not read: %d", s("battery_soc"));
	CHECK(logged("battery: bad xnuloader cache at") && logged("version 2"), "and why is said: %s", log_text);
}

/* a loader that gave no address, a kernel that was not asked, a board without the feature: nothing mapped */
static void
no_address(void)
{
	phone("phone-cmd");
	boot_args = "battery=1";
	publish(VALID, 50, 0, 0, 20);
	hakios_battery_init();
	usleep(150 * 1000);
	CHECK(mapped == 0 && mapped_elsewhere == 0 && s("battery_soc") == -1, "nothing mapped, nothing known");
	CHECK(logged("battery: xnuloader did not provide battery_shared_pa"), "and why is said: %s", log_text);
}

/* battery=0 is not being asked; an address of 0 is no address */
static void
asked_for_none(void)
{
	static char arguments[96];

	phone("phone-cmd");
	snprintf(arguments, sizeof(arguments), "battery=0 battery_shared_pa=%#llx", CACHE_PA);
	boot_args = arguments;
	publish(VALID, 50, 0, 0, 20);
	hakios_battery_init();
	usleep(150 * 1000);
	CHECK(mapped == 0 && s("battery_soc") == -1 && !logged("battery:"), "battery=0: nothing mapped, nothing said");
}

static void
address_zero(void)
{
	phone("phone-cmd");
	boot_args = "battery=1 battery_shared_pa=0";
	hakios_battery_init();
	usleep(150 * 1000);
	CHECK(mapped == 0 && mapped_elsewhere == 0, "nothing mapped at 0");
	CHECK(logged("battery: xnuloader did not provide battery_shared_pa"), "said: %s", log_text);
}

static void
off_by_default(void)
{
	static char arguments[64];

	phone("phone-cmd");
	snprintf(arguments, sizeof(arguments), "battery_shared_pa=%#llx", CACHE_PA);
	boot_args = arguments;
	publish(VALID, 50, 0, 0, 20);
	hakios_battery_init();
	usleep(150 * 1000);
	CHECK(mapped == 0 && s("battery_soc") == -1, "without battery=1 the page is not even mapped");
	CHECK(!logged("battery:"), "and nothing is said: %s", log_text);
}

static void
board_without_it(void)
{
	phone("qemu-virt");
	publish(VALID, 50, 0, 0, 20);
	hakios_battery_init();
	usleep(150 * 1000);
	CHECK(mapped == 0 && mapped_elsewhere == 0 && s("battery_soc") == -1, "a board that does not list the feature maps nothing");
	CHECK(!logged("battery:"), "and says nothing: %s", log_text);
}

/* what the audio DSP's battery manager reports instead: kept for the sysctls, handed on to Darwin's power source */
static void
from_the_dsp(void)
{
	struct hakios_battery_state state = {
		.size = sizeof(state), .percent_hundredths = 8349, .voltage_uv = 4201000, .current_ua = -512000,
		.temperature_hundredths = 3149, .present = 1, .external = 1, .status = 1, .full_uah = 4100000,
		.design_uah = 4250000, .cycles = 212,
	};

	phone("phone-cmd");
	hakios_battery_report(&state);
	CHECK(s("battery_soc") == 83 && s("battery_voltage_mv") == 4201 && s("battery_current_ma") == -512 &&
	    s("battery_temperature_c") == 31, "rounded to what the sysctls carry: %d%%, %d mV, %d mA, %d C", s("battery_soc"),
	    s("battery_voltage_mv"), s("battery_current_ma"), s("battery_temperature_c"));
	CHECK(s("battery_charging") == 1 && s("battery_charger_present") == 1 && s("battery_from_dsp") == 1 && s("battery_present") == 1,
	    "its state");
	CHECK(s("battery_full_uah") == 4100000 && s("battery_design_uah") == 4250000 && s("battery_cycles") == 212,
	    "what the gauge has learnt");
	CHECK(reported == 1 && reported_size == sizeof(state), "handed on whole to the power source Darwin reads");
	state.percent_hundredths = 10160;
	state.full_uah = 0;
	hakios_battery_report(&state);
	CHECK(s("battery_soc") == 100 && s("battery_full_uah") == 4100000, "never above 100%%; a value not known yet keeps the last");
	state.design_uah = 0;
	state.cycles = 0;
	state.present = 0;
	state.external = 0;
	state.status = 2;
	state.percent_hundredths = -100;
	hakios_battery_report(&state);
	CHECK(s("battery_design_uah") == 4250000 && s("battery_cycles") == 212, "nor the design's charge, nor the cycles");
	CHECK(s("battery_present") == 0 && s("battery_charger_present") == 0 && s("battery_charging") == 0, "no battery, no charger: said");
	CHECK(s("battery_soc") == 0, "never under 0%%: %d", s("battery_soc"));
	state.percent_hundredths = 10000;
	hakios_battery_report(&state);
	CHECK(s("battery_soc") == 100, "100%% is 100%%: %d", s("battery_soc"));
}

/* ---- what Darwin is told, from the firmware's readings (hakios_battery_core.h) ----------------------- */

static const struct hakios_battery_state *told(void) { return (const struct hakios_battery_state *)(const void *)last_report; }

/* the arithmetic: the table, the resistance, the firmware's figure believed only when the voltage agrees */
static void
the_arithmetic(void)
{
	CHECK(bat_tenths_at(3880) == 500 && bat_tenths_at(3300) == 0 && bat_tenths_at(4500) == 1000, "the table's ends and a row");
	CHECK(bat_tenths_at(3910) == 550, "between two rows: %d", bat_tenths_at(3910));
	CHECK(bat_ocv_mv(4347, 557) == 4391 && bat_ocv_mv(4410, -397) == 4379, "redwood's two readings come to one cell: %d, %d",
	    bat_ocv_mv(4347, 557), bat_ocv_mv(4410, -397));
	CHECK(bat_estimate_tenths(73, 0, 4012, 850) == 730, "a figure the voltage agrees with is the firmware's");
	CHECK(bat_estimate_tenths(15, 0, 4405, -373) >= 990, "15%% at 4.4 V is not: %d", bat_estimate_tenths(15, 0, 4405, -373));
	CHECK(bat_estimate_tenths(40, 1, 3880, 0) == 500, "an estimate of the firmware's own gives way to this one's");
	CHECK(bat_estimate_tenths(40, 0, -1, 0) == 400, "no voltage: the firmware's figure as it is");
	CHECK(bat_shown_tenths(-1, 640, 0) == 640, "the first look is shown as it is");
	CHECK(bat_shown_tenths(640, 600, 0) == 638 && bat_shown_tenths(640, 600, 1) == 640, "down a little while it gives charge, not while it takes it");
	CHECK(bat_shown_tenths(640, 680, 1) == 642 && bat_shown_tenths(640, 680, 0) == 640, "up a little while it takes charge, not while it gives it");
	CHECK(bat_shown_tenths(150, 990, 0) == 170, "far off, toward it whichever way: %d", bat_shown_tenths(150, 990, 0));

	{
		/* 22 % on a 67 W charger, then a computer: what the tablet read on 2026-12-25 */
		struct bat_track t = { 0 };
		struct bat_look look = { .gauge_percent = 22, .mv = 3752, .discharge_ma = 92, .external = 1, .capacity_mah = 8720 };
		int now = bat_track_tenths(&t, &look), last = now, down = 0, jump = 0;

		CHECK(now == 220, "starts at the gauge's figure: %d", now);
		look.elapsed_ms = 5000;
		look.discharge_ma = -2414;
		look.mv = 3937;
		for (int k = 0; k < 60; k++) {
			look.gauge_estimated = k % 7 == 3;
			look.mv = k % 11 == 5 ? -1 : 3937;
			now = bat_track_tenths(&t, &look);
			down += now < last;
			last = now;
		}
		CHECK(down == 0 && now >= 241 && now <= 245, "five minutes of 2.4 A are 2.3 %%: %d, went down %d times", now, down);
		look.external = 0;
		look.gauge_estimated = 1;
		look.mv = 3758;
		look.discharge_ma = -2827;
		for (int k = 0; k < 6; k++) {
			now = bat_track_tenths(&t, &look);
			jump += now != last;
		}
		CHECK(jump == 0, "pulling the plug changes nothing: %d after %d", now, last);
		look.external = 1;
		look.discharge_ma = 431;
		for (int k = 0; k < 24; k++) now = bat_track_tenths(&t, &look);
		CHECK(last - now >= 0 && last - now <= 2, "nor does a computer: %d after %d", now, last);
	}
	{
		struct bat_track t = { 0 };
		struct bat_look look = { .gauge_percent = 40, .mv = 3830, .discharge_ma = 400, .capacity_mah = 8720 };
		int now = bat_track_tenths(&t, &look), last = now, up = 0;

		look.elapsed_ms = 5000;
		look.gauge_percent = 30;
		look.mv = 3760;
		for (int k = 0; k < 720; k++) {
			now = bat_track_tenths(&t, &look);
			up += now > last;
			last = now;
		}
		CHECK(up == 0 && now >= 300 && now <= 352, "an hour later it has come to the gauge's figure: %d", now);
		look.gauge_percent = 2;
		look.mv = 3480;
		for (int k = 0; k < 200; k++) now = bat_track_tenths(&t, &look);
		CHECK(now <= 25, "an empty cell is shown empty: %d", now);
		look.external = 1;
		look.gauge_percent = 100;
		look.mv = 4390;
		look.discharge_ma = -100;
		for (int k = 0; k < 600; k++) now = bat_track_tenths(&t, &look);
		CHECK(now == 1000, "a full one full: %d", now);
	}
}

/* redwood's day: the firmware said 15%% at 4.4 V on a computer's port, taking 373 mA */
static void
a_stale_figure_is_not_shown(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | CHARGER | VOLTAGE_VALID | CHARGING, 15, 4405, -373, 45);
	hakios_battery_init();
	WAIT_FOR(reported > 0, 2000);
	CHECK(reported > 0 && reported_size == sizeof(struct hakios_battery_state), "Darwin is told");
	CHECK(told()->percent_hundredths >= 9900, "nearly full, not 15%%: %d", told()->percent_hundredths);
	CHECK(told()->status == 1 && told()->external == 1 && told()->current_ua == 373000, "charging, 373 mA in, Darwin's way round: %d %d %d",
	    told()->status, told()->external, told()->current_ua);
	CHECK(told()->voltage_uv == 4405000 && told()->temperature_hundredths == 4500 && told()->present == 1, "the rest as read");
	CHECK(s("battery_soc") == 15 && s("battery_shown") >= 990, "the sysctls: the firmware's figure, and what is shown: %d, %d",
	    s("battery_soc"), s("battery_shown"));
}

/* on a computer's port, drawing more than it gives: on a charger, not charging */
static void
on_a_port_that_gives_too_little(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | CHARGER | VOLTAGE_VALID | CHARGING, 60, 3900, 450, 40);
	hakios_battery_init();
	WAIT_FOR(reported > 0, 2000);
	CHECK(told()->external == 1 && told()->status == 3 && told()->current_ua == -450000, "not charging: %d, %d mA",
	    told()->status, told()->current_ua / 1000);
	CHECK(told()->percent_hundredths == 6000, "the firmware's 60%%, which its voltage under load agrees with: %d", told()->percent_hundredths);
	publish(VALID | PRESENT | VOLTAGE_VALID, 60, 3880, 300, 40);
	WAIT_FOR(told()->external == 0, 2000);
	CHECK(told()->external == 0 && told()->status == 2, "off the charger: discharging (%d)", told()->status);
}

/* what is shown follows the firmware a little at a time: a drop of 4 points in one reading is not shown at once */
static void
shown_a_little_at_a_time(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 64, 3960, 200, 30);
	hakios_battery_init();
	WAIT_FOR(s("battery_shown") == 640, 2000);
	CHECK(s("battery_shown") == 640, "the first: %d", s("battery_shown"));
	publish(VALID | PRESENT | VOLTAGE_VALID, 60, 3950, 200, 30);
	WAIT_FOR(s("battery_shown") < 640, 2000);
	CHECK(s("battery_shown") >= 636 && s("battery_shown") <= 638, "two tenths a look: %d", s("battery_shown"));
	WAIT_FOR(s("battery_shown") == 600, 3000);
	CHECK(s("battery_shown") == 600, "and there in the end: %d", s("battery_shown"));
}

static void
design_capacity(void)
{
	phone("nabu");
	publish(VALID | PRESENT | VOLTAGE_VALID, 50, 3880, 0, 30);
	hakios_battery_init();
	WAIT_FOR(reported > 0, 2000);
	CHECK(told()->design_uah == 8720000 && told()->charge_uah == 4360000, "design %d, charge %d", told()->design_uah,
	    told()->charge_uah);
	CHECK(told()->full_uah == 0 && told()->cycles == 0, "nothing learnt is made up");
	CHECK(s("battery_design_uah") == 8720000, "the sysctl: %d", s("battery_design_uah"));
}

static void
dark_sleep_policy(void)
{
	phone("nabu");
	fake_display_dark = true;
	publish(VALID | PRESENT | VOLTAGE_VALID, 50, 3880, 0, 30);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 50, 1000);
	CHECK(battery_poll_interval_ms() == BATTERY_POLL_DARK_IDLE_MS, "dark idle: %u", battery_poll_interval_ms());

	battery_charger_present = 1;
	CHECK(battery_poll_interval_ms() == BATTERY_POLL_DARK_ACTIVE_MS, "dark charger: %u", battery_poll_interval_ms());
	battery_charger_present = 0;

	battery_soc_percent = 15;
	CHECK(battery_poll_interval_ms() == BATTERY_POLL_DARK_ACTIVE_MS, "dark low soc: %u", battery_poll_interval_ms());
	battery_soc_percent = 50;

	battery_temperature_c = 45;
	CHECK(battery_poll_interval_ms() == BATTERY_POLL_DARK_ACTIVE_MS, "dark warm: %u", battery_poll_interval_ms());
	battery_temperature_c = 30;

	publish(VALID | PRESENT | VOLTAGE_VALID, 48, 3860, 0, 30);
	usleep(150 * 1000);
	CHECK(s("battery_soc") == 50, "remains asleep in dark window: %d", s("battery_soc"));

	fake_display_dark = false;
	thread_wakeup(&hakios_display_wake_event);
	WAIT_FOR(s("battery_soc") == 48, 1000);
	CHECK(s("battery_soc") == 48, "display wake polls immediately: %d", s("battery_soc"));
	CHECK(battery_poll_interval_ms() == BATTERY_POLL_LIT_MS, "lit restores 5s: %u", battery_poll_interval_ms());
}

static void
dark_sleep_summary(void)
{
	phone("nabu");
	fake_display_dark = true;
	publish(VALID | PRESENT | VOLTAGE_VALID, 50, 3870, 60, 30);
	hakios_battery_init();
	WAIT_FOR(s("battery_soc") == 50, 1000);
	CHECK(battery_current_ma == 60, "a dark reading: %d", battery_current_ma);
	usleep(100 * 1000);
	CHECK(!logged("sleep_key: battery: dark"), "nothing said while dark");

	publish(VALID | PRESENT | VOLTAGE_VALID, 50, 3880, 900, 30);

	fake_display_dark = false;
	thread_wakeup(&hakios_display_wake_event);
	WAIT_FOR(logged("sleep_key: battery: dark"), 1000);
	CHECK(logged("readings, ma avg -60 range -60..-60, mv 3870 -> 3870, external 0"), "the dark summary: %s", log_text);

	struct hakios_sleep_battery snap;
	CHECK(hakios_battery_sleep_snapshot(&snap) && snap.valid, "sleep snapshot valid");
	CHECK(snap.charge_mah > 0 && snap.voltage_mv == 3880, "snap charge=%d mv=%d", snap.charge_mah, snap.voltage_mv);
}

static void
no_design_capacity(void)
{
	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 50, 3880, 0, 30);
	hakios_battery_init();
	WAIT_FOR(reported > 0, 2000);
	CHECK(told()->design_uah == 0 && told()->charge_uah == 0, "design %d, charge %d", told()->design_uah, told()->charge_uah);
}

/* once the audio DSP's battery manager speaks, the firmware's readings are not passed on */
static void
the_dsp_knows_better(void)
{
	struct hakios_battery_state state = {
		.size = sizeof(state), .percent_hundredths = 5100, .voltage_uv = 3900000, .current_ua = -100000,
		.temperature_hundredths = 3000, .present = 1, .external = 0, .status = 2,
	};

	phone("phone-cmd");
	publish(VALID | PRESENT | VOLTAGE_VALID, 64, 3960, 200, 30);
	hakios_battery_init();
	WAIT_FOR(reported > 0, 2000);
	hakios_battery_report(&state);
	reported = 0;
	publish(VALID | PRESENT | VOLTAGE_VALID, 20, 3700, 200, 30);
	usleep(250 * 1000);
	CHECK(reported == 0, "nothing more from the firmware: %u", reported);
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } scenarios[] = {
		{ "read_and_followed", read_and_followed }, { "estimated_and_without_voltage", estimated_and_without_voltage },
		{ "torn_update", torn_update }, { "updated_while_copied", updated_while_copied }, { "empty_and_full", empty_and_full }, { "impossible_values", impossible_values }, { "not_a_cache", not_a_cache }, { "shorter_cache", shorter_cache }, { "goes_bad_later", goes_bad_later },
		{ "another_version", another_version }, { "no_address", no_address }, { "off_by_default", off_by_default },
		{ "board_without_it", board_without_it }, { "from_the_dsp", from_the_dsp }, { "asked_for_none", asked_for_none },
		{ "the_arithmetic", the_arithmetic }, { "a_stale_figure_is_not_shown", a_stale_figure_is_not_shown },
		{ "on_a_port_that_gives_too_little", on_a_port_that_gives_too_little },
		{ "shown_a_little_at_a_time", shown_a_little_at_a_time }, { "the_dsp_knows_better", the_dsp_knows_better },
		{ "address_zero", address_zero }, { "design_capacity", design_capacity }, { "no_design_capacity", no_design_capacity },
		{ "dark_sleep_policy", dark_sleep_policy }, { "dark_sleep_summary", dark_sleep_summary },
	};

	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			if (freopen("/dev/null", "w", stdout) == NULL) {
				return 2;
			}
			scenarios[i].run();
			fprintf(stderr, "%-20s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
