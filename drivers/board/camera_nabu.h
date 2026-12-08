/* SM8150/Xiaomi Pad 5 sensor and rear torch bring-up, included by camera.c. */

/*
 * PM8150L flash LED v2 (qcom,qpnp-flash-led-v2, SID 5 0xd300) and PM8150L temp-alarm
 * (qcom,spmi-temp-alarm, SID 4 0x2400). Stock nabu.dts wires camera-flash@0 to
 * qcom,torch_0 (id 0, 12.5 mA/step) and qcom,led_switch_0 (mask 0x01).
 */
#define NABU_FLASH_SPMI_ID              0x5d3u
#define NABU_ALARM_SPMI_ID              0x424u

#define NABU_FLASH_REVISION1            0x00u
#define NABU_FLASH_PERPH_TYPE           0x04u
#define NABU_FLASH_PERPH_TYPE_EXPECTED  0x18u
#define NABU_FLASH_PERPH_SUBTYPE        0x05u
#define NABU_FLASH_STATUS1              0x08u
#define NABU_FLASH_STATUS2              0x09u
#define NABU_FLASH_STATUS2_VPH_DROOP    0x10u
#define NABU_FLASH_INT_RT_STS           0x10u
#define NABU_FLASH_RT_FAULT             0x01u
#define NABU_FLASH_RT_RAMP_UP           0x10u

#define NABU_FLASH_SAFETY_TMR0          0x40u
#define NABU_FLASH_SAFETY_TMR_DISABLED  0x13u
#define NABU_FLASH_TGR_CURRENT0         0x43u
#define NABU_FLASH_CURRENT_MASK         0x7fu
#define NABU_FLASH_MOD_CTRL             0x46u
#define NABU_FLASH_MOD_ENABLE           0x80u
#define NABU_FLASH_IRES                 0x47u
#define NABU_FLASH_IRES_LED0_MASK       0x03u
#define NABU_FLASH_IRES_12P5_MA         0x00u
#define NABU_FLASH_IRES_5P0_MA          0x03u
#define NABU_FLASH_STROBE_CTRL0         0x49u
#define NABU_FLASH_HW_SW_STROBE_SEL     0x04u
#define NABU_FLASH_EN_LED_CTRL          0x4cu
#define NABU_FLASH_LED0_ENABLE          0x01u

#define NABU_ALARM_SUBTYPE              0x05u
#define NABU_ALARM_SUBTYPE_GEN1         0x08u
#define NABU_ALARM_STATUS               0x08u

#define NABU_TORCH_MAX_MA               150u
#define NABU_TORCH_MIN_MA               5u
#define NABU_TORCH_IRES_WA_MA           20u
#define NABU_TORCH_MAX_CODE_12P5        11u     /* (11 + 1) * 12.5 mA = 150 mA */
#define NABU_TORCH_MAX_CODE_5P0         3u      /* (3 + 1) * 5.0 mA = 20 mA */
#define NABU_TORCH_MAX_MS               30000u
#define NABU_TORCH_POLL_MS              100u
#define NABU_TORCH_HOT_BATTERY_C        45

struct nabu_torch_plan {
	uint32_t current_ma;
	uint8_t ires_idx;
	uint8_t target_code;
};

struct nabu_torch_ops {
	bool (*flash_read)(void *ctx, uint8_t reg, uint8_t *value);
	bool (*flash_write)(void *ctx, uint8_t reg, uint8_t value);
	bool (*alarm_read)(void *ctx, uint8_t reg, uint8_t *value);
	int (*battery_temp_c)(void *ctx);
};

struct nabu_torch_core {
	const struct nabu_torch_ops *ops;
	void *ctx;
	uint8_t perph_type;
	uint8_t perph_subtype;
	uint8_t revision;
	uint8_t alarm_subtype;
	bool alarm_present;
	bool probed;
	bool lit;
	bool broken;
	bool waiting_for_off;
	uint32_t applied_permille;
	uint64_t lit_since_ms;
	uint64_t last_poll_ms;
	uint32_t max_on_ms;
	uint32_t times_lit;
	uint32_t times_cut;
	const char *fault_reason;
};

static inline bool
nabu_torch_reg_allowed(uint8_t reg)
{
	return reg == NABU_FLASH_SAFETY_TMR0 || reg == NABU_FLASH_TGR_CURRENT0 ||
	       reg == NABU_FLASH_MOD_CTRL || reg == NABU_FLASH_IRES ||
	       reg == NABU_FLASH_STROBE_CTRL0 || reg == NABU_FLASH_EN_LED_CTRL;
}

static inline struct nabu_torch_plan
nabu_torch_compute_plan(uint32_t permille)
{
	struct nabu_torch_plan plan = { 0, NABU_FLASH_IRES_12P5_MA, 0 };
	uint32_t ma, code;

	if (permille == 0) {
		return plan;
	}
	if (permille > 1000u) {
		permille = 1000u;
	}
	ma = (NABU_TORCH_MAX_MA * permille + 500u) / 1000u;
	if (ma < NABU_TORCH_MIN_MA) {
		ma = NABU_TORCH_MIN_MA;
	}
	if (ma > NABU_TORCH_MAX_MA) {
		ma = NABU_TORCH_MAX_MA;
	}
	if (ma <= NABU_TORCH_IRES_WA_MA) {
		code = (ma * 1000u + 2500u) / 5000u - 1u;
		if (code > NABU_TORCH_MAX_CODE_5P0) {
			code = NABU_TORCH_MAX_CODE_5P0;
		}
		plan.ires_idx = NABU_FLASH_IRES_5P0_MA;
		plan.target_code = (uint8_t)code;
		plan.current_ma = (code + 1u) * 5u;
	} else {
		code = (ma * 1000u + 6250u) / 12500u - 1u;
		if (code > NABU_TORCH_MAX_CODE_12P5) {
			code = NABU_TORCH_MAX_CODE_12P5;
		}
		plan.ires_idx = NABU_FLASH_IRES_12P5_MA;
		plan.target_code = (uint8_t)code;
		plan.current_ma = ((code + 1u) * 125u + 5u) / 10u;
	}
	return plan;
}

