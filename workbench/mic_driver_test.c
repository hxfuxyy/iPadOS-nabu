#include "fakekernel.h"

extern char log_text[];

/* ---- registers: memory that keeps what is written, and where writes went ------------------------------ */

#define CELLS   4096
static struct { uint64_t address; uint32_t value; } cells[CELLS];
static unsigned cell_count;
static uint64_t writes[CELLS];
static unsigned write_count;
#define NGD_MODEL_BASE 0x171c1000u
static struct {
	bool capability, reject, wrong_reply;
	uint32_t tx[5];
	unsigned words;
} ngd_model;
static struct {
	bool enabled;
	uint8_t page;
	uint16_t stuck_reg;
	uint8_t registers[0x1000];
	uint8_t ifd_registers[0x200];
} tavil_model;

static uint32_t *
cell(uint64_t address)
{
	for (unsigned i = 0; i < cell_count; i++) {
		if (cells[i].address == address) {
			return &cells[i].value;
		}
	}
	if (cell_count == CELLS) {
		abort();
	}
	cells[cell_count].address = address;
	return &cells[cell_count++].value;
}

static void
tavil_model_message(uint32_t word)
{
	uint32_t header = *cell(NGD_MODEL_BASE + 0x30);
	uint32_t *irq = cell(NGD_MODEL_BASE + 0x14);
	uint8_t code = (header >> 8) & 0x7f;
	bool ifd = (uint8_t)(header >> 16) == 0xce;
	uint16_t element = code == 0x60 ? (uint16_t)word : (uint16_t)((header >> 24) | (word & 0xff) << 8);
	uint16_t index = (element >> 4) - 0x800;
	uint16_t reg = ((uint16_t)tavil_model.page << 8) | index;
	uint8_t *registers = ifd ? tavil_model.ifd_registers : tavil_model.registers;

	*irq |= 1u << 31;
	if (ifd) {
		reg = index;
	}
	if (code == 0x60) {
		*cell(NGD_MODEL_BASE + 0x70) = 0x6405 | (header & 0xff000000);
		*cell(NGD_MODEL_BASE + 0x74) = registers[reg];
		*irq |= 1u << 30;
	} else if (code == 0x68 && !ifd && index == 0) {
		tavil_model.page = word >> 8;
	} else if (code == 0x68 && reg != tavil_model.stuck_reg) {
		registers[reg] = word >> 8;
	}
}

/* ---- the TX SoundWire master, where a scenario wants it: its link, its command FIFO and a device's registers - */

#define SWR             0x04230000u     /* the made-up SoC's tx-swr */
static struct {
	bool modelled, answers, wrong_id, fifo_full, reads_unanswered;
	unsigned answer_after;                  /* an answer comes after that many looks at the FIFO's status */
	bool linked;
	uint32_t answer;                        /* the read FIFO's word, while one waits there */
	bool waiting;
	uint8_t device_reg[16][0x10000];        /* what each device's registers hold */
	uint16_t stuck_reg;                     /* a register that keeps none of what is written (0: none) */
	unsigned status_reads, fifo_status_reads, fifo_reads, commands, slave_status_reads;
	uint8_t ids[32];                        /* the ids reads were sent with */
	unsigned id_count;
} swr;

static bool
swr_model_rd(uint64_t address, uint32_t *value)
{
	if (!swr.modelled || address < SWR || address >= SWR + 0x2000) {
		return false;
	}
	switch ((uint32_t)(address - SWR)) {
	case 0x0014:                            /* COMP_STATUS */
		swr.status_reads++;
		*value = swr.linked;
		return true;
	case 0x030c:                            /* CMD_FIFO_STATUS: [12:8] commands queued, [20:16] answers waiting */
		swr.fifo_status_reads++;
		if (swr.answer_after > 0) {
			swr.answer_after--;
		}
		*value = (swr.fifo_full ? 16u << 8 : 0) | (swr.waiting && swr.answer_after == 0 ? 1u << 16 : 0);
		return true;
	case 0x0318:                            /* CMD_FIFO_RD_FIFO */
		swr.fifo_reads++;
		*value = swr.answer;
		swr.waiting = false;
		return true;
	}
	return false;
}

static void
swr_model_wr(uint64_t address, uint32_t value)
{
	uint8_t device = value >> 20 & 0xf, id = value >> 16 & 0xf;
	uint16_t reg = (uint16_t)value;

	if (!swr.modelled || address < SWR || address >= SWR + 0x2000) {
		return;
	}
	switch ((uint32_t)(address - SWR)) {
	case 0x0004:                            /* COMP_CFG: 3, on; the link comes up if anybody is on the bus */
		swr.linked = value == 3 && swr.answers;
		break;
	case 0x0300:                            /* CMD_FIFO_WR_CMD */
		swr.commands++;
		if (reg != swr.stuck_reg || reg == 0) {
			swr.device_reg[device][reg] = (uint8_t)(value >> 24);
		}
		break;
	case 0x0304:                            /* CMD_FIFO_RD_CMD */
		swr.commands++;
		if (swr.id_count < 32) {
			swr.ids[swr.id_count++] = id;
		}
		if (swr.answers && !swr.reads_unanswered) {
			swr.answer = swr.device_reg[device][reg] | (uint32_t)(swr.wrong_id ? (id + 1) & 0xf : id) << 8;
			swr.waiting = true;
		}
		break;
	}
}

uint32_t
hakios_test_rd(vm_offset_t address)
{
	uint32_t value;

	swr.slave_status_reads += address == SWR + 0x1090;     /* (MCP_SLV_STATUS, modelled or not) */
	return swr_model_rd(address, &value) ? value : *cell(address);
}

