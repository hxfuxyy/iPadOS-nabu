#include "fakekernel.h"

extern char log_text[];

/* ---- the pin controller: what was written where, and two pins that toggle ---------------------------- */

#define TEST_TLMM_SIZE       0x100000u
static uint32_t pin_regs[TEST_TLMM_SIZE / 4];
static vm_offset_t tlmm_at;
static unsigned toggling[2] = { ~0u, ~0u }, reads[2];
static unsigned written_cfg[256], written_io[256];

/* ---- the four amplifiers on the board's I2C pins: CS35L41s that answer as up and well, or, glitched, all ones ---- */

#define AMP_SDA         60u
#define AMP_SCL         61u
static bool amps_on_bus;
static volatile bool amps_glitch;
static struct {
	bool active, reading, ours, sda_low, was_sda, was_scl;
	unsigned bit, byte;
	uint8_t shift, address;
	uint32_t reg, word, out;
	unsigned regs[4];
	struct { uint32_t reg, value; } store[4][256];
} amps;

static uint32_t *
amp_register(unsigned amp, uint32_t reg)
{
	for (unsigned i = 0; i < amps.regs[amp]; i++) {
		if (amps.store[amp][i].reg == reg) {
			return &amps.store[amp][i].value;
		}
	}
	if (amps.regs[amp] == 256) {
		return NULL;
	}
	amps.store[amp][amps.regs[amp]].reg = reg;
	amps.store[amp][amps.regs[amp]].value = 0;
	return &amps.store[amp][amps.regs[amp]++].value;
}

static uint32_t
amp_read(unsigned amp, uint32_t reg)
{
	uint32_t *value;

	if (amps_glitch) {
		return UINT32_MAX;
	}
	switch (reg) {
	case 0x0000: return 0x35a40;
	case 0x0004: return 0xb2;
	case 0x0010: return 1;
	case 0x2850: return 0x35a40;
	case 0x10010: return 1u << 24 | 1u << 23;
	case 0x10018: return 0;
	case 0x1001c: return 2;
	case 0x10098: return 2;
	}
	value = amp_register(amp, reg);
	return value ? *value : 0;
}

static bool
amp_line(unsigned pin)
{
	uint32_t cfg = pin_regs[0x1000 * pin / 4], io = pin_regs[0x1000 * pin / 4 + 1];
	bool soc_low = (cfg & 1u << 9) && !(io & 2);

	return !(soc_low || (pin == AMP_SDA && amps.sda_low));
}

static void
amp_drive(void)
{
	if (!amps.active || !amps.ours) {
		amps.sda_low = false;
	} else if (amps.reading) {
		amps.sda_low = amps.bit < 8 && !(amps.out >> (7 - amps.bit) & 1);
	} else {
		amps.sda_low = amps.bit == 8;
	}
}

static void
amp_byte(void)
{
	uint8_t byte = amps.shift;

	if (amps.reading) {
		amps.out = amps.word >> (24 - 8 * (amps.byte % 4)) & 0xff;
		return;
	}
	if (amps.byte == 0) {
		amps.address = byte >> 1;
		amps.ours = amps.address >= 0x40 && amps.address <= 0x43;
		if (amps.ours && (byte & 1)) {
			amps.word = amp_read(amps.address - 0x40u, amps.reg);
		}
	} else if (amps.byte <= 4) {
		amps.reg = amps.reg << 8 | byte;
	} else if (amps.byte <= 8) {
		uint32_t *value;

		amps.word = amps.word << 8 | byte;
		if (amps.byte == 8 && amps.ours && (value = amp_register(amps.address - 0x40u, amps.reg)) != NULL) {
			*value = amps.word;
		}
	}
}

static void
amp_lines_changed(void)
{
	bool sda = amp_line(AMP_SDA), scl = amp_line(AMP_SCL);

	if (scl && amps.was_scl && sda != amps.was_sda) {
		amps.active = !sda;
		amps.reading = amps.ours = false;
		amps.bit = amps.byte = 0;
		amps.shift = 0;
		amp_drive();
	} else if (scl && !amps.was_scl && amps.active) {
		if (amps.bit < 8) {
			amps.shift = (uint8_t)(amps.shift << 1 | sda);
		} else if (amps.reading && sda) {
			amps.ours = false;
		}
		amps.bit++;
	} else if (!scl && amps.was_scl && amps.active) {
		if (amps.bit == 8 && !amps.reading) {
			amp_byte();
		} else if (amps.bit == 9) {
			if (!amps.reading && amps.byte == 0 && amps.ours && (amps.shift & 1)) {
				amps.reading = true;
				amps.byte = 0;
			} else {
				amps.byte++;
			}
			amps.bit = 0;
			amps.shift = 0;
			if (amps.reading) {
				amp_byte();
			}
		}
		amp_drive();
	}
	amps.was_sda = amp_line(AMP_SDA);
	amps.was_scl = scl;
}

/* ---- the apps SMMU (the made-up SoC's smmu { } apps): a megabyte of registers, 128 pages of 4K each half ---- */

#define SMMU_AT         0x16000000u
#define SMMU_BYTES      0x100000u
#define CONTEXT_AT(n)   (SMMU_AT + (128u + (n)) * 0x1000u)
static uint32_t smmu_regs[SMMU_BYTES / 4];
static unsigned smmu_writes, tlb_looks;
static bool tlb_stuck;
static bool smr_deaf;