static inline void
nabu_torch_core_init(struct nabu_torch_core *core, const struct nabu_torch_ops *ops, void *ctx, bool alarm_present)
{
	*core = (struct nabu_torch_core){
		.ops = ops,
		.ctx = ctx,
		.alarm_present = alarm_present,
		.max_on_ms = NABU_TORCH_MAX_MS,
	};
}

static inline bool
nabu_torch_put(struct nabu_torch_core *core, uint8_t reg, uint8_t value, bool force)
{
	uint8_t back = 0xffu;

	if (!nabu_torch_reg_allowed(reg)) {
		core->broken = true;
		core->fault_reason = "disallowed flash register";
		return false;
	}
	if ((core->broken && !force) || core->ops == NULL || core->ops->flash_write == NULL || core->ops->flash_read == NULL) {
		core->broken = true;
		core->fault_reason = "write not permitted";
		return false;
	}
	if (!core->ops->flash_write(core->ctx, reg, value) || !core->ops->flash_read(core->ctx, reg, &back)) {
		core->broken = true;
		core->fault_reason = "SPMI write/read failed";
		return false;
	}
	if (back != value) {
		core->broken = true;
		core->fault_reason = "register readback mismatch";
		return false;
	}
	return true;
}

static inline bool
nabu_torch_put_bits(struct nabu_torch_core *core, uint8_t reg, uint8_t mask, uint8_t value, bool force)
{
	uint8_t now = 0;

	if (!nabu_torch_reg_allowed(reg)) {
		core->broken = true;
		core->fault_reason = "disallowed flash register";
		return false;
	}
	if ((core->broken && !force) || core->ops == NULL || core->ops->flash_read == NULL) {
		core->broken = true;
		core->fault_reason = "read not permitted";
		return false;
	}
	if (!core->ops->flash_read(core->ctx, reg, &now)) {
		core->broken = true;
		core->fault_reason = "SPMI read failed";
		return false;
	}
	if ((now & mask) == (value & mask)) {
		return true;
	}
	return nabu_torch_put(core, reg, (uint8_t)((now & ~mask) | (value & mask)), force);
}

static inline uint8_t
nabu_torch_alarm_stage(uint8_t subtype, uint8_t status)
{
	return subtype == NABU_ALARM_SUBTYPE_GEN1 ? (uint8_t)(status & 0x03u) : (uint8_t)((status >> 4) & 0x07u);
}

static inline bool
nabu_torch_probe(struct nabu_torch_core *core)
{
	uint8_t alarm_status = 0;

	if (core->ops == NULL || core->ops->flash_read == NULL) {
		return false;
	}
	if (!core->ops->flash_read(core->ctx, NABU_FLASH_PERPH_TYPE, &core->perph_type) ||
	    !core->ops->flash_read(core->ctx, NABU_FLASH_PERPH_SUBTYPE, &core->perph_subtype) ||
	    !core->ops->flash_read(core->ctx, NABU_FLASH_REVISION1, &core->revision)) {
		core->fault_reason = "flash identification read failed";
		return false;
	}
	if (core->perph_type != NABU_FLASH_PERPH_TYPE_EXPECTED) {
		core->fault_reason = "unexpected PMIC peripheral type";
		return false;
	}
	if (core->alarm_present && core->ops->alarm_read != NULL) {
		if (!core->ops->alarm_read(core->ctx, NABU_ALARM_SUBTYPE, &core->alarm_subtype) ||
		    !core->ops->alarm_read(core->ctx, NABU_ALARM_STATUS, &alarm_status)) {
			core->alarm_present = false;
		}
	} else {
		core->alarm_present = false;
	}
	core->probed = true;
	return true;
}

static inline const char *
nabu_torch_check_fault(struct nabu_torch_core *core)
{
	uint8_t rt = 0, s1 = 0, s2 = 0, alarm_status = 0;

	if (!core->ops->flash_read(core->ctx, NABU_FLASH_INT_RT_STS, &rt) ||
	    !core->ops->flash_read(core->ctx, NABU_FLASH_STATUS1, &s1) ||
	    !core->ops->flash_read(core->ctx, NABU_FLASH_STATUS2, &s2)) {
		return "flash status read failed";
	}
	if (core->alarm_present && core->ops->alarm_read != NULL) {
		if (!core->ops->alarm_read(core->ctx, NABU_ALARM_STATUS, &alarm_status)) {
			return "temp-alarm status read failed";
		}
		if (nabu_torch_alarm_stage(core->alarm_subtype, alarm_status) != 0) {
			return "PM8150L over-temperature alarm active";
		}
	}
	if ((rt & NABU_FLASH_RT_FAULT) != 0) {
		return "flash fault interrupt active";
	}
	if (s1 != 0) {
		return "LED open/short fault";
	}
	if ((s2 & NABU_FLASH_STATUS2_VPH_DROOP) != 0) {
		return "VPH droop fault";
	}
	if (core->ops->battery_temp_c != NULL && core->ops->battery_temp_c(core->ctx) >= NABU_TORCH_HOT_BATTERY_C) {
		return "battery temperature limit exceeded";
	}
	return NULL;
}