void
hakios_test_wr(vm_offset_t address, uint32_t value)
{
	swr_model_wr(address, value);
	*cell(address) = value;
	switch (address) {
	case NGD_MODEL_BASE:
		if ((value & 1) && ngd_model.capability) {
			*cell(NGD_MODEL_BASE + 0x70) = 0xc3;
			*cell(NGD_MODEL_BASE + 0x14) |= 1u << 30;
		}
		break;
	case NGD_MODEL_BASE + 0x18:
		*cell(NGD_MODEL_BASE + 0x14) &= ~value;
		break;
	case NGD_MODEL_BASE + 0x30:
	case NGD_MODEL_BASE + 0x34:
	case NGD_MODEL_BASE + 0x38:
		if (tavil_model.enabled && address == NGD_MODEL_BASE + 0x34) {
			tavil_model_message(value);
			break;
		}
		if (ngd_model.words < 5) {
			ngd_model.tx[ngd_model.words++] = value;
		}
		if (ngd_model.words == 2) {
			*cell(NGD_MODEL_BASE + 0x14) |= 1u << (ngd_model.reject ? 25 : 31);
			if (!ngd_model.reject) {
				*cell(NGD_MODEL_BASE + 4) |= 2;
			}
		}
		if (ngd_model.words == 5) {
			*cell(NGD_MODEL_BASE + 0x14) |= 3u << 30;
			*cell(NGD_MODEL_BASE + 0x70) = 0x01ff0ecb;
			*cell(NGD_MODEL_BASE + 0x74) = ngd_model.wrong_reply ? 0x02500200 : 0x02500100;
			*cell(NGD_MODEL_BASE + 0x78) = 0x002a0217;
		}
		break;
	}
	if (write_count < CELLS) {
		writes[write_count++] = address;
	}
}

static unsigned
written(uint64_t address)
{
	unsigned n = 0;

	for (unsigned i = 0; i < write_count; i++) {
		n += writes[i] == address;
	}
	return n;
}

vm_offset_t ml_io_map(vm_offset_t phys, vm_size_t size __unused) { return phys; }
vm_offset_t ml_io_map_unmappable(vm_offset_t phys __unused, vm_size_t size __unused, unsigned int flags __unused) { return 0; }
void hakios_rpmh_lock(void) { }
void hakios_rpmh_unlock(void) { }

#pragma GCC diagnostic ignored "-Wformat"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define KERNEL 1
#define HAKIOS_MMIO_TEST 1
#include "board/board.c"
#define get mic_get
#include "board/mic.c"
#undef get
#undef printf

/* ---- the audio DSP: answers as a scenario tells it to, and what it was asked -------------------------- */

enum dsp_answer { DSP_SILENT, DSP_RESULT, DSP_OWN_ANSWER, DSP_ANOTHER_RESULT, DSP_SHORT_RESULT };
static struct { bool put; enum dsp_answer how; uint32_t status, word; } dsp_script[16];
static unsigned dsp_asked;
static struct { uint32_t opcode, length, words[13]; } dsp_heard[16];

/* the next command's answer: as the scenario put it, or "done" when it put none */
static void
dsp_will(enum dsp_answer how, uint32_t status, uint32_t word)
{
	static unsigned put;

	dsp_script[put].put = true;
	dsp_script[put].how = how;
	dsp_script[put].status = status;
	dsp_script[put].word = word;
	put++;
}

bool
hakios_adsp_apr(uint8_t service __unused, uint16_t port __unused, uint32_t token __unused, uint32_t opcode,
    const void *payload, uint32_t length, uint32_t wait_ms __unused, struct hakios_apr_answer *answer)
{
	unsigned n = dsp_asked++ % 16;

	dsp_heard[n].opcode = opcode;
	dsp_heard[n].length = length;
	memset(dsp_heard[n].words, 0, sizeof(dsp_heard[n].words));
	if (payload != NULL) {
		memcpy(dsp_heard[n].words, payload, length < sizeof(dsp_heard[n].words) ? length : sizeof(dsp_heard[n].words));
	}
	memset(answer, 0, sizeof(*answer));
	switch (dsp_script[n].put ? dsp_script[n].how : DSP_RESULT) {
	case DSP_SILENT:
		return false;
	case DSP_RESULT:
	case DSP_ANOTHER_RESULT:
	case DSP_SHORT_RESULT:
		answer->opcode = APR_BASIC_RSP_RESULT;
		answer->length = dsp_script[n].how == DSP_SHORT_RESULT ? 4 : 8;
		answer->words[0] = dsp_script[n].how == DSP_ANOTHER_RESULT ? opcode + 1 : opcode;
		answer->words[1] = dsp_script[n].status;
		return true;
	case DSP_OWN_ANSWER:
		answer->opcode = opcode + 1;    /* (the vote's answer is the request's opcode and one) */
		answer->length = 4;
		answer->words[0] = dsp_script[n].word;
		return true;
	}
	return false;
}
void hakios_adsp_apr_events_second(hakios_apr_events_t handler __unused) { }
bool hakios_audio_dsp_memory(uintptr_t *memory __unused, uint64_t *dsp_address __unused, uint32_t *bytes __unused) { return false; }
void hakios_audio_dsp_memory_put(void) { }
bool hakios_audio_recording_mic(void) { return false; }
void hakios_audio_record_fed(const int16_t *frames __unused, uint32_t count __unused) { }
void hakios_haptic_pretend(uint32_t peak __unused) { }

static bool qmi_server_present;
static unsigned qmi_asked, qmi_fail_at;
static uint32_t qmi_lookup_service, qmi_lookup_version_instance;
static struct { int size; uint8_t bytes[32]; } qmi_requests[3];

bool
hakios_adsp_qmi_server(uint32_t service, uint32_t version_instance, uint32_t *node, uint32_t *port)
{
	qmi_lookup_service = service;
	qmi_lookup_version_instance = version_instance;
	*node = 5;
	*port = 26;
	return qmi_server_present;
}

