#include <unistd.h>

#include "fakekernel.h"
#define KERNEL 1
#include <sys/board/audio.h>
#include <sys/board/qmi.h>
#include "board/board.h"
#include "../components/audio/mic_beam_delay.h"

extern char log_text[];
void loader_log_putc(char c);

const struct qmi_elem_info qmi_response_type_v01_ei[] = {
	{ .data_type = QMI_EOTI },
};

static const struct hakios_board test_board = {
	.name = "nabu",
	.mic = { .wired = true, .codec_reset = 143 },
};

const struct hakios_board *
hakios_board(void)
{
	return &test_board;
}

bool
hakios_display_dark(void)
{
	return false;
}

void
hakios_rpmh_lock(void)
{
}

void
hakios_rpmh_unlock(void)
{
}

bool
hakios_adsp_qmi_server(uint32_t service, uint32_t version_instance, uint32_t *node, uint32_t *port)
{
	(void)service;
	(void)version_instance;
	(void)node;
	(void)port;
	return false;
}

int
hakios_adsp_qmi_request(uint32_t node, uint32_t port, uint16_t message, const struct qmi_elem_info *req_ei,
    const void *req, const struct qmi_elem_info *rsp_ei, void *rsp)
{
	(void)node;
	(void)port;
	(void)message;
	(void)req_ei;
	(void)req;
	(void)rsp_ei;
	(void)rsp;
	return -1;
}

static bool fail_next_read;
static uint32_t read_submits;
static uint32_t submitted_mask;
static int16_t fake_dsp_buf[8 * 2048];

void
hakios_adsp_apr_events_second(hakios_apr_events_t handler)
{
	(void)handler;
}

bool
hakios_audio_dsp_memory(uintptr_t *memory, uint64_t *dsp_address, uint32_t *bytes)
{
	*memory = (uintptr_t)fake_dsp_buf;
	*dsp_address = 0x110008000ull;
	*bytes = 8 * 4096;
	return true;
}

void
hakios_audio_dsp_memory_put(void)
{
}

bool
hakios_adsp_apr(uint8_t service, uint16_t port, uint32_t token, uint32_t opcode, const void *payload,
    uint32_t length, uint32_t wait_ms, struct hakios_apr_answer *answer)
{
	(void)port;
	(void)payload;
	(void)length;
	(void)wait_ms;
	if (service == 7 && opcode == 0x00010daau) {
		if (answer != NULL) {
			answer->opcode = 0x000110e8u;
			answer->length = 8;
			answer->words[0] = opcode;
			answer->words[1] = 0;
		}
		return true;
	}
	if (service == 7 && opcode == 0x00010dacu) {
		if (fail_next_read) {
			fail_next_read = false;
			return false;
		}
		read_submits++;
		submitted_mask |= 1u << (token & 31);
		return true;
	}
	return false;
}

static uint8_t tavil_regs[4096];
static uint8_t tavil_page;
static uint8_t ngd_rx_msg[32];
static bool ngd_rx_ready;
static bool ngd_tx_done;

uint32_t
hakios_test_rd(vm_offset_t address)
{
	uint32_t off = (uint32_t)(address & 0xfffu);

	if (off == 0x0014u) {
		uint32_t status = 0;

		if (ngd_tx_done) {
			status |= 1u << 31;
		}
		if (ngd_rx_ready) {
			status |= 1u << 30;
		}
		return status;
	}
	if (off >= 0x0070u && off < 0x0090u) {
		unsigned i = off - 0x0070u;

		return (uint32_t)ngd_rx_msg[i] | (uint32_t)ngd_rx_msg[i + 1] << 8 |
		       (uint32_t)ngd_rx_msg[i + 2] << 16 | (uint32_t)ngd_rx_msg[i + 3] << 24;
	}
	return 0;
}

static uint32_t ngd_tx_words[3];
static unsigned ngd_tx_need;