static inline bool
nabu_torch_dark(struct nabu_torch_core *core, bool force)
{
	bool ok = nabu_torch_put_bits(core, NABU_FLASH_EN_LED_CTRL, NABU_FLASH_LED0_ENABLE, 0x00u, force) &&
	          nabu_torch_put_bits(core, NABU_FLASH_MOD_CTRL, NABU_FLASH_MOD_ENABLE, 0x00u, force) &&
	          nabu_torch_put_bits(core, NABU_FLASH_TGR_CURRENT0, NABU_FLASH_CURRENT_MASK, 0x00u, force) &&
	          nabu_torch_put(core, NABU_FLASH_SAFETY_TMR0, NABU_FLASH_SAFETY_TMR_DISABLED, force);

	if (ok) {
		core->lit = false;
		core->applied_permille = 0;
	}
	return ok;
}

static inline bool
nabu_torch_light(struct nabu_torch_core *core, uint32_t permille)
{
	struct nabu_torch_plan plan;
	const char *why;

	if (!core->probed || core->broken || permille == 0) {
		return false;
	}
	if (permille > 1000u) {
		permille = 1000u;
	}
	if (!core->lit && (why = nabu_torch_check_fault(core)) != NULL) {
		core->broken = true;
		core->fault_reason = why;
		return false;
	}
	plan = nabu_torch_compute_plan(permille);
	if (!nabu_torch_put_bits(core, NABU_FLASH_IRES, NABU_FLASH_IRES_LED0_MASK, plan.ires_idx, false) ||
	    !nabu_torch_put_bits(core, NABU_FLASH_STROBE_CTRL0, NABU_FLASH_HW_SW_STROBE_SEL, 0x00u, false) ||
	    !nabu_torch_put_bits(core, NABU_FLASH_TGR_CURRENT0, NABU_FLASH_CURRENT_MASK, plan.target_code, false) ||
	    !nabu_torch_put(core, NABU_FLASH_SAFETY_TMR0, NABU_FLASH_SAFETY_TMR_DISABLED, false)) {
		return false;
	}
	if (!core->lit) {
		if (!nabu_torch_put_bits(core, NABU_FLASH_MOD_CTRL, NABU_FLASH_MOD_ENABLE, NABU_FLASH_MOD_ENABLE, false) ||
		    !nabu_torch_put_bits(core, NABU_FLASH_EN_LED_CTRL, NABU_FLASH_LED0_ENABLE, NABU_FLASH_LED0_ENABLE, false)) {
			return false;
		}
	}
	core->lit = true;
	core->applied_permille = permille;
	return true;
}

static inline bool
nabu_torch_step(struct nabu_torch_core *core, uint32_t wanted_permille, uint64_t now_ms)
{
	uint32_t want = wanted_permille > 1000u ? 1000u : wanted_permille;
	const char *why;

	if (core->broken || !core->probed) {
		return false;
	}
	if (want == 0) {
		core->waiting_for_off = false;
	}
	if (core->waiting_for_off) {
		want = 0;
	}
	if (want != core->applied_permille) {
		bool was_lit = core->lit;

		if (want == 0) {
			if (!nabu_torch_dark(core, false)) {
				return false;
			}
		} else {
			if (!nabu_torch_light(core, want)) {
				return false;
			}
			if (!was_lit) {
				core->lit_since_ms = now_ms;
				core->last_poll_ms = now_ms;
				core->times_lit++;
			}
		}
	}
	if (core->lit && core->max_on_ms > 0 && now_ms - core->lit_since_ms >= core->max_on_ms) {
		core->times_cut++;
		core->waiting_for_off = true;
		return nabu_torch_dark(core, false);
	}
	if (core->lit && now_ms - core->last_poll_ms >= NABU_TORCH_POLL_MS) {
		core->last_poll_ms = now_ms;
		if ((why = nabu_torch_check_fault(core)) != NULL) {
			core->fault_reason = why;
			(void)nabu_torch_dark(core, true);
			core->broken = true;
			return false;
		}
	}
	return true;
}

#ifndef NABU_TORCH_HOST_TEST

#define NABU_CAMCC_PHYS         0x0ad00000
#define NABU_CAMCC_SIZE         0x10000
#define NABU_GCC_CAMERA_AHB     0xb008
#define NABU_GCC_CAMERA_XO      0xb044
#define PMIC_GPIO_LV            0x10
#define PMIC_GPIO_MV            0x11

/* Stock nabu.dts CCI0 camera slots 0 and 2. The DT's reg values are slot IDs. */
static const struct nabu_sensor {
	struct sensor_hw hw;
	unsigned vana_gpio;
	uint32_t chip_id;
} nabu_sensors[] = {
	{
		.hw = {
			.name = "rear (OV13B10)", .bus_name = "CCI 0 master 0",
			.sda = 17, .scl = 18, .reset = 28, .mclk_pin = 13, .mclk_drive = 6,
			.mclk_cmd = 0x5004, .mclk_cbcr = 0x501c, .csiphy = 0,
		},
		.vana_gpio = 11, .chip_id = 0x560d42,
	},
	{
		.hw = {
			.name = "front (OV8856)", .bus_name = "CCI 0 master 1",
			.sda = 19, .scl = 20, .reset = 30, .mclk_pin = 14, .mclk_drive = 4,
			.mclk_cmd = 0x5024, .mclk_cbcr = 0x503c, .csiphy = 1,
		},
		.vana_gpio = 31, .chip_id = 0x00885a,
	},
};