static uint32_t *
smmu(uint32_t address)
{
	return &smmu_regs[(address - SMMU_AT) / 4];
}

uint32_t
hakios_test_rd(vm_offset_t address)
{
	uint32_t offset = (uint32_t)(address - tlmm_at);

	if (address >= SMMU_AT && address < SMMU_AT + SMMU_BYTES) {
		if (address >= CONTEXT_AT(0) && (address & 0xfff) == 0x7f4) {
			tlb_looks++;
			return tlb_stuck;
		}
		return *smmu((uint32_t)address);
	}
	if (amps_on_bus && (offset == 0x1000u * AMP_SDA + 4 || offset == 0x1000u * AMP_SCL + 4)) {
		return amp_line(offset / 0x1000u);
	}
	for (unsigned i = 0; i < 2; i++) {
		if (toggling[i] != ~0u && offset == 0x1000u * toggling[i] + 4) {
			return reads[i]++ & 1;
		}
	}
	return offset < TEST_TLMM_SIZE ? pin_regs[offset / 4] : 0;
}

void
hakios_test_wr(vm_offset_t address, uint32_t value)
{
	uint32_t offset = (uint32_t)(address - tlmm_at);

	if (address >= SMMU_AT && address < SMMU_AT + SMMU_BYTES) {
		smmu_writes++;
		if (address >= CONTEXT_AT(0) && (address & 0xfff) == 0x58) {
			*smmu((uint32_t)address) &= ~value;
		} else if (smr_deaf && address >= SMMU_AT + 0x800 && address < SMMU_AT + 0xc00) {
		} else {
			*smmu((uint32_t)address) = value;
		}
		return;
	}
	if (offset < TEST_TLMM_SIZE) {
		pin_regs[offset / 4] = value;
		if (offset % 0x1000 == 0) {
			written_cfg[offset / 0x1000]++;
		} else if (offset % 0x1000 == 4) {
			written_io[offset / 0x1000]++;
		}
		if (amps_on_bus && (offset / 0x1000 == AMP_SDA || offset / 0x1000 == AMP_SCL)) {
			amp_lines_changed();
		}
	}
}

vm_offset_t ml_io_map(vm_offset_t phys, vm_size_t size __unused) { return phys; }

/* memory the driver asks for: pages of the host's, at the addresses they have here */
uint64_t kvtophys(vm_offset_t va) { return va; }

int
kmem_alloc(void *map __unused, vm_offset_t *address, vm_size_t size, int flags __unused, int tag __unused)
{
	void *memory = NULL;

	if (posix_memalign(&memory, 4096, size) != 0) {
		return 1;
	}
	memset(memory, 0, size);
	*address = (vm_offset_t)memory;
	return 0;
}

void kmem_free(void *map __unused, vm_offset_t address __unused, vm_size_t size __unused) { }
struct fake_lock hakios_smmu_lock = { PTHREAD_MUTEX_INITIALIZER };

#pragma GCC diagnostic ignored "-Wformat"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define KERNEL 1
#define HAKIOS_MMIO_TEST 1
#include "board/board.c"
#define get sound_get
#include "board/sound.c"
#undef get
#undef printf

/* (the audio DSP's driver, the amplifiers', the guard's and Darwin's audio device: these scenarios reach none of them) */
/* the audio DSP: answers as a scenario puts them (none put: "done"), and what it was asked */
enum dsp_answer { DSP_RESULT, DSP_SILENT, DSP_OWN_ANSWER, DSP_ANOTHER_RESULT };
static struct { enum dsp_answer how; uint32_t status; } dsp_script[16];
static unsigned dsp_put, dsp_asked;
static struct { uint8_t service; uint16_t port; uint32_t opcode, length; uint8_t payload[96]; } dsp_heard[16];

static void
dsp_will(enum dsp_answer how, uint32_t status)
{
	dsp_script[dsp_put].how = how;
	dsp_script[dsp_put].status = status;
	dsp_put++;
}

