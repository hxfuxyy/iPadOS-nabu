#ifndef HAKIOS_CS35L41_H
#define HAKIOS_CS35L41_H

#include "cs35l41_otp.h"

enum {
	CS35_ID = 0x0000, CS35_REV = 0x0004, CS35_OTP_ID = 0x0010,
	CS35_TEST_KEY = 0x0040, CS35_OTP_MEM = 0x0400, CS35_OTP_DEVICE = 0x2850,
	CS35_PWR1 = 0x2014, CS35_PWR2 = 0x2018, CS35_PWR3 = 0x201c,
	CS35_PWR_ERRATA = 0x2084, CS35_PLL = 0x2c04, CS35_GLOBAL_CLK = 0x2c0c,
	CS35_FS_MON = 0x2d10, CS35_BST_PEAK = 0x3808, CS35_BST_COEFF = 0x3810,
	CS35_BST_SLOPE = 0x3814, CS35_TEMP_WARN = 0x4220,
	CS35_ASP_ENABLE = 0x4800, CS35_ASP_RATE = 0x4804, CS35_ASP_FORMAT = 0x4808,
	CS35_ASP_HIZ = 0x480c, CS35_ASP_RX_SLOT = 0x4820, CS35_ASP_RX_WIDTH = 0x4840,
	CS35_DAC_SRC = 0x4c00, CS35_VOLUME = 0x6000, CS35_GAIN = 0x6c04,
	CS35_IRQ1 = 0x10010, CS35_IRQ3 = 0x10018, CS35_IRQ4 = 0x1001c,
	CS35_IRQ_RAW3 = 0x10098,
	CS35_PDN_DONE = 1u << 23, CS35_PUP_DONE = 1u << 24,
	CS35_FAULTS = 0x800281c0u, CS35_OTP_DONE = 2, CS35_OTP_ERROR = 1u << 31,
	CS35_PLL_LOCK = 2, CS35_BCLK_12M288 = 0x33, CS35_NABU_ASP_RATE = 0x28, CS35_MUTE = 0x4cfu << 3,
	CS35_PCM_GAIN_MASK = 0x1fu << 5, CS35_PCM_GAIN_4P5DB = 4u << 5,
	CS35_SRC_ASPRX1 = 8, CS35_VOLUME_MASK = 0x7ffu << 3,
	/* 13.5 dB of default attenuation, with the same 12 dB minimum. */
	CS35_DEFAULT_BELOW = 108, CS35_MIN_BELOW = 96, CS35_MAX_BELOW = 816,
};

static const struct {
	uint8_t address, slot;
	const char *name;
} cs35l41_amps[] = {
	{ 0x40, 1, "BR" }, { 0x41, 0, "TR" }, { 0x42, 3, "BL" }, { 0x43, 2, "TL" },
};

struct cs35l41_reg {
	uint32_t address, value;
};

static bool
cs35l41_xfer(struct i2c_gpio *bus, uint8_t address, uint32_t reg, uint32_t *value, bool read)
{
	for (unsigned attempt = 0; attempt < 3; attempt++) {
		if (attempt > 0) {
			spin_us(50);
		}
		bus->clock_timeout = false;
		i2c_gpio_start(bus);
		bool ok = i2c_gpio_write(bus, address << 1);
		for (int shift = 24; ok && shift >= 0; shift -= 8) {
			ok = i2c_gpio_write(bus, (uint8_t)(reg >> shift));
		}
		if (ok && read) {
			i2c_gpio_start(bus);
			ok = i2c_gpio_write(bus, (address << 1) | 1);
		}
		uint32_t data = read ? 0 : *value;
		for (int shift = 24; ok && shift >= 0; shift -= 8) {
			if (read) {
				data = (data << 8) | i2c_gpio_read(bus, shift != 0);
			} else {
				ok = i2c_gpio_write(bus, (uint8_t)(data >> shift));
			}
		}
		i2c_gpio_stop(bus);
		if (ok && !bus->clock_timeout) {
			if (read) {
				*value = data;
			}
			return true;
		}
		if (!i2c_gpio_level(bus->sda) && i2c_gpio_level(bus->scl)) {
			for (unsigned clk = 0; clk < 9 && !i2c_gpio_level(bus->sda); clk++) {
				i2c_gpio_line(bus, I2C_GPIO_SCL, false);
				i2c_gpio_half_bit();
				i2c_gpio_line(bus, I2C_GPIO_SCL, true);
				i2c_gpio_half_bit();
			}
			i2c_gpio_stop(bus);
		}
	}
	return false;
}