static const struct nabu_sensor *nabu_sensor;
static uint32_t nabu_vio_addr;
static bool nabu_vio_voted;
static uint8_t nabu_vdig_restore;
static uint32_t nabu_saved_ahb, nabu_saved_xo, nabu_saved_vana_cfg, nabu_saved_vana_io;
static bool nabu_gcc_on, nabu_pins_saved;

static void
nabu_gpio_output(unsigned pin, uint32_t original, bool high)
{
	gpio_set(pin, high);
	wr(GPIO_CFG(pin), (original & ~CFG_GPIO_MASK) | sm8150_gpio_ownership(original) | CFG_OUTPUT);
}

/* Both stock sensor nodes point to the same fixed VDIG regulator (PM8150L GPIO3). */
static bool
nabu_vdig_on(void)
{
	uint8_t type, subtype;
	uint8_t *found = pgpio_found_regs;
	const uint8_t set[] = { 0, 5, 1, 0x80, 0x80 };
	const uint8_t mask[] = { 7, 7, 3, 0x8f, 0x80 };

	if (pgpio_read(PGPIO_TYPE, &type) != NULL || type != 0x10 ||
	    pgpio_read(PGPIO_SUBTYPE, &subtype) != NULL || (subtype != PMIC_GPIO_LV && subtype != PMIC_GPIO_MV) ||
	    !pgpio_read_all(found)) {
		say("camera: PM8150L GPIO3 needs readable LV/MV GPIO registers\n");
		return false;
	}
	if (pgpio_active(found)) {
		return true;
	}
	if (pgpio_write == 0) {
		say("camera: PM8150L GPIO3 is not writable by APSS\n");
		return false;
	}
	for (unsigned i = 0; i < sizeof(set); i++) {
		uint8_t value = (found[i] & ~mask[i]) | set[i];

		if (value != found[i]) {
			nabu_vdig_restore |= 1u << i;
			if (!pgpio_put(pgpio_which[i], value, false)) {
				return false;
			}
		}
	}
	spin_us(135);
	return true;
}

static bool
nabu_vio(bool on)
{
	uint32_t enable = on;
	bool ok = false;

	if (!leaving) {
		hakios_rpmh_lock();
	}
	if (rd(rsc + RSC_TCS(CAMERA_TCS) + TCS_STATUS) != 0) {
		nabu_vio_voted |= on;
		ok = rpmh_write(1, &nabu_vio_addr, &enable);
	}
	if (!leaving) {
		hakios_rpmh_unlock();
	}
	say("camera: PM8150L L1 VIO (1.8 V) %s%s\n", on ? "enable" : "release", ok ? "" : " failed");
	return ok;
}

static bool nabu_publish_frame(vm_offset_t src, uint32_t frame_bytes, bool full, uint64_t frame_time);

#include "camera_nabu_camss.h"

static void
nabu_darwin_frame(struct hakios_camera_frame *f, unsigned sensor, bool full)
{
	const struct nabu_capture_mode *mode = full ? &nabu_full_mode : &nabu_capture_modes[sensor];

	f->width = mode->width;
	f->height = mode->height;
	f->stride = RAW10_STRIDE(mode->width);
	f->format = 1;
	f->bayer = mode->bayer;
	f->black = 64;
	f->line_ns = mode->line_ns;
	f->gain_unity = mode->gain_unity;
	f->gain_max = mode->gain_limit;
	f->frame_lines = f->frame_lines_min = f->frame_lines_max = mode->frame_lines;
	f->margin = mode->margin;
	f->sensor = sensor;
	f->darwin_back = NABU_REAR_PHY;
	f->darwin_front = NABU_FRONT_PHY;
	strlcpy(f->chip, mode->chip, sizeof(f->chip));
}

static bool
nabu_publish_frame(vm_offset_t src, uint32_t frame_bytes, bool full, uint64_t frame_time)
{
	int slot = -1;

	lck_mtx_lock(&darwin_lock);
	if (!nabu_session_active() || (full ? frame_bytes > nabu_full_slot_bytes : nabu_still_pending)) {
		lck_mtx_unlock(&darwin_lock);
		return false;
	}
	for (int i = 0; i < (full ? 1 : RING); i++) {
		if (place[i].state != PLACE_READING &&
		    !(place[i].state == PLACE_READY && place[i].full && place[i].sequence > darwin_given) &&
		    (slot < 0 || place[i].sequence < place[slot].sequence)) {
			slot = i;
		}
	}
	if (slot >= 0) {
		place[slot].state = PLACE_WRITING;
	}
	lck_mtx_unlock(&darwin_lock);
	if (slot < 0) {
		return false;
	}
	vm_offset_t dst = nabu_ring_slot((unsigned)slot);

	hakios_cache_invalidate(src, src + round_page(frame_bytes));
	memcpy((void *)dst, (const void *)src, frame_bytes);
	lck_mtx_lock(&darwin_lock);
	bool published = nabu_session_active() && (full || !nabu_still_pending);
	if (!published) {
		place[slot].state = PLACE_FREE;
	} else {
		place[slot].sensor = hw->csiphy;
		place[slot].full = full;
		place[slot].focus = nabu_focus_position;
		place[slot].exposure_lines = nabu_exposure[hw->csiphy].lines;
		place[slot].gain = nabu_exposure[hw->csiphy].gain;
		place[slot].time = frame_time;
		place[slot].sequence = ++darwin_frames_done;
		place[slot].state = PLACE_READY;
	}
	lck_mtx_unlock(&darwin_lock);
	wakeup(&darwin_frames_done);
	return published;
}

