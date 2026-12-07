/* Host tests for the nabu PM8150L flash LED v2 (qcom,qpnp-flash-led-v2) torch driver. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NABU_TORCH_HOST_TEST
#include "../drivers/board/camera_nabu.h"

struct write_entry {
	uint8_t reg;
	uint8_t val;
};

struct flash_model {
	uint8_t flash_reg[256];
	uint8_t alarm_reg[256];
	int battery_c;
	bool fail_read;
	bool fail_write;
	bool stuck_reg;
	uint8_t stuck_addr;
	unsigned forbidden_writes;
	struct write_entry log[64];
	unsigned log_count;
};

static bool
model_flash_read(void *ctx, uint8_t reg, uint8_t *value)
{
	struct flash_model *m = ctx;

	if (m->fail_read) {
		return false;
	}
	*value = m->flash_reg[reg];
	return true;
}

static bool
model_flash_write(void *ctx, uint8_t reg, uint8_t value)
{
	struct flash_model *m = ctx;

	if (!nabu_torch_reg_allowed(reg)) {
		m->forbidden_writes++;
	}
	if (m->fail_write) {
		return false;
	}
	if (m->log_count < sizeof(m->log) / sizeof(m->log[0])) {
		m->log[m->log_count++] = (struct write_entry){ reg, value };
	}
	if (!m->stuck_reg || reg != m->stuck_addr) {
		m->flash_reg[reg] = value;
	}
	if ((m->flash_reg[NABU_FLASH_MOD_CTRL] & NABU_FLASH_MOD_ENABLE) &&
	    (m->flash_reg[NABU_FLASH_EN_LED_CTRL] & NABU_FLASH_LED0_ENABLE)) {
		m->flash_reg[NABU_FLASH_INT_RT_STS] |= NABU_FLASH_RT_RAMP_UP;
	} else {
		m->flash_reg[NABU_FLASH_INT_RT_STS] &= (uint8_t)~NABU_FLASH_RT_RAMP_UP;
	}
	return true;
}

static bool
model_alarm_read(void *ctx, uint8_t reg, uint8_t *value)
{
	struct flash_model *m = ctx;

	*value = m->alarm_reg[reg];
	return true;
}

static int
model_battery_temp(void *ctx)
{
	struct flash_model *m = ctx;

	return m->battery_c;
}

static const struct nabu_torch_ops model_ops = {
	.flash_read = model_flash_read,
	.flash_write = model_flash_write,
	.alarm_read = model_alarm_read,
	.battery_temp_c = model_battery_temp,
};

static struct flash_model
make_model(void)
{
	struct flash_model m;

	memset(&m, 0, sizeof(m));
	m.flash_reg[NABU_FLASH_REVISION1] = 0x02;
	m.flash_reg[NABU_FLASH_PERPH_TYPE] = NABU_FLASH_PERPH_TYPE_EXPECTED;
	m.flash_reg[NABU_FLASH_PERPH_SUBTYPE] = 0x04;
	m.flash_reg[NABU_FLASH_STROBE_CTRL0] = NABU_FLASH_HW_SW_STROBE_SEL; /* starts as HW strobe */
	m.alarm_reg[NABU_ALARM_SUBTYPE] = 0x09; /* gen2 temp alarm */
	m.alarm_reg[NABU_ALARM_STATUS] = 0x00;
	m.battery_c = 30;
	return m;
}

static void
test_current_plan(void)
{
	struct nabu_torch_plan p;

	p = nabu_torch_compute_plan(0);
	assert(p.current_ma == 0 && p.target_code == 0);

	/* Low levels (<= 20 mA) must engage PM8150L_IRES_WA (5.0 mA/step, ires_idx = 3). */
	p = nabu_torch_compute_plan(1);
	assert(p.ires_idx == NABU_FLASH_IRES_5P0_MA);
	assert(p.target_code == 0 && p.current_ma == 5);

	p = nabu_torch_compute_plan(100); /* 15 mA -> 5 mA/step code 2 */
	assert(p.ires_idx == NABU_FLASH_IRES_5P0_MA);
	assert(p.target_code == 2 && p.current_ma == 15);

	p = nabu_torch_compute_plan(133); /* 20 mA -> 5 mA/step code 3 */
	assert(p.ires_idx == NABU_FLASH_IRES_5P0_MA);
	assert(p.target_code == 3 && p.current_ma == 20);

	/* Above 20 mA uses 12.5 mA/step (ires_idx = 0) and never exceeds 150 mA (code 11). */
	p = nabu_torch_compute_plan(500); /* 75 mA -> code 5 */
	assert(p.ires_idx == NABU_FLASH_IRES_12P5_MA);
	assert(p.target_code == 5 && p.current_ma == 75);

	p = nabu_torch_compute_plan(1000); /* 150 mA -> code 11 */
	assert(p.ires_idx == NABU_FLASH_IRES_12P5_MA);
	assert(p.target_code == 11 && p.current_ma == 150);

	p = nabu_torch_compute_plan(5000); /* clamped to 1000 -> 150 mA */
	assert(p.ires_idx == NABU_FLASH_IRES_12P5_MA);
	assert(p.target_code == 11 && p.current_ma == 150);
}

