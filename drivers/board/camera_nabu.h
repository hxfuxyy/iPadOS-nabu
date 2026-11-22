/* SM8150/Xiaomi Pad 5 sensor bring-up, included by camera.c. */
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
static uint32_t nabu_camera_mode;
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
	spin_us(135); /* stock fixed regulator's enable-ramp-delay */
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

#include "camera_nabu_camss.h"

static bool
nabu_camera_down(void)
{
	bool ok = true;

	if (nabu_pins_saved) {
		gpio_set(hw->reset, false);
	}
	if (nabu_camera_mode == 2) {
		ok = nabu_capture_down();
	}
	if (nabu_pins_saved) {
		mclk_off();
	}
	/* Restore the enable bit first if it was clear, then restore the GPIO controls. */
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
	spin_us(10); /* GCC uses BRANCH_HALT_DELAY here (external NoC parent). */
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
	/* The VANA switches are fed by the shared PM8150L BOB. VDIG's input is stub S4A. */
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
	/* Sensor strap addresses from OmniVision/Linux module references, in 7-bit form. */
	static const uint8_t addresses[] = { 0x36, 0x10 };
	const uint8_t reg[] = { 0x30, 0x0a };

	/* Take the CCI pins in GPIO mode, as the other camera path does. */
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
			if (nabu_camera_mode == 2 && hw->csiphy == NABU_PHY_SELECT && !leaving) {
				nabu_capture(&bus, addresses[i]);
			}
			return;
		}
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
	say("camera: nabu probe done\n");
	thread_terminate(current_thread());
}

/* camera=1 probes both slots, camera=2 also captures from the front sensor. */
static void
nabu_camera_init(void)
{
	thread_t thread;
	uint32_t enabled = 0;

	if (!PE_parse_boot_argn("camera", &enabled, sizeof(enabled)) || (enabled != 1 && enabled != 2)) {
		return;
	}
	if (!TLMM_PHYS || !GCC_PHYS || !RSC_PHYS || !RSC_TCS_BASE || !CMD_DB_PHYS || !CMD_DB_SIZE ||
	    hakios_board()->rpmh.tcs_counts[0] < 2) {
		say("camera: nabu is missing TLMM, GCC or RPMh resources\n");
		return;
	}
	nabu_camera = true;
	nabu_camera_mode = enabled;
	if (kernel_thread_start(nabu_camera_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		nabu_camera = false;
		say("camera: could not start nabu camera thread\n");
	}
}