static bool
nabu_camera_down(void)
{
	bool ok = true;

	if (leaving && nabu_vaf_on) {
		nabu_vcm_power_off();
	}
	if (nabu_pins_saved) {
		gpio_set(hw->reset, false);
	}
	if (nabu_camera_mode >= 2) {
		ok = nabu_capture_down();
	}
	if (nabu_pins_saved) {
		mclk_off();
	}

	for (unsigned i = sizeof(pgpio_which); i-- != 0;) {
		uint8_t bit = 1u << i;

		if ((nabu_vdig_restore & bit) && pgpio_put(pgpio_which[i], pgpio_found_regs[i], true)) {
			nabu_vdig_restore &= ~bit;
		}
	}
	ok &= nabu_vdig_restore == 0;
	if (nabu_pins_saved) {
		unsigned vana = nabu_sensor->vana_gpio;

		wr(GPIO_IO(vana), nabu_saved_vana_io & IO_LATCH);
		wr(GPIO_CFG(vana), nabu_saved_vana_cfg);
		wr(GPIO_IO(hw->reset), found_reset_io & IO_LATCH);
		wr(GPIO_CFG(hw->reset), found_reset_cfg);
		nabu_pins_saved = false;
		pins_found = false;
	}
	if (nabu_vio_voted) {
		nabu_vio_voted = !nabu_vio(false);
		ok &= !nabu_vio_voted;
	}
	if (nabu_gcc_on) {
		gdsc_off();
		wr(gcc + NABU_GCC_CAMERA_XO, nabu_saved_xo);
		wr(gcc + NABU_GCC_CAMERA_AHB, nabu_saved_ahb);
		nabu_gcc_on = false;
	}
	return ok;
}

static bool
nabu_camera_power(const struct nabu_sensor *sensor)
{
	nabu_sensor = sensor;
	hw = &sensor->hw;

	nabu_saved_ahb = rd(gcc + NABU_GCC_CAMERA_AHB);
	nabu_saved_xo = rd(gcc + NABU_GCC_CAMERA_XO);
	nabu_gcc_on = true;
	wr(gcc + NABU_GCC_CAMERA_AHB, nabu_saved_ahb | 1);
	wr(gcc + NABU_GCC_CAMERA_XO, nabu_saved_xo | 1);
	spin_us(10);
	if (!(rd(gcc + NABU_GCC_CAMERA_AHB) & 1) || !(rd(gcc + NABU_GCC_CAMERA_XO) & 1)) {
		say("camera: GCC camera AHB or XO gate did not enable\n");
		return false;
	}
	if (!gdsc_on()) {
		return false;
	}

	find_pins();
	nabu_saved_vana_cfg = rd(GPIO_CFG(sensor->vana_gpio));
	nabu_saved_vana_io = rd(GPIO_IO(sensor->vana_gpio));
	nabu_pins_saved = true;
	nabu_gpio_output(hw->reset, found_reset_cfg, false);
	wait_ms(1);
	if (!nabu_vio(true)) {
		return false;
	}

	nabu_gpio_output(sensor->vana_gpio, nabu_saved_vana_cfg, true);
	wait_ms(1);
	say("camera: %s VANA enable GPIO%u asserted (shared BOB feed)\n", hw->name, sensor->vana_gpio);
	if (!nabu_vdig_on() || !mclk_on(19200)) {
		return false;
	}
	wait_ms(2);
	gpio_set(hw->reset, true);
	wait_ms(10);
	say("camera: %s powered, reset GPIO%u released, CSIPHY%u\n", hw->name, hw->reset, hw->csiphy);
	return true;
}

static void
nabu_camera_identify(const struct nabu_sensor *sensor)
{
	static const uint8_t addresses[] = { 0x36, 0x10 };
	const uint8_t reg[] = { 0x30, 0x0a };

	struct bus bus = { .name = hw->bus_name, .pins = { .sda = hw->sda, .scl = hw->scl, .claim_egpio = true } };

	for (unsigned i = 0; i < sizeof(addresses); i++) {
		uint8_t data[3];

		if (!i2c_transfer(&bus, addresses[i], reg, sizeof(reg), data, sizeof(data))) {
			say("camera: %s %s address %#x: no chip ID response\n", hw->name, bus.name, addresses[i]);
			continue;
		}
		uint32_t id = (uint32_t)data[0] << 16 | (uint32_t)data[1] << 8 | data[2];

		say("camera: %s %s address %#x chip ID %#08x (%s)\n", hw->name, bus.name, addresses[i], id,
		    id == sensor->chip_id ? "match" : "unexpected");
		if (id == sensor->chip_id) {
			if (!leaving && (nabu_camera_mode == 3 || (nabu_camera_mode == 4 && hw->csiphy == NABU_REAR_PHY) ||
			    (nabu_camera_mode == 2 && hw->csiphy == NABU_FRONT_PHY))) {
				nabu_capture(&bus, addresses[i]);
			}
			return;
		}
	}
}