void
hakios_test_wr(vm_offset_t address, uint32_t value)
{
	uint32_t off = (uint32_t)(address & 0xfffu);

	if (off == 0x0018u) {
		if (value & (1u << 31)) {
			ngd_tx_done = false;
		}
		if (value & (1u << 30)) {
			ngd_rx_ready = false;
		}
		return;
	}
	if (off >= 0x0030u && off < 0x003cu) {
		unsigned idx = (off - 0x0030u) / 4;

		ngd_tx_words[idx] = value;
		if (idx == 0) {
			unsigned len = value & 0x1fu;

			ngd_tx_need = (len + 3) / 4;
		}
		if (idx + 1 >= ngd_tx_need) {
			uint8_t bytes[12];
			for (unsigned i = 0; i < 3; i++) {
				bytes[i * 4 + 0] = (uint8_t)(ngd_tx_words[i] >> 0);
				bytes[i * 4 + 1] = (uint8_t)(ngd_tx_words[i] >> 8);
				bytes[i * 4 + 2] = (uint8_t)(ngd_tx_words[i] >> 16);
				bytes[i * 4 + 3] = (uint8_t)(ngd_tx_words[i] >> 24);
			}
			uint8_t code = bytes[1] & 0x7fu;
			uint8_t addr = bytes[2];
			ngd_tx_done = true;
			if (code == 0x68u) {
				uint16_t elem = (uint16_t)bytes[3] | (uint16_t)bytes[4] << 8;
				uint16_t reg = (elem >> 4) - 0x800u;
				uint8_t val = bytes[5];

				if (reg == 0) {
					tavil_page = val;
				} else {
					uint16_t full = (uint16_t)tavil_page << 8 | (reg & 0xffu);

					if (full < sizeof(tavil_regs)) {
						tavil_regs[full] = val;
					}
				}
			} else if (code == 0x60u) {
				uint8_t tid = bytes[3];
				uint16_t elem = (uint16_t)bytes[4] | (uint16_t)bytes[5] << 8;
				uint16_t reg = (elem >> 4) - 0x800u;
				uint16_t full = (uint16_t)tavil_page << 8 | (reg & 0xffu);

				memset(ngd_rx_msg, 0, sizeof(ngd_rx_msg));
				ngd_rx_msg[0] = 5u;
				ngd_rx_msg[1] = 0x64u;
				ngd_rx_msg[2] = addr;
				ngd_rx_msg[3] = tid;
				ngd_rx_msg[4] = full < sizeof(tavil_regs) ? tavil_regs[full] : 0;
				ngd_rx_ready = true;
			}
		}
	}
}

#define HAKIOS_MMIO_TEST 1
#define printf(...) ((void)0)
#pragma GCC diagnostic ignored "-Wformat"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "board/mic.c"
#undef printf

static bool mic_power_active;
static unsigned mic_activity;
void hakios_audio_session(unsigned route, bool running)
{
	if (route == 2) mic_power_active = running;
}
void hakios_audio_activity(void) { mic_activity++; }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

#define NODE "hakios-mic"

static void
setup_mic_dev(void)
{
	int major = cdevsw_add(-1, &mic_cdevsw);

	ring = kalloc_data(RING_FRAMES * sizeof(int16_t), Z_WAITOK | Z_ZERO);
	devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, NODE);
}

