/* The real backlight driver against a KTZ8866 register model behind GPIO I2C.
 * Test the wire, brightness byte order, firmware handover, Darwin's sysctls,
 * minimum clamp, mux restoration and failures, without any device attached.
 */
#include <unistd.h>
#include "fakekernel.h"
#include "board/board.h"

#define I2C_DEVICE_SDA 0
#define I2C_DEVICE_SCL 1
#define I2C_DEVICE_ADDRESS 0x11
#include "i2c_device_model.h"

#define TLMM_BASE 0x03000000u
#define SOUTH_OFFSET 0xd00000u
#define AS_FOUND (1u << 2 | 3u)
static const uint32_t offsets[256] = { [0] = SOUTH_OFFSET, [1] = SOUTH_OFFSET + 0x1000 };
static const struct hakios_board tablet = {
	.name = "nabu-model",
	.pins = { .tlmm = TLMM_BASE, .size = SOUTH_OFFSET + 0x2000, .offsets = offsets },
	.backlight = { .type = HAKIOS_BACKLIGHT_KTZ8866, .i2c = 0x880000, .address = 0x11,
	               .sda = 0, .scl = 1, .raw_min = 24, .raw_max = 2047 },
};
const struct hakios_board *hakios_board(void) { return &tablet; }
vm_offset_t ml_io_map(vm_offset_t phys, vm_size_t size __unused) { return phys; }

uint32_t
hakios_test_rd(vm_offset_t address)
{
	address -= SOUTH_OFFSET;
	i2c_device_looked_at(address);
	return tlmm_model_rd(address);
}
void hakios_test_wr(vm_offset_t address, uint32_t value) { tlmm_model_wr(address - SOUTH_OFFSET, value); }

#pragma GCC diagnostic ignored "-Wformat"
#define KERNEL 1
#define HAKIOS_MMIO_TEST 1
#include "board/backlight.c"

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)
#define WAIT_FOR(cond, ms) do { for (int waited_ = 0; !(cond) && waited_ < (ms); waited_ += 5) usleep(5000); } while (0)
extern char log_text[];
static uint8_t written_regs[4096], written_values[4096];
static unsigned written_n;
static bool fail_after_lsb;

static void
written(uint8_t reg, uint8_t value)
{
	CHECK(written_n < 4096, "write trace overflow");
	if (written_n >= 4096) {
		return;
	}
	CHECK(reg == (written_n % 2 == 0 ? 4 : 5), "only LSB then MSB may be written, got %#x", reg);
	if (reg == 4) {
		CHECK(value <= 7, "LSB must be three bits");
	}
	written_regs[written_n] = reg;
	written_values[written_n++] = value;
	device.reg[reg] = value;
	if (fail_after_lsb && reg == 4) {
		device.absent = true; // the following MSB transaction NACKs
	}
	if (reg == 5) {
		unsigned raw = value << 3 | device.reg[4];

		CHECK((raw >= 24 || (hakios_sleep_key_enabled() && raw == 0)) && raw <= 2047, "unsafe raw %u", raw);
	}
}

static void
untouched(void)
{
	CHECK(device.driven_high == 0, "open-drain pins drove high");
	CHECK(model.elsewhere == 0, "access outside SDA/SCL registers");
	CHECK(model.cfg[0] == AS_FOUND && model.cfg[1] == AS_FOUND, "firmware mux was not restored");
	CHECK(model.io[0] == 0 && model.io[1] == 0, "firmware latches were not restored");
	for (unsigned pin = 2; pin < PINS; pin++) {
		CHECK(model.cfg[pin] == 0 && model.io[pin] == 0, "unrelated pin %u touched (including HWEN/ENP/ENN)", pin);
	}
	CHECK(device.reg[8] == 0x5f && device.reg[2] == 0x53 && device.reg[3] == 0xbd && device.reg[0x14] == 0x66,
	    "firmware enable/sinks/configuration/ramps changed");
}

static void
slider(unsigned level, unsigned expected)
{
	set("level", level);
	EVENTUALLY(get("raw") == expected, 5000, "brightness reached the panel");
	EVENTUALLY(get("shown") == level, 5000, "slider ramp settled");
}

