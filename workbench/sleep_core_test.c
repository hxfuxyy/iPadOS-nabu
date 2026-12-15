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
	assert(strcmp(hakios_wake_reason_name(out.reason), "cover") == 0);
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
	test_rpmh_program_tcs();
	printf("sleep_core_test: ok\n");
	return 0;
}