int
hakios_adsp_qmi_request(uint32_t node, uint32_t port, uint16_t message, const struct qmi_elem_info *request_ei,
    const void *request, const struct qmi_elem_info *response_ei, void *response)
{
	unsigned i = qmi_asked++;
	uint8_t reply[] = { QMI_RESPONSE, 1, 0, (uint8_t)message, 0, 7, 0, 2, 4, 0, 0, 0, 0, 0 };

	if (i >= sizeof(qmi_requests) / sizeof(qmi_requests[0]) || node != 5 || port != 26) {
		return EINVAL;
	}
	qmi_requests[i].size = hakios_qmi_encode(QMI_REQUEST, message, 1, request_ei, request, qmi_requests[i].bytes,
	    sizeof(qmi_requests[i].bytes));
	if (qmi_fail_at == i + 1) {
		return ETIMEDOUT;
	}
	return hakios_qmi_decode(reply, sizeof(reply), response_ei, response) == sizeof(reply) ? 0 : EINVAL;
}

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static void
nabu_slimbus_format(void)
{
	static const uint32_t expected[] = {
		0x00244001, 0, 0, 0,
		0x0001020c, 0x00010212, 24,
		1, 0x00100000, 0x00010000, 134, 0, 48000,
	};

	CHECK(nabu_set_slimbus_format(), "DSP accepts the SLIMbus format");
	CHECK(dsp_asked == 1 && dsp_heard[0].opcode == 0x000100ef, "only set the AFE port format");
	CHECK(dsp_heard[0].length == sizeof(expected) && memcmp(dsp_heard[0].words, expected, sizeof(expected)) == 0,
	    "SLIMBUS_0_TX mono PCM format and Tavil TX6 channel map");
	CHECK(write_count == 0, "the codec and controller registers were untouched");
}

static void
nabu_slimbus_opt_in(void)
{
	board = "nabu";
	boot_args = "";
	hakios_mic_dsp_up();
	CHECK(fake_threads_started == 0 && dsp_asked == 0, "no default capture or SoundWire probe on Nabu");
	boot_args = "mic=4";
	hakios_mic_dsp_up();
	hakios_mic_dsp_down();
	CHECK(fake_threads_started == 1 && slimbus_probe, "Nabu mic=4 opts in to the SLIMbus probe");
}

static void
nabu_tavil_top_mic(void)
{
	tavil_model.enabled = true;
	tavil_model.registers[0x0622] = 0x10;
	tavil_model.registers[0x0a93] = 0x03;
	CHECK(nabu_tavil_adc(NGD_MODEL_BASE, 0xcf), "%s", log_text);
	CHECK(tavil_model.registers[0x0606] == 0, "leave the reset SIDO source selected");
	CHECK(tavil_model.registers[0x0671] == 0xfa, "MICBIAS3 test bank uses the vendor initialization");
	CHECK(tavil_model.registers[0x0625] == 0x50, "AMIC1 gets 1800 mV from MICBIAS3");
	CHECK(tavil_model.registers[0x0622] == 0x10, "MICBIAS1 remains disabled");
	CHECK((tavil_model.registers[0x060e] & 0x9f) == 0x88 && !(tavil_model.registers[0x060f] & 0x40),
	    "ADC1 enabled with sample hold released");
	CHECK((tavil_model.registers[0x0a91] & 0x3f) == 0x24 && !(tavil_model.registers[0x0a93] & 1),
	    "DEC6 is powered and unmuted with the vendor PATH_CFG1 setting");
	tavil_model.registers[0x0625] = 0;
	tavil_model.stuck_reg = 0x0625;
	CHECK(!nabu_tavil_adc(NGD_MODEL_BASE, 0xcf), "an acknowledged write with wrong bias readback cannot start capture");
	uint8_t recovery = 0;
	CHECK(nabu_tavil_write(NGD_MODEL_BASE, 0xce, 0x1f6, 2) &&
	    nabu_tavil_read_window(NGD_MODEL_BASE, 0xce, 0x1f6, &recovery) && recovery == 2,
	    "IFD TX6 recovery uses the full unpaged offset");
}

static void
nabu_slimbus_short_ack(void)
{
	dsp_will(DSP_SHORT_RESULT, 0, 0);
	CHECK(!nabu_set_slimbus_format(), "short ACK rejected");
	CHECK(dsp_asked == 1, "only set the AFE port format");
	CHECK(strstr(log_text, "an answer not expected") != NULL,
	    "%s", log_text);
}

static void
nabu_ngd_power_probe(void)
{
	static const uint8_t select[] = { 0, 1, 0, 0x20, 0, 14, 0, 1, 4, 0, 0, 0, 0, 0, 0x10, 4, 0, 2, 0, 0, 0 };
	static const uint8_t active[] = { 0, 1, 0, 0x21, 0, 7, 0, 1, 4, 0, 2, 0, 0, 0 };
	static const uint8_t inactive[] = { 0, 1, 0, 0x21, 0, 7, 0, 1, 4, 0, 1, 0, 0, 0 };

	qmi_server_present = true;
	*cell(0x171c0000) = 0x00020000;
	*cell(0x171c1004) = 2;
	nabu_probe_slimbus_ngd();
	CHECK(qmi_lookup_service == 0x301 && qmi_lookup_version_instance == 1, "SLIMbus service v1 instance 0");
	CHECK(qmi_asked == 3, "select, vote active, vote inactive");
	CHECK(qmi_requests[0].size == sizeof(select) && memcmp(qmi_requests[0].bytes, select, sizeof(select)) == 0,
	    "select instance 0 with remote master");
	CHECK(qmi_requests[1].size == sizeof(active) && memcmp(qmi_requests[1].bytes, active, sizeof(active)) == 0, "vote active");
	CHECK(qmi_requests[2].size == sizeof(inactive) && memcmp(qmi_requests[2].bytes, inactive, sizeof(inactive)) == 0,
	    "return vote inactive");
	CHECK(strstr(log_text, "version 0x2 status 0x2, logical address assigned") != NULL && write_count == 0, "%s", log_text);
}

static void
nabu_ngd_power_timeout(void)
{
	qmi_server_present = true;
	qmi_fail_at = 2;
	nabu_probe_slimbus_ngd();
	CHECK(qmi_asked == 3 && qmi_requests[2].bytes[10] == 1, "retract a vote whose reply may have been lost");
	CHECK(cell_count == 0 && write_count == 0, "the clocked registers are off limits without an active ACK");
}

static void
nabu_ngd_no_service(void)
{
	nabu_probe_slimbus_ngd();
	CHECK(qmi_asked == 0 && cell_count == 0 && write_count == 0, "no endpoint or MMIO without a service announcement");
}

static void
nabu_ngd_pio_setup(void)
{
	qmi_server_present = true;
	level = 3;
	*cell(0x171c0000) = 0x02020000;
	*cell(NGD_MODEL_BASE + 4) = 0x40c;
	*cell(NGD_MODEL_BASE + 8) = 0x55;
}