bool
hakios_adsp_apr(uint8_t service, uint16_t port, uint32_t token __unused, uint32_t opcode, const void *payload,
    uint32_t length, uint32_t wait_ms __unused, struct hakios_apr_answer *answer)
{
	unsigned n = dsp_asked++ % 16;

	dsp_heard[n].service = service;
	dsp_heard[n].port = port;
	dsp_heard[n].opcode = opcode;
	dsp_heard[n].length = length;
	if (length && length <= sizeof(dsp_heard[n].payload)) {
		memcpy(dsp_heard[n].payload, payload, length);
	}
	memset(answer, 0, sizeof(*answer));
	switch (dsp_script[n].how) {
	case DSP_SILENT:
		return false;
	case DSP_OWN_ANSWER:
		answer->opcode = opcode + 1;
		answer->length = 4;
		return true;
	case DSP_RESULT:
	case DSP_ANOTHER_RESULT:
		answer->opcode = APR_BASIC_RSP_RESULT;
		answer->length = 8;
		answer->words[0] = dsp_script[n].how == DSP_ANOTHER_RESULT ? opcode + 1 : opcode;
		answer->words[1] = dsp_script[n].status;
		return true;
	}
	return false;
}
void hakios_adsp_apr_events(hakios_apr_events_t handler __unused) { }
const uint8_t *hakios_adsp_fw_file(const char *name __unused, uint64_t *size __unused) { return NULL; }
void hakios_adsp_fw_free(const uint8_t *data __unused, uint64_t size __unused) { }
int hakios_orientation_get(void) { return 0; }
void hakios_guard_configure(bool hpf __unused, uint32_t gain __unused) { }
void hakios_guard_attenuation(uint32_t below __unused) { }
void hakios_guard_monitor(uint32_t below __unused) { }
void hakios_guard_process(int16_t *frames __unused, uint32_t count __unused) { }
void hakios_guard_take_report(struct hakios_guard_report *report) { memset(report, 0, sizeof(*report)); }
int hakios_guard_decibels(uint64_t ratio __unused) { return 0; }
void hakios_audio_set_sink(const char *name __unused, hakios_audio_sink_t sink __unused) { }
void hakios_audio_set_clocked_sink(const char *name __unused, hakios_audio_sink_t sink __unused) { }
static uint32_t completed_frames;
void hakios_audio_period_complete(uint32_t frames) { completed_frames += frames; }
bool hakios_audio_volume(uint32_t *below __unused, bool *muted __unused, uint32_t *generation __unused) { return false; }
bool hakios_audio_recording_fed(void) { return false; }
void hakios_audio_record_fed(const int16_t *frames __unused, uint32_t count __unused) { }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

/* a board wired unlike nabu, on a made-up chip: its sound's pins, reset, pin controller and SMMU elsewhere */
static const struct hakios_board test_board = {
	.name = "phone-keys",
	.features = HAKIOS_HAS_SPEAKER_CS35L41,
	.pins = { .tlmm = 0x01100000, .size = TEST_TLMM_SIZE },
	.smmu = { .apps = SMMU_AT, .audio_stream = { 0x1801, 0 } },
	.cs35l41 = { .sda = AMP_SDA, .scl = AMP_SCL, .reset = 9, .sound_pin = { 120, 121, 122 }, .sound_function = { 3, 4, 5 } },
};

static void
start(void)
{
	tlmm.phys = hakios_board()->pins.tlmm;
	tlmm_at = tlmm.phys;
}

/* ---- scenarios ---------------------------------------------------------------------------------------- */

/* the three pins set up are the board's, each with the board's function, the amplifiers' reset held low, and no
 * other pin is touched */
static void
the_boards_pins(void)
{
	const unsigned *wanted = (const unsigned[]){ 120, 121, 122 };

	start();
	pins_on();
	for (unsigned pin = 0; pin < 256; pin++) {
		bool ours = (pin >= wanted[0] && pin <= wanted[2]) || pin == test_board.cs35l41.reset;

		CHECK(written_cfg[pin] == (ours ? 1u : 0u) && written_io[pin] == (ours ? 1u : 0u), "pin %u: %u, %u", pin,
		    written_cfg[pin], written_io[pin]);
	}
	for (unsigned i = 0; i < 3; i++) {
		CHECK((pin_regs[0x1000 * wanted[i] / 4] >> 2 & 0xf) == 3 + i, "pin %u's function: %#x", wanted[i],
		    pin_regs[0x1000 * wanted[i] / 4]);
	}
	CHECK(reset_held && pin_regs[0x1000 * test_board.cs35l41.reset / 4 + 1] == 0, "the reset low");
	CHECK(logged("gpio120 (bit clock)") && logged("gpio121 (frame sync)") && logged("gpio122 (TDM data out)"),
	    "named by the board's numbers: %s", log_text);
}

/* the clock the driver watches is at the board's bit clock and frame sync pins: seen to run there ... */
static void
the_clock_watched_at_the_boards_pins(void)
{
	start();
	pins_on();
	toggling[0] = 120;
	toggling[1] = 121;
	CHECK(tdm_clock_runs(), "the clock runs at the board's pins: %s", log_text);
	CHECK(!logged("gpio97") && !logged("gpio100"), "not the first phone's pins: %s", log_text);
}

/* ... and not taken for running when only the first phone's pins toggle */
static void
not_at_the_first_phones(void)
{
	start();
	pins_on();
	toggling[0] = 97;
	toggling[1] = 100;
	CHECK(!tdm_clock_runs(), "the board's pins are still: %s", log_text);
}

/* ... nor when the bit clock runs and the frame sync does not */
static void
no_frames(void)
{
	start();
	pins_on();
	toggling[0] = 120;
	CHECK(!tdm_clock_runs(), "a bit clock without frames is no interface running: %s", log_text);
}

/* ---- the SMMU: the DSP's view of the buffers ---------------------------------------------------------------- */

#define AUDIO           0x1801u

/* an SMMU of 16 match registers and 8 contexts, of which the boot chain has used two of each for other streams */
static void
an_smmu(void)
{
	start();
	apps_smmu.phys = hakios_board()->smmu.apps;
	*smmu(SMMU_AT + SMMU_IDR0) = 16;
	*smmu(SMMU_AT + SMMU_IDR1) = 6u << 28 | 8;
	*smmu(SMMU_AT + SMMU_SMR(0)) = 1u << 31 | 0x0100;
	*smmu(SMMU_AT + SMMU_S2CR(0)) = 0;
	*smmu(SMMU_AT + SMMU_SMR(1)) = 1u << 31 | 0x0200;
	*smmu(SMMU_AT + SMMU_S2CR(1)) = 1;
	*smmu(SMMU_AT + SMMU_SMR(2)) = 0x0333;
	*smmu(SMMU_AT + SMMU_S2CR(2)) = 0x0444;
}