static bool
cs35l41_write(struct i2c_gpio *bus, uint8_t address, uint32_t reg, uint32_t value)
{
	return cs35l41_xfer(bus, address, reg, &value, false);
}

static bool
cs35l41_read(struct i2c_gpio *bus, uint8_t address, uint32_t reg, uint32_t *value)
{
	return cs35l41_xfer(bus, address, reg, value, true);
}

static bool
cs35l41_update(struct i2c_gpio *bus, uint8_t address, uint32_t reg, uint32_t mask, uint32_t value)
{
	uint32_t old;
	return cs35l41_read(bus, address, reg, &old) &&
	    ((old & mask) == value || cs35l41_write(bus, address, reg, (old & ~mask) | value));
}

static bool
cs35l41_write_regs(struct i2c_gpio *bus, uint8_t address, const struct cs35l41_reg *regs, unsigned count)
{
	for (unsigned i = 0; i < count; i++) {
		if (!cs35l41_write(bus, address, regs[i].address, regs[i].value)) {
			return false;
		}
	}
	return true;
}

static bool
cs35l41_keys(struct i2c_gpio *bus, uint8_t address, bool unlock, bool errata)
{
	uint32_t first = unlock ? 0x55 : 0xcc;
	uint32_t second = unlock ? 0xaa : 0x33;
	if (errata) {
		first *= 0x101;
		second *= 0x101;
	}
	return cs35l41_write(bus, address, CS35_TEST_KEY, first) &&
	    cs35l41_write(bus, address, CS35_TEST_KEY, second);
}

static bool
cs35l41_wait(struct i2c_gpio *bus, uint8_t address, uint32_t reg, uint32_t mask)
{
	uint32_t status;
	unsigned read_errors = 0;
	for (unsigned ms = 0; ms < 200; ms++) {
		if (!cs35l41_read(bus, address, reg, &status)) {
			if (++read_errors >= 5) {
				return false;
			}
			sleep_ms(1);
			continue;
		}
		read_errors = 0;
		if (status & mask) {
			return true;
		}
		sleep_ms(1);
	}
	return false;
}

static bool
cs35l41_unpack_otp(struct i2c_gpio *bus, uint8_t address)
{
	uint32_t id, device, otp[32];
	bool vmon_polarity;
	unsigned bit = 2 * 32 + 16;

	if (!cs35l41_read(bus, address, CS35_OTP_ID, &id) ||
	    !cs35l41_read(bus, address, CS35_OTP_DEVICE, &device)) {
		return false;
	}
	if (device == 0x35a40 && (id == 1 || id == 2 || id == 6 || id == 8)) {
		vmon_polarity = id == 2 || id == 6;
	} else if (device == 0 && id == 3) {
		vmon_polarity = true;
	} else {
		return false;
	}
	for (unsigned word = 0; word < sizeof(otp) / sizeof(otp[0]); word++) {
		if (!cs35l41_read(bus, address, CS35_OTP_MEM + 4 * word, &otp[word])) {
			return false;
		}
	}

	bool ok = cs35l41_keys(bus, address, true, false);
	for (unsigned i = 0; ok && i < sizeof(cs35l41_trims) / sizeof(cs35l41_trims[0]); i++) {
		const struct cs35l41_trim *field = &cs35l41_trims[i];
		unsigned last = (bit + field->width - 1) / 32;
		uint64_t data = otp[bit / 32];
		if (last != bit / 32) {
			data |= (uint64_t)otp[last] << 32;
		}
		uint32_t mask = (1u << field->width) - 1;
		uint32_t value = (uint32_t)(data >> (bit % 32)) & mask;
		bit += field->width;
		if (field->reg != 0x4000 || vmon_polarity) {
			ok = cs35l41_update(bus, address, field->reg, mask << field->shift, value << field->shift);
		}
	}
	return cs35l41_keys(bus, address, false, false) && ok;
}