static void
nabu_ngd_pio_restored(void)
{
	CHECK(*cell(NGD_MODEL_BASE) == 0 && *cell(NGD_MODEL_BASE + 8) == 0x55, "PIO registers are restored after the probe");
	CHECK(written(NGD_MODEL_BASE + 0x10) == 0, "the IRQ enable is untouched");
	CHECK(qmi_asked == 3 && qmi_requests[2].bytes[10] == 1, "return the active vote");
}

static void
nabu_ngd_pio_success(void)
{
	static const uint32_t expected[] = { 0xd9ff01c7, 0x000101c5, 0x01ff0d4a, 0x02500100, 0x00000217 };

	nabu_ngd_pio_setup();
	ngd_model.capability = true;
	nabu_probe_slimbus_ngd();
	CHECK(ngd_model.words == 5 && memcmp(ngd_model.tx, expected, sizeof(expected)) == 0, "satellite and address query wire packets");
	CHECK(strstr(log_text, "Nabu Tavil PGD logical address 0x2a") != NULL, "%s", log_text);
	nabu_ngd_pio_restored();
}

static void
nabu_ngd_pio_no_capability(void)
{
	nabu_ngd_pio_setup();
	nabu_probe_slimbus_ngd();
	CHECK(ngd_model.words == 0 && strstr(log_text, "MASTER_CAPABILITY timed out") != NULL, "%s", log_text);
	nabu_ngd_pio_restored();
}

static void
nabu_ngd_pio_busy(void)
{
	nabu_ngd_pio_setup();
	*cell(NGD_MODEL_BASE) = 3;
	nabu_probe_slimbus_ngd();
	CHECK(write_count == 0 && strstr(log_text, "controller in use") != NULL, "%s", log_text);
	CHECK(qmi_asked == 3 && qmi_requests[2].bytes[10] == 1, "return the active vote");
}

static void
nabu_ngd_pio_nack(void)
{
	nabu_ngd_pio_setup();
	ngd_model.capability = ngd_model.reject = true;
	nabu_probe_slimbus_ngd();
	CHECK(ngd_model.words == 2 && strstr(log_text, "NGD TX 0x1 rejected") != NULL, "%s", log_text);
	nabu_ngd_pio_restored();
}

static void
nabu_ngd_pio_mismatched_reply(void)
{
	nabu_ngd_pio_setup();
	ngd_model.capability = ngd_model.wrong_reply = true;
	nabu_probe_slimbus_ngd();
	CHECK(ngd_model.words == 5 && strstr(log_text, "address reply has unexpected device or address") != NULL &&
	    strstr(log_text, "Nabu Tavil PGD logical address") == NULL, "%s", log_text);
	nabu_ngd_pio_restored();
}

/* the made-up SoC's (workbench/devices/phone-keys/soc.dtsi) */
#define LPI             0x043c0000u
#define LPI_SLEW        0x0455a000u
#define HCTL_REGISTER   0x042a90b0u

/* ---- scenarios ---------------------------------------------------------------------------------------- */

/* the SoundWire pins set up are the SoC file's, their slew fields its, and no other of the subsystem's pins */
static void
the_socs_pins(void)
{
	static const unsigned pins[] = { 3, 4, 5 }, fields[] = { 8, 10, 12 };

	blocks_from_board();
	*cell(LPI_SLEW) = 0xffffffff;
	CHECK(pins_on(), "set up: %s", log_text);
	for (unsigned pin = 0; pin < 16; pin++) {
		bool ours = pin >= 3 && pin <= 5;

		CHECK(written(LPI + 0x1000 * pin) == ours && written(LPI + 0x1000 * pin + 4) == ours, "pin %u: %u, %u", pin,
		    written(LPI + 0x1000 * pin), written(LPI + 0x1000 * pin + 4));
	}
	for (unsigned i = 0; i < 3; i++) {
		CHECK((*cell(LPI + 0x1000 * pins[i]) >> 2 & 0xf) == 1, "pin %u's function: %#x", pins[i], *cell(LPI + 0x1000 * pins[i]));
		CHECK((*cell(LPI_SLEW) >> fields[i] & 3) == 1, "pin %u's slew field at bit %u: %#x", pins[i], fields[i], *cell(LPI_SLEW));
	}
	CHECK((*cell(LPI_SLEW) & ~(0x3fu << 8)) == ~(0x3fu << 8), "no other slew field changed: %#x", *cell(LPI_SLEW));
	pins_restore();
	CHECK(*cell(LPI_SLEW) == 0xffffffff, "put back as found: %#x", *cell(LPI_SLEW));
}

/* the hardware control register is the one tx-swr-hctl names: its bit 1 cleared, and put back as found */
static void
the_socs_hctl(void)
{
	blocks_from_board();
	*cell(HCTL_REGISTER) = 0x3;
	(void)master_on();              /* (no link comes up: nothing answers on the bus) */
	CHECK(written(HCTL_REGISTER) == 1 && *cell(HCTL_REGISTER) == 0x1, "bit 1 cleared there: %u writes, %#x",
	    written(HCTL_REGISTER), *cell(HCTL_REGISTER));
	CHECK(written(HCTL_REGISTER & ~0xfffu) == 0 && written(HCTL_REGISTER - 0xb0 + 0xa8) == 0, "not at the page's start, "
	    "nor where an SM7325 has it");
	master_off();
	CHECK(written(HCTL_REGISTER) == 2 && *cell(HCTL_REGISTER) == 0x3, "put back as found: %#x", *cell(HCTL_REGISTER));
}

/* ---- the DSP's answers to the driver's commands ------------------------------------------------------- */