static bool
memory(uintptr_t *at, uint64_t *dsp, uint32_t *bytes)
{
	return hakios_audio_dsp_memory(at, dsp, bytes);
}

/* nothing set up for the stream: the first free match register and the first unused context are ours, with
 * page tables that put our buffers at the DSP's addresses; given back, all is as it was */
static void
smmu_set_up(void)
{
	uintptr_t at = 0;
	uint64_t dsp = 0, ttbr, *root, *second, *third;
	uint32_t bytes = 0;

	an_smmu();
	CHECK(memory(&at, &dsp, &bytes), "given: %s", log_text);
	CHECK(*smmu(SMMU_AT + SMMU_SMR(2)) == (1u << 31 | AUDIO) && *smmu(SMMU_AT + SMMU_S2CR(2)) == 2,
	    "match register 2 sends the stream to context 2: %#x %#x", *smmu(SMMU_AT + SMMU_SMR(2)), *smmu(SMMU_AT + SMMU_S2CR(2)));
	CHECK((*smmu(CONTEXT_AT(2) + SMMU_CB_SCTLR) & 1) && *smmu(CONTEXT_AT(2) + SMMU_CB_TCR) == SMMU_TCR_39_BITS,
	    "context 2 on, of 39 bits: %#x", *smmu(CONTEXT_AT(2) + SMMU_CB_SCTLR));
	ttbr = (uint64_t)*smmu(CONTEXT_AT(2) + SMMU_CB_TTBR0 + 4) << 32 | *smmu(CONTEXT_AT(2) + SMMU_CB_TTBR0);
	CHECK(ttbr >> 48 == 2, "its tables tagged with its number: %#llx", (unsigned long long)ttbr);
	root = (uint64_t *)(uintptr_t)(ttbr & PTE_ADDRESS);
	second = (uint64_t *)(uintptr_t)(root[0] & PTE_ADDRESS);
	third = (uint64_t *)(uintptr_t)(second[0x80] & PTE_ADDRESS);
	CHECK((root[0] & 3) == 3 && (second[0x80] & 3) == 3, "0x10000000 through the root's first and the second's 128th");
	for (unsigned page = 0; page < SHARED_BYTES / 4096; page++) {
		CHECK(third[page] == ((uint64_t)(buffer + 4096 * page) | AUDIO_PTE), "page %u", page);
	}
	CHECK(third[SHARED_BYTES / 4096] == 0, "and no page past the buffers");
	CHECK(buffer != 0 && at == buffer + BUFFER_BYTES && dsp == (AUDIO_ADDRESSES | 1ull << 32) + BUFFER_BYTES && bytes == MIC_BYTES,
	    "the microphones' part, as the DSP sees it: %#llx", (unsigned long long)dsp);
	hakios_audio_dsp_memory_put();
	CHECK(*smmu(SMMU_AT + SMMU_SMR(2)) == 0x0333 && *smmu(SMMU_AT + SMMU_S2CR(2)) == 0x0444 &&
	    *smmu(CONTEXT_AT(2) + SMMU_CB_SCTLR) == 0, "put back as found");
	CHECK(logged("the SMMU has refused the DSP nothing"), "and nothing was refused: %s", log_text);
}

/* the boot chain lets the stream through untranslated already (a match register whose mask covers it): used as it is */
static void
smmu_let_through(void)
{
	uintptr_t at = 0;
	uint64_t dsp = 0;
	uint32_t bytes = 0;

	an_smmu();
	*smmu(SMMU_AT + SMMU_SMR(1)) = 1u << 31 | 0x1u << 16 | 0x1800;
	*smmu(SMMU_AT + SMMU_S2CR(1)) = 1u << 16;
	smmu_writes = 0;
	CHECK(memory(&at, &dsp, &bytes), "given: %s", log_text);
	CHECK(dsp == ((uint64_t)buffer | 1ull << 32) + BUFFER_BYTES, "at its own address: %#llx", (unsigned long long)dsp);
	CHECK(smmu_writes == 0, "nothing written: %u", smmu_writes);
}