static void
nabu_serve_darwin(void)
{
	unsigned sensor = NABU_FRONT_PHY;

	ring_place_bytes = round_page(NABU_REAR_FRAME_BYTES);
	nabu_full_slot_bytes = frames_bytes >= NABU_FULL_FRAME_BYTES ? round_page(NABU_FULL_FRAME_BYTES) : ring_place_bytes;
	for (;;) {
		ring_bytes = (RING - 1) * ring_place_bytes + nabu_full_slot_bytes;
		if (kmem_alloc(kernel_map, &ring, ring_bytes, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
		    VM_KERN_MEMORY_IOKIT) == KERN_SUCCESS) {
			break;
		}
		if (nabu_full_slot_bytes == ring_place_bytes) {
			give_up("no memory for Nabu camera frames");
			wakeup(&darwin_frames_done);
			return;
		}
		nabu_full_slot_bytes = ring_place_bytes;
	}
	say("camera: Nabu front and rear streams ready for /dev/hakios-camera\n");
	while (!leaving && !broken) {
		lck_mtx_lock(&darwin_lock);
		while (!leaving && !(darwin_open && darwin_wanted && nabu_camera_failures < 2)) {
			(void)msleep(DARWIN_OPEN_CHANNEL, &darwin_lock, PZERO, "nabu-camera-idle", NULL);
		}
		if (darwin_switch_to) {
			sensor = darwin_switch_to - 1;
			darwin_switch_to = 0;
			darwin_given = darwin_frames_done;
		}
		nabu_active_sensor = sensor;
		nabu_capture_session = __atomic_load_n(&nabu_camera_session, __ATOMIC_RELAXED);
		darwin_wanted = false;
		darwin_ask.pending = false;
		darwin_ask.focus_pending = false;
		nabu_still_pending = false;
		lck_mtx_unlock(&darwin_lock);
		if (leaving) {
			break;
		}
		uint64_t before = darwin_frames_done;
		if (nabu_camera_power(&nabu_sensors[sensor])) {
			nabu_camera_identify(&nabu_sensors[sensor]);
		}
		bool stopped = nabu_camera_down();
		lck_mtx_lock(&darwin_lock);
		darwin_streaming = false;
		if (__atomic_load_n(&nabu_camera_session, __ATOMIC_RELAXED) == nabu_capture_session &&
		    darwin_open && !darwin_switch_to) {
			nabu_camera_failures = darwin_frames_done == before ? nabu_camera_failures + 1 : 0;
			if (nabu_camera_failures >= 2) {
				darwin_wanted = false;
				say("camera: %s did not deliver a frame after two attempts; reopen to retry\n",
				    nabu_capture_modes[sensor].chip);
			}
		}
		lck_mtx_unlock(&darwin_lock);
		if (!stopped) {
			give_up("Nabu camera transport did not stop cleanly");
		}
		say("camera: Nabu %s stream stopped after %llu frames\n", nabu_capture_modes[sensor].chip, darwin_frames_done - before);
		wakeup(&darwin_frames_done);
	}
}

static void
nabu_camera_thread(__unused void *parameter, __unused wait_result_t result)
{
	uint32_t secs = 20;

	(void)PE_parse_boot_argn("cam_after", &secs, sizeof(secs));
	wait_ms((secs > 60 ? 60 : secs) * 1000);
	tlmm = ml_io_map(TLMM_PHYS, TLMM_SIZE);
	gcc = ml_io_map(GCC_PHYS, 0x30000);
	camcc = ml_io_map(NABU_CAMCC_PHYS, NABU_CAMCC_SIZE);
	rsc = ml_io_map(RSC_PHYS, 0x10000);
	if (tlmm && gcc && camcc && rsc && hakios_spmi_map(&arb)) {
		pgpio_find();
		uint32_t vio = rpmh_resource("ldoc1", NULL, 0, NULL);

		if (pgpio_found && vio != 0 && !(vio & 3)) {
			nabu_vio_addr = vio + VRM_ENABLE;
			if (nabu_camera_mode == 3) {
				nabu_serve_darwin();
				thread_terminate(current_thread());
				return;
			}
			for (unsigned i = 0; i < sizeof(nabu_sensors) / sizeof(nabu_sensors[0]) && !leaving; i++) {
				const struct nabu_sensor *sensor = &nabu_sensors[i];

				say("camera: probing %s on %s\n", sensor->hw.name, sensor->hw.bus_name);
				broken = false;
				if (nabu_camera_power(sensor)) {
					nabu_camera_identify(sensor);
				} else {
					say("camera: %s power-up failed\n", sensor->hw.name);
				}
				if (!nabu_camera_down()) {
					say("camera: cleanup failed, stopping sensor probes\n");
					break;
				}
				say("camera: %s probe power released\n", sensor->hw.name);
			}
		} else {
			say("camera: PM8150L VDIG GPIO or ldoc1 is missing\n");
		}
	} else {
		say("camera: could not map nabu camera power resources\n");
	}
	if (nabu_camera_mode == 3) {
		give_up("Nabu camera power resources unavailable");
		wakeup(&darwin_frames_done);
	}
	say("camera: nabu probe done\n");
	thread_terminate(current_thread());
}

extern int hakios_battery_temperature(void);

static struct hakios_spmi nabu_torch_arb;
static struct nabu_torch_core nabu_torch;
static uint16_t nabu_torch_flash_ch, nabu_torch_alarm_ch;
static vm_offset_t nabu_torch_flash_write;
static bool nabu_torch_flash_found, nabu_torch_flash_writable, nabu_torch_alarm_found;
static bool nabu_torch_dev_made;
static volatile uint32_t nabu_torch_wanted;
static volatile uint32_t nabu_torch_shown;
static LCK_MTX_DECLARE(nabu_torch_lock, &darwin_lck_grp);

static bool
nabu_torch_spmi_read_ch(uint16_t channel, uint8_t reg, uint8_t *value)
{
	const char *problem = "no channel";

	for (int tries = 0; tries < 3; tries++) {
		lock();
		problem = hakios_spmi_read(hakios_spmi_observer(&nabu_torch_arb, channel), reg, value, 1);
		unlock();
		if (problem == NULL || strcmp(problem, SPMI_SAYS_DROPPED) != 0) {
			break;
		}
	}
	return problem == NULL;
}