/* "done", a refusal by name (and by none, past the names known), no answer, an answer to something else */
static void
the_dsps_answers(void)
{
	dsp_will(DSP_RESULT, 0, 0);
	CHECK(command("a command", APR_SVC_AFE, 0x100, NULL, 0, 0, NULL), "done is done");
	CHECK(strstr(log_text, "mic: a command: done") != NULL, "said: %s", log_text);
	dsp_will(DSP_RESULT, 2, 0);
	CHECK(!command("a refused one", APR_SVC_AFE, 0x101, NULL, 0, 0, NULL) &&
	    strstr(log_text, "a refused one: REFUSED: bad parameter") != NULL, "refused, by name: %s", log_text);
	dsp_will(DSP_RESULT, 20, 0);
	CHECK(!command("the last name", APR_SVC_AFE, 0x102, NULL, 0, 0, NULL) &&
	    strstr(log_text, "the last name: REFUSED: not there") != NULL, "the last of the names: %s", log_text);
	dsp_will(DSP_RESULT, 21, 0);
	CHECK(!command("past the names", APR_SVC_AFE, 0x103, NULL, 0, 0, NULL) &&
	    strstr(log_text, "past the names: REFUSED: an error this does not know") != NULL, "past them: %s", log_text);
	dsp_will(DSP_SILENT, 0, 0);
	CHECK(!command("unanswered", APR_SVC_AFE, 0x104, NULL, 0, 0, NULL) &&
	    strstr(log_text, "unanswered (opcode 0x104): NO ANSWER") != NULL, "no answer: %s", log_text);
	dsp_will(DSP_ANOTHER_RESULT, 0, 0);
	CHECK(!command("answered for another", APR_SVC_AFE, 0x105, NULL, 0, 0, NULL) &&
	    strstr(log_text, "answered for another: an answer not expected") != NULL, "a result for another command: %s", log_text);
}

/* a command whose answer is its own: that answer, not a result, even a good one; and not another's */
static void
an_answer_of_its_own(void)
{
	struct hakios_apr_answer answer;

	dsp_will(DSP_OWN_ANSWER, 0, 7);
	CHECK(command("asked", APR_SVC_AFE, 0x200, NULL, 0, 0x201, &answer) && answer.words[0] == 7, "its answer");
	dsp_will(DSP_RESULT, 0, 0);
	CHECK(!command("asked again", APR_SVC_AFE, 0x200, NULL, 0, 0x201, &answer), "a good result is not the answer asked for");
	dsp_will(DSP_OWN_ANSWER, 0, 7);
	CHECK(!command("asked another", APR_SVC_AFE, 0x200, NULL, 0, 0x300, &answer), "nor another command's answer");
	dsp_will(DSP_OWN_ANSWER, 0, 7);
	CHECK(!command("answered unasked", APR_SVC_AFE, 0x200, NULL, 0, 0, &answer), "nor an answer to a command that waits for none");
}

/* the two votes, the handle each is given and given back with; the second not asked for once the first is refused */
static void
the_votes(void)
{
	dsp_will(DSP_OWN_ANSWER, 0, 11);
	dsp_will(DSP_OWN_ANSWER, 0, 12);
	CHECK(clocks_on(), "on: %s", log_text);
	CHECK(dsp_asked == 4 && dsp_heard[0].opcode == AFE_CMD_REMOTE_LPASS_CORE_HW_VOTE_REQUEST && dsp_heard[0].words[0] == 3 &&
	    dsp_heard[1].words[0] == 4 && dsp_heard[2].opcode == AFE_SVC_CMD_SET_PARAM, "the votes, then the clocks: %u asked",
	    dsp_asked);
	clocks_off();
	CHECK(dsp_asked == 8, "two clocks off and two votes given back: %u", dsp_asked);
	CHECK(dsp_heard[6].opcode == AFE_CMD_REMOTE_LPASS_CORE_HW_DEVOTE_REQUEST && dsp_heard[6].words[0] == 4 &&
	    dsp_heard[6].words[1] == 12 && dsp_heard[7].words[0] == 3 && dsp_heard[7].words[1] == 11,
	    "each block's, with its handle: %u %u, %u %u", dsp_heard[6].words[0], dsp_heard[6].words[1], dsp_heard[7].words[0],
	    dsp_heard[7].words[1]);
	clocks_off();
	CHECK(dsp_asked == 8, "off again: nothing more (%u)", dsp_asked);
}

static void
the_first_vote_refused(void)
{
	dsp_will(DSP_RESULT, 3, 0);
	CHECK(!clocks_on(), "not on");
	CHECK(dsp_asked == 1, "the second vote not asked for: %u", dsp_asked);
	clocks_off();
	CHECK(dsp_asked == 1, "nothing to give back: %u", dsp_asked);
}

/* ---- the SoundWire master -------------------------------------------------------------------------------- */

/* the link comes up: the frame is 50 rows and 2 columns at 48 frames a sync, the FIFO's retries and its flag set */
static void
the_link_up(void)
{
	blocks_from_board();
	swr.modelled = swr.answers = true;
	CHECK(master_on(), "on: %s", log_text);
	CHECK(*cell(SWR + 0x101c) == (1u << 3 | 47u << 16), "MCP_FRAME_CTRL_BANK0: %#x", *cell(SWR + 0x101c));
	CHECK((*cell(SWR + 0x1048) & 0x3e0000) == 0x3e0000, "31 pings: %#x", *cell(SWR + 0x1048));
	CHECK(*cell(SWR + 0x0314) == 0x80000003, "CMD_FIFO_CFG: %#x", *cell(SWR + 0x0314));
	CHECK(written(SWR + 0x0008) == 2, "reset twice, as Android does: %u", written(SWR + 0x0008));
	CHECK(strstr(log_text, "the SoundWire link IS UP") != NULL, "said");
	master_off();
	CHECK(*cell(SWR + 0x0004) == 0 && *cell(SWR + 0x0204) == 0 && written(SWR + 0x0008) == 3, "off, interrupts off, reset");
}

/* nobody on the bus: a hundred looks, about 50 ms, and no more */
static void
the_link_down(void)
{
	blocks_from_board();
	swr.modelled = true;
	CHECK(!master_on(), "not on");
	CHECK(swr.status_reads == 101, "COMP_STATUS read %u times (a hundred looks and once to say it)", swr.status_reads);
	CHECK(strstr(log_text, "the SoundWire link DID NOT COME UP") != NULL, "said: %s", log_text);
	CHECK(written(SWR + 0x0314) == 1, "the FIFO's flag not set on a link that is not there");
}