/* the SMMU's state that is somebody else's: left alone, and no memory for the DSP */
static void
smmu_left_alone(void)
{
	const char *which = getenv("SOUND_CASE");
	unsigned i = which ? (unsigned)atoi(which) : 0;
	uintptr_t at;
	uint64_t dsp;
	uint32_t bytes;
	static const char *const said[] = {
		"does not let it through untranslated", "numbers its streams with 16 bits", "not a megabyte",
		"no match register or no context left", "no match register or no context left", "IS SWITCHED ON",
		"does not finish forgetting old translations", "DID NOT TAKE WHAT WAS WRITTEN",
	};

	an_smmu();
	switch (i) {
	case 0: *smmu(SMMU_AT + SMMU_SMR(0)) = 1u << 31 | AUDIO; break;
	case 1: *smmu(SMMU_AT + SMMU_SCR0) = 1u << 3; break;
	case 2: *smmu(SMMU_AT + SMMU_IDR1) = 7u << 28 | 8; break;
	case 3: for (unsigned n = 2; n < 16; n++) { *smmu(SMMU_AT + SMMU_SMR(n)) = 1u << 31 | n; } break;
	case 4: *smmu(SMMU_AT + SMMU_IDR1) = 6u << 28 | 2; break;
	case 5: *smmu(CONTEXT_AT(2) + SMMU_CB_SCTLR) = 1; break;
	case 6: tlb_stuck = true; break;
	default: smr_deaf = true; break;
	}
	smmu_writes = 0;
	CHECK(!memory(&at, &dsp, &bytes), "case %u: none: %s", i, log_text);
	CHECK(logged(said[i]), "case %u: said: %s", i, log_text);
	CHECK(i >= 6 ? *smmu(SMMU_AT + SMMU_SMR(2)) == 0x0333 : smmu_writes == 0, "case %u: nothing of it changed (%u written)", i,
	    smmu_writes);
	CHECK(i != 6 || tlb_looks == 101, "a hundred milliseconds of looks, then given up: %u", tlb_looks);
}

/* what the SMMU refused the DSP while it was on is said when it is put back */
static void
smmu_faults_said(void)
{
	uintptr_t at;
	uint64_t dsp;
	uint32_t bytes;

	an_smmu();
	CHECK(memory(&at, &dsp, &bytes), "given");
	*smmu(CONTEXT_AT(2) + SMMU_CB_FSR) = 1u << 1;
	*smmu(CONTEXT_AT(2) + SMMU_CB_FAR) = 0x10008000;
	hakios_audio_dsp_memory_put();
	CHECK(logged("THE SMMU HAS REFUSED A REQUEST: context 2: status 0x2, address 0x10008000"), "said: %s", log_text);
}

/* ---- the DSP's events about the stream -------------------------------------------------------------------- */

/* a write's "done" gives its period back, with an error if its status says one; a refused write too; underflows
 * counted; and what is not the stream's, or not about a write of ours, is somebody else's */
static void
the_streams_events(void)
{
	const uint32_t ok[4] = { 0x1000, 0, 3840, 0 }, failed[4] = { 0x1000, 0, 3840, 2 };

	CHECK(!events(APR_SVC_AFE, 0, ASM_DATA_EVENT_WRITE_DONE_V2, WRITE_TOKEN | 1, ok, 16), "another service's: not taken");
	CHECK(!events(APR_SVC_ASM, 0, ASM_DATA_EVENT_WRITE_DONE_V2, 1, ok, 16), "a write's done without our token: not taken");
	CHECK(written_done == 0 && returned == 0, "nothing counted");
	CHECK(events(APR_SVC_ASM, 0, ASM_DATA_EVENT_WRITE_DONE_V2, WRITE_TOKEN | 3, ok, 16), "period 3 done");
	CHECK(written_done == 1 && returned == 1u << 3 && write_errors == 0, "given back, no error: %#x", returned);
	CHECK(completed_frames == PERIOD_FRAMES, "complete successful period advances the HAL clock");
	CHECK(events(APR_SVC_ASM, 0, ASM_DATA_EVENT_WRITE_DONE_V2, WRITE_TOKEN | 5, failed, 16), "period 5 done, badly");
	CHECK(written_done == 2 && returned == (1u << 3 | 1u << 5) && write_errors == 1, "given back, an error: %u", write_errors);
	CHECK(events(APR_SVC_ASM, 0, ASM_DATA_EVENT_WRITE_DONE_V2, WRITE_TOKEN | 6, failed, 12), "a short one");
	CHECK(write_errors == 2 && (returned & 1u << 6), "missing status is an error, and the period is returned: %u", write_errors);
	CHECK(events(APR_SVC_ASM, 0, APR_BASIC_RSP_RESULT, WRITE_TOKEN | 7, failed, 8) && write_errors == 3 && (returned & 1u << 7),
	    "a write refused outright: an error, and its period back");
	CHECK(!events(APR_SVC_ASM, 0, APR_BASIC_RSP_RESULT, 7, failed, 8) && write_errors == 3, "a command's answer is not ours");
	CHECK(completed_frames == PERIOD_FRAMES, "failed writes do not advance the HAL clock");
	CHECK(events(APR_SVC_ASM, 0, ASM_SESSION_EVENT_RX_UNDERFLOW, 0, ok, 0) && underflows == 1, "an underflow");
	CHECK(!events(APR_SVC_ASM, 0, 0x12345, WRITE_TOKEN, ok, 16) && underflows == 1 && written_done == 4, "anything else: not taken");
}

/* ---- the DSP's answers to the driver's commands ------------------------------------------------------- */