static bool
nabu_torch_op_flash_read(__unused void *ctx, uint8_t reg, uint8_t *value)
{
	return nabu_torch_flash_found && nabu_torch_spmi_read_ch(nabu_torch_flash_ch, reg, value);
}

static bool
nabu_torch_op_flash_write(__unused void *ctx, uint8_t reg, uint8_t value)
{
	const char *problem = "not writable";

	if (!nabu_torch_flash_found || !nabu_torch_flash_writable || nabu_torch_flash_write == 0) {
		return false;
	}
	if (SPMI_ID_OF(hakios_spmi_channel_map(&nabu_torch_arb, nabu_torch_flash_ch)) != NABU_FLASH_SPMI_ID) {
		return false;
	}
	for (int tries = 0; tries < 3; tries++) {
		lock();
		problem = hakios_spmi_write(nabu_torch_flash_write, reg, value);
		unlock();
		if (problem == NULL || strcmp(problem, SPMI_SAYS_DROPPED) != 0) {
			break;
		}
	}
	return problem == NULL;
}

static bool
nabu_torch_op_alarm_read(__unused void *ctx, uint8_t reg, uint8_t *value)
{
	return nabu_torch_alarm_found && nabu_torch_spmi_read_ch(nabu_torch_alarm_ch, reg, value);
}

static int
nabu_torch_op_battery_temp(__unused void *ctx)
{
	return hakios_battery_temperature();
}

static const struct nabu_torch_ops nabu_torch_spmi_ops = {
	.flash_read = nabu_torch_op_flash_read,
	.flash_write = nabu_torch_op_flash_write,
	.alarm_read = nabu_torch_op_alarm_read,
	.battery_temp_c = nabu_torch_op_battery_temp,
};

static uint64_t
nabu_torch_now_ms(void)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

static int
nabu_torch_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	return 0;
}

static int
nabu_torch_read(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint32_t value = nabu_torch_shown;

	return uiomove((caddr_t)&value, (int)MIN(sizeof(value), (size_t)uio_resid(uio)), uio);
}

static int
nabu_torch_write(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	uint32_t value;
	int error;

	while (uio_resid(uio) >= (user_ssize_t)sizeof(value)) {
		if ((error = uiomove((caddr_t)&value, sizeof(value), uio)) != 0) {
			return error;
		}
		lck_mtx_lock(&nabu_torch_lock);
		nabu_torch_wanted = value > 1000u ? 1000u : value;
		lck_mtx_unlock(&nabu_torch_lock);
		wakeup((void *)(uintptr_t)&nabu_torch_wanted);
	}
	return 0;
}

static const struct cdevsw nabu_torch_cdevsw = {
	.d_open = nabu_torch_open, .d_close = nabu_torch_open,
	.d_read = nabu_torch_read, .d_write = nabu_torch_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset,
	.d_select = eno_select, .d_mmap = eno_mmap, .d_strategy = eno_strat,
	.d_type = 0,
};

static void
nabu_torch_find_channels(void)
{
	for (uint32_t n = 0; n < nabu_torch_arb.channels; n++) {
		uint32_t map = hakios_spmi_channel_map(&nabu_torch_arb, n);
		uint32_t id = SPMI_ID_OF(map);
		uint32_t owner;

		if (map == 0) {
			continue;
		}
		owner = hakios_spmi_channel_owner(&nabu_torch_arb, n);
		if (id == NABU_FLASH_SPMI_ID && (!nabu_torch_flash_found || owner == nabu_torch_arb.system)) {
			nabu_torch_flash_found = true;
			nabu_torch_flash_ch = (uint16_t)n;
			nabu_torch_flash_writable = owner == nabu_torch_arb.system;
		} else if (id == NABU_ALARM_SPMI_ID && (!nabu_torch_alarm_found || owner == nabu_torch_arb.system)) {
			nabu_torch_alarm_found = true;
			nabu_torch_alarm_ch = (uint16_t)n;
		}
	}
}

static void
nabu_torch_thread(__unused void *parameter, __unused wait_result_t result)
{
	if (!hakios_spmi_map(&nabu_torch_arb)) {
		say("torch: SPMI arbiter unavailable (version %#x)\n", nabu_torch_arb.version);
		goto out;
	}
	nabu_torch_find_channels();
	if (!nabu_torch_flash_found) {
		say("torch: PM8150L flash peripheral 0x%03x not found in SPMI table\n", NABU_FLASH_SPMI_ID);
		goto out;
	}
	if (!nabu_torch_flash_writable) {
		say("torch: PM8150L flash channel %u is not writable by APSS\n", nabu_torch_flash_ch);
		goto out;
	}
	nabu_torch_flash_write = hakios_spmi_map_write(nabu_torch_flash_ch);
	if (nabu_torch_flash_write == 0) {
		say("torch: could not map SPMI write channel %u\n", nabu_torch_flash_ch);
		goto out;
	}
	nabu_torch_core_init(&nabu_torch, &nabu_torch_spmi_ops, NULL, nabu_torch_alarm_found);
	if (!nabu_torch_probe(&nabu_torch)) {
		say("torch: PM8150L flash probe failed (%s, type %#x subtype %#x rev %#x)\n",
		    nabu_torch.fault_reason ? nabu_torch.fault_reason : "unknown",
		    nabu_torch.perph_type, nabu_torch.perph_subtype, nabu_torch.revision);
		goto out;
	}
	say("torch: PM8150L flash v2 ready on channel %u (type %#x subtype %#x rev %#x, max %u mA, timeout %u s)\n",
	    nabu_torch_flash_ch, nabu_torch.perph_type, nabu_torch.perph_subtype, nabu_torch.revision,
	    NABU_TORCH_MAX_MA, NABU_TORCH_MAX_MS / 1000u);
	while (!leaving && !nabu_torch.broken) {
		uint32_t prev = nabu_torch.applied_permille;
		uint32_t want;

		lck_mtx_lock(&nabu_torch_lock);
		want = nabu_torch_wanted;
		lck_mtx_unlock(&nabu_torch_lock);
		if (!nabu_torch_step(&nabu_torch, want, nabu_torch_now_ms())) {
			say("torch: stopped due to %s\n", nabu_torch.fault_reason ? nabu_torch.fault_reason : "hardware fault");
			break;
		}
		nabu_torch_shown = nabu_torch.applied_permille;
		if (nabu_torch.applied_permille != prev) {
			say("torch: level %u/1000%s\n", nabu_torch.applied_permille,
			    nabu_torch.waiting_for_off ? " (safety timeout)" : "");
		}
		lck_mtx_lock(&nabu_torch_lock);
		if (!leaving && nabu_torch_wanted == want) {
			struct timespec ts = { 0, 20 * NSEC_PER_MSEC };
			(void)msleep((void *)(uintptr_t)&nabu_torch_wanted, &nabu_torch_lock, PZERO, "nabu-torch", &ts);
		}
		lck_mtx_unlock(&nabu_torch_lock);
	}
	if (nabu_torch.lit) {
		(void)nabu_torch_dark(&nabu_torch, true);
	}
	nabu_torch_shown = 0;
out:
	thread_terminate(current_thread());
}

