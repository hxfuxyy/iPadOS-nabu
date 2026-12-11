/* Part of the loader (included by loader.c, not compiled alone): the LCD's light, the KTZ8866 on two of the SoC's pins, switched off and on again while the system is off. */
/* ------------------------------------------------------------------------ */

#define HAKIOS_TIME_H
#define HAKIOS_TLMM_H

#define PANEL_LIGHT_TLMM     0x03000000ul
#define PANEL_LIGHT_ADDRESS  0x11u
#define PANEL_LIGHT_ID       0x01u
#define PANEL_LIGHT_BRT_LSB  0x04u
#define PANEL_LIGHT_BRT_MSB  0x05u
#define PANEL_LIGHT_EN       0x08u

static const uint32_t panel_light_pin[2] = { 0xd00000u, 0xd01000u };

#define GPIO_CFG(n)          (PANEL_LIGHT_TLMM + panel_light_pin[(n)])
#define GPIO_IO(n)           (GPIO_CFG(n) + 4)
#define CFG_PULL_UP          3u
#define CFG_OUTPUT           (1u << 9)
#define CFG_GPIO_MASK        0x3ffu

static inline uint32_t
sm8150_gpio_ownership(uint32_t cfg)
{
	return cfg & (1u << 11) ? 1u << 12 : 0;
}

static inline void
spin_us(uint32_t us)
{
	BS->stall(us);
}

static inline uint32_t
rd(uint64_t a)
{
	return *(volatile uint32_t *)(uintptr_t)a;
}

static inline void
wr(uint64_t a, uint32_t v)
{
	*(volatile uint32_t *)(uintptr_t)a = v;
}

#include "../../../../drivers/board/i2c_gpio.h"

static struct i2c_gpio panel_light_bus = { .sda = 0, .scl = 1 };
static uint8_t panel_light_saved[2];
static int panel_light_dark;

static bool
panel_light_register(uint8_t reg, uint8_t *value, bool write)
{
	bool ok;

	if (!i2c_gpio_take(&panel_light_bus)) return false;
	i2c_gpio_start(&panel_light_bus);
	ok = i2c_gpio_write(&panel_light_bus, PANEL_LIGHT_ADDRESS << 1) && i2c_gpio_write(&panel_light_bus, reg);
	if (ok && write) {
		ok = i2c_gpio_write(&panel_light_bus, *value);
	} else if (ok) {
		i2c_gpio_start(&panel_light_bus);
		ok = i2c_gpio_write(&panel_light_bus, PANEL_LIGHT_ADDRESS << 1 | 1);
		if (ok) *value = i2c_gpio_read(&panel_light_bus, false);
	}
	i2c_gpio_stop(&panel_light_bus);
	i2c_gpio_give_back(&panel_light_bus);
	return ok && !panel_light_bus.clock_timeout;
}

static void
panel_light(int on)
{
	if (on ? !panel_light_dark : panel_light_dark) return;
	if (!on) {
		uint8_t id = 0xff, en = 0, lsb = 0, msb = 0, zero = 0;
		if (!panel_light_register(PANEL_LIGHT_ID, &id, false) || id == 0xff ||
		    !panel_light_register(PANEL_LIGHT_EN, &en, false) || !(en & 0x40) || !(en & 0x3f) ||
		    !panel_light_register(PANEL_LIGHT_BRT_LSB, &lsb, false) || !panel_light_register(PANEL_LIGHT_BRT_MSB, &msb, false) ||
		    (msb == 0 && lsb == 0)) {
			print("panel light: no KTZ8866 lit at %x (id %x, BL_EN %x, brightness %x/%x); left on\n",
			    (uint64_t)PANEL_LIGHT_ADDRESS, (uint64_t)id, (uint64_t)en, (uint64_t)msb, (uint64_t)lsb);
			return;
		}
		panel_light_saved[0] = lsb;
		panel_light_saved[1] = msb;
		if (!panel_light_register(PANEL_LIGHT_BRT_LSB, &zero, true) || !panel_light_register(PANEL_LIGHT_BRT_MSB, &zero, true)) {
			print("panel light: writing the brightness failed\n");
		}
		panel_light_dark = 1;
		return;
	}
	uint8_t lsb = panel_light_saved[0], msb = panel_light_saved[1];
	if (!panel_light_register(PANEL_LIGHT_BRT_LSB, &lsb, true) || !panel_light_register(PANEL_LIGHT_BRT_MSB, &msb, true)) {
		print("panel light: restoring the brightness %x/%x failed\n", (uint64_t)msb, (uint64_t)lsb);
		return;
	}
	panel_light_dark = 0;
}