/* done, refused by name, not answered, answered for another command; its own answer when one is waited for */
static void
the_dsps_answers(void)
{
	dsp_will(DSP_RESULT, 0);
	CHECK(command("a command", APR_SVC_ASM, 0x12, 0x100, NULL, 0, 0, NULL) && dsp_heard[0].service == APR_SVC_ASM &&
	    dsp_heard[0].port == 0x12, "done, to the service and port asked");
	CHECK(logged("sound: a command: done"), "said: %s", log_text);
	dsp_will(DSP_RESULT, 13);
	CHECK(!command("a refused one", APR_SVC_AFE, 0, 0x101, NULL, 0, 0, NULL) && logged("a refused one: REFUSED: aborted"),
	    "refused by name: %s", log_text);
	dsp_will(DSP_SILENT, 0);
	CHECK(!command("unanswered", APR_SVC_AFE, 0, 0x102, NULL, 0, 0, NULL) && logged("unanswered (opcode 0x102 to service 4, port 0): NO ANSWER"),
	    "no answer: %s", log_text);
	dsp_will(DSP_ANOTHER_RESULT, 0);
	CHECK(!command("for another", APR_SVC_AFE, 0, 0x103, NULL, 0, 0, NULL) && logged("for another: an answer not expected"),
	    "a result for another command: %s", log_text);
	dsp_will(DSP_OWN_ANSWER, 0);
	CHECK(command("asked", APR_SVC_ADM, 0, 0x200, NULL, 0, 0x201, NULL), "its own answer, waited for");
	dsp_will(DSP_RESULT, 0);
	CHECK(!command("asked again", APR_SVC_ADM, 0, 0x200, NULL, 0, 0x201, NULL), "a good result is not the answer waited for");
	dsp_will(DSP_OWN_ANSWER, 0);
	CHECK(!command("not waited for", APR_SVC_ADM, 0, 0x200, NULL, 0, 0, NULL), "nor an answer to a command that waits for none");
	dsp_will(DSP_OWN_ANSWER, 0);
	CHECK(!command("another's", APR_SVC_ADM, 0, 0x200, NULL, 0, 0x300, NULL), "nor another command's answer");
}

/* sound=0, or none: the DSP's coming up starts nothing and says nothing */
static void
said_off(void)
{
	boot_args = getenv("SOUND_CASE")[0] == '0' ? "sound=0" : "";
	hakios_sound_dsp_up();
	CHECK(!logged("sound:") && level == 0, "nothing said or kept: %s", log_text);
	CHECK(tlmm.phys == 0 && apps_smmu.phys == 0, "nothing looked for: the pins at %#llx, the SMMU at %#llx",
	    (unsigned long long)tlmm.phys, (unsigned long long)apps_smmu.phys);
}

/* a board whose board.dts lists no amplifiers: what the DSP would be told is not for it */
static void
no_amplifiers(void)
{
	board = "phone-cmd";
	found = NULL;
	looked = false;
	boot_args = "sound=1";
	hakios_sound_dsp_up();
	CHECK(logged("sound: disabled: this board's board.dts lists no \"speaker-cs35l41\"") && level == 0, "said: %s", log_text);
}

/*
 * What Darwin writes, through the ring to the periods the DSP plays: each frame's left and right in their
 * places and in order, its loudest sample kept, silence (no more than 8) not taken for sound, no more taken
 * than there is room for, and the indices running on past 2^32.
 */
static void
darwins_frames_through_the_ring(void)
{
	static int16_t periods[4096 * 2 / 2] __attribute__((aligned(4096)));
	const int16_t frames[] = { 100, -200, 300, 5, -5, 7, 30000, -31000 }, quiet[] = { 8, -8, 0, 3 };
	const int16_t *samples = periods;
	bool in_order = true;

	buffer = (vm_offset_t)periods;
	CHECK(darwin_sink(frames, 4) == 4 && ring_head == 4, "four frames taken: head %u", ring_head);
	CHECK(darwin_peak == 31000, "the loudest sample kept: %u", darwin_peak);
	CHECK(last_sound_us != 0, "sound heard");
	period_fill_darwin(0);
	for (unsigned i = 0; i < 4; i++) {
		in_order &= samples[4 * i] == frames[2 * i + 1] && samples[4 * i + 1] == frames[2 * i + 1] &&
		    samples[4 * i + 2] == frames[2 * i] && samples[4 * i + 3] == frames[2 * i];
	}
	CHECK(in_order, "the period has them in slot order: %d %d %d %d", samples[0], samples[1], samples[2], samples[3]);
	CHECK(samples[16] == 0 && samples[4 * PERIOD_FRAMES - 1] == 0, "the rest of the period silence");
	CHECK(ring_tail == 4 && fed_frames == 4 && silent_frames == PERIOD_FRAMES - 4, "tail %u, fed %llu, silent %llu",
	    ring_tail, (unsigned long long)fed_frames, (unsigned long long)silent_frames);

	last_sound_us = 0;
	darwin_peak = 0;
	CHECK(darwin_sink(quiet, 2) == 2 && last_sound_us == 0, "8 and less is silence, not sound");
	darwin_peak = 200;
	CHECK(darwin_sink(frames + 2, 1) == 1 && darwin_peak == 300, "a louder left alone raises the peak: %u", darwin_peak);

	ring_tail = ring_head = 0u - 2;
	CHECK(darwin_sink(frames, 4) == 4 && ring_head == 2, "taken across the wrap: head %u", ring_head);
	period_fill_darwin(1);
	in_order = true;
	for (unsigned i = 0; i < 4; i++) {
		const int16_t *period = periods + 4096 / 2;     /* (a period every 4096 bytes) */
		in_order &= period[4 * i] == frames[2 * i + 1] && period[4 * i + 2] == frames[2 * i];
	}
	CHECK(in_order && ring_tail == 2, "and given out in order across it");

	ring_head = ring_tail + RING_FRAMES - 2;
	CHECK(darwin_sink(frames, 4) == 2 && ring_head == ring_tail + RING_FRAMES, "no more than the room: head %u", ring_head);
}

