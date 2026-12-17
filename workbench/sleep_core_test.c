#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "board/sleep_core.h"

typedef uintptr_t vm_offset_t;

static uint32_t fake_tcs[0x400 / 4];

static uint32_t
rd(vm_offset_t addr)
{
	return fake_tcs[addr / 4];
}

static void
wr(vm_offset_t addr, uint32_t val)
{
	fake_tcs[addr / 4] = val;
}

static void
sleep_us(uint32_t us)
{
	(void)us;
}

#define HAKIOS_TIME_H
#include "board/rpmh.h"

static void
test_psci_standby_selection(void)
{
	uint32_t state = 0;

	assert(hakios_psci_select_standby(0x3u, 0, &state));
	assert(state == 0x00000001u);
	assert((state & (1u << 30)) == 0);

	assert(hakios_psci_select_standby(0x3u, 1, &state));
	assert(state == 0x00000000u);
	assert(!hakios_psci_select_standby(0x3u, 2, &state));

	assert(hakios_psci_select_standby(0x0u, 0, &state));
	assert(state == 0x00000000u);
	assert(!hakios_psci_select_standby(0x0u, 1, &state));
	assert(!hakios_psci_select_standby(0x3u, 0, NULL));
}

static void
test_sleep_summary_and_reasons(void)
{
	struct hakios_sleep_stats st;
	struct hakios_sleep_summary out;

	memset(&st, 0, sizeof(st));
	assert(!hakios_sleep_state_exit(&st, 1000, 0, 0, 0, false, false, &out));

	hakios_sleep_state_enter(&st, 1000000000ULL, 10, 1, 5);
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_WIFI, 2000000000ULL);
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_POWER_KEY, 2500000000ULL);
	assert(hakios_sleep_state_exit(&st, 3000000000ULL, 110, 2, 15, true, true, &out));
	assert(out.seq == 1);
	assert(out.asleep_ms == 2000);
	assert(out.reason == HAKIOS_WAKE_POWER_KEY);
	assert(out.reason_count == 1);
	assert(out.psci_ok == 100 && out.psci_fail == 1 && out.wfi == 10);
	assert(out.ddr_floor && out.tcs_ok);
	assert(strcmp(hakios_wake_reason_name(out.reason), "power-key") == 0);

	hakios_sleep_state_enter(&st, 10000000000ULL, 110, 2, 15);
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_WIFI, 12000000000ULL);
	assert(hakios_sleep_state_exit(&st, 15000000000ULL, 210, 2, 20, true, true, &out));
	assert(out.seq == 2);
	assert(out.asleep_ms == 5000);
	assert(out.reason == HAKIOS_WAKE_WIFI);
	assert(out.reason_count == 1);
	assert(strcmp(hakios_wake_reason_name(out.reason), "wifi") == 0);

	hakios_sleep_state_enter(&st, 20000000000ULL, 210, 2, 20);
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_WIFI, 21000000000ULL);
	assert(hakios_sleep_state_exit(&st, 30000000000ULL, 310, 2, 25, false, true, &out));
	assert(out.seq == 3);
	assert(out.asleep_ms == 10000);
	assert(out.reason == HAKIOS_WAKE_UNKNOWN);
	assert(out.reason_count == 1);
	assert(strcmp(hakios_wake_reason_name(out.reason), "alarm/notif") == 0);

	hakios_sleep_state_enter(&st, 40000000000ULL, 310, 2, 25);
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_COVER, 41000000000ULL);
	assert(hakios_sleep_state_exit(&st, 41500000000ULL, 320, 2, 25, true, true, &out));
	assert(out.seq == 4 && out.reason == HAKIOS_WAKE_COVER && out.reason_count == 1);
	assert(out.total_wakes == 4);
	assert(!out.bat_valid);
	assert(strcmp(hakios_wake_reason_name(out.reason), "cover") == 0);

	char line[384];
	assert(hakios_sleep_format_summary(&out, line, sizeof(line)) > 0);
	assert(strstr(line, "wakes=4") != NULL);
	assert(strstr(line, "bat=n/a") != NULL);
}