/* a register of a device read over the bus, each read with the next id, 1 to 14 and then 0 */
static void
reads_over_the_bus(void)
{
	uint8_t value = 0;

	blocks_from_board();
	swr.modelled = swr.answers = true;
	CHECK(master_on(), "on");
	swr.device_reg[2][0x41] = 0x5a;
	for (unsigned i = 0; i < 17; i++) {
		CHECK(swr_read(2, 0x41, &value) && value == 0x5a, "read %u: %#x", i, value);
	}
	for (unsigned i = 0; i < 17; i++) {
		CHECK(swr.ids[i] == (i + 1) % 15, "read %u went with id %u", i, swr.ids[i]);
	}
	CHECK(swr_write(2, 0x41, 0x33, 0) && swr.device_reg[2][0x41] == 0x33, "a write: %#x", swr.device_reg[2][0x41]);
}

/* an answer with another read's id is not this read's: four of them, and it is said */
static void
an_answer_for_another_read(void)
{
	uint8_t value = 0;

	blocks_from_board();
	swr.modelled = swr.answers = swr.wrong_id = true;
	CHECK(master_on(), "on");
	CHECK(!swr_read(2, 0x41, &value), "no value");
	CHECK(swr.fifo_reads == 4, "the read FIFO looked at %u times", swr.fifo_reads);
	CHECK(strstr(log_text, "device 2 register 0x41: no answer") != NULL, "said: %s", log_text);
}

/* an answer a while after the read: waited for, and the read FIFO looked at once, when it is there */
static void
an_answer_a_while_after(void)
{
	uint8_t value = 0;

	blocks_from_board();
	swr.modelled = swr.answers = true;
	CHECK(master_on(), "on");
	swr.device_reg[2][0x41] = 0x5a;
	swr.answer_after = 5;
	swr.fifo_status_reads = 0;
	CHECK(swr_read(2, 0x41, &value) && value == 0x5a, "read: %#x", value);
	CHECK(swr.fifo_reads == 1 && swr.fifo_status_reads == 5, "the FIFO read %u times, its status %u", swr.fifo_reads,
	    swr.fifo_status_reads);
}

/* no answer at all: twenty looks at the FIFO's status for each of four tries, then it is said */
static void
no_answer_at_all(void)
{
	uint8_t value = 0;

	blocks_from_board();
	swr.modelled = swr.answers = swr.reads_unanswered = true;
	CHECK(master_on(), "on");
	swr.fifo_status_reads = 0;
	CHECK(!swr_read(2, 0x41, &value), "no value");
	CHECK(swr.fifo_status_reads == 4 * 20 + 1 && swr.fifo_reads == 4, "the status looked at %u times, the FIFO %u",
	    swr.fifo_status_reads, swr.fifo_reads);
}

/* a full command FIFO is waited for, twenty looks, and the command written then */
static void
a_full_fifo(void)
{
	blocks_from_board();
	swr.modelled = swr.answers = true;
	CHECK(master_on(), "on");
	swr.fifo_full = true;
	swr.fifo_status_reads = 0;
	CHECK(swr_write(2, 0x41, 0x33, 0), "written");
	CHECK(swr.fifo_status_reads == 20 && swr.commands == 1, "%u looks, %u commands", swr.fifo_status_reads, swr.commands);
}

/* ---- the codec, on the bus ------------------------------------------------------------------------------- */

#define CODEC_ID        0x000d01170223ull       /* the WCD938x's TX device */

/* what the master's enumerator says is device d: its ID, and its status (0 gone, 1 attached, 2 alert) */
static void
enumerated(uint8_t d, uint64_t id, uint32_t status)
{
	*cell(SWR + 0x0530 + 8 * d) = (uint32_t)id;
	*cell(SWR + 0x0534 + 8 * d) = (uint32_t)(id >> 32);
	*cell(SWR + 0x1090) = (*cell(SWR + 0x1090) & ~(3u << 2 * d)) | status << 2 * d;
}

/* the codec's TX device among others on the bus: found by its ID, attached or asking for attention */
static void
the_codec_found(void)
{
	blocks_from_board();
	enumerated(1, 0x000d01170224ull, 1);            /* its RX device */
	enumerated(4, CODEC_ID, 1);
	CHECK(codec_wait() == 4, "device 4: %s", log_text);
	enumerated(4, CODEC_ID, 2);
	CHECK(codec_wait() == 4, "asking for attention, still found");
	enumerated(4, CODEC_ID, 0);
	enumerated(5, CODEC_ID | 0x1000000000000ull, 1);       /* (the ID's top bits are not the part's: 48 bits are) */
	CHECK(codec_wait() == 5, "by the 48 bits of its ID");
}

/* not on the bus: some 200 ms, then what the master has seen, the devices it has an ID of */
static void
the_codec_not_there(void)
{
	blocks_from_board();
	enumerated(1, 0x000d01170224ull, 1);
	enumerated(4, CODEC_ID, 0);                     /* (seen once, gone) */
	CHECK(codec_wait() == 0, "none");
	CHECK(swr.slave_status_reads == 200 * 11 + 1, "two hundred looks at each of the 11 devices, and once to say it: %u",
	    swr.slave_status_reads);
	CHECK(strstr(log_text, "did not show up") != NULL && strstr(log_text, "device 1: ID 0xd01170224") != NULL &&
	    strstr(log_text, "device 4: ID 0xd01170223") != NULL && strstr(log_text, "device 2:") == NULL, "said: %s", log_text);
}

/* a codec whose registers hold something else than what is wanted, set up as wcd938x_init_reg() sets one up */
static void
codec(void)
{
	blocks_from_board();
	swr.modelled = swr.answers = true;
	CHECK(master_on(), "on");
	codec_device = 4;
	memset(swr.device_reg[4], 0xa5, sizeof(swr.device_reg[4]));
	swr.device_reg[4][0x34ce] = 0x05;               /* EFUSE_REG_30 */
}