static void
nabu_tdm_route(void)
{
	struct afe_clock_set clock;
	struct afe_group_tdm group;
	struct afe_tdm port;
	struct afe_slot_mapping slots;

	if (getenv("SOUND_CASE")[0] == '1') {
		for (unsigned i = 0; i < 3; i++) {
			dsp_will(DSP_RESULT, 0);
		}
		dsp_will(DSP_RESULT, 1);
		CHECK(!afe_on() && dsp_asked == 4 && clock_on && group_on && !port_on, "TDM rejection prevents device start");
		afe_off();
		CHECK(dsp_asked == 6 && !clock_on && !group_on, "clock and group released after config rejection");
		return;
	}
	CHECK(afe_on() && dsp_asked == 6, "TDM clock, group, config, slots and port start");
	memcpy(&clock, dsp_heard[0].payload + 28, sizeof(clock));
	memcpy(&group, dsp_heard[1].payload + 28, sizeof(group));
	memcpy(&port, dsp_heard[3].payload + 28, sizeof(port));
	memcpy(&slots, dsp_heard[4].payload + 28, sizeof(slots));
	CHECK(clock.id == 0x206 && clock.hz == 12288000 && clock.attribute == 4 && clock.enable == 1,
	    "QUAT TDM clock");
	CHECK(group.group == 0x9130 && group.ports[0] == 0x9030 && group.ports[1] == 0x9032 &&
	    group.slots == 8 && group.slot_mask == 255 && group.slot_bits == 32 && group.rate == 48000,
	    "QUAT TDM group");
	CHECK(port.channels == 4 && port.bits == 24 && port.sync_mode == 1 && port.sync_source == 1 &&
	    port.invert_sync == 1 && port.data_delay == 1 && port.slot_bits == 32 && port.slots == 8,
	    "QUAT TDM port format");
	CHECK(slots.channels == 4 && slots.offsets[0] == 0 && slots.offsets[1] == 4 &&
	    slots.offsets[2] == 8 && slots.offsets[3] == 12 && slots.offsets[4] == 0xffff,
	    "QUAT TDM channel slots");
	CHECK(dsp_heard[5].opcode == AFE_PORT_CMD_DEVICE_START && dsp_heard[5].payload[0] == 0x30 &&
	    dsp_heard[5].payload[1] == 0x90, "QUAT TDM start");
	afe_off();
	CHECK(dsp_asked == 9 && !port_on && !clock_on && !group_on, "QUAT TDM stop");
}

static void
nabu_quad_pcm(void)
{
	static int16_t samples[4096 / 2] __attribute__((aligned(4096)));
	const int16_t stereo[] = { 100, -200, 300, -400 };
	const int16_t quad[] = { -200, -200, 100, 100, -400, -400, 300, 300 };
	buffer = (vm_offset_t)samples;
	memset(samples, 0x55, sizeof(samples));
	CHECK(darwin_sink(stereo, 2) == 2, "stereo frames queued");
	period_fill_darwin(0);
	CHECK(!memcmp(samples, quad, sizeof(quad)), "TDM slot order TR, BR, TL, BL");
	CHECK(samples[8] == 0 && samples[4 * PERIOD_FRAMES - 1] == 0 &&
	    samples[4 * PERIOD_FRAMES] == 0x5555, "quad period padded with silence within its page");
	CHECK(cs35l41_volume_value(0) == ((0x800 - 96) << 3) &&
	    cs35l41_volume_value(CS35_DEFAULT_BELOW) == ((0x800 - 108) << 3) &&
	    cs35l41_volume_value(UINT32_MAX) == CS35_MUTE, "default level, loudness ceiling and mute");
}

static void
nabu_tiled_pins(void)
{
	static const uint32_t offsets[256] = { [92] = 0x4000, [137] = 0x1000, [138] = 0x2000, [140] = 0x3000 };
	static const struct hakios_board fixture = {
		.features = HAKIOS_HAS_SPEAKER_CS35L41,
		.pins = { .tlmm = 0x03000000, .size = TEST_TLMM_SIZE, .offsets = offsets },
		.cs35l41 = { .sda = 98, .scl = 99, .reset = 92, .sound_pin = {137, 138, 140}, .sound_function = {1, 2, 3} },
	};

	found = &fixture;
	looked = true;
	boot_args = "sound=2";
	hakios_sound_dsp_up();
	CHECK(level == 0 && !running && !reset_held && !dsp_asked && tlmm.base == 0, "unsupported levels leave hardware alone");
	start();
	for (unsigned i = 1; i <= 4; i++) {
		pin_regs[0x400 * i] = 0x55;
		pin_regs[0x400 * i + 1] = 2;
	}
	pins_on();
	for (unsigned i = 1; i <= 3; i++) {
		CHECK((pin_regs[0x400 * i] >> 2 & 0xf) == i && written_cfg[i] == 1, "mux at tile offset %u", i);
	}
	CHECK(reset_held && (pin_regs[0x1000] & CFG_OUTPUT) && pin_regs[0x1001] == 0, "low shared reset");
	CHECK(written_cfg[137] == 0 && written_cfg[92] == 0, "linear GPIO registers untouched");
	CHECK(!cs35l41_prepare() && !cs35_ready && pin_regs[0x1001] == 0,
	    "stuck I2C bus returns the four amplifiers to reset");
	pins_off();
	for (unsigned i = 1; i <= 4; i++) {
		CHECK(pin_regs[0x400 * i] == 0x55 && pin_regs[0x400 * i + 1] == 2, "pin %u restored", i);
	}
	CHECK(!reset_held, "shared reset restored");

	pins_on();
	hakios_sound_quiesce();
	CHECK(!cs35l41_prepare(), "quiesced amplifiers cannot be initialized again");
	pins_off();
	CHECK(!reset_held && (pin_regs[0x1000] & CFG_OUTPUT) && pin_regs[0x1001] == 0,
	    "pin teardown keeps shared reset low after quiesce");
}