static void
ring_and_clock(void)
{
	struct hakios_audio_clock clock;
	int16_t period[MIC_PERIOD_FRAMES];
	int16_t out[MIC_PERIOD_FRAMES];
	uint32_t gen0;

	setup_mic_dev();
	CHECK(fake_dev_ioctl(NODE, HAKIOS_AUDIO_GET_CLOCK, &clock) == 0 && !clock.attached && clock.frames == 0,
	    "detached before open");
	CHECK(fake_dev_ioctl(NODE, 0x1234, &clock) == ENOTTY, "unknown ioctl rejected");

	CHECK(fake_dev_open(NODE, 0) == 0, "open succeeds");
	CHECK(mic_power_active && mic_activity == 1, "capture holds audio power");
	capture_session = mic_current_session();
	CHECK(fake_dev_ioctl(NODE, HAKIOS_AUDIO_GET_CLOCK, &clock) == 0 && !clock.attached, "detached until first period");
	gen0 = clock.generation;

	for (unsigned i = 0; i < MIC_PERIOD_FRAMES; i++) {
		period[i] = (int16_t)(i - 480);
	}
	uint64_t t1 = mach_absolute_time();
	ring_put(period, MIC_PERIOD_FRAMES, t1);
	CHECK(fake_dev_ioctl(NODE, HAKIOS_AUDIO_GET_CLOCK, &clock) == 0 && clock.attached &&
	    clock.frames == MIC_PERIOD_FRAMES && clock.host_time == t1 && clock.generation == gen0,
	    "clock attaches on first period");
	size_t got = 99;
	CHECK(fake_dev_pread(NODE, out, sizeof(out), 0, &got) == 0 && got == 0, "not primed before RING_KEEP");

	ring_put(period, MIC_PERIOD_FRAMES, t1 + 400 * MIC_PERIOD_FRAMES);
	ring_put(period, MIC_PERIOD_FRAMES, t1 + 800 * MIC_PERIOD_FRAMES);
	CHECK(fake_dev_ioctl(NODE, HAKIOS_AUDIO_GET_CLOCK, &clock) == 0 &&
	    clock.frames == 3 * MIC_PERIOD_FRAMES && clock.host_time == t1 + 800 * MIC_PERIOD_FRAMES,
	    "clock advances with each period");

	CHECK(fake_dev_pread(NODE, out, sizeof(out), 0, &got) == 0 && got == sizeof(out), "reads full period once primed");
	CHECK(memcmp(out, period, sizeof(out)) == 0, "samples preserved");

	for (unsigned p = 0; p < 20; p++) {
		ring_put(period, MIC_PERIOD_FRAMES, t1 + (uint64_t)(p + 3) * 400 * MIC_PERIOD_FRAMES);
	}
	CHECK(fake_dev_pread(NODE, out, sizeof(out), 0, &got) == 0 && got == sizeof(out), "reads after 400ms stall");
	CHECK(ring_skipped == 0, "400ms stall does not drop frames (skipped=%llu)", (unsigned long long)ring_skipped);

	for (unsigned p = 0; p < 55; p++) {
		ring_put(period, MIC_PERIOD_FRAMES, t1 + (uint64_t)(p + 23) * 400 * MIC_PERIOD_FRAMES);
	}
	CHECK(fake_dev_pread(NODE, out, sizeof(out), 0, &got) == 0 && got == sizeof(out), "reads after >1s overrun");
	CHECK(ring_skipped > 0, "overrun beyond RING_MOST skips stale frames");

	CHECK(fake_dev_close(NODE) == 0, "close succeeds");
	CHECK(!mic_power_active, "last close releases capture power");
	CHECK(fake_dev_ioctl(NODE, HAKIOS_AUDIO_GET_CLOCK, &clock) == 0 && !clock.attached &&
	    clock.frames == 0 && clock.generation != gen0, "close detaches clock and bumps generation");
}

static void
tavil_gain(void)
{
	nabu_mic_route = 1;
	memset(tavil_regs, 0, sizeof(tavil_regs));
	tavil_page = 0;
	CHECK(nabu_tavil_adc(0x1000, 0xcf), "top-mic ADC setup succeeds");
	CHECK(tavil_regs[nabu_routes[1].dec_vol] == 0x09, "top-mic dec_vol is +9 dB (got %#x)",
	    tavil_regs[nabu_routes[1].dec_vol]);
	CHECK((tavil_regs[nabu_routes[1].adc_reg] & 0x9fu) == 0x88u, "top-mic adc_reg is +12 dB enabled (got %#x)",
	    tavil_regs[nabu_routes[1].adc_reg]);
}