static void
test_sleep_battery_drain_summary(void)
{
	struct hakios_sleep_stats st;
	struct hakios_sleep_summary out;
	struct hakios_sleep_battery start = {
		.valid = true, .soc_tenths = 940, .charge_mah = 8196,
		.voltage_mv = 4250, .current_ma = -80, .external = false,
	};
	struct hakios_sleep_battery end = {
		.valid = true, .soc_tenths = 915, .charge_mah = 7978,
		.voltage_mv = 4210, .current_ma = -25, .external = false,
	};
	char line[384];

	memset(&st, 0, sizeof(st));
	hakios_sleep_state_enter_bat(&st, 0ULL, 100, 0, 0, &start);
	for (unsigned i = 0; i < 60; i++) {
		hakios_sleep_state_sample(&st, -100);
		hakios_sleep_state_sample(&st, 36);
	}
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_WIFI, 3599000000000ULL);
	assert(hakios_sleep_state_exit_bat(&st, 3600000000000ULL, 10100, 0, 0, true, true,
	    &end, &out));
	assert(out.bat_valid);
	assert(out.soc_start_tenths == 940 && out.soc_end_tenths == 915);
	assert(out.charge_start_mah == 8196 && out.charge_end_mah == 7978);
	assert(out.mah_drop == 218);
	assert(out.avg_ma == -32 && out.avg_ma_samples == 120);
	assert(out.mv_start == 4250 && out.mv_end == 4210 && !out.external);
	assert(out.total_wakes == 1 && out.top_reason[0] == HAKIOS_WAKE_WIFI && out.top_count[0] == 1);
	assert(hakios_sleep_format_summary(&out, line, sizeof(line)) > 0);
	assert(strstr(line, "soc=94.0->91.5%") != NULL);
	assert(strstr(line, "mah=8196->7978(drop=218)") != NULL);
	assert(strstr(line, "avg=-32mA(120)") != NULL);
	assert(strstr(line, "mv=4250->4210 ext=0") != NULL);
	assert(strstr(line, "wakes=1 top=wifi:1") != NULL);

	hakios_sleep_state_sample(&st, 999);
	assert(st.current_samples == 120);
	hakios_sleep_state_enter_bat(&st, 4000000000000ULL, 10100, 0, 0, &start);
	hakios_sleep_state_note_wake(&st, HAKIOS_WAKE_POWER_KEY, 4001000000000ULL);
	assert(hakios_sleep_state_exit_bat(&st, 7600000000000ULL, 10200, 0, 0, true, true,
	    &end, &out));
	assert(out.avg_ma == -218 && out.avg_ma_samples == 0);
	assert(out.total_wakes == 2);
	assert(hakios_sleep_format_summary(&out, line, sizeof(line)) > 0);
	assert(strstr(line, "avg=-218mA(0)") != NULL);
	assert(strstr(line, "wakes=2 top=wifi:1,power-key:1") != NULL);
}

static void
test_rpmh_program_tcs(void)
{
	uint32_t addr[3] = { 0x50000, 0x5003c, 0x50008 };
	uint32_t data1[3] = { 0x40000000u, 0x40000000u, 0x40000000u };
	uint32_t data2[1] = { 0x60000008u };

	memset(fake_tcs, 0, sizeof(fake_tcs));
	assert(hakios_rpmh_program_tcs_with(0, RPMH_LAYOUT_V2, addr, data1, 3) == NULL);
	assert(fake_tcs[0x1c / 4] == 0x7u);
	assert(fake_tcs[(0x30 + 20 * 0 + 4) / 4] == 0x50000);
	assert(fake_tcs[(0x30 + 20 * 2 + 8) / 4] == 0x40000000u);

	assert(hakios_rpmh_program_tcs_with(0, RPMH_LAYOUT_V2, &addr[2], data2, 1) == NULL);
	assert(fake_tcs[0x1c / 4] == 0x7u);
	assert(fake_tcs[(0x30 + 20 * 2 + 8) / 4] == 0x60000008u);

	assert(hakios_rpmh_program_tcs_with(0, RPMH_LAYOUT_V2, addr, data1, 0) != NULL);
}

int
main(void)
{
	test_psci_standby_selection();
	test_sleep_summary_and_reasons();
	test_sleep_battery_drain_summary();
	test_rpmh_program_tcs();
	printf("sleep_core_test: ok\n");
	return 0;
}