static void
test_probe_and_sequence(void)
{
	struct flash_model m = make_model();
	struct nabu_torch_core core;

	/* Wrong peripheral type must be rejected. */
	m.flash_reg[NABU_FLASH_PERPH_TYPE] = 0x10;
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(!nabu_torch_probe(&core));
	assert(!core.probed);

	/* Valid PM8150L flash v2 probe + enable + level change + disable sequence. */
	m = make_model();
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(core.probed && core.alarm_present && core.alarm_subtype == 0x09);

	assert(nabu_torch_step(&core, 1000, 100));
	assert(core.lit && core.applied_permille == 1000 && core.times_lit == 1);
	assert(m.forbidden_writes == 0);
	/* Verify exact PM8150L register state: SW strobe, 12.5 mA/step, code 11, timer disabled, mod+led0 on. */
	assert((m.flash_reg[NABU_FLASH_IRES] & 0x03) == NABU_FLASH_IRES_12P5_MA);
	assert((m.flash_reg[NABU_FLASH_STROBE_CTRL0] & NABU_FLASH_HW_SW_STROBE_SEL) == 0);
	assert((m.flash_reg[NABU_FLASH_TGR_CURRENT0] & 0x7f) == 11);
	assert(m.flash_reg[NABU_FLASH_SAFETY_TMR0] == NABU_FLASH_SAFETY_TMR_DISABLED);
	assert((m.flash_reg[NABU_FLASH_MOD_CTRL] & NABU_FLASH_MOD_ENABLE) != 0);
	assert((m.flash_reg[NABU_FLASH_EN_LED_CTRL] & NABU_FLASH_LED0_ENABLE) != 0);
	/* Verify enable order: EN_LED_CTRL is written last, immediately after MOD_CTRL. */
	assert(m.log_count >= 5);
	assert(m.log[m.log_count - 2].reg == NABU_FLASH_MOD_CTRL);
	assert(m.log[m.log_count - 1].reg == NABU_FLASH_EN_LED_CTRL);

	/* Dim to 10% (15 mA, PM8150L_IRES_WA) while lit without re-toggling MOD_CTRL/EN_LED_CTRL. */
	unsigned before_dim = m.log_count;
	assert(nabu_torch_step(&core, 100, 120));
	assert(core.lit && core.applied_permille == 100 && core.times_lit == 1);
	assert((m.flash_reg[NABU_FLASH_IRES] & 0x03) == NABU_FLASH_IRES_5P0_MA);
	assert((m.flash_reg[NABU_FLASH_TGR_CURRENT0] & 0x7f) == 2);
	for (unsigned i = before_dim; i < m.log_count; i++) {
		assert(m.log[i].reg != NABU_FLASH_MOD_CTRL && m.log[i].reg != NABU_FLASH_EN_LED_CTRL);
	}

	/* Turn off and verify reverse order: EN_LED_CTRL -> MOD_CTRL -> TGR_CURRENT0 -> SAFETY_TMR0. */
	unsigned before_off = m.log_count;
	assert(nabu_torch_step(&core, 0, 140));
	assert(!core.lit && core.applied_permille == 0);
	assert(m.log_count >= before_off + 4);
	assert(m.log[before_off + 0].reg == NABU_FLASH_EN_LED_CTRL && m.log[before_off + 0].val == 0x00);
	assert(m.log[before_off + 1].reg == NABU_FLASH_MOD_CTRL && m.log[before_off + 1].val == 0x00);
	assert(m.log[before_off + 2].reg == NABU_FLASH_TGR_CURRENT0 && m.log[before_off + 2].val == 0x00);
	assert(m.log[before_off + 3].reg == NABU_FLASH_SAFETY_TMR0 && m.log[before_off + 3].val == NABU_FLASH_SAFETY_TMR_DISABLED);
}