int
main(int argc, char **argv)
{
	if (argc < 2) {
		puts("sleep control readonly off absent unlit busy stretch_timeout failure partial explicit override badrange");
		return 0;
	}
	const char *scenario = argv[1];

	tlmm_model_at(TLMM_BASE);
	model.after_write = changed;
	model.cfg[0] = model.cfg[1] = AS_FOUND;
	device.was_sda = device.was_scl = true;
	device.reg[1] = 0x18; // a model revision, not a guessed hardware ID requirement
	device.reg[2] = 0x53;
	device.reg[3] = 0xbd;
	device.reg[4] = 5;
	device.reg[5] = 100; // inherited raw 805, deliberately not exactly invertible
	device.reg[8] = 0x5f;
	device.reg[0x14] = 0x66;
	device.written = written;
	lines();
	boot_args = "backlight=2";
	if (!strcmp(scenario, "sleep")) boot_args = "backlight=2 sleep_key=1";
	if (!strcmp(scenario, "readonly")) boot_args = "backlight=1";
	if (!strcmp(scenario, "off")) boot_args = "";
	if (!strcmp(scenario, "absent")) device.absent = true;
	if (!strcmp(scenario, "busy")) device.stuck = true;
	if (!strcmp(scenario, "stretch_timeout")) device.stretch = 1000;
	if (!strcmp(scenario, "unlit")) device.reg[8] = 0x1f;
	if (!strcmp(scenario, "explicit")) boot_args = "backlight=2 bl_level=1000";
	if (!strcmp(scenario, "override")) boot_args = "backlight=2 bl_backend=ktz8866";
	if (!strcmp(scenario, "badrange")) boot_args = "backlight=2 bl_min=0";
	hakios_backlight_init();
	if (!strcmp(scenario, "sleep")) {
		usleep(150000);
		CHECK(get("raw") == 805 && written_n == 0, "inherited raw changed");
		for (unsigned cycle = 0; cycle < 3; cycle++) {
			hakios_display_set_power(0);
			EVENTUALLY(get("raw") == 0, 5000, "sleep is truly black");
			CHECK(hakios_display_dark(), "dark policy did not follow off");
			hakios_display_set_power(1);
			EVENTUALLY(get("raw") == 805, 5000, "exact inherited brightness restored");
			CHECK(!hakios_display_dark(), "wake policy did not follow on");
		}
		slider(500, 464);
		set("power", 0);
		EVENTUALLY(get("raw") == 0, 5000, "sysctl off shares policy");
		set("level", 700);
		usleep(100000);
		CHECK(get("raw") == 0, "slider relit a dark panel");
		set("power", 1);
		EVENTUALLY(get("shown") == 700, 5000, "wake follows pending brightness");
		hakios_backlight_quiesce();
		CHECK((device.reg[5] << 3 | device.reg[4]) == 805, "quiesce restores firmware brightness");
	} else if (!strcmp(scenario, "control") || !strcmp(scenario, "failure") || !strcmp(scenario, "partial") || !strcmp(scenario, "override")) {
		usleep(150000); // first frame must keep firmware's exact raw, not a rounded inverse
		CHECK(get("raw") == 805 && written_n == 0, "handover changed firmware brightness");
		CHECK(!strcmp(get_string("backend"), "ktz8866"), "Darwin cannot see the backend");
		CHECK(!hakios_backlight_soft() && hakios_backlight_dim() == 256, "software dimming still active");
		if (!strcmp(scenario, "failure") || !strcmp(scenario, "partial")) {
			fail_after_lsb = !strcmp(scenario, "partial");
			device.absent = !fail_after_lsb;
			set("level", 1000);
			EVENTUALLY(broken, 5000, "NACK stops future writes");
			CHECK(written_n == (fail_after_lsb ? 1u : 0u) && strstr(log_text, "writes stopped"), "failure was not contained/logged");
		} else {
			slider(0, 24);
			slider(500, 464); // independent expected gamma value (backlight_test covers the curve)
			slider(1000, 2047);
			set("power", 0);
			EVENTUALLY(get("raw") == 24, 5000, "display off obeys bring-up floor");
			set("level", 500);
			usleep(100000);
			CHECK(get("raw") == 24, "slider while off changed the light");
			set("power", 1);
			EVENTUALLY(get("raw") == 464, 5000, "wake follows slider");
			EVENTUALLY(get("shown") == 500, 5000, "wake ramp settled");
			usleep(100000);
			hakios_backlight_quiesce();
			CHECK((device.reg[5] << 3 | device.reg[4]) == 805, "loader brightness not restored");
			CHECK(written_n % 2 == 0, "incomplete brightness pair");
		}
	} else if (!strcmp(scenario, "explicit")) {
		EVENTUALLY(get("raw") == 2047, 5000, "explicit boot level reached");
		CHECK(written_n > 2 && written_values[1] < 255, "boot level jumped instead of ramping from firmware");
	} else {
		CHECK(!strcmp(get_string("backend"), "none"), "inspection/failure must not advertise control");
		CHECK(fake_threads_started == 0 && written_n == 0, "unexpected thread/register writes");
		if (!strcmp(scenario, "off") || !strcmp(scenario, "badrange")) {
			CHECK(model.reads == 0 && model.writes == 0, "disabled/invalid backend accessed pins");
		}
	}
	if (!strcmp(scenario, "unlit")) device.reg[8] = 0x5f; // only for unchanged-state assertion below
	untouched();
	printf("ktz8866 %s: %s (%u brightness register writes)\n", scenario, failures ? "FAIL" : "ok", written_n);
	return failures != 0;
}