static bool
cs35l41_errata(struct i2c_gpio *bus, uint8_t address, uint32_t rev)
{
	static const struct cs35l41_reg b0_b2[] = {
		{ 0x4100, 0 }, { 0x4310, 0 }, { 0x4400, 0 }, { 0x381c, 0x51 },
		{ 0x02bc20e0, 0 }, { 0x02bc2020, 0 },
	};
	static const struct cs35l41_reg a0[] = {
		{ 0x3854, 0x05180240 }, { 0x4100, 0 }, { 0x4310, 0 }, { 0x4400, 0 },
		{ 0x7418, 0x9091a1c8 }, { 0x3014, 0x0200ee0e }, { 0x381c, 0x51 },
		{ 0x54, 4 }, { 0x10318, 0 }, { 0x10b18, 0 },
		{ 0x02bc20e0, 0 }, { 0x02bc2020, 0 },
	};
	const struct cs35l41_reg *regs = rev == 0xa0 ? a0 : b0_b2;
	unsigned count = rev == 0xa0 ? sizeof(a0) / sizeof(a0[0]) : sizeof(b0_b2) / sizeof(b0_b2[0]);
	bool ok = cs35l41_keys(bus, address, true, true) && cs35l41_write_regs(bus, address, regs, count);
	return cs35l41_keys(bus, address, false, true) && ok;
}

static bool
cs35l41_setup(struct i2c_gpio *bus, uint8_t address, unsigned slot)
{
	uint32_t chip, rev, status;

	if (!cs35l41_wait(bus, address, CS35_IRQ4, CS35_OTP_DONE) ||
	    !cs35l41_read(bus, address, CS35_IRQ3, &status) || (status & CS35_OTP_ERROR) ||
	    !cs35l41_read(bus, address, CS35_ID, &chip) || (chip != 0x35a40 && chip != 0x35b40) ||
	    !cs35l41_read(bus, address, CS35_REV, &rev) || (rev != 0xa0 && rev != 0xb0 && rev != 0xb2) ||
	    !cs35l41_errata(bus, address, rev) || !cs35l41_unpack_otp(bus, address)) {
		return false;
	}

	bool ok = cs35l41_keys(bus, address, true, false) &&
	    cs35l41_write(bus, address, CS35_FS_MON, (36u << 12) | 16);
	if (!cs35l41_keys(bus, address, false, false) || !ok) {
		return false;
	}

	static const struct cs35l41_reg format[] = {
		{ CS35_ASP_HIZ, 3 }, { CS35_GLOBAL_CLK, 3 },
		{ CS35_ASP_FORMAT, 0x20200000 }, { CS35_ASP_RX_WIDTH, 24 },
		{ CS35_DAC_SRC, CS35_SRC_ASPRX1 }, { CS35_ASP_ENABLE, 1u << 16 },
		{ CS35_PLL, 0x800 }, { CS35_PLL, 0x800 | (CS35_BCLK_12M288 << 5) },
		{ CS35_PLL, CS35_BCLK_12M288 << 5 }, { CS35_PLL, (CS35_BCLK_12M288 << 5) | 0x10 },
	};

	return cs35l41_update(bus, address, CS35_VOLUME, CS35_VOLUME_MASK, CS35_MUTE) &&
	    cs35l41_update(bus, address, CS35_GAIN, CS35_PCM_GAIN_MASK, CS35_PCM_GAIN_4P5DB) &&
	    cs35l41_update(bus, address, CS35_ASP_RATE, 0x3f, CS35_NABU_ASP_RATE) &&
	    cs35l41_write_regs(bus, address, format, sizeof(format) / sizeof(format[0])) &&
	    cs35l41_update(bus, address, CS35_ASP_RX_SLOT, 0x3f3f, (slot + 4) | (slot << 8)) &&
	    cs35l41_update(bus, address, CS35_TEMP_WARN, 3, 3) &&
	    cs35l41_update(bus, address, CS35_BST_COEFF, 0xffff, 0x2424) &&
	    cs35l41_update(bus, address, CS35_BST_SLOPE, 0xff03, 0x7500) &&
	    cs35l41_update(bus, address, CS35_BST_PEAK, 0x7f, 0x40) &&
	    cs35l41_update(bus, address, CS35_PWR2, 0x30, 0x20);
}

static inline uint32_t
cs35l41_volume_value(uint32_t attenuation)
{
	if (attenuation > CS35_MAX_BELOW) {
		return CS35_MUTE;
	}
	if (attenuation < CS35_MIN_BELOW) {
		attenuation = CS35_MIN_BELOW;
	}
	return ((0x800u - attenuation) & 0x7ff) << 3;
}

static bool
cs35l41_power_patch(struct i2c_gpio *bus, uint8_t address, bool on)
{
	bool ok = cs35l41_keys(bus, address, true, false) &&
	    cs35l41_write(bus, address, CS35_PWR_ERRATA, on ? 0x002f1aa0 : 0x002f1aa3);
	return cs35l41_keys(bus, address, false, false) && ok;
}

#endif