static void
test_whitelist_and_readback(void)
{
	struct flash_model m = make_model();
	struct nabu_torch_core core;

	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));

	/* Disallowed register write is rejected without touching the PMIC. */
	assert(!nabu_torch_put(&core, 0x4e, 0x01, false));
	assert(core.broken && m.forbidden_writes == 0 && m.log_count == 0);

	/* Stuck register (readback mismatch) trips broken and stops further writes. */
	m = make_model();
	m.stuck_reg = true;
	m.stuck_addr = NABU_FLASH_TGR_CURRENT0;
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(!nabu_torch_step(&core, 500, 100));
	assert(core.broken && !core.lit);
	assert((m.flash_reg[NABU_FLASH_EN_LED_CTRL] & NABU_FLASH_LED0_ENABLE) == 0);
}

static void
test_safety_timeout(void)
{
	struct flash_model m = make_model();
	struct nabu_torch_core core;

	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	core.max_on_ms = 5000;

	assert(nabu_torch_step(&core, 800, 1000));
	assert(core.lit && core.applied_permille == 800);

	/* Still on before timeout. */
	assert(nabu_torch_step(&core, 800, 5999));
	assert(core.lit);

	/* Cuts off at timeout and stays off while wanted remains non-zero. */
	assert(nabu_torch_step(&core, 800, 6000));
	assert(!core.lit && core.applied_permille == 0 && core.waiting_for_off && core.times_cut == 1);
	assert(nabu_torch_step(&core, 800, 6100));
	assert(!core.lit && core.waiting_for_off);

	/* Re-arms only after wanted goes to 0, then lights again on non-zero. */
	assert(nabu_torch_step(&core, 0, 6200));
	assert(!core.lit && !core.waiting_for_off);
	assert(nabu_torch_step(&core, 500, 6300));
	assert(core.lit && core.applied_permille == 500 && core.times_lit == 2);
}

static void
test_fault_and_thermal_guards(void)
{
	struct flash_model m;
	struct nabu_torch_core core;

	/* Case 1: LED open/short fault in STATUS1 while lit. */
	m = make_model();
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(nabu_torch_step(&core, 600, 100));
	assert(core.lit);
	m.flash_reg[NABU_FLASH_STATUS1] = 0x01;
	assert(!nabu_torch_step(&core, 600, 200));
	assert(core.broken && !core.lit);
	assert((m.flash_reg[NABU_FLASH_EN_LED_CTRL] & NABU_FLASH_LED0_ENABLE) == 0);

	/* Case 2: VPH droop fault in STATUS2 bit 4 while lit. */
	m = make_model();
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(nabu_torch_step(&core, 600, 100));
	m.flash_reg[NABU_FLASH_STATUS2] = NABU_FLASH_STATUS2_VPH_DROOP;
	assert(!nabu_torch_step(&core, 600, 200));
	assert(core.broken && !core.lit);

	/* Case 3: PM8150L gen2 temp-alarm stage != 0 while lit. */
	m = make_model();
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(nabu_torch_step(&core, 600, 100));
	m.alarm_reg[NABU_ALARM_STATUS] = 0x10; /* gen2 stage 1 in [6:4] */
	assert(!nabu_torch_step(&core, 600, 200));
	assert(core.broken && !core.lit);

	/* Case 4: PM8150L gen1 temp-alarm stage != 0 before lighting. */
	m = make_model();
	m.alarm_reg[NABU_ALARM_SUBTYPE] = NABU_ALARM_SUBTYPE_GEN1;
	m.alarm_reg[NABU_ALARM_STATUS] = 0x01; /* gen1 stage 1 in [1:0] */
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(!nabu_torch_step(&core, 600, 100));
	assert(core.broken && !core.lit);

	/* Case 5: Battery >= 45 C cuts off immediately. */
	m = make_model();
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(nabu_torch_step(&core, 600, 100));
	m.battery_c = NABU_TORCH_HOT_BATTERY_C;
	assert(!nabu_torch_step(&core, 600, 200));
	assert(core.broken && !core.lit);

	/* Case 6: Force-off on shutdown works even if broken was already set. */
	m = make_model();
	nabu_torch_core_init(&core, &model_ops, &m, true);
	assert(nabu_torch_probe(&core));
	assert(nabu_torch_step(&core, 600, 100));
	core.broken = true;
	assert(nabu_torch_dark(&core, true));
	assert(!core.lit);
	assert((m.flash_reg[NABU_FLASH_EN_LED_CTRL] & NABU_FLASH_LED0_ENABLE) == 0);
	assert((m.flash_reg[NABU_FLASH_MOD_CTRL] & NABU_FLASH_MOD_ENABLE) == 0);
}

int
main(void)
{
	test_current_plan();
	test_probe_and_sequence();
	test_whitelist_and_readback();
	test_safety_timeout();
	test_fault_and_thermal_guards();
	printf("nabu PM8150L flash LED v2 torch tests passed\n");
	return 0;
}