static void *
complete_reads_thread(void *arg)
{
	(void)arg;
	uint32_t payload[6] = { 0, 0, 0, 0, MIC_PERIOD_BYTES, 0 };

	for (unsigned i = 0; i < 16; i++) {
		unsigned p = i % MIC_PERIODS;

		while (!(submitted_mask & (1u << p))) {
			usleep(1000);
		}
		if (i == 0) {
			fail_next_read = true;
		}
		submitted_mask &= ~(1u << p);
		mic_events(APR_SVC_ASM, MIC_STREAM_PORT, ASM_DATA_EVENT_READ_DONE_V2, READ_TOKEN | p, payload, sizeof(payload));
		usleep(2000);
	}
	(void)fake_dev_close(NODE);
	return NULL;
}

static void
listen_read_retry(void)
{
	pthread_t feeder;

	setup_mic_dev();
	mic_memory = (uintptr_t)fake_dsp_buf;
	mic_address = 0x110008000ull;
	CHECK(fake_dev_open(NODE, 0) == 0, "open succeeds");
	capture_session = mic_current_session();
	read_submits = 0;
	submitted_mask = 0;
	fail_next_read = false;

	pthread_create(&feeder, NULL, complete_reads_thread, NULL);
	listen(true);
	pthread_join(feeder, NULL);

	CHECK(reads_done >= 16, "listen recovered after transient mic_read failure (reads_done=%u)", reads_done);
	CHECK(read_submits >= 16, "reads resubmitted (%u)", read_submits);
	CHECK(ring_written >= 16 * MIC_PERIOD_FRAMES, "all periods written to ring (%llu)", (unsigned long long)ring_written);
}

static void
beam_delay_expand(void)
{
	struct hakios_mic_beam_delay state;
	const int16_t a[5] = { 10, 20, 30, 40, 50 };
	const int16_t b[4] = { 60, 70, 80, 90 };
	int16_t out[36];

	hakios_mic_beam_delay_reset(&state);
	hakios_mic_beam_delay_expand(&state, a, out, 5, 2);
	hakios_mic_beam_delay_expand(&state, b, out + 10, 4, 2);

	const int16_t want_ch0[9] = { 10, 20, 30, 40, 50, 60, 70, 80, 90 };
	for (unsigned i = 0; i < 9; i++) {
		CHECK(out[2 * i] == want_ch0[i], "ch0[%u] = %d (want %d)", i, out[2 * i], want_ch0[i]);
		CHECK(out[2 * i + 1] == 0, "ch1[%u] = %d (want 0)", i, out[2 * i + 1]);
	}

	hakios_mic_beam_delay_reset(&state);
	hakios_mic_beam_delay_expand(&state, a, out, 4, 4);
	for (unsigned i = 0; i < 4; i++) {
		CHECK(out[4 * i] == a[i], "4ch ch0[%u] = %d (want %d)", i, out[4 * i], a[i]);
		CHECK(out[4 * i + 1] == 0 && out[4 * i + 2] == 0 && out[4 * i + 3] == 0,
		    "4ch aux channels zero at %u", i);
	}
}

static const struct {
	const char *name;
	void (*run)(void);
} scenarios[] = {
	{ "ring_and_clock", ring_and_clock },
	{ "tavil_gain", tavil_gain },
	{ "listen_read_retry", listen_read_retry },
	{ "beam_delay_expand", beam_delay_expand },
};

int
main(int argc, char **argv)
{
	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			scenarios[i].run();
			if (failures != 0) {
				fprintf(stderr, "%s: %d failure(s)\n", scenarios[i].name, failures);
				return 1;
			}
			fprintf(stderr, "%-18s ok\n", scenarios[i].name);
			return 0;
		}
	}
	fprintf(stderr, "unknown scenario: %s\n", argv[1]);
	return 2;
}