static void
the_codec_set_up(void)
{
	static const struct { uint16_t reg; uint8_t mask, value; } wanted[] = {
		{ 0x3474, 0xff, 0x00 }, { 0x3475, 0xff, 0x00 }, { 0x3476, 0xff, 0x00 },         /* INTR_LEVEL_0..2 */
		{ 0x3022, 0x3f, 35 }, { 0x3023, 0x3f, 35 }, { 0x3025, 0x3f, 35 }, { 0x3026, 0x3f, 35 }, /* MICB1..4: 2750 mV */
		{ 0x3103, 0xce, 0xca },                         /* SLEEP_CTL: 0x80, 0x40, the efuse's 5 << 1 */
		{ 0x312a, 0x10, 0x00 }, { 0x3029, 0xf0, 0x80 }, /* LDORXTX_CONFIG, BIAS_VBG_FINE_ADJ */
		{ 0x3001, 0xc0, 0x80 },                         /* ANA_BIAS: 0x40 set and taken away again */
		{ 0x3132, 0xf0, 0x00 }, { 0x3140, 0x1f, 0x15 }, { 0x3141, 0x1f, 0x15 }, { 0x30dd, 0xc0, 0x80 },
		{ 0x345b, 0x02, 0x02 }, { 0x31e1, 0xff, 0x14 }, { 0x31df, 0x1f, 0x08 },
		{ 0x34d0, 0xff, 0x55 }, { 0x34d1, 0xff, 0x44 }, { 0x34d2, 0xff, 0x11 }, { 0x34d3, 0xff, 0x00 }, { 0x34d4, 0xff, 0x00 },
		{ 0x306b, 0xe0, 0xe0 }, { 0x306e, 0xe0, 0xe0 }, { 0x3071, 0xe0, 0xe0 }, { 0x3074, 0xe0, 0xe0 },
		{ 0x308f, 0x01, 0x00 }, { 0x30e2, 0xc0, 0x00 },
	};

	codec();
	CHECK(codec_init(), "set up: %s", log_text);
	for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++) {
		uint8_t now = swr.device_reg[4][wanted[i].reg];

		CHECK((now & wanted[i].mask) == wanted[i].value && (now & ~wanted[i].mask) == (0xa5 & ~wanted[i].mask),
		    "%#x: %#x, its bits %#x wanted %#x and the others left", wanted[i].reg, now, wanted[i].mask, wanted[i].value);
	}
	CHECK(strstr(log_text, "(efuse 30: 0x5)") != NULL, "the efuse said");
}

/* a register that holds what is wanted already is read, not written */
static void
the_codec_left_as_it_is(void)
{
	unsigned before;

	codec();
	swr.device_reg[4][0x3022] = 0xa3;               /* MICB1 at 2750 mV already */
	before = swr.commands;
	CHECK(codec_bits(0x3022, 0x3f, 35) && swr.commands == before + 1, "one read, no write: %u", swr.commands - before);
	CHECK(codec_bits(0x3022, 0x3f, 36) && swr.commands == before + 4 && swr.device_reg[4][0x3022] == 0xa4,
	    "then a read, a write and its read back: %u, %#x", swr.commands - before - 1, swr.device_reg[4][0x3022]);
}

/* a register that does not take what is written stops it there: nothing after it is written */
static void
the_codec_does_not_take_it(void)
{
	codec();
	swr.stuck_reg = 0x3023;                         /* MICB2 */
	CHECK(!codec_init(), "not set up");
	CHECK(strstr(log_text, "the codec's 0x3023 <- 0xa3, but it reads 0xa5: STOPPING HERE") != NULL, "said: %s", log_text);
	CHECK(swr.device_reg[4][0x3022] == 0xa3 && swr.device_reg[4][0x3025] == 0xa5 && swr.device_reg[4][0x3103] == 0xa5,
	    "MICB1 written, MICB3 and SLEEP_CTL not");
	CHECK(!codec_put(0x3474, 1, 0) && !codec_bits(0x3474, 1, 1), "nothing more, once stopped");
}

/* ---- the run's lines, said again at its end (hakios_mic_quiesce()) ------------------------------------- */

static unsigned
occurrences(const char *text)
{
	unsigned n = 0;

	for (const char *at = log_text; (at = strstr(at, text)) != NULL; at++) {
		n++;
	}
	return n;
}

/* nothing said: nothing said again, not even that this is the run's lines */
static void
nothing_to_say_again(void)
{
	hakios_mic_quiesce();
	CHECK(log_text[0] == 0, "the log: \"%s\"", log_text);
}

/* every line again, after a "> ", each on a line of its own: one without its newline, or empty, gets one */
static void
the_run_said_again(void)
{
	say("mic: first\n");
	say("mic: no newline");
	say("%s", "");
	say("mic: last\n");
	hakios_mic_quiesce();
	CHECK(strstr(log_text, "mic: what happened in this run, again:\n> mic: first\n> mic: no newline\n> \n> mic: last\n") != NULL &&
	    strcmp(log_text + strlen(log_text) - strlen("> mic: last\n"), "> mic: last\n") == 0, "the log: \"%s\"", log_text);
}

/* more lines than are kept: the latest of them, oldest first */
static void
the_latest_lines_said_again(void)
{
	char last[32];

	for (unsigned i = 0; i < KEPT_LINES + 50; i++) {
		say("mic: line %u\n", i);
	}
	hakios_mic_quiesce();
	snprintf(last, sizeof(last), "> mic: line %u\n", KEPT_LINES + 49);
	CHECK(occurrences("> mic: line ") == KEPT_LINES, "%u lines said again", occurrences("> mic: line "));
	CHECK(occurrences("> mic: line 49\n") == 0 && occurrences("again:\n> mic: line 50\n") == 1, "from the 51st on");
	CHECK(strcmp(log_text + strlen(log_text) - strlen(last), last) == 0, "to the last: %s", log_text + strlen(log_text) - 40);
}

/* ---- the ring Darwin's audio server reads (/dev/hakios-mic) ---- */

static int16_t heard[RING_FRAMES], got[RING_FRAMES];
static uint64_t put_so_far;

/* `count' more frames heard: each the number of the frame it is (mod 32768) */
static void
hear(uint32_t count)
{
	int16_t samples[1000];

	while (count > 0) {
		uint32_t n = count < 1000 ? count : 1000;

		for (uint32_t i = 0; i < n; i++) {
			samples[i] = (int16_t)((put_so_far + i) & 0x7fff);
		}
		ring_put(samples, n);
		put_so_far += n;
		count -= n;
	}
}