/* ---- the amplifiers on their bus ---------------------------------------------------------------------------- */

static unsigned
said_times(const char *text)
{
	unsigned times = 0;

	for (const char *at = log_text; (at = strstr(at, text)) != NULL; at += strlen(text)) {
		times++;
	}
	return times;
}

/* a status of all ones is the bus failing, not the amplifiers: no fault kept of theirs, and they start again */
static void
amps_all_ones(void)
{
	start();
	amps_on_bus = true;
	pins_on();
	CHECK(cs35l41_prepare() && cs35l41_power(true) && cs35l41_healthy(), "up and well: %s", log_text);
	amps_glitch = true;
	CHECK(!cs35l41_healthy() && !cs35_hw_fault && !cs35_ready, "all ones: unwell, held in reset, no fault of theirs");
	CHECK(logged("bus failure (IRQ1 0xffffffff, RAW3 0xffffffff, rd 0/0)"), "said as unread: %s", log_text);
	amps_glitch = false;
	CHECK(speaker_start() && cs35_on, "started again: %s", log_text);
}

static void *
watcher(void *unused __unused)
{
	watch();
	return NULL;
}

static void
play_until(const char *text, unsigned times)
{
	for (uint64_t began = now_us(); said_times(text) < times && now_us() - began < 10000000; sleep_ms(10)) {
		last_sound_us = now_us();
	}
}

/* ... and the watcher that finds them so while they play starts them again, rather than giving them up */
static void
amps_all_ones_watched(void)
{
	pthread_t thread;

	start();
	amps_on_bus = true;
	pins_on();
	below = CS35_DEFAULT_BELOW;
	CHECK(pthread_create(&thread, NULL, watcher, NULL) == 0, "a watcher");
	play_until("the amplifiers are up", 1);
	CHECK(said_times("the amplifiers are up") == 1, "up: %s", log_text);
	amps_glitch = true;
	play_until("amplifiers failed while playing (1/5); will restart", 1);
	amps_glitch = false;
	play_until("the amplifiers are up", 2);
	stopping = true;
	pthread_join(thread, NULL);
	CHECK(logged("amplifiers failed while playing (1/5); will restart") && !cs35_hw_fault, "a retry, no fault: %s", log_text);
	CHECK(logged("the amplifiers were started 2 times") && !logged("given up on"), "up again, not given up: %s", log_text);
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); unsigned cases; } scenarios[] = {
		{ "the_boards_pins", the_boards_pins, 1 }, { "the_clock_watched_at_the_boards_pins", the_clock_watched_at_the_boards_pins, 1 },
		{ "not_at_the_first_phones", not_at_the_first_phones, 1 }, { "no_frames", no_frames, 1 },
		{ "smmu_set_up", smmu_set_up, 1 }, { "smmu_let_through", smmu_let_through, 1 },
		{ "smmu_left_alone", smmu_left_alone, 8 }, { "smmu_faults_said", smmu_faults_said, 1 },
		{ "the_streams_events", the_streams_events, 1 }, { "the_dsps_answers", the_dsps_answers, 1 },
		{ "darwins_frames_through_the_ring", darwins_frames_through_the_ring, 1 }, { "said_off", said_off, 2 },
		{ "no_amplifiers", no_amplifiers, 1 },
		{ "nabu_tdm_route", nabu_tdm_route, 2 }, { "nabu_quad_pcm", nabu_quad_pcm, 1 }, { "nabu_tiled_pins", nabu_tiled_pins, 1 },
		{ "amps_all_ones", amps_all_ones, 1 }, { "amps_all_ones_watched", amps_all_ones_watched, 1 },
	};
	char name[64];
	const char *colon;

	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			for (unsigned c = 0; c < scenarios[i].cases; c++) {
				if (scenarios[i].cases == 1) {
					printf("%s\n", scenarios[i].name);
				} else {
					printf("%s:%u\n", scenarios[i].name, c);
				}
			}
		}
		return 0;
	}
	snprintf(name, sizeof(name), "%s", argv[1]);
	if ((colon = strchr(argv[1], ':')) != NULL) {
		name[colon - argv[1]] = 0;
		setenv("SOUND_CASE", colon + 1, 1);
	}
	board = "phone-keys";
	found = &test_board;
	looked = true;
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(name, scenarios[i].name) == 0) {
			if (freopen("/dev/null", "w", stdout) == NULL) {
				return 2;
			}
			scenarios[i].run();
			fprintf(stderr, "%-36s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
