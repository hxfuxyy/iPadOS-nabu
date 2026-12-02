#ifdef HAKIOS_THERMAL_HOST_TEST
#pragma GCC diagnostic ignored "-Wformat"
#define KERNEL 1
#include "fakekernel.h"

void hakios_tl(const char *format, ...) __printflike(1, 2);

#define main thermal_driver_main
#include "thermal_driver_test.c"
#undef main

void hakios_cpuload_start(void) {}
void hakios_ddr_init(bool enabled __unused) {}
void hakios_membench(void) {}

#undef EPSS_FREQ_TABLE
#undef EPSS_PERF_STATE
#undef EPSS_TABLE_ROWS
#undef XO_KHZ
#undef ALTERNATE_KHZ
#define perf_state cpu_perf_state
#define read_table cpu_read_table
#include "board/cpufreq.c"
#undef read_table
#undef perf_state

int
main(void)
{
	uint32_t busy[32] = { 0 };
	extern bool fake_display_dark;

	osm_phone(500);
	fake_cores = 7;
	boot_args = "cpufreq=1 thermal=2 th_period_ms=100 park_small=0";
	gov_start();
	CHECK(gov_on && gov[0].base && gov[1].base && !gov[2].base, "thermal=2 boots the governor for fully owned domains");
	for (unsigned i = 0; i < GOV_DOWN_LOOKS; i++) {
		gov_look(busy);
	}
	CHECK(perf[0] == 0 && perf[1] == 0, "CPUs can idle before the thermal thread initializes");
	hakios_thermal_init();
	CHECK(get("most") == 5 && governed[0] && governed[1] && !governed[2], "thermal uses the governor's complete range even when already idle");

	for (unsigned i = 0; i < fake_cores; i++) {
		busy[i] = 100;
	}
	gov_look(busy);
	CHECK(perf[0] == 8 && perf[1] == 8, "cool load boosts both governed clusters");

	temperature(0, 14, 720);
	WAIT_FOR(get("step") >= 1 && perf[2] < 8, 1000);
	gov_look(busy);
	CHECK(perf[0] < 8 && perf[1] < 8, "crossing the trip lowers both ceilings under load");

	temperature(0, 14, 550);
	WAIT_FOR(get("step") == 0 && perf[2] == 8, 2000);
	gov_look(busy);
	CHECK(perf[0] == 8 && perf[1] == 8, "clearing the trip restores both ceilings");

	temperature(0, 14, 960);
	WAIT_FOR(get("step") == 5 && perf[2] == 4, 1000);
	CHECK(get("step") == 5 && perf[2] == 4, "critical applies the unmanaged floor");
	CHECK(perf[0] == 8 && perf[1] == 8, "thermal thread leaves both governed CPU requests alone");
	gov_look(busy);
	CHECK(perf[0] == 3 && perf[1] == 4, "critical caps each cluster immediately, using compact OSM rows");
	for (unsigned i = 0; i < GOV_DOWN_LOOKS; i++) {
		gov_look((uint32_t[32]){ 0 });
	}
	CHECK(perf[0] == 0 && perf[1] == 0, "governed clusters can idle below a hot ceiling");

	temperature(0, 14, 660);
	WAIT_FOR((int32_t)get("hottest") == 660, 1000);
	usleep(200000);
	gov_look(busy);
	CHECK(get("step") == 5 && perf[0] == 3 && perf[1] == 4, "hysteresis holds the ceilings");
	fake_display_dark = true;
	gov_look(busy);
	CHECK(perf[0] == 0 && perf[1] == 0, "display sleep still requests the lowest OPP");
	fake_display_dark = false;
	gov_look(busy);
	CHECK(perf[0] == 3 && perf[1] == 4, "wake observes the ceilings");

	temperature(0, 14, 550);
	WAIT_FOR(get("step") == 0 && perf[2] == 8, 2000);
	gov_look(busy);
	CHECK(perf[0] == 8 && perf[1] == 8 && perf[2] == 8, "cooling restores headroom");

	temperature(0, 14, 960);
	WAIT_FOR(get("step") == 5 && perf[2] == 4, 1000);
	gov_look(busy);
	hakios_thermal_quiesce();
	CHECK(perf[0] == 3 && perf[1] == 4 && perf[2] == 8, "thermal restore touches only unmanaged domains");
	hakios_cpufreq_quiesce();
	CHECK(perf[0] == 8 && perf[1] == 8 && foreign == 0, "governor restores its own top rows");
	if (!failures) {
		puts("governor + thermal OSM integration: ok");
	}
	return failures != 0;
}
#endif