/* what a read of `frames' gives, in frames; whether they run on one from the other from `first' */
static uint32_t
read_frames(uint32_t frames, int first, bool *in_order)
{
	struct uio uio = { .base = (char *)got, .resid = frames * 2, .to_kernel = false };
	uint32_t n;

	mic_dev_read(0, &uio, 0);
	n = (uint32_t)(frames * 2 - uio.resid) / 2;
	*in_order = true;
	for (uint32_t i = 0; i < n; i++) {
		*in_order &= got[i] == (int16_t)((first + (int)i) & 0x7fff);
	}
	return n;
}

/*
 * Nothing is given until 40 ms are there; then what has come, in order, the reader kept 40 ms behind; a read
 * that finds too little takes it all and waits for 40 ms again; more than 100 ms waiting, and the oldest
 * is skipped; frames run on across the ring's end.
 */
static void
the_ring_darwin_reads(void)
{
	uint64_t skipped;
	bool in_order;

	ring = heard;
	mic_dev_open(0, 0, 0, NULL);
	capture_session = mic_current_session();
	hear(1000);
	CHECK(read_frames(480, 0, &in_order) == 0, "nothing before 40 ms are there");
	hear(1000);
	CHECK(read_frames(480, 0, &in_order) == 480 && in_order, "then from the first frame, in order");
	CHECK(read_frames(0, 0, &in_order) == 0, "a read of nothing is nothing");
	CHECK(read_frames(2000, 480, &in_order) == 1520 && in_order && ring_dry == 1, "too little: all of it, once dry (%llu)",
	    (unsigned long long)ring_dry);
	hear(1000);
	CHECK(read_frames(480, 2000, &in_order) == 0, "and nothing again until 40 ms are there");
	hear(5000);
	CHECK(read_frames(480, 8000 - RING_KEEP, &in_order) == 480 && in_order && ring_skipped == 6000 - RING_KEEP,
	    "more than 100 ms waiting: the oldest skipped, the reader 40 ms behind (%llu skipped)", (unsigned long long)ring_skipped);
	hear(16384 - 8000 + 1000);      /* (frames 15464 to 17383 waiting: across the ring's end) */
	CHECK(read_frames(RING_KEEP, 17384 - RING_KEEP, &in_order) == RING_KEEP && in_order, "across the ring's end, in order");
	CHECK(ring_dry == 1, "a read of just what was there did not run dry (%llu)", (unsigned long long)ring_dry);
	skipped = ring_skipped;
	hear(RING_MOST);
	CHECK(read_frames(480, 17384, &in_order) == 480 && in_order && ring_skipped == skipped,
	    "100 ms waiting, and not more: nothing skipped (%llu)", (unsigned long long)(ring_skipped - skipped));
}

static void
mic_session_reopen(void)
{
	bool in_order;

	ring = heard;
	mic_dev_open(0, 0, 0, NULL);
	capture_session = mic_current_session();
	hear(2000);
	CHECK(read_frames(480, 0, &in_order) == 480 && in_order, "first session has its frames");
	mic_dev_close(0, 0, 0, NULL);
	CHECK(read_frames(480, 480, &in_order) == 0, "closed device has no frames");
	mic_dev_open(0, 0, 0, NULL);
	CHECK(!mic_capture_requested(), "a quick reopen cancels the old DSP capture");
	hear(1000);
	CHECK(read_frames(480, 0, &in_order) == 0, "old queued and late frames both discarded");
	capture_session = mic_current_session();
	hear(2000);
	CHECK(read_frames(480, 3000, &in_order) == 480 && in_order, "new session has only post-reopen samples");
	mic_dev_open(0, 0, 0, NULL);
	CHECK(mic_capture_requested() && read_frames(480, 3480, &in_order) == 480 && in_order,
	    "another open while active preserves the cursor");
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } scenarios[] = {
		{ "nabu_slimbus_format", nabu_slimbus_format },
		{ "nabu_tavil_top_mic", nabu_tavil_top_mic },
		{ "nabu_slimbus_opt_in", nabu_slimbus_opt_in },
		{ "nabu_slimbus_short_ack", nabu_slimbus_short_ack },
		{ "nabu_ngd_power_probe", nabu_ngd_power_probe }, { "nabu_ngd_power_timeout", nabu_ngd_power_timeout },
		{ "nabu_ngd_no_service", nabu_ngd_no_service },
		{ "nabu_ngd_pio_success", nabu_ngd_pio_success }, { "nabu_ngd_pio_no_capability", nabu_ngd_pio_no_capability },
		{ "nabu_ngd_pio_busy", nabu_ngd_pio_busy }, { "nabu_ngd_pio_nack", nabu_ngd_pio_nack },
		{ "nabu_ngd_pio_mismatched_reply", nabu_ngd_pio_mismatched_reply },
		{ "the_socs_pins", the_socs_pins }, { "the_socs_hctl", the_socs_hctl },
		{ "nothing_to_say_again", nothing_to_say_again }, { "the_run_said_again", the_run_said_again },
		{ "the_latest_lines_said_again", the_latest_lines_said_again }, { "the_dsps_answers", the_dsps_answers },
		{ "an_answer_of_its_own", an_answer_of_its_own }, { "the_votes", the_votes },
		{ "the_first_vote_refused", the_first_vote_refused }, { "the_link_up", the_link_up }, { "the_link_down", the_link_down },
		{ "reads_over_the_bus", reads_over_the_bus }, { "an_answer_for_another_read", an_answer_for_another_read },
		{ "a_full_fifo", a_full_fifo }, { "an_answer_a_while_after", an_answer_a_while_after }, { "no_answer_at_all", no_answer_at_all }, { "the_codec_found", the_codec_found }, { "the_codec_not_there", the_codec_not_there },
		{ "the_codec_set_up", the_codec_set_up }, { "the_codec_left_as_it_is", the_codec_left_as_it_is },
		{ "the_codec_does_not_take_it", the_codec_does_not_take_it }, { "the_ring_darwin_reads", the_ring_darwin_reads },
		{ "mic_session_reopen", mic_session_reopen },
	};

	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	board = "phone-keys";
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			if (freopen("/dev/null", "w", stdout) == NULL) {
				return 2;
			}
			scenarios[i].run();
			fprintf(stderr, "%-24s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