static void
nabu_torch_init(void)
{
	thread_t thread;
	int major;

	if (hakios_board()->spmi.core == 0 || hakios_board()->spmi.channels == 0) {
		return;
	}
	major = cdevsw_add(-1, &nabu_torch_cdevsw);
	if (major < 0 || devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-torch") == NULL) {
		say("torch: /dev/hakios-torch cannot be created\n");
		return;
	}
	nabu_torch_dev_made = true;
	if (kernel_thread_start(nabu_torch_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		say("torch: could not start PM8150L torch thread\n");
	}
}

static void
nabu_torch_quiesce(void)
{
	uint8_t mod = 0xffu, en = 0xffu, cur = 0xffu;

	if (!nabu_torch_dev_made || nabu_torch_flash_write == 0) {
		return;
	}
	if (nabu_torch.lit) {
		(void)nabu_torch_dark(&nabu_torch, true);
	}
	nabu_torch_shown = 0;
	(void)nabu_torch_op_flash_read(NULL, NABU_FLASH_MOD_CTRL, &mod);
	(void)nabu_torch_op_flash_read(NULL, NABU_FLASH_EN_LED_CTRL, &en);
	(void)nabu_torch_op_flash_read(NULL, NABU_FLASH_TGR_CURRENT0, &cur);
	say("torch: quiesced (mod %#x en %#x cur %#x)\n", mod, en, cur);
}

/* camera=1 probes both slots, camera=2 captures a front sample, camera=3 serves both cameras, camera=4 captures a rear sample. */
static void
nabu_camera_init(void)
{
	thread_t thread;
	uint32_t enabled = 0, save_raw = 0;

	if (!PE_parse_boot_argn("camera", &enabled, sizeof(enabled)) || enabled < 1 || enabled > 4) {
		return;
	}
	if (!TLMM_PHYS || !GCC_PHYS || !RSC_PHYS || !RSC_TCS_BASE || !CMD_DB_PHYS || !CMD_DB_SIZE ||
	    hakios_board()->rpmh.tcs_counts[0] < 2) {
		say("camera: nabu is missing TLMM, GCC or RPMh resources\n");
		return;
	}
	nabu_camera = true;
	nabu_camera_mode = enabled;
	if (enabled == 3) {
		if (!nabu_dma_alloc(NABU_FULL_FRAME_BYTES) &&
		    !nabu_dma_alloc(2u * (uint32_t)round_page(NABU_REAR_FRAME_BYTES)) &&
		    !nabu_dma_alloc(NABU_REAR_FRAME_BYTES)) {
			nabu_camera = false;
			return;
		}
		camdev_make();
		if (!camdev_made) {
			kmem_free(kernel_map, frames, frames_bytes);
			frames = 0;
			nabu_camera = false;
			return;
		}
		say("camera: reserved %llu bytes of IFE0 DMA memory for both sensors\n",
		    (unsigned long long)frames_bytes);
		nabu_torch_init();
	}
	/* cam_save_raw=1 retains a completed RAW10 probe frame in RAM until loader handoff. */
	if ((enabled == 2 || enabled == 4) && PE_parse_boot_argn("cam_save_raw", &save_raw, sizeof(save_raw)) && save_raw == 1) {
		keep_bytes = round_page(CAM_HEADER_BYTES + (enabled == 4 ? NABU_REAR_FRAME_BYTES : NABU_FRAME_BYTES));
		if (kmem_alloc_contig(kernel_map, &keep, keep_bytes, PAGE_MASK, 0, 0,
		    KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
			keep = keep_bytes = 0;
			say("camera: no contiguous memory for camera RAW10 recording\n");
		}
	}
	if (kernel_thread_start(nabu_camera_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		if (keep != 0) {
			kmem_free(kernel_map, keep, keep_bytes);
			keep = keep_bytes = 0;
		}
		if (frames != 0) {
			kmem_free(kernel_map, frames, frames_bytes);
			frames = 0;
		}
		if (camdev_made) {
			give_up("could not start Nabu camera thread");
		}
		nabu_camera = false;
		say("camera: could not start nabu camera thread\n");
	}
}
#endif /* !NABU_TORCH_HOST_TEST */
