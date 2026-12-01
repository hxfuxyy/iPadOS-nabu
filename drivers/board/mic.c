#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <libkern/OSAtomic.h>
#include <kern/kalloc.h>
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/board/audio.h>
#include <sys/board/input.h>
#include <sys/board/qmi.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "cache.h"
#include "board.h"
#include "time.h"

static LCK_GRP_DECLARE(mic_lock_group, "hakios-mic");
static LCK_MTX_DECLARE(mic_lock, &mic_lock_group);      /* what is asked for, and given back */

static uint32_t level;
static bool running;
static bool slimbus_probe;
static volatile bool stopping;                  /* the run ends (hakios_mic_dsp_down()) */

static int say(const char *format, ...) __printflike(1, 2);

/*
 * Every line is kept as well, and all of them said again at the run's end (hakios_mic_quiesce()):
 * the log of a run keeps its beginning and its end, and this happens in between.
 */
#define KEPT_LINES              400
static char kept[KEPT_LINES][168];
static unsigned kept_count;

static int
say(const char *format, ...)
{
	char line[400];
	va_list list;
	int length;

	va_start(list, format);
	length = vsnprintf(line, sizeof(line), format, list);
	va_end(list);
	for (const char *c = line; *c != 0; c++) {
		loader_log_putc(*c);
	}
	printf("%s", line);
	strlcpy(kept[kept_count++ % KEPT_LINES], line, sizeof(kept[0]));
	return length;
}

/* A line that says all went as it should: not said again in Darwin's later recordings (mic=4), where it is the same each time. */
static bool quiet;
#define note(...)       do { if (!quiet) { say(__VA_ARGS__); } } while (0)

void
hakios_mic_quiesce(void)
{
	if (kept_count == 0) {
		return;
	}
	for (const char *c = "mic: what happened in this run, again:\n"; *c != 0; c++) {
		loader_log_putc(*c);
	}
	for (unsigned i = kept_count > KEPT_LINES ? kept_count - KEPT_LINES : 0; i < kept_count; i++) {
		loader_log_putc('>');
		loader_log_putc(' ');
		const char *line = kept[i % KEPT_LINES];
		size_t length = strlen(line);

		for (const char *c = line; *c != 0; c++) {
			loader_log_putc(*c);
		}
		if (length == 0 || line[length - 1] != '\n') {
			loader_log_putc('\n');
		}
	}
}

#define HAKIOS_MMIO_EXACT
#include "mmio.h"

#define HAKIOS_TLMM nabu_tlmm
static vm_offset_t nabu_tlmm;
#include "tlmm.h"
#include "cmd_db.h"
#include "rpmh.h"

static bool broken;                     /* a write that did not read back: nothing more is written, all is undone */
static char last_write[120] = "nothing written";

struct block {
	const char *name;
	uint32_t phys, size;
	vm_offset_t base;
};

static uint32_t
get(struct block *b, const char *name, uint32_t offset)
{
	uint32_t value;

	if (b->base == 0) {
		b->base = ml_io_map(b->phys, b->size);
	}
	value = rd(b->base + offset);
	note("mic: %s %s (%#x) = %#x\n", b->name, name, b->phys + offset, value);
	return value;
}

/*
 * A register written (and read back, unless `check' is 0: some bits clear themselves). A write that
 * does not read back as written (in the bits of `check') stops the bring-up.
 */
static bool
put(struct block *b, const char *name, uint32_t offset, uint32_t value, uint32_t check)
{
	uint32_t back;

	if (broken) {
		return false;
	}
	if (b->base == 0) {
		b->base = ml_io_map(b->phys, b->size);
	}
	snprintf(last_write, sizeof(last_write), "%#x to %s %s (%#x)", value, b->name, name, b->phys + offset);
	wr(b->base + offset, value);
	back = rd(b->base + offset);
	if ((back & check) != (value & check)) {
		say("mic: %s %s (%#x) <- %#x, but it reads %#x: STOPPING HERE\n", b->name, name, b->phys + offset, value, back);
		broken = true;
		return false;
	}
	note("mic: %s %s (%#x) <- %#x%s\n", b->name, name, b->phys + offset, value, check ? ", reads back" : "");
	return true;
}

/* only the bits of `mask' changed */
static bool
put_bits(struct block *b, const char *name, uint32_t offset, uint32_t mask, uint32_t value)
{
	uint32_t now;

	if (b->base == 0) {
		b->base = ml_io_map(b->phys, b->size);
	}
	now = rd(b->base + offset);
	return put(b, name, offset, (now & ~mask) | (value & mask), mask);
}

/* ---- the DSP: votes and clocks ------------------------------------------------------------------- */

#define APR_SVC_AFE                             4
#define APR_BASIC_RSP_RESULT                    0x000110e8u
#define APR_WAIT_MS                             1000
#define AFE_SVC_CMD_SET_PARAM                   0x000100f3u
#define AFE_MODULE_CLOCK_SET                    0x0001028fu
#define AFE_PARAM_ID_CLOCK_SET                  0x00010290u
#define AFE_CMD_REMOTE_LPASS_CORE_HW_VOTE_REQUEST       0x000100f4u
#define AFE_CMD_RSP_REMOTE_LPASS_CORE_HW_VOTE_REQUEST   0x000100f5u
#define AFE_CMD_REMOTE_LPASS_CORE_HW_DEVOTE_REQUEST     0x000100f6u
#define LPASS_HW_MACRO_BLOCK                    3
#define LPASS_HW_DCODEC_BLOCK                   4
#define CLOCK_TX_CORE                           0x30c
#define CLOCK_TX_NPL                            0x30d
#define CLOCK_HZ                                19200000
#define CLOCK_COUPLE_NO                         1

static bool
command(const char *what, uint8_t service, uint32_t opcode, const void *payload, uint32_t length, uint32_t wanted,
    struct hakios_apr_answer *answer)
{
	struct hakios_apr_answer local;

	if (answer == NULL) {
		answer = &local;
	}
	if (!hakios_adsp_apr(service, 0, 0, opcode, payload, length, APR_WAIT_MS, answer)) {
		say("mic: %s (opcode %#x): NO ANSWER\n", what, opcode);
		return false;
	}
	if (answer->opcode == APR_BASIC_RSP_RESULT && answer->length >= 8 && answer->words[0] == opcode) {
		if (answer->words[1] == 0) {
			note("mic: %s: done\n", what);
		} else {
			say("mic: %s: REFUSED: %s\n", what, hakios_apr_status_name(answer->words[1]));
		}
		return answer->words[1] == 0 && wanted == 0;
	}
	if (wanted != 0 && answer->opcode == wanted) {
		return true;
	}
	say("mic: %s: an answer not expected: opcode %#x, %u bytes: %#x %#x\n", what, answer->opcode, answer->length,
	    answer->words[0], answer->words[1]);
	return false;
}

struct afe_param {
	uint32_t module, param;
	uint16_t size, reserved;
} __attribute__((packed));

struct afe_clock_set {
	uint32_t version, id, hz;
	uint16_t attribute, root;
	uint32_t enable;
} __attribute__((packed));

static bool
afe_service_param(const char *what, uint32_t module, uint32_t param, const void *data, uint16_t size)
{
	uint8_t packet[16 + sizeof(struct afe_param) + 64];
	uint32_t *head = (uint32_t *)packet;
	struct afe_param *p = (struct afe_param *)(packet + 16);

	bzero(packet, sizeof(packet));
	head[0] = (uint32_t)sizeof(*p) + size;          /* payload size; address 0 and handle 0: in band */
	p->module = module;
	p->param = param;
	p->size = size;
	memcpy(packet + 16 + sizeof(*p), data, size);
	return command(what, APR_SVC_AFE, AFE_SVC_CMD_SET_PARAM, packet, 16 + (uint32_t)sizeof(*p) + size, 0, NULL);
}

static bool
afe_clock(const char *what, uint32_t id, bool on)
{
	struct afe_clock_set clock = { 1, id, CLOCK_HZ, CLOCK_COUPLE_NO, 0, on };

	return afe_service_param(what, AFE_MODULE_CLOCK_SET, AFE_PARAM_ID_CLOCK_SET, &clock, sizeof(clock));
}

static uint32_t vote_handle[5];
static bool voted[5], core_clock, npl_clock;

static bool
vote(uint32_t block, const char *client)
{
	struct {
		uint32_t block;
		char client[8];
	} __attribute__((packed)) request = { block, { 0 } };
	struct hakios_apr_answer answer;
	char what[80];

	strlcpy(request.client, client, sizeof(request.client));
	snprintf(what, sizeof(what), "the LPASS's vote for block %u (\"%s\")", block, client);
	if (!command(what, APR_SVC_AFE, AFE_CMD_REMOTE_LPASS_CORE_HW_VOTE_REQUEST, &request, sizeof(request),
	    AFE_CMD_RSP_REMOTE_LPASS_CORE_HW_VOTE_REQUEST, &answer)) {
		return false;
	}
	vote_handle[block] = answer.words[0];
	voted[block] = true;
	say("mic: %s: given, handle %u\n", what, vote_handle[block]);
	return true;
}

static void
devote(uint32_t block)
{
	uint32_t request[2] = { block, vote_handle[block] };
	char what[64];

	if (!voted[block]) {
		return;
	}
	snprintf(what, sizeof(what), "the LPASS's vote for block %u, given back", block);
	(void)command(what, APR_SVC_AFE, AFE_CMD_REMOTE_LPASS_CORE_HW_DEVOTE_REQUEST, request, sizeof(request), 0, NULL);
	voted[block] = false;
}

static bool
clocks_on(void)
{
	if (!vote(LPASS_HW_MACRO_BLOCK, "LPASS_HW_MACRO") || !vote(LPASS_HW_DCODEC_BLOCK, "LPASS_HW_DCODEC")) {
		return false;
	}
	core_clock = afe_clock("the TX macro's core clock (0x30c) at 19.2 MHz, on", CLOCK_TX_CORE, true);
	if (!core_clock) {
		return false;
	}
	npl_clock = afe_clock("the TX macro's NPL clock (0x30d) at 19.2 MHz, on", CLOCK_TX_NPL, true);
	return npl_clock;
}

static void
clocks_off(void)
{
	if (npl_clock) {
		(void)afe_clock("the TX macro's NPL clock, off", CLOCK_TX_NPL, false);
		npl_clock = false;
	}
	if (core_clock) {
		(void)afe_clock("the TX macro's core clock, off", CLOCK_TX_CORE, false);
		core_clock = false;
	}
	devote(LPASS_HW_DCODEC_BLOCK);
	devote(LPASS_HW_MACRO_BLOCK);
}

/* ---- the blocks, read ------------------------------------------------------------------------------ */

/* (where each is: the SoC file's lpass { }, at the start) */
static struct block tx_macro = { "the TX macro", 0, 0x1000 };
static struct block va_macro = { "the VA macro", 0, 0x1000 };
static struct block tx_swr = { "the TX SoundWire master", 0, 0x2000 };
static struct block tx_hctl = { "the TX SoundWire master's HCTL", 0, 0x1000 };        /* the page of its register ... */
#define HCTL                    (hakios_board()->lpass.tx_swr_hctl & 0xfffu)            /* ... and where in it that is */
static struct block lpi = { "the LPASS pins", 0, 0x10000 };
static struct block tlmm = { "the pin controller", 0, 0x100000 };       /* where: the SoC file's pins { }, at the start */
/* the TX SoundWire's pins (the SoC file's lpass { } swr-tx-pins): the clock without a pull, the data lines pulled down */
#define SWR_PINS                (hakios_board()->lpass.swr_tx_pin_count)
#define SWR_PIN(i)              ((unsigned)hakios_board()->lpass.swr_tx_pins[i])
#define SWR_SLEW_BIT(i)         ((unsigned)hakios_board()->lpass.swr_tx_slew[i])
#define SWR_PULL(i)             ((i) == 0 ? 0u : 2u)

/* The codec's reset: which of the SoC's pins it is on is the board's mic { } (the codec node's reset-gpios). */
#define RESET_PIN               ((uint32_t)hakios_board()->mic.codec_reset)
#define TLMM_CFG_RESET          (0x1000 * RESET_PIN)
#define TLMM_IO_RESET           (0x1000 * RESET_PIN + 4)

/* "gpio83 " and what is said of it (for one line at a time: the text is the last asked for) */
static const char *
reset_name(const char *what)
{
	static char name[64];

	snprintf(name, sizeof(name), "gpio%u %s", RESET_PIN, what);
	return name;
}

static void
look(void)
{
	static const struct { const char *name; uint32_t offset; } tx[] = {
		{ "MCLK_CONTROL", 0x000 }, { "FS_CNT_CONTROL", 0x004 }, { "SWR_CONTROL", 0x008 }, { "TOP_CFG0", 0x080 },
		{ "SWR_CTRL", 0x088 }, { "FREQ_MCLK", 0x090 }, { "SWR_AMIC0_CTL", 0x0d0 }, { "SWR_AMIC1_CTL", 0x0d4 },
	}, va[] = {
		{ "MCLK_CONTROL", 0x000 }, { "FS_CNT_CONTROL", 0x004 }, { "TOP_CFG0", 0x080 },
	}, swr[] = {
		{ "COMP_HW_VERSION", 0x000 }, { "COMP_CFG", 0x004 }, { "COMP_STATUS", 0x014 }, { "COMP_PARAMS", 0x100 },
		{ "COMP_MASTER_ID", 0x104 }, { "INTERRUPT_STATUS", 0x200 }, { "ENUMERATOR_CFG", 0x500 },
		{ "ENUMERATOR_STATUS", 0x504 }, { "MCP_FRAME_CTRL_BANK0", 0x101c }, { "MCP_BUS_CTRL", 0x1044 },
		{ "MCP_CFG", 0x1048 }, { "MCP_STATUS", 0x104c }, { "MCP_SLV_STATUS", 0x1090 },
	};
	for (size_t i = 0; i < sizeof(tx) / sizeof(tx[0]); i++) {
		(void)get(&tx_macro, tx[i].name, tx[i].offset);
	}
	for (size_t i = 0; i < sizeof(va) / sizeof(va[0]); i++) {
		(void)get(&va_macro, va[i].name, va[i].offset);
	}
	for (unsigned i = 0; i < SWR_PINS; i++) {
		char name[48];

		snprintf(name, sizeof(name), "gpio%u config (SoundWire TX)", SWR_PIN(i));
		(void)get(&lpi, name, 0x1000 * SWR_PIN(i));
		snprintf(name, sizeof(name), "gpio%u in/out", SWR_PIN(i));
		(void)get(&lpi, name, 0x1000 * SWR_PIN(i) + 4);
	}
	(void)get(&tlmm, reset_name("config (the codec's reset)"), TLMM_CFG_RESET);
	(void)get(&tlmm, reset_name("in/out"), TLMM_IO_RESET);
	/* (last: the master is a block of its own, and not yet known; with its version above 1.5.1 the votes are all it needs) */
	for (size_t i = 0; i < sizeof(swr) / sizeof(swr[0]); i++) {
		(void)get(&tx_swr, swr[i].name, swr[i].offset);
	}
	(void)get(&tx_hctl, "HCTL", HCTL);
}

/* ---- the codec's reset, the master's pins ------------------------------------------------------------ */

static uint32_t found_reset_cfg, found_reset_io;
static bool reset_taken;

static bool
reset_release(void)
{
	if (tlmm.base == 0) {
		tlmm.base = ml_io_map(tlmm.phys, tlmm.size);
	}
	found_reset_cfg = rd(tlmm.base + TLMM_CFG_RESET);
	found_reset_io = rd(tlmm.base + TLMM_IO_RESET);
	reset_taken = true;
	/* the sleep state: gpio, 16 mA, no pull, output low; 20 us; the active state: output high */
	if (!put(&tlmm, reset_name("out (the codec's reset)"), TLMM_IO_RESET, 0, 2) ||
	    !put(&tlmm, reset_name("config: gpio, 16 mA, no pull, output"), TLMM_CFG_RESET, 0x3c0, 0x3ff)) {
		return false;
	}
	spin_us(30);
	if (!put(&tlmm, reset_name("out: high (the codec out of reset)"), TLMM_IO_RESET, 2, 2)) {
		return false;
	}
	spin_us(30);
	return true;
}

static void
reset_restore(void)
{
	if (!reset_taken) {
		return;
	}
	broken = false;         /* (putting back is done whatever went before) */
	(void)put(&tlmm, reset_name("out: low (the codec in reset)"), TLMM_IO_RESET, 0, 2);
	(void)put(&tlmm, reset_name("config, as it was found"), TLMM_CFG_RESET, found_reset_cfg, 0x3ff);
	(void)put(&tlmm, reset_name("out, as it was found"), TLMM_IO_RESET, found_reset_io & 2, 2);
	reset_taken = false;
}

static struct block lpi_slew = { "the LPASS pins' slew rates", 0, 0x1000 };     /* where: the SoC file's lpass { } */
static uint32_t found_pin_cfg[4], found_pin_dir[4], found_slew, slew_mask;   /* (the slew bits the pins have) */
static bool pins_taken;

/* where each block is: the SoC file's pins { } and lpass { } */
static void
blocks_from_board(void)
{
	tlmm.phys = hakios_board()->pins.tlmm;
	tx_macro.phys = hakios_board()->lpass.tx_macro;
	va_macro.phys = hakios_board()->lpass.va_macro;
	tx_swr.phys = hakios_board()->lpass.tx_swr;
	tx_hctl.phys = hakios_board()->lpass.tx_swr_hctl & ~0xfffu;
	lpi.phys = hakios_board()->lpass.lpi;
	lpi_slew.phys = hakios_board()->lpass.lpi_slew;
}

static bool
pins_on(void)
{
	uint32_t slew;

	if (lpi.base == 0) {
		lpi.base = ml_io_map(lpi.phys, lpi.size);
	}
	if (lpi_slew.base == 0) {
		lpi_slew.base = ml_io_map(lpi_slew.phys, lpi_slew.size);
	}
	for (unsigned i = 0; i < SWR_PINS; i++) {
		found_pin_cfg[i] = rd(lpi.base + 0x1000 * SWR_PIN(i));
		found_pin_dir[i] = rd(lpi.base + 0x1000 * SWR_PIN(i) + 4);
	}
	found_slew = rd(lpi_slew.base);
	pins_taken = true;
	slew = found_slew;
	for (unsigned i = 0; i < SWR_PINS; i++) {
		slew = (slew & ~(3u << SWR_SLEW_BIT(i))) | (1u << SWR_SLEW_BIT(i));
		slew_mask |= 3u << SWR_SLEW_BIT(i);
	}
	if (!put(&lpi_slew, "slew rates: 1 for the SoundWire's pins", 0, slew, slew_mask)) {
		return false;
	}
	for (unsigned i = 0; i < SWR_PINS; i++) {
		/* [1:0] pull, [5:2] function, [8:6] drive (mA / 2 - 1), [9] output: function 1, 2 mA, not an output */
		uint32_t cfg = (found_pin_cfg[i] & ~0x3ffu) | SWR_PULL(i) | 1u << 2;

		if (!put(&lpi, i == 0 ? "the SoundWire TX clock's pin" : "a SoundWire TX data pin", 0x1000 * SWR_PIN(i), cfg, 0x3ff) ||
		    !put(&lpi, "its direction: in", 0x1000 * SWR_PIN(i) + 4, 0, 2)) {
			return false;
		}
	}
	return true;
}

static void
pins_restore(void)
{
	if (!pins_taken) {
		return;
	}
	broken = false;
	for (unsigned i = 0; i < SWR_PINS; i++) {
		(void)put(&lpi, "a pin, as it was found", 0x1000 * SWR_PIN(i), found_pin_cfg[i], 0x3ff);
		(void)put(&lpi, "its direction, as it was found", 0x1000 * SWR_PIN(i) + 4, found_pin_dir[i], 2);
	}
	(void)put(&lpi_slew, "slew rates, as they were found", 0, found_slew, slew_mask);
	pins_taken = false;
}

/* ---- the TX macro's clocks, the SoundWire master ----------------------------------------------------- */

#define TX_MCLK_CONTROL         0x000
#define TX_FS_CNT_CONTROL       0x004
#define TX_SWR_CONTROL          0x008
#define TX_FREQ_MCLK            0x090
#define VA_MCLK_CONTROL         0x000
#define VA_FS_CNT_CONTROL       0x004
#define VA_TOP_CFG0             0x080

#define SWRM_COMP_CFG                   0x0004
#define SWRM_COMP_SW_RESET              0x0008
#define SWRM_COMP_STATUS                0x0014
#define SWRM_INTERRUPT_EN               0x0204
#define SWRM_INTERRUPT_CLEAR            0x0208
#define SWRM_CPU1_INTERRUPT_EN          0x0210
#define SWRM_CMD_FIFO_WR_CMD            0x0300
#define SWRM_CMD_FIFO_RD_CMD            0x0304
#define SWRM_CMD_FIFO_CMD               0x0308
#define SWRM_CMD_FIFO_STATUS            0x030c
#define SWRM_CMD_FIFO_CFG               0x0314
#define SWRM_CMD_FIFO_RD_FIFO           0x0318
#define SWRM_ENUMERATOR_CFG             0x0500
#define SWRM_ENUMERATOR_SLAVE_DEV_ID_1(m) (0x0530 + 0x8 * (m))
#define SWRM_ENUMERATOR_SLAVE_DEV_ID_2(m) (0x0534 + 0x8 * (m))
#define SWRM_MCP_FRAME_CTRL_BANK0       0x101c
#define SWRM_MCP_BUS_CTRL               0x1044
#define SWRM_MCP_CFG                    0x1048
#define SWRM_MCP_SLV_STATUS             0x1090
#define SWRM_INTERRUPT_STATUS_MASK      0x1fdfd
#define SWR_BUS_HZ                      9600000         /* MCLK_FREQ: FREQ_MCLK 1 is 9.6 MHz */
#define SWR_ROWS                        50
#define SWR_COLUMNS                     2
#define SWR_FRAME_SYNC_HZ               4000
#define CODEC_TX_ID                     0x000d01170223ull       /* the tree's wcd938x-tx-slave */
#define SWRS_SCP_INT_STATUS_MASK_1      0x41

static bool tx_clocks_taken, master_taken;
static uint32_t found_hctl;
static uint8_t read_id = 0;

static bool
tx_clocks_on(void)
{
	tx_clocks_taken = true;
	/* bolero_clk_rsc_fs_gen_request(): the tree's qcom,fs-gen-sequence, register, mask, value */
	return put_bits(&va_macro, "MCLK_CONTROL (fs-gen)", VA_MCLK_CONTROL, 0x01, 0x01) &&
	       put_bits(&va_macro, "FS_CNT_CONTROL (fs-gen)", VA_FS_CNT_CONTROL, 0x03, 0x03) &&
	       put_bits(&va_macro, "FS_CNT_CONTROL (fs-gen)", VA_FS_CNT_CONTROL, 0x03, 0x01) &&
	       put_bits(&va_macro, "TOP_CFG0 (fs-gen)", VA_TOP_CFG0, 0x02, 0x02) &&
	       /*
	        * tx_macro_mclk_enable(): "9.6 MHz MCLK" -- written as Android writes it; on the phone it reads
	        * 0 back whether the macro's clock runs or not (Android never reads it)
	        */
	       put(&tx_macro, "FREQ_MCLK: 9.6 MHz (it reads 0 back whatever is written)", TX_FREQ_MCLK, 1, 0) &&
	       put_bits(&tx_macro, "MCLK_CONTROL: on", TX_MCLK_CONTROL, 0x01, 0x01) &&
	       put_bits(&tx_macro, "FS_CNT_CONTROL: on", TX_FS_CNT_CONTROL, 0x01, 0x01) &&
	       /* tx_macro_tx_va_mclk_enable(): the SoundWire clock, with the first reset */
	       put_bits(&tx_macro, "SWR_CONTROL: reset", TX_SWR_CONTROL, 0x02, 0x02) &&
	       put_bits(&tx_macro, "SWR_CONTROL: clock on", TX_SWR_CONTROL, 0x01, 0x01) &&
	       put_bits(&tx_macro, "SWR_CONTROL: reset over", TX_SWR_CONTROL, 0x02, 0x00);
}

static void
tx_clocks_off(void)
{
	if (!tx_clocks_taken) {
		return;
	}
	broken = false;
	(void)put_bits(&tx_macro, "SWR_CONTROL: clock off", TX_SWR_CONTROL, 0x01, 0x00);
	(void)put_bits(&tx_macro, "FS_CNT_CONTROL: off", TX_FS_CNT_CONTROL, 0x01, 0x00);
	(void)put_bits(&tx_macro, "MCLK_CONTROL: off", TX_MCLK_CONTROL, 0x01, 0x00);
	(void)put(&tx_macro, "FREQ_MCLK: as at reset", TX_FREQ_MCLK, 0, 0);
	(void)put_bits(&va_macro, "TOP_CFG0 (fs-gen off)", VA_TOP_CFG0, 0x02, 0x00);
	(void)put_bits(&va_macro, "FS_CNT_CONTROL (fs-gen off)", VA_FS_CNT_CONTROL, 0x03, 0x00);
	(void)put_bits(&va_macro, "MCLK_CONTROL (fs-gen off)", VA_MCLK_CONTROL, 0x01, 0x00);
	tx_clocks_taken = false;
}

static uint32_t
swr_rd(uint32_t offset)
{
	if (tx_swr.base == 0) {
		tx_swr.base = ml_io_map(tx_swr.phys, tx_swr.size);
	}
	return rd(tx_swr.base + offset);
}

static bool
master_on(void)
{
	uint32_t ssp = SWR_BUS_HZ * 2 / (SWR_ROWS * SWR_COLUMNS * SWR_FRAME_SYNC_HZ), cfg;
	bool linked = false;

	if (tx_hctl.base == 0) {
		tx_hctl.base = ml_io_map(tx_hctl.phys, tx_hctl.size);
	}
	found_hctl = rd(tx_hctl.base + HCTL);
	master_taken = true;
	/* "SW workaround to gate hw_ctl for SWR version >= 1.6" */
	if (!put(&tx_hctl, "HCTL: bit 1 cleared", HCTL, found_hctl & ~2u, 0x3)) {
		return false;
	}
	spin_us(505);
	/* swrm_runtime_resume(): the reset written twice, as it does */
	if (!put(&tx_swr, "COMP_SW_RESET", SWRM_COMP_SW_RESET, 1, 0) || !put(&tx_swr, "COMP_SW_RESET", SWRM_COMP_SW_RESET, 1, 0) ||
	    !put(&tx_swr, "MCP_BUS_CTRL", SWRM_MCP_BUS_CTRL, 1, 0)) {
		return false;
	}
	/* swrm_master_init() */
	cfg = (swr_rd(SWRM_MCP_CFG) & ~0x3e0000u) | 0x1fu << 17;
	if (!put(&tx_swr, "MCP_FRAME_CTRL_BANK0: 50 rows, 2 columns", SWRM_MCP_FRAME_CTRL_BANK0, 1u << 3 | 0u | (ssp - 1) << 16,
	    0xffffffff) ||
	    !put(&tx_swr, "ENUMERATOR_CFG: auto", SWRM_ENUMERATOR_CFG, 1, 1) ||
	    !put(&tx_swr, "MCP_CFG: 31 pings", SWRM_MCP_CFG, cfg, 0x3e0000) ||
	    !put(&tx_swr, "CMD_FIFO_CFG: 3 retries", SWRM_CMD_FIFO_CFG, 3, 0xff) ||
	    !put(&tx_swr, "MCP_BUS_CTRL", SWRM_MCP_BUS_CTRL, 2, 0) ||
	    !put(&tx_swr, "COMP_CFG: interrupts as pulses", SWRM_COMP_CFG, 2, 0) ||
	    !put(&tx_swr, "INTERRUPT_CLEAR", SWRM_INTERRUPT_CLEAR, 0xffffffff, 0) ||
	    !put(&tx_swr, "INTERRUPT_EN", SWRM_INTERRUPT_EN, SWRM_INTERRUPT_STATUS_MASK, 0) ||
	    !put(&tx_swr, "CPU1_INTERRUPT_EN", SWRM_CPU1_INTERRUPT_EN, SWRM_INTERRUPT_STATUS_MASK, 0) ||
	    !put(&tx_swr, "COMP_CFG: on", SWRM_COMP_CFG, 3, 0)) {
		return false;
	}
	for (int i = 0; i < 100 && !linked; i++) {
		linked = swr_rd(SWRM_COMP_STATUS) & 1;
		if (!linked) {
			spin_us(510);
		}
	}
	say("mic: the SoundWire link %s (COMP_STATUS %#x)\n", linked ? "IS UP" : "DID NOT COME UP", swr_rd(SWRM_COMP_STATUS));
	if (!linked) {
		return false;
	}
	return put(&tx_swr, "CMD_FIFO_CFG: | 0x80000000", SWRM_CMD_FIFO_CFG, swr_rd(SWRM_CMD_FIFO_CFG) | 0x80000000u, 0);
}

static void
master_off(void)
{
	if (!master_taken) {
		return;
	}
	broken = false;
	(void)put(&tx_swr, "COMP_CFG: off", SWRM_COMP_CFG, 0, 0);
	(void)put(&tx_swr, "INTERRUPT_EN: none", SWRM_INTERRUPT_EN, 0, 0);
	(void)put(&tx_swr, "CPU1_INTERRUPT_EN: none", SWRM_CPU1_INTERRUPT_EN, 0, 0);
	(void)put(&tx_swr, "COMP_SW_RESET", SWRM_COMP_SW_RESET, 1, 0);
	(void)put(&tx_hctl, "HCTL, as it was found", HCTL, found_hctl, 0x3);
	master_taken = false;
}

/* A command to a device on the bus (SWR_REG_VAL_PACK): a register written. */
static bool
swr_write(uint8_t device, uint16_t reg, uint8_t value, uint8_t id)
{
	uint32_t command = reg | (uint32_t)id << 16 | (uint32_t)device << 20 | (uint32_t)value << 24;

	for (int i = 0; i < 20 && ((swr_rd(SWRM_CMD_FIFO_STATUS) >> 8) & 0x1f) >= 16; i++) {
		spin_us(500);
	}
	snprintf(last_write, sizeof(last_write), "SoundWire: device %u register %#x <- %#x", device, reg, value);
	wr(tx_swr.base + SWRM_CMD_FIFO_WR_CMD, command);
	spin_us(155);
	return true;
}

/* ... and one read: false if the answer does not come (or is not this command's) */
static bool
swr_read(uint8_t device, uint16_t reg, uint8_t *value)
{
	uint32_t answer = 0;

	read_id = read_id < 14 ? read_id + 1 : 0;
	wr(tx_swr.base + SWRM_CMD_FIFO_RD_CMD, reg | (uint32_t)read_id << 16 | (uint32_t)device << 20 | 1u << 24);
	spin_us(255);
	for (int tries = 0; tries < 4; tries++) {
		for (int i = 0; i < 20 && ((swr_rd(SWRM_CMD_FIFO_STATUS) >> 16) & 0x1f) == 0; i++) {
			spin_us(500);
		}
		answer = swr_rd(SWRM_CMD_FIFO_RD_FIFO);
		if (((answer >> 8) & 0xf) == read_id) {
			*value = (uint8_t)answer;
			return true;
		}
		spin_us(505);
	}
	say("mic: SoundWire: device %u register %#x: no answer (fifo %#x, last %#x)\n", device, reg, swr_rd(SWRM_CMD_FIFO_STATUS),
	    answer);
	return false;
}

static uint8_t codec_device;

/* the codec's TX device, enumerated: its device number, 0 if it did not show up */
static uint8_t
codec_wait(void)
{
	for (int waited = 0; waited < 200; waited++) {
		for (uint8_t d = 1; d <= 11; d++) {
			uint64_t id = (uint64_t)swr_rd(SWRM_ENUMERATOR_SLAVE_DEV_ID_2(d)) << 32 | swr_rd(SWRM_ENUMERATOR_SLAVE_DEV_ID_1(d));
			uint32_t status = (swr_rd(SWRM_MCP_SLV_STATUS) >> (2 * d)) & 3;

			if ((id & 0xffffffffffffull) == CODEC_TX_ID && (status == 1 || status == 2)) {
				say("mic: the codec's TX device is device %u on the bus (ID %#llx, status %u) after %d ms\n", d,
				    id & 0xffffffffffffull, status, waited);
				return d;
			}
		}
		sleep_ms(1);
	}
	say("mic: the codec's TX device did not show up; the master has seen:\n");
	for (uint8_t d = 1; d <= 11; d++) {
		uint64_t id = (uint64_t)swr_rd(SWRM_ENUMERATOR_SLAVE_DEV_ID_2(d)) << 32 | swr_rd(SWRM_ENUMERATOR_SLAVE_DEV_ID_1(d));

		if (id != 0) {
			say("mic:   device %u: ID %#llx\n", d, id);
		}
	}
	say("mic:   slave status %#x\n", swr_rd(SWRM_MCP_SLV_STATUS));
	return 0;
}

static void
codec_look(void)
{
	static const struct { const char *name; uint16_t reg; } regs[] = {
		{ "DIGITAL_CHIP_ID0", 0x3401 }, { "DIGITAL_CHIP_ID1", 0x3402 }, { "DIGITAL_CHIP_ID2", 0x3403 },
		{ "DIGITAL_CHIP_ID3", 0x3404 }, { "SCP DEVICE_ID_0", 0x0050 }, { "SCP DEVICE_ID_1", 0x0051 },
	};

	for (size_t i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
		uint8_t value;

		if (swr_read(codec_device, regs[i].reg, &value)) {
			say("mic: the codec's %s (%#x) = %#x\n", regs[i].name, regs[i].reg, value);
		}
	}
}

/* ---- mic=3: the codec set up as Android sets it up for the main microphone ----------------------------- */

#define WCD_ANA_BIAS                    0x3001
#define WCD_ANA_TX_CH1                  0x300e
#define WCD_ANA_TX_CH2                  0x300f
#define WCD_ANA_MICB1                   0x3022
#define WCD_ANA_MICB2                   0x3023
#define WCD_ANA_MICB3                   0x3025
#define WCD_ANA_MICB4                   0x3026
#define WCD_BIAS_VBG_FINE_ADJ           0x3029
#define WCD_MICB1_TEST_CTL_1            0x306b
#define WCD_MICB1_TEST_CTL_2            0x306c
#define WCD_MICB2_TEST_CTL_1            0x306e
#define WCD_MICB2_TEST_CTL_2            0x306f
#define WCD_MICB3_TEST_CTL_1            0x3071
#define WCD_MICB3_TEST_CTL_2            0x3072
#define WCD_MICB4_TEST_CTL_1            0x3074
#define WCD_MICB4_TEST_CTL_2            0x3075
#define WCD_TX_3_4_TEST_BLK_EN2         0x308f
#define WCD_HPH_REFBUFF_UHQA_CTL        0x30dd
#define WCD_HPH_SURGE_HPHLR_SURGE_EN    0x30e2
#define WCD_SLEEP_CTL                   0x3103
#define WCD_LDORXTX_CONFIG              0x312a
#define WCD_HPH_NEW_INT_RDAC_GAIN_CTL   0x3132
#define WCD_HPH_NEW_INT_RDAC_HD2_CTL_L  0x3140
#define WCD_HPH_NEW_INT_RDAC_HD2_CTL_R  0x3141
#define WCD_TXFE_ICTRL_STG2MAIN_ULP     0x31df
#define WCD_TXFE_ICTRL_STG2CASC_ULP     0x31e1
#define WCD_SWR_TX_CLK_RATE             0x3405
#define WCD_CDC_ANA_CLK_CTL             0x3408
#define WCD_CDC_DIG_CLK_CTL             0x3409
#define WCD_CDC_TX_ANA_MODE_0_1         0x3410
#define WCD_CDC_ANA_TX_CLK_CTL          0x3417
#define WCD_CDC_REQ_CTL                 0x3457
#define WCD_CDC_DMIC_CTL                0x345b
#define WCD_INTR_LEVEL_0                0x3474
#define WCD_EFUSE_REG_30                0x34ce
#define WCD_TX_REQ_FB_CTL_0             0x34d0
#define SWRS_SCP_CONTROL                0x0044
#define SWRS_SCP_FRAME_CTRL_BANK(m)     (0x0060 + 0x10 * (m))
#define SWRS_SCP_HOST_CLK_DIV2_CTL_BANK(m) (0x00e0 + 0x10 * (m))
#define SWRS_DP_CHANNEL_ENABLE_BANK(n, m) (0x120 + 0x100 * (n) + 0x10 * (m))
#define SWRS_DP_SAMPLE_CONTROL_1_BANK(n, m) (0x122 + 0x100 * (n) + 0x10 * (m))
#define SWRS_DP_SAMPLE_CONTROL_2_BANK(n, m) (0x123 + 0x100 * (n) + 0x10 * (m))
#define SWRS_DP_OFFSET_CONTROL_1_BANK(n, m) (0x124 + 0x100 * (n) + 0x10 * (m))
#define SWRS_DP_OFFSET_CONTROL_2_BANK(n, m) (0x125 + 0x100 * (n) + 0x10 * (m))
#define SWRS_DP_LANE_CONTROL_BANK(n, m) (0x128 + 0x100 * (n) + 0x10 * (m))
#define SWRM_MCP_STATUS                 0x104c
#define SWRM_MCP_FRAME_CTRL_BANK(m)     (0x101c + 0x40 * (m))
#define SWRM_DP_PORT_CTRL_BANK(n, m)    (0x1024 + 0x100 * (n) + 0x40 * (m))
#define SWRM_DP_PORT_CTRL_2_BANK(n, m)  (0x1028 + 0x100 * (n) + 0x40 * (m))
#define SWRM_DP_PORT_HCTRL_BANK(n, m)   (0x1034 + 0x100 * (n) + 0x40 * (m))
#define SWRM_DP_SAMPLECTRL2_BANK(n, m)  (0x103c + 0x100 * (n) + 0x40 * (m))

static uint8_t write_id;

/* a register of the codec's (device codec_device on the bus) written and, unless `check' is 0, read back */
static bool
codec_put(uint16_t reg, uint8_t value, uint8_t check)
{
	uint8_t back = 0;

	if (broken) {
		return false;
	}
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, reg, value, write_id);
	if (check == 0) {
		note("mic: the codec's 0x%04x <- 0x%02x\n", reg, value);
		return true;
	}
	if (!swr_read(codec_device, reg, &back) || (back & check) != (value & check)) {
		say("mic: the codec's 0x%04x <- 0x%02x, but it reads 0x%02x: STOPPING HERE\n", reg, value, back);
		broken = true;
		return false;
	}
	note("mic: the codec's 0x%04x <- 0x%02x, reads back\n", reg, value);
	return true;
}

static bool
codec_bits(uint16_t reg, uint8_t mask, uint8_t value)
{
	uint8_t now = 0;

	if (broken || !swr_read(codec_device, reg, &now)) {
		broken = true;
		return false;
	}
	return (now & mask) == (value & mask) || codec_put(reg, (uint8_t)((now & ~mask) | (value & mask)), mask);
}

/* a command to all devices on the bus (device 15, command id 15: Android's broadcasts) */
static void
broadcast(uint16_t reg, uint8_t value)
{
	swr_write(0xf, reg, value, 0xf);
	note("mic: SoundWire, to all: 0x%04x <- 0x%02x\n", reg, value);
	sleep_ms(10);           /* ("10 ms for the broadcast to complete", swrm_cmd_fifo_wr_cmd()) */
}

/* to all devices, with an ordinary command id (swrm_cmd_fifo_wr_cmd(..., 0xF, 0x00, ...)) */
static void
to_all(uint16_t reg, uint8_t value)
{
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(0xf, reg, value, write_id);
	note("mic: SoundWire, to all: 0x%04x <- 0x%02x\n", reg, value);
}

/* wcd938x_bind(), wcd938x_set_micbias_data(), wcd938x_init_reg() */
static bool
codec_init(void)
{
	uint8_t efuse = 0;
	/* the tree's qcom,cdc-micbias1..4-mv: 2750 mV, (2750 - 1000) / 50 */
	const uint8_t vout = (2750 - 1000) / 50;

	if (!codec_put(WCD_INTR_LEVEL_0, 0, 0xff) || !codec_put(WCD_INTR_LEVEL_0 + 1, 0, 0xff) ||
	    !codec_put(WCD_INTR_LEVEL_0 + 2, 0, 0xff) ||
	    !codec_bits(WCD_ANA_MICB1, 0x3f, vout) || !codec_bits(WCD_ANA_MICB2, 0x3f, vout) ||
	    !codec_bits(WCD_ANA_MICB3, 0x3f, vout) || !codec_bits(WCD_ANA_MICB4, 0x3f, vout) ||
	    !codec_bits(WCD_SLEEP_CTL, 0x0e, 0x0e) || !codec_bits(WCD_SLEEP_CTL, 0x80, 0x80)) {
		return false;
	}
	sleep_ms(1);
	if (!codec_bits(WCD_SLEEP_CTL, 0x40, 0x40)) {
		return false;
	}
	sleep_ms(1);
	if (!codec_bits(WCD_LDORXTX_CONFIG, 0x10, 0x00) || !codec_bits(WCD_BIAS_VBG_FINE_ADJ, 0xf0, 0x80) ||
	    !codec_bits(WCD_ANA_BIAS, 0x80, 0x80) || !codec_bits(WCD_ANA_BIAS, 0x40, 0x40)) {
		return false;
	}
	sleep_ms(10);
	if (!codec_bits(WCD_ANA_BIAS, 0x40, 0x00) || !codec_bits(WCD_HPH_NEW_INT_RDAC_GAIN_CTL, 0xf0, 0x00) ||
	    !codec_bits(WCD_HPH_NEW_INT_RDAC_HD2_CTL_L, 0x1f, 0x15) || !codec_bits(WCD_HPH_NEW_INT_RDAC_HD2_CTL_R, 0x1f, 0x15) ||
	    !codec_bits(WCD_HPH_REFBUFF_UHQA_CTL, 0xc0, 0x80) || !codec_bits(WCD_CDC_DMIC_CTL, 0x02, 0x02) ||
	    !codec_bits(WCD_TXFE_ICTRL_STG2CASC_ULP, 0xff, 0x14) || !codec_bits(WCD_TXFE_ICTRL_STG2MAIN_ULP, 0x1f, 0x08) ||
	    !codec_bits(WCD_TX_REQ_FB_CTL_0, 0xff, 0x55) || !codec_bits(WCD_TX_REQ_FB_CTL_0 + 1, 0xff, 0x44) ||
	    !codec_bits(WCD_TX_REQ_FB_CTL_0 + 2, 0xff, 0x11) || !codec_bits(WCD_TX_REQ_FB_CTL_0 + 3, 0xff, 0x00) ||
	    !codec_bits(WCD_TX_REQ_FB_CTL_0 + 4, 0xff, 0x00) ||
	    !codec_bits(WCD_MICB1_TEST_CTL_1, 0xe0, 0xe0) || !codec_bits(WCD_MICB2_TEST_CTL_1, 0xe0, 0xe0) ||
	    !codec_bits(WCD_MICB3_TEST_CTL_1, 0xe0, 0xe0) || !codec_bits(WCD_MICB4_TEST_CTL_1, 0xe0, 0xe0) ||
	    !codec_bits(WCD_TX_3_4_TEST_BLK_EN2, 0x01, 0x00) || !swr_read(codec_device, WCD_EFUSE_REG_30, &efuse) ||
	    !codec_bits(WCD_SLEEP_CTL, 0x0e, (uint8_t)((efuse & 0x07) << 1)) ||
	    !codec_bits(WCD_HPH_SURGE_HPHLR_SURGE_EN, 0xc0, 0x00)) {
		return false;
	}
	say("mic: the codec is set up as wcd938x_init_reg() sets it up (efuse 30: %#x)\n", efuse);
	return true;
}

/*
 * The bus and ADC1's data port as Android has them while the phone records from its handset
 * microphones (the HAL's "handset-mic" = "handset-dmic-endfire": ADC1, the main microphone, and
 * ADC4, the top one, both in "low power" mode). With two ADCs on, wcd938x_codec_enable_adc() asks
 * for twice an ADC's 4.8 MHz, 9.6 MHz, and swr-mstr-ctrl adds its ports' rates up to the same: the
 * bus at 9.6 MHz (MCLK / 1), the frame 50 rows x 16 columns, the codec's TX clock rate "9.6 MHz".
 * The ports then come from the 9.6 MHz tables: the codec's (the tree's qcom,swr-phy-dev-addr makes
 * swrm_get_device_frame_shape() use swrdev_frame_params_9p6MHz: tx_wcd_9p6MHz TX1 { si 3, offsets
 * 0 0, lane 1 }) and the master's (sm_port_map_shima, usecase 0: tx_frame_params_shima TX1 { si 7,
 * offsets 0 0, lane 1 }). ADC1 alone is all that is on here; its port is the codec's port 0 (its
 * DP1), channel 1, to the master's port 1, channel 1. Written into the bank not in use, then the
 * banks switched, then the other bank.
 *
 * Android's tables for ADC1 alone (the "main-mic" path: a 4.8 MHz bus, si 7 on both sides) carry
 * half of what ADC1 makes in "low power" mode: what comes out of the decimator is then a loud,
 * clipped tone at about the bus clock / 560, whatever the microphone hears (mic_main=1 shows it).
 */
static uint8_t bank_now;
static uint32_t adc_on = 1;             /* boot-arg mic_adc=0 (a test): ADC1 and its mic bias left off, the port alone */
static uint32_t main_timing;            /* boot-arg mic_main=1 (a test): the bus and ports of Android's one-microphone tables */
static uint32_t tap;                    /* boot-arg mic_tap=1 (a test): inject diagnostic tone from 2 s to 3 s of listening */
static uint32_t test_bits;              /* boot-arg mic_test=N (tests): 1 no mic bias, 2 the ADC's input held (HPF init) */

static bool
port_config(uint8_t bank, bool first)
{
	uint8_t codec_interval = main_timing ? 7 : 3, master_interval = 7;

	/* the codec's side (swrm_apply_port_config() first: the devices' clock halved in that bank) */
	if (first) {
		to_all(SWRS_SCP_HOST_CLK_DIV2_CTL_BANK(bank), 0x01);
	}
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, SWRS_DP_CHANNEL_ENABLE_BANK(0, bank), 0x01, write_id);
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, SWRS_DP_SAMPLE_CONTROL_1_BANK(0, bank), codec_interval, write_id);
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, SWRS_DP_SAMPLE_CONTROL_2_BANK(0, bank), 0, write_id);
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, SWRS_DP_OFFSET_CONTROL_1_BANK(0, bank), 0, write_id);
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, SWRS_DP_OFFSET_CONTROL_2_BANK(0, bank), 0, write_id);
	write_id = write_id < 14 ? write_id + 1 : 0;
	swr_write(codec_device, SWRS_DP_LANE_CONTROL_BANK(0, bank), 1, write_id);
	note("mic: the codec's data port 1, bank %u: channel 1 on, sample interval %u, offsets 0 0, lane 1\n", bank, codec_interval);
	/* the master's port 1 */
	return put(&tx_swr, "DP_PORT_CTRL (port 1): channel 1, offsets 0 0, interval 7", SWRM_DP_PORT_CTRL_BANK(1, bank),
	           0x01u << 24 | 0u << 16 | 0u << 8 | master_interval, 0xffffffff) &&
	       put(&tx_swr, "DP_SAMPLECTRL2 (port 1)", SWRM_DP_SAMPLECTRL2_BANK(1, bank), 0, 0xff) &&
	       put(&tx_swr, "DP_PORT_CTRL_2 (port 1): lane 1", SWRM_DP_PORT_CTRL_2_BANK(1, bank), 1, 0xff) &&
	       /* (it reads 0 back on the phone whatever is written; Android writes it and never reads it) */
	       put(&tx_swr, "DP_PORT_HCTRL (port 1): hstop 15, hstart 0", SWRM_DP_PORT_HCTRL_BANK(1, bank), 0xf0, 0);
}

static bool
datapath_on(void)
{
	/* the codec's TX clock rate: "9.6 MHz" (0) in both banks; "4.8 MHz" (1) for mic_main=1 */
	uint8_t current = 0, bank, rate = main_timing ? 1 : 0;
	uint32_t frame;

	/* wcd938x_codec_enable_adc(): the codec's TX clock rate in the bank about to be used */
	if (!swr_read(codec_device, SWRS_SCP_CONTROL, &current)) {
		return false;
	}
	bank = (current & 0x40) ? 0 : 1;
	if (!codec_bits(WCD_SWR_TX_CLK_RATE, bank ? 0xf0 : 0x0f, (uint8_t)(bank ? rate << 4 : rate))) {
		return false;
	}
	/* swrm_slvdev_datapath_control() */
	bank = (swr_rd(SWRM_MCP_STATUS) & 1) ? 0 : 1;
	if (!put(&tx_swr, "CPU1_INTERRUPT_EN", SWRM_CPU1_INTERRUPT_EN, SWRM_INTERRUPT_STATUS_MASK, 0) || !port_config(bank, true)) {
		return false;
	}
	/*
	 * 50 rows, 16 columns; the bus at 9.6 MHz: MCLK / 1, "ssp period" 9.6 MHz x 2 / (50 x 16 x 4000) = 6
	 * (mic_main=1: 4.8 MHz, MCLK / 2, 3)
	 */
	frame = (swr_rd(SWRM_MCP_FRAME_CTRL_BANK(bank)) & ~0xff07ffu) | 1u << 3 | 7u | (main_timing ? 1u : 0u) << 8 |
	    (main_timing ? 3u - 1 : 6u - 1) << 16;
	if (!put(&tx_swr, main_timing ? "MCP_FRAME_CTRL (the bank to come): 50 x 16, MCLK / 2" :
	    "MCP_FRAME_CTRL (the bank to come): 50 x 16, MCLK / 1", SWRM_MCP_FRAME_CTRL_BANK(bank), frame, 0xff07ff)) {
		return false;
	}
	broadcast(SWRS_SCP_FRAME_CTRL_BANK(bank), 1u << 3 | 7u);       /* (enable_bank_switch(): the switch itself) */
	bank_now = (swr_rd(SWRM_MCP_STATUS) & 1);
	say("mic: the banks switched: the master is in bank %u now (asked for %u)\n", bank_now, bank);
	if (bank_now != bank || !port_config(bank ? 0 : 1, false)) {
		return false;
	}
	/* and the codec's rate in the other bank */
	if (!codec_bits(WCD_SWR_TX_CLK_RATE, bank ? 0x0f : 0xf0, (uint8_t)(bank ? rate : rate << 4))) {
		return false;
	}
	/* (what the codec's port says it is set to, both banks; its interrupts) */
	for (uint8_t b = 0; b < 2; b++) {
		uint8_t v[6] = { 0 };

		(void)swr_read(codec_device, SWRS_DP_CHANNEL_ENABLE_BANK(0, b), &v[0]);
		(void)swr_read(codec_device, SWRS_DP_SAMPLE_CONTROL_1_BANK(0, b), &v[1]);
		(void)swr_read(codec_device, SWRS_DP_OFFSET_CONTROL_1_BANK(0, b), &v[2]);
		(void)swr_read(codec_device, SWRS_DP_LANE_CONTROL_BANK(0, b), &v[3]);
		(void)swr_read(codec_device, SWRS_SCP_FRAME_CTRL_BANK(b), &v[4]);
		(void)swr_read(codec_device, SWRS_SCP_HOST_CLK_DIV2_CTL_BANK(b), &v[5]);
		note("mic: the codec's DP1, bank %u: channels %#x, interval %u, offset %u, lane %u; frame %#x, div2 %#x\n", b, v[0], v[1],
		    v[2], v[3], v[4], v[5]);
	}
	{
		uint8_t status = 0, control = 0, dp_int = 0, dp_ctl = 0;

		(void)swr_read(codec_device, 0x0040, &status);
		(void)swr_read(codec_device, SWRS_SCP_CONTROL, &control);
		(void)swr_read(codec_device, 0x0100, &dp_int);
		(void)swr_read(codec_device, 0x0102, &dp_ctl);
		note("mic: the codec's SCP int status %#x, control/status %#x; DP1 int status %#x, port control %#x; the master's DP1 "
		    "interrupt status %#x\n", status, control, dp_int, dp_ctl, swr_rd(0x1100));
	}
	return true;
}

/* "MIC BIAS1" (wcd938x_micbias_control(MICB_ENABLE)), then ADC1's request (wcd938x_enable_req()) in "low power" mode */
static bool
adc1_on(void)
{
	return codec_bits(WCD_CDC_DIG_CLK_CTL, 0xf0, 0xf0) && codec_bits(WCD_CDC_ANA_CLK_CTL, 0x10, 0x10) &&
	       codec_bits(WCD_CDC_ANA_TX_CLK_CTL, 0x01, 0x01) && codec_bits(WCD_MICB1_TEST_CTL_2, 0x01, 0x01) &&
	       codec_bits(WCD_MICB2_TEST_CTL_2, 0x01, 0x01) && codec_bits(WCD_MICB3_TEST_CTL_2, 0x01, 0x01) &&
	       codec_bits(WCD_MICB4_TEST_CTL_2, 0x01, 0x01) && codec_bits(WCD_ANA_MICB1, 0xc0, (test_bits & 1) ? 0x00 : 0x40) &&
	       /* "ADC1 Volume" 6 (Xiaomi's mixer paths) */
	       codec_bits(WCD_ANA_TX_CH1, 0x1f, 6) &&
	       codec_bits(WCD_CDC_ANA_CLK_CTL, 0x08, 0x08) && codec_bits(WCD_CDC_ANA_CLK_CTL, 0x10, 0x10) &&
	       codec_bits(WCD_CDC_REQ_CTL, 0x02, 0x02) && codec_bits(WCD_CDC_REQ_CTL, 0x01, 0x00) &&
	       codec_bits(WCD_ANA_TX_CH2, 0x40, 0x40) && codec_bits(WCD_CDC_TX_ANA_MODE_0_1, 0x0f, 0x05) &&
	       codec_bits(WCD_CDC_DIG_CLK_CTL, 0x10, 0x10) && codec_bits(WCD_ANA_TX_CH2, 0x40, (test_bits & 2) ? 0x40 : 0x00);
}

/* ---- the TX macro's decimator 1 ------------------------------------------------------------------------- */

#define TX_TOP_CSR_SWR_CTRL             0x088
#define TX_SWR_MIC0_CTL                 0x0d0
#define TX_SWR_MIC1_CTL                 0x0d4
#define TX_SWR_MIC2_CTL                 0x0c0
#define TX_ADC_MUX1_CFG0                0x108
#define TX_ADC_MUX1_CFG1                0x10c
#define TX1_PATH_CTL                    0x480
#define TX1_PATH_CFG0                   0x484
#define TX1_VOL_CTL                     0x48c
#define TX1_PATH_SEC2                   0x498

#define VA_CORE_ID_0                    0x0c0
#define VA_CORE_ID_1                    0x0c4
#define VA_SWR_MIC_CTL0                 0x0d0
#define VA_SWR_MIC_CTL1                 0x0d4
#define VA_SWR_MIC_CTL2                 0x0d8

static uint32_t found_dec[10], found_va_mic[3];
static uint32_t smic_input = 1;         /* boot-arg mic_input=N: TX SMIC MUX1's input (1 SWR_MIC0, Android's; 0 ZERO, a test) */
static bool dec_taken, va_mic_taken;
static unsigned bolero_version;         /* 20 or 21: the digital codec's own core ID (bolero_soc_codec_probe()) */
static uint8_t hpf_cut_off;             /* the decimator's high-pass filter as it was found */

static const uint32_t dec_regs[] = {
	TX_TOP_CSR_SWR_CTRL, TX_SWR_MIC0_CTL, TX_SWR_MIC1_CTL, TX_SWR_MIC2_CTL, TX_SWR_MIC2_CTL + 4, TX_SWR_MIC2_CTL + 8,
	TX_SWR_MIC2_CTL + 12, TX_ADC_MUX1_CFG0, TX_ADC_MUX1_CFG1, TX1_PATH_CTL,
};

/*
 * Which bolero this is: its core ID, as bolero_soc_codec_probe() reads it (01 0F: 2.0, 02 0E: 2.1),
 * whatever the tree says ("qcom,bolero-version" 4). 2.1 has the SoundWire mics' clock dividers in
 * the VA macro, which va_macro_init() sets (SWR_MIC_CTL0..2: 0xEE, 0xCC); 2.0 in the TX macro,
 * which tx_macro_enable_dec() sets.
 */
static bool
bolero_look(void)
{
	uint32_t id0 = get(&va_macro, "CORE_ID_0", VA_CORE_ID_0) & 0xff, id1 = get(&va_macro, "CORE_ID_1", VA_CORE_ID_1) & 0xff;

	bolero_version = id0 == 0x01 && id1 == 0x0f ? 20 : id0 == 0x02 && id1 == 0x0e ? 21 : 0;
	say("mic: the digital codec is bolero %s\n", bolero_version == 20 ? "2.0" : bolero_version == 21 ? "2.1" : "OF AN UNKNOWN VERSION");
	if (bolero_version != 21) {
		return bolero_version == 20;
	}
	for (unsigned i = 0; i < 3; i++) {
		found_va_mic[i] = get(&va_macro, "SWR_MIC_CTL (as found)", VA_SWR_MIC_CTL0 + 4 * i);
	}
	va_mic_taken = true;
	return put_bits(&va_macro, "SWR_MIC_CTL0 (va_macro_init())", VA_SWR_MIC_CTL0, 0xee, 0xcc) &&
	       put_bits(&va_macro, "SWR_MIC_CTL1", VA_SWR_MIC_CTL1, 0xee, 0xcc) &&
	       put_bits(&va_macro, "SWR_MIC_CTL2", VA_SWR_MIC_CTL2, 0xee, 0xcc);
}

/* the mixer controls' writes ("TX SMIC MUX1" SWR_MIC0, "TX DEC1 MUX" SWR_MIC), hw_params' rate, and the decimator's PMU */
static bool
dec1_on(void)
{
	uint32_t cfg0;

	for (size_t i = 0; i < sizeof(dec_regs) / sizeof(dec_regs[0]); i++) {
		found_dec[i] = get(&tx_macro, "(as found)", dec_regs[i]);
	}
	dec_taken = true;
	if (!put_bits(&tx_macro, "TX1_TX_PATH_CFG0: an analog mic", TX1_PATH_CFG0, 0x80, 0x00) ||
	    !put_bits(&tx_macro, smic_input == 1 ? "ADC_MUX1_CFG0: SWR_MIC0" : "ADC_MUX1_CFG0: ANOTHER INPUT (mic_input)", TX_ADC_MUX1_CFG0,
	    0x0f, smic_input & 0x0f) ||
	    !put_bits(&tx_macro, "ADC_MUX1_CFG1: SWR_MIC", TX_ADC_MUX1_CFG1, 0x03, 0x01) ||
	    !put_bits(&tx_macro, "TX1_TX_PATH_CTL: 48 kHz", TX1_PATH_CTL, 0x0f, 0x04) ||
	    /* PRE_PMU: the decimator's mode (0), its PGA muted */
	    !put_bits(&tx_macro, "TX1_TX_PATH_CFG0: mode 0", TX1_PATH_CFG0, 0x06, 0x00) ||
	    !put_bits(&tx_macro, "TX1_TX_PATH_CTL: muted", TX1_PATH_CTL, 0x10, 0x10) ||
	    /* POST_PMU: on; the high-pass filter at 150 Hz while it settles */
	    !put_bits(&tx_macro, "TX1_TX_PATH_CTL: on", TX1_PATH_CTL, 0x20, 0x20)) {
		return false;
	}
	cfg0 = get(&tx_macro, "TX1_TX_PATH_CFG0", TX1_PATH_CFG0);
	hpf_cut_off = (cfg0 & 0x60) >> 5;
	if (hpf_cut_off != 2 && !put_bits(&tx_macro, "TX1_TX_PATH_CFG0: high-pass 150 Hz", TX1_PATH_CFG0, 0x60, 2u << 5)) {
		return false;
	}
	if (hpf_cut_off != 2) {
		if (!put_bits(&tx_macro, "TX1_TX_PATH_SEC2: filter gate", TX1_PATH_SEC2, 0x03, 0x02)) {
			return false;
		}
		sleep_ms(6);
		if (!put_bits(&tx_macro, "TX1_TX_PATH_SEC2", TX1_PATH_SEC2, 0x02, 0x00)) {
			return false;
		}
	}
	/* the gain, written again after the decimator is on ("TX_DEC1 Volume" 84: 0 dB) */
	if (!put(&tx_macro, "TX1_TX_VOL_CTL: 0 dB", TX1_VOL_CTL, get(&tx_macro, "TX1_TX_VOL_CTL", TX1_VOL_CTL), 0xff)) {
		return false;
	}
	if (bolero_version != 20) {
		return true;
	}
	/* bolero 2.0 only: the SoundWire mics' clocks */
	return put_bits(&tx_macro, "TOP_CSR_SWR_CTRL", TX_TOP_CSR_SWR_CTRL, 0x01, 0x01) &&
	       put_bits(&tx_macro, "SWR_MIC0_CTL", TX_SWR_MIC0_CTL, 0x0e, 0x0c) &&
	       put_bits(&tx_macro, "SWR_MIC1_CTL", TX_SWR_MIC1_CTL, 0x0e, 0x0c) &&
	       put_bits(&tx_macro, "SWR_MIC2_CTL", TX_SWR_MIC2_CTL, 0x0e, 0x00) &&
	       put_bits(&tx_macro, "SWR_MIC3_CTL", TX_SWR_MIC2_CTL + 4, 0x0e, 0x00) &&
	       put_bits(&tx_macro, "SWR_MIC4_CTL", TX_SWR_MIC2_CTL + 8, 0x0e, 0x00) &&
	       put_bits(&tx_macro, "SWR_MIC5_CTL", TX_SWR_MIC2_CTL + 12, 0x0e, 0x00);
}

/* after TX_MACRO_AMIC_UNMUTE_DELAY_MS: the PGA unmuted */
static bool
dec1_unmute(void)
{
	return put_bits(&tx_macro, "TX1_TX_PATH_CTL: unmuted", TX1_PATH_CTL, 0x10, 0x00);
}

/* after TX_MACRO_AMIC_HPF_DELAY_MS: the codec's hold on ADC1 let go, the filter back to where it was */
static bool
dec1_settled(void)
{
	return codec_bits(WCD_ANA_TX_CH2, 0x40, (test_bits & 2) ? 0x40 : 0x00) &&
	       put_bits(&tx_macro, "TX1_TX_PATH_CFG0: high-pass as it was", TX1_PATH_CFG0, 0x60, (uint32_t)hpf_cut_off << 5) &&
	       put_bits(&tx_macro, "TX1_TX_PATH_SEC2: filter gate", TX1_PATH_SEC2, 0x03, 0x02) &&
	       (spin_us(21), put_bits(&tx_macro, "TX1_TX_PATH_SEC2", TX1_PATH_SEC2, 0x03, 0x01));
}

static void
dec1_off(void)
{
	if (!dec_taken) {
		return;
	}
	broken = false;
	(void)put_bits(&tx_macro, "TX1_TX_PATH_CTL: muted", TX1_PATH_CTL, 0x10, 0x10);
	(void)put_bits(&tx_macro, "TX1_TX_PATH_CTL: off", TX1_PATH_CTL, 0x20, 0x00);
	for (size_t i = 0; i < sizeof(dec_regs) / sizeof(dec_regs[0]); i++) {
		(void)put(&tx_macro, "(put back as found)", dec_regs[i], found_dec[i], 0);
	}
	dec_taken = false;
}

static void
va_mic_off(void)
{
	if (!va_mic_taken) {
		return;
	}
	broken = false;
	for (unsigned i = 0; i < 3; i++) {
		(void)put(&va_macro, "SWR_MIC_CTL (put back as found)", VA_SWR_MIC_CTL0 + 4 * i, found_va_mic[i], 0);
	}
	va_mic_taken = false;
}

/* ---- the DSP: the codec DMA port, a device path for recording, a stream that is read ------------------ */

#define APR_SVC_ASM                             7
#define APR_SVC_ADM                             8
#define AFE_PORT_CMD_DEVICE_START               0x000100e5u
#define AFE_PORT_CMD_DEVICE_STOP                0x000100e6u
#define AFE_PORT_CMD_SET_PARAM_V2               0x000100efu
#define AFE_MODULE_AUDIO_DEV_INTERFACE          0x0001020cu
#define AFE_PARAM_ID_CODEC_DMA_CONFIG           0x000102b8u
#define AFE_PARAM_ID_SLIMBUS_CONFIG             0x00010212u
#define MIC_PORT                                0xb037          /* TX_CDC_DMA_TX_3 */
#define NABU_MIC_PORT                           0x4001          /* SLIMBUS_0_TX */
#define ADM_CMD_DEVICE_OPEN_V5                  0x00010326u
#define ADM_CMDRSP_DEVICE_OPEN_V5               0x00010329u
#define ADM_CMD_DEVICE_CLOSE_V5                 0x00010327u
#define ADM_CMD_MATRIX_MAP_ROUTINGS_V5          0x00010325u
#define ADM_PATH_LIVE_RECORDING                 2
#define ADM_MATRIX_AUDIO_TX                     1
#define ADM_TOPOLOGY_NONE                       0x00010312u
#define ASM_CMD_SHARED_MEM_MAP_REGIONS          0x00010d92u
#define ASM_CMDRSP_SHARED_MEM_MAP_REGIONS       0x00010d93u
#define ASM_CMD_SHARED_MEM_UNMAP_REGIONS        0x00010d94u
#define ASM_STREAM_CMD_OPEN_READ_V3             0x00010db4u
#define ASM_STREAM_CMD_SET_ENCDEC_PARAM         0x00010c10u
#define ASM_PARAM_ID_ENCDEC_ENC_CFG_BLK_V2      0x00010da3u
#define ASM_SESSION_CMD_RUN_V2                  0x00010daau
#define ASM_DATA_CMD_READ_V2                    0x00010dacu
#define ASM_DATA_EVENT_READ_DONE_V2             0x00010d9au
#define ASM_STREAM_CMD_CLOSE                    0x00010bcdu
#define ASM_TOPOLOGY_NONE                       0x00010c68u
#define ASM_MEDIA_FMT_MULTI_CHANNEL_PCM_V2      0x00010da5u
#define ASM_SHMEM_4K_POOL                       3
#define MIC_SESSION                             2               /* (the speakers' is 1) */
#define MIC_STREAM_PORT                         (MIC_SESSION << 8 | 1)
#define READ_TOKEN                              0x40000000u     /* | the period */
#define PCM_CHANNEL_FC                          3
#define MIC_RATE                                48000
#define MIC_PERIODS                             8
#define MIC_PERIOD_FRAMES                       960             /* 20 ms, one channel of 16 bits */
#define MIC_PERIOD_BYTES                        (MIC_PERIOD_FRAMES * 2)

static uintptr_t mic_memory;
static uint64_t mic_address;
static bool memory_taken, mic_mapped, mic_copp_open, mic_stream_open, mic_port_on;
static uint32_t mic_map_handle, mic_copp;
static volatile uint32_t read_ready, read_errors, reads_done;
static volatile uint32_t read_sizes[MIC_PERIODS];

static bool
mic_events(uint8_t service, __unused uint16_t port, uint32_t opcode, uint32_t token, const uint32_t *payload, uint32_t length)
{
	if (service != APR_SVC_ASM || !(token & READ_TOKEN) || (token & 0x3fffffff) >= MIC_PERIODS) {
		return false;
	}
	if (opcode == ASM_DATA_EVENT_READ_DONE_V2) {
		if (length < 24 || payload[0] != 0) {
			OSIncrementAtomic((volatile SInt32 *)&read_errors);
		}
		read_sizes[token & 0x3fffffff] = length >= 24 ? payload[4] : 0;
		OSIncrementAtomic((volatile SInt32 *)&reads_done);
		OSBitOrAtomic(1u << (token & 31), &read_ready);
		return true;
	}
	if (opcode == APR_BASIC_RSP_RESULT) {
		OSIncrementAtomic((volatile SInt32 *)&read_errors);
		OSBitOrAtomic(1u << (token & 31), &read_ready);
		read_sizes[token & 0x3fffffff] = 0;
		return true;
	}
	return false;
}

static bool
mic_read(unsigned period)
{
	uint32_t read[5] = { (uint32_t)(mic_address + 4096 * period), (uint32_t)((mic_address + 4096 * period) >> 32),
		             mic_map_handle, MIC_PERIOD_BYTES, period };

	return hakios_adsp_apr(APR_SVC_ASM, MIC_STREAM_PORT, READ_TOKEN | period, ASM_DATA_CMD_READ_V2, read, sizeof(read), 0, NULL);
}

static bool
afe_port_param(uint16_t port, uint32_t param, const void *data, uint16_t size, const char *what)
{
	struct {
		uint16_t port, size;
		uint32_t address_low, address_high, handle;
		struct afe_param param;
		uint8_t data[64];
	} __attribute__((packed)) packet = {
		.port = port, .size = sizeof(struct afe_param) + size,
		.param = { AFE_MODULE_AUDIO_DEV_INTERFACE, param, size, 0 },
	};

	if (size > sizeof(packet.data)) {
		return false;
	}
	memcpy(packet.data, data, size);
	return command(what, APR_SVC_AFE, AFE_PORT_CMD_SET_PARAM_V2, &packet, 16 + packet.size, 0, NULL);
}

/* mic_route=0|1: 0 main-mic, 1 top-mic. */
struct nabu_mic_route {
	const char *name;
	uint8_t tx_port, tx_channel;
	uint16_t micb_test, micb_reg;
	uint16_t dec_in_reg, amic_mux_reg;
	uint8_t amic_mux_val, tx_mux_mask, tx_mux_val;
	uint16_t dec_ctl, dec_cfg0, dec_cfg1, dec_vol, dec_sec2;
	uint16_t adc_reg, hold_reg;
};

static const struct nabu_mic_route nabu_routes[2] = {
	[0] = {
		"main-mic", 6u, 134u,
		0x0671u, 0x0625u,
		0x0d22u, 0x0d28u, 0x01u, 0x30u, 0x20u,
		0x0a91u, 0x0a92u, 0x0a93u, 0x0a94u, 0x0a99u,
		0x060eu, 0x060fu,
	},
	[1] = {
		"top-mic", 5u, 133u,
		0x0674u, 0x0626u,
		0x0d20u, 0x0d27u, 0x03u, 0x0cu, 0x08u,
		0x0a81u, 0x0a82u, 0x0a83u, 0x0a84u, 0x0a89u,
		0x0610u, 0x0611u,
	},
};
static uint32_t nabu_mic_route;

static const struct nabu_mic_route *
nabu_active_route(void)
{
	return &nabu_routes[nabu_mic_route == 1 ? 1 : 0];
}

static bool
nabu_set_slimbus_format(void)
{
	const struct nabu_mic_route *r = nabu_active_route();
	struct {
		uint32_t version;
		uint16_t device, bit_width, format, channels;
		uint8_t channel_map[8];
		uint32_t rate;
	} __attribute__((packed)) config = { 1, 0, 16, 0, 1, { r->tx_channel }, MIC_RATE };

	return afe_port_param(NABU_MIC_PORT, AFE_PARAM_ID_SLIMBUS_CONFIG, &config, sizeof(config), "Nabu SLIMBUS_0_TX format");
}

/* The NGD controller of the Nabu audio SLIMbus (cell-index 1 in Android's DT). */
#define NABU_SLIM_NGD_BASE              0x171c0000u
#define NABU_SLIM_NGD_VERSION           0x0000u
#define NABU_SLIM_NGD_V1                0x0800u
#define NABU_SLIM_NGD_V2                0x1000u
#define NABU_SLIM_NGD_CFG               0x0000u
#define NABU_SLIM_NGD_STATUS            0x0004u
#define NABU_SLIM_NGD_RX_CFG            0x0008u
#define NABU_SLIM_NGD_IRQ_EN            0x0010u
#define NABU_SLIM_NGD_IRQ_STATUS        0x0014u
#define NABU_SLIM_NGD_IRQ_CLEAR         0x0018u
#define NABU_SLIM_NGD_TX                0x0030u
#define NABU_SLIM_NGD_RX                0x0070u
#define NABU_SLIM_NGD_CFG_ENABLE        1u
#define NABU_SLIM_NGD_CFG_MSGQ          6u
#define NABU_SLIM_NGD_RX_IMMEDIATE      (1u << 16)
#define NABU_SLIM_NGD_IRQ_TX_ERRORS     (0x2eu << 24)
#define NABU_SLIM_NGD_IRQ_RX            (1u << 30)
#define NABU_SLIM_NGD_IRQ_TX            (1u << 31)
#define NABU_SLIM_NGD_HAS_ADDRESS       (1u << 1)
#define NABU_SLIM_TYPE_DEST_USER        2u
#define NABU_SLIM_TYPE_SRC_USER         6u
#define NABU_SLIM_TYPE_CORE             0u
#define NABU_SLIM_REQUEST_VALUE         0x60u
#define NABU_SLIM_REPLY_VALUE           0x64u
#define NABU_SLIM_CHANGE_VALUE          0x68u
#define TAVIL_SLIM_REG_BASE             0x800u
#define TAVIL_CHIP_ID                   0x21u
#define NABU_SLIM_MASTER_CAPABILITY     0x00u
#define NABU_SLIM_REPORT_SATELLITE      0x01u
#define NABU_SLIM_ADDR_QUERY            0x0du
#define NABU_SLIM_ADDR_REPLY            0x0eu
#define NABU_SLIM_GENERIC_ACK           0x25u
#define NABU_SLIM_CONNECT_SOURCE        0x2cu
#define NABU_SLIM_DISCONNECT            0x2eu
#define NABU_SLIM_MANAGER_SUCCESS       0x20u
#define NABU_TAVIL_TX_PORT              6u
#define NABU_TAVIL_TX_CHANNEL           134u
#define NABU_SLIM_MANAGER_ADDR          0xffu
#define NABU_SLIM_WAIT_MS               500u
#define SLIMBUS_QMI_SERVICE             0x0301u
#define SLIMBUS_QMI_VERSION_INSTANCE    0x0001u
#define SLIMBUS_QMI_SELECT              0x0020u
#define SLIMBUS_QMI_POWER               0x0021u
#define SLIMBUS_INSTANCE_AUDIO          0u
#define SLIMBUS_ADSP_MASTER             2u
#define SLIMBUS_POWER_INACTIVE          1u
#define SLIMBUS_POWER_ACTIVE            2u

struct slim_select {
	uint32_t instance, mode;
};

static const struct qmi_elem_info slim_select_ei[] = {
	{ QMI_UNSIGNED_4_BYTE, 1, sizeof(uint32_t), NO_ARRAY, 0x01, offsetof(struct slim_select, instance), NULL },
	{ QMI_UNSIGNED_4_BYTE, 1, sizeof(uint32_t), NO_ARRAY, 0x10, offsetof(struct slim_select, mode), NULL },
	{ .data_type = QMI_EOTI },
};
static const struct qmi_elem_info slim_power_ei[] = {
	{ QMI_UNSIGNED_4_BYTE, 1, sizeof(uint32_t), NO_ARRAY, 0x01, 0, NULL },
	{ .data_type = QMI_EOTI },
};
static const struct qmi_elem_info slim_response_ei[] = {
	{ QMI_STRUCT, 1, sizeof(struct qmi_response_type_v01), NO_ARRAY, 0x02, 0, qmi_response_type_v01_ei },
	{ .data_type = QMI_EOTI },
};

static bool
slim_qmi(uint32_t node, uint32_t port, uint16_t message, const struct qmi_elem_info *ei, const void *request,
    const char *what)
{
	struct qmi_response_type_v01 response = { UINT16_MAX, UINT16_MAX };
	int error = hakios_adsp_qmi_request(node, port, message, ei, request, slim_response_ei, &response);

	if (error != 0) {
		say("mic: Nabu SLIMbus QMI %s: transport error %d\n", what, error);
		return false;
	}
	if (response.result != QMI_RESULT_SUCCESS_V01 || response.error != QMI_ERR_NONE_V01) {
		say("mic: Nabu SLIMbus QMI %s: result %u, error %u\n", what, response.result, response.error);
		return false;
	}
	say("mic: Nabu SLIMbus QMI %s: done\n", what);
	return true;
}

static bool
nabu_ngd_receive(vm_offset_t ngd, uint8_t type, uint8_t code, uint8_t message[32])
{
	for (unsigned waited = 0; waited < NABU_SLIM_WAIT_MS && !stopping; waited++) {
		if (rd(ngd + NABU_SLIM_NGD_IRQ_STATUS) & NABU_SLIM_NGD_IRQ_RX) {
			uint32_t word = rd(ngd + NABU_SLIM_NGD_RX);
			unsigned length = word & 0x1f;

			for (unsigned i = 0; i < length; i++) {
				if (i != 0 && i % 4 == 0) {
					word = rd(ngd + NABU_SLIM_NGD_RX + i);
				}
				message[i] = (uint8_t)(word >> (8 * (i % 4)));
			}
			wr(ngd + NABU_SLIM_NGD_IRQ_CLEAR, NABU_SLIM_NGD_IRQ_RX);
			hakios_barrier();
			if (length >= 2 && message[0] >> 5 == type && (message[1] & 0x7f) == code) {
				return true;
			}
		}
		sleep_ms(1);
	}
	return false;
}

static bool
nabu_ngd_send(vm_offset_t ngd, uint8_t type, uint8_t code, uint8_t address, const uint8_t *payload, unsigned length)
{
	uint32_t packet[3] = { (length + 3) | (uint32_t)type << 5 | (uint32_t)code << 8 |
	    (uint32_t)address << 16, 0, 0 };

	if (stopping || length > sizeof(packet) - 3) {
		return false;
	}
	for (unsigned i = 0; i < length; i++) {
		unsigned at = i + 3;

		packet[at / 4] |= (uint32_t)payload[i] << (8 * (at % 4));
	}
	uint32_t tx_events = NABU_SLIM_NGD_IRQ_TX | NABU_SLIM_NGD_IRQ_TX_ERRORS;
	uint32_t stale = rd(ngd + NABU_SLIM_NGD_IRQ_STATUS) & tx_events;

	if (stale != 0) {
		wr(ngd + NABU_SLIM_NGD_IRQ_CLEAR, stale);
		hakios_barrier();
	}
	for (unsigned i = 0; i < (length + 6) / 4; i++) {
		wr(ngd + NABU_SLIM_NGD_TX + i * 4, packet[i]);
	}
	hakios_barrier();
	for (unsigned waited = 0; waited < NABU_SLIM_WAIT_MS && !stopping; waited++) {
		uint32_t done = rd(ngd + NABU_SLIM_NGD_IRQ_STATUS) & tx_events;

		if (done != 0) {
			wr(ngd + NABU_SLIM_NGD_IRQ_CLEAR, done);
			hakios_barrier();
			if (done & NABU_SLIM_NGD_IRQ_TX_ERRORS) {
				say("mic: Nabu NGD TX %#x rejected, IRQ %#x\n", code, done);
				return false;
			}
			return true;
		}
		sleep_ms(1);
	}
	say("mic: Nabu NGD TX %#x timed out\n", code);
	return false;
}

static bool
nabu_tavil_read_id(vm_offset_t ngd, uint8_t address)
{
	/* Four-byte slice of the codec's page-zero register window. */
	const uint16_t element = ((TAVIL_SLIM_REG_BASE + TAVIL_CHIP_ID) << 4) | 0x0b;
	const uint8_t query[] = { 2, (uint8_t)element, (uint8_t)(element >> 8) };
	uint8_t reply[32];

	if (!nabu_ngd_send(ngd, NABU_SLIM_TYPE_CORE, NABU_SLIM_REQUEST_VALUE, address, query, sizeof(query))) {
		return false;
	}
	if (!nabu_ngd_receive(ngd, NABU_SLIM_TYPE_CORE, NABU_SLIM_REPLY_VALUE, reply)) {
		say("mic: Nabu Tavil chip ID read timed out\n");
	} else if ((reply[0] & 0x1f) == 8 && reply[3] == query[0]) {
		const unsigned major = (unsigned)reply[6] | (unsigned)reply[7] << 8;
		const unsigned minor = (unsigned)reply[4] | (unsigned)reply[5] << 8;

		say("mic: Nabu Tavil chip ID major %#x minor %#x\n", major, minor);
		return major == 0x108 && minor == 1;
	} else {
		say("mic: Nabu Tavil chip ID read returned invalid length or transaction\n");
	}
	return false;
}

static bool
nabu_tavil_write(vm_offset_t ngd, uint8_t address, uint16_t reg, uint8_t value)
{
	const uint16_t element = ((TAVIL_SLIM_REG_BASE + reg) << 4) | 8;
	const uint8_t data[] = { (uint8_t)element, (uint8_t)(element >> 8), value };

	return nabu_ngd_send(ngd, NABU_SLIM_TYPE_CORE, NABU_SLIM_CHANGE_VALUE, address, data, sizeof(data));
}

static bool dsp_path_on(uint16_t port);
static void dsp_off(uint16_t port);
static void listen(bool for_darwin);

/* Linux wcd934x_bring_up. Called only with a verified chip ID and a reset GPIO we own. */
static bool
nabu_tavil_init(vm_offset_t ngd, uint8_t address)
{
	static const struct { uint8_t reg, value; bool delay; } init[] = {
		{ 0x09, 0x01 },                      /* CODEC_RPM_RST_CTL */
		{ 0x00, 0x07 },                      /* page select */
		{ 0x1b, 0x19 },                      /* SIDO_NEW_VOUT_A_STARTUP */
		{ 0x1c, 0x15, true },                /* SIDO_NEW_VOUT_D_STARTUP */
		{ 0x00, 0x00 },
		{ 0x11, 0x05 }, { 0x11, 0x07 },       /* CODEC_RPM_PWR_CDC_DIG_HM_CTL */
		{ 0x09, 0x03 }, { 0x09, 0x07 },
		{ 0x11, 0x03 },
	};

	for (unsigned i = 0; i < sizeof(init) / sizeof(init[0]); i++) {
		if (!nabu_tavil_write(ngd, address, init[i].reg, init[i].value)) {
			say("mic: Nabu Tavil codec startup stopped at step %u\n", i + 1);
			return false;
		}
		if (init[i].delay) {
			sleep_ms(1);
		}
	}
	say("mic: Nabu Tavil codec startup writes acknowledged\n");
	return nabu_tavil_read_id(ngd, address);
}

static bool
nabu_slim_source(vm_offset_t ngd, uint8_t pgd, bool connect)
{
	const struct nabu_mic_route *r = nabu_active_route();
	const uint8_t open[] = { pgd, r->tx_port, r->tx_channel, 4 };
	const uint8_t close[] = { pgd, r->tx_port, 5 };
	const uint8_t *query = connect ? open : close;
	unsigned count = connect ? sizeof(open) : sizeof(close);
	uint8_t reply[32];

	if (!nabu_ngd_send(ngd, NABU_SLIM_TYPE_DEST_USER, connect ? NABU_SLIM_CONNECT_SOURCE : NABU_SLIM_DISCONNECT,
	    NABU_SLIM_MANAGER_ADDR, query, count) ||
	    !nabu_ngd_receive(ngd, NABU_SLIM_TYPE_SRC_USER, NABU_SLIM_GENERIC_ACK, reply)) {
		say("mic: Nabu Tavil TX%u %s acknowledgement missing\n", r->tx_port, connect ? "connect" : "disconnect");
		return false;
	}
	bool ack = (reply[0] & 0x1f) >= 5 && reply[3] == query[count - 1] && (reply[4] & NABU_SLIM_MANAGER_SUCCESS);
	say("mic: Nabu Tavil TX%u %s %s\n", r->tx_port, connect ? "connect" : "disconnect", ack ? "acknowledged" : "rejected");
	return ack;
}

static bool
nabu_tavil_ifd(vm_offset_t ngd, uint8_t *address)
{
	/* TI, then the Tavil interface device's enumeration address in the stock DT. */
	const uint8_t query[] = { 3, 0x00, 0x00, 0x50, 0x02, 0x17, 0x02 };
	uint8_t reply[32];

	if (!nabu_ngd_send(ngd, NABU_SLIM_TYPE_DEST_USER, NABU_SLIM_ADDR_QUERY, NABU_SLIM_MANAGER_ADDR, query, sizeof(query)) ||
	    !nabu_ngd_receive(ngd, NABU_SLIM_TYPE_SRC_USER, NABU_SLIM_ADDR_REPLY, reply) ||
	    (reply[0] & 0x1f) < 11 || reply[3] != query[0] || memcmp(reply + 4, query + 1, 6) != 0 ||
	    reply[10] == NABU_SLIM_MANAGER_ADDR) {
		say("mic: Nabu Tavil interface device address unavailable\n");
		return false;
	}
	*address = reply[10];
	say("mic: Nabu Tavil interface device logical address %#x\n", *address);
	return true;
}

/* The codec's ADC routing is not configured in this transport test. */
static void
nabu_slimbus_capture(void)
{
	const uint16_t start[] = { NABU_MIC_PORT, 0 };

	if (nabu_set_slimbus_format() && dsp_path_on(NABU_MIC_PORT)) {
		mic_port_on = command("Nabu SLIMBUS_0_TX start", APR_SVC_AFE, AFE_PORT_CMD_DEVICE_START,
		    start, sizeof(start), 0, NULL);
		if (mic_port_on) {
			listen(level == 9);
		}
	}
	dsp_off(NABU_MIC_PORT);
}

static bool
nabu_tavil_clock(bool enable)
{
	static vm_offset_t rsc;
	static uint32_t request;
	const struct hakios_board *board = hakios_board();
	const char *error;

	if (!request) {
		const struct cmd_db_header *db = (const void *)ml_io_map_unmappable(
		    board->rpmh.cmd_db, board->rpmh.cmd_db_size, VM_WIMG_WCOMB);
		uint32_t clock = db ? hakios_cmd_db_address(db, board->rpmh.cmd_db_size, "lnbclka2") : 0;
		if (!clock || (clock & 3) || !board->rpmh.rsc) {
			say("mic: Nabu Tavil external clock is unavailable\n");
			return false;
		}
		rsc = ml_io_map(board->rpmh.rsc, 0x10000);
		if (!rsc) {
			return false;
		}
		request = clock + 4;  /* RPMh VRM enable register */
	}
	uint32_t vote = enable;
	hakios_rpmh_lock();
	error = hakios_rpmh_send_rsc(rsc, board->rpmh.tcs_offset, &request, &vote, 1);
	hakios_rpmh_unlock();
	say("mic: Nabu Tavil external clock %s: %s\n", enable ? "enable" : "release", error ?: "acknowledged");
	return error == NULL;
}

/* The interface device (IFD) uses flat offsets. The codec (PGD) pages its register window. */
static bool
nabu_tavil_read_window(vm_offset_t ngd, uint8_t address, uint16_t reg, uint8_t *value)
{
	const uint16_t element = ((TAVIL_SLIM_REG_BASE + reg) << 4) | 8;
	const uint8_t query[] = { 6, (uint8_t)element, (uint8_t)(element >> 8) };
	uint8_t reply[32];

	if (!nabu_ngd_send(ngd, NABU_SLIM_TYPE_CORE, NABU_SLIM_REQUEST_VALUE, address, query, sizeof(query)) ||
	    !nabu_ngd_receive(ngd, NABU_SLIM_TYPE_CORE, NABU_SLIM_REPLY_VALUE, reply) ||
	    (reply[0] & 0x1f) != 5 || reply[3] != query[0]) {
		say("mic: Nabu Tavil device %#x register window offset %#x could not be read\n", address, reg);
		return false;
	}
	*value = reply[4];
	return true;
}

static bool
nabu_tavil_read(vm_offset_t ngd, uint8_t pgd, uint16_t reg, uint8_t *value)
{
	return nabu_tavil_write(ngd, pgd, 0, reg >> 8) && nabu_tavil_read_window(ngd, pgd, reg & 0xff, value);
}

static bool
nabu_tavil_update(vm_offset_t ngd, uint8_t pgd, uint16_t reg, uint8_t mask, uint8_t value)
{
	uint8_t current;

	if (!nabu_tavil_read(ngd, pgd, reg, &current)) {
		return false;
	}
	uint8_t wanted = (current & ~mask) | (value & mask);
	return wanted == current || nabu_tavil_write(ngd, pgd, reg & 0xff, wanted);
}

static bool
nabu_tavil_adc(vm_offset_t ngd, uint8_t pgd)
{
	const struct nabu_mic_route *r = nabu_active_route();
	const struct { uint16_t reg; uint8_t mask, value; unsigned delay_ms; } setup[] = {
		{ 0x0601, 0xc0, 0xc0, 1 },
		{ 0x0601, 0x70, 0 },
		{ 0x0003, 0x03, 0x01 },
		{ 0x0711, 0xb3, 0x91 },
		{ 0x0d42, 0x01, 0x01 },
		{ 0x0d41, 0x01, 0x01 },
		{ 0x0002, 0x03, 0, 1 },
		{ 0x0603, 0x80, 0x80 },
		{ 0x0025, 0x1e, 0x10 },
		{ 0x0025, 0x01, 0x01, 5 },
		{ r->micb_test, 0xff, 0xfa },
		{ r->micb_reg, 0x3f, 0x10 },
		{ r->micb_reg, 0xc0, 0x40, 1 },
		{ r->dec_in_reg, 0x0c, 0x04 },
		{ r->amic_mux_reg, 0x07, r->amic_mux_val },
		{ 0x0d3b, r->tx_mux_mask, r->tx_mux_val },
		{ r->dec_cfg0, 0x86, 0 },
		{ r->dec_cfg1, 0x01, 0 },
		{ r->dec_ctl, 0x3f, 0x34 },
		{ r->dec_vol, 0xff, 0x12 },
		{ r->hold_reg, 0x40, 0x40 },
		{ r->adc_reg, 0x9f, 0x88 },
		{ r->dec_cfg0, 0x60, 0x40 },
		{ r->dec_sec2, 0x02, 0x02, 1 },
		{ r->dec_sec2, 0x02, 0, 40 },
		{ r->dec_ctl, 0x10, 0, 260 },
		{ r->hold_reg, 0x40, 0 },
		{ r->dec_cfg0, 0x60, 0 },
		{ r->dec_sec2, 0x02, 0x02, 1 },
		{ r->dec_sec2, 0x02, 0 },
	};
	uint8_t bias, adc, hold, dec, efuse = 0, mclk_cfg = 0, dec_vol = 0;

	for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); i++) {
		if (!nabu_tavil_update(ngd, pgd, setup[i].reg, setup[i].mask, setup[i].value)) {
			return false;
		}
		if (setup[i].delay_ms) {
			sleep_ms(setup[i].delay_ms);
		}
	}
	if (!nabu_tavil_read(ngd, pgd, r->micb_reg, &bias) || !nabu_tavil_read(ngd, pgd, r->adc_reg, &adc) ||
	    !nabu_tavil_read(ngd, pgd, r->hold_reg, &hold) || !nabu_tavil_read(ngd, pgd, r->dec_ctl, &dec)) {
		return false;
	}
	(void)nabu_tavil_read(ngd, pgd, 0x0039, &efuse);
	(void)nabu_tavil_read(ngd, pgd, 0x0003, &mclk_cfg);
	(void)nabu_tavil_read(ngd, pgd, r->dec_vol, &dec_vol);
	bool ready = bias == 0x50 && (adc & 0x9f) == 0x88 && !(hold & 0x40) && (dec & 0x3f) == 0x24;

	say("mic: Nabu Tavil %s %s: MICBIAS %#x, ADC %#x, hold %#x, DEC %#x, vol %#x, mclk %#x, efuse %#x\n",
	    r->name, ready ? "configured" : "readback mismatch", bias, adc, hold, dec, dec_vol, mclk_cfg, efuse);
	return ready;
}

static void
nabu_tavil_capture(vm_offset_t ngd, uint8_t pgd)
{
	const struct nabu_mic_route *r = nabu_active_route();
	const uint16_t channel_mask = 0x100 + 4 * r->tx_port;
	const uint16_t port_cfg = 0x50 + r->tx_port;
	const uint16_t recovery_cfg = 0x1f0 + r->tx_port;
	uint8_t ifd;

	if (!nabu_tavil_ifd(ngd, &ifd)) {
		return;
	}
	/* The vendor codec configures TX auto-recovery before enabling its port. */
	if (!nabu_tavil_write(ngd, ifd, recovery_cfg, 0x02) ||
	    !nabu_tavil_write(ngd, ifd, channel_mask, 1u << r->tx_port) ||
	    !nabu_tavil_write(ngd, ifd, channel_mask + 1, 0) ||
	    !nabu_tavil_write(ngd, ifd, port_cfg, 5)) {
		return;
	}
	uint8_t low, high, config, recovery;
	if (nabu_tavil_read_window(ngd, ifd, channel_mask, &low) &&
	    nabu_tavil_read_window(ngd, ifd, channel_mask + 1, &high) &&
	    nabu_tavil_read_window(ngd, ifd, port_cfg, &config) &&
	    nabu_tavil_read_window(ngd, ifd, recovery_cfg, &recovery)) {
		say("mic: Nabu Tavil IFD TX%u: channel mask %#x, port cfg %#x, auto-recovery %#x\n",
		    r->tx_port, low | (unsigned)high << 8, config, recovery);
	}
	bool clock = level >= 8 && nabu_tavil_clock(true);
	if (nabu_slim_source(ngd, pgd, true) && (level == 7 || (clock && nabu_tavil_adc(ngd, pgd)))) {
		nabu_slimbus_capture();
	}
	(void)nabu_slim_source(ngd, pgd, false);
}

static void
nabu_ngd_address_probe(vm_offset_t ngd, uint32_t status, bool owns_reset)
{
	const uint8_t satellite[] = { 0xd9, 0xc5, 1, 1 };
	/* Transaction ID, then the Tavil PGD enumeration address from Nabu's DT. */
	const uint8_t query[] = { 1, 0x00, 0x01, 0x50, 0x02, 0x17, 0x02 };
	uint8_t response[32] = { 0 };
	const uint32_t cfg = rd(ngd + NABU_SLIM_NGD_CFG);
	const uint32_t irq = rd(ngd + NABU_SLIM_NGD_IRQ_EN);

	if ((cfg & (NABU_SLIM_NGD_CFG_ENABLE | NABU_SLIM_NGD_CFG_MSGQ)) || irq != 0) {
		say("mic: Nabu NGD PIO skipped: controller in use (CFG %#x, IRQ enable %#x)\n", cfg, irq);
		return;
	}
	const uint32_t rx_cfg = rd(ngd + NABU_SLIM_NGD_RX_CFG);

	wr(ngd + NABU_SLIM_NGD_RX_CFG, rx_cfg | NABU_SLIM_NGD_RX_IMMEDIATE);
	wr(ngd + NABU_SLIM_NGD_CFG, cfg | NABU_SLIM_NGD_CFG_ENABLE);
	hakios_barrier();
	if (!(status & NABU_SLIM_NGD_HAS_ADDRESS)) {
		if (!nabu_ngd_receive(ngd, NABU_SLIM_TYPE_SRC_USER, NABU_SLIM_MASTER_CAPABILITY, response)) {
			say("mic: Nabu NGD MASTER_CAPABILITY timed out (status %#x, IRQ %#x)\n",
			    rd(ngd + NABU_SLIM_NGD_STATUS), rd(ngd + NABU_SLIM_NGD_IRQ_STATUS));
			goto restore;
		}
		say("mic: Nabu NGD received MASTER_CAPABILITY\n");
		if (!nabu_ngd_send(ngd, NABU_SLIM_TYPE_SRC_USER, NABU_SLIM_REPORT_SATELLITE, NABU_SLIM_MANAGER_ADDR, satellite, sizeof(satellite))) {
			goto restore;
		}
		for (unsigned waited = 0; waited < NABU_SLIM_WAIT_MS && !stopping; waited++) {
			status = rd(ngd + NABU_SLIM_NGD_STATUS);
			if (status & NABU_SLIM_NGD_HAS_ADDRESS) {
				break;
			}
			sleep_ms(1);
		}
		if (!(status & NABU_SLIM_NGD_HAS_ADDRESS)) {
			say("mic: Nabu NGD sent REPORT_SATELLITE, logical address still pending (status %#x)\n", status);
			goto restore;
		}
		say("mic: Nabu NGD logical address assigned after REPORT_SATELLITE\n");
	}
	if (nabu_ngd_send(ngd, NABU_SLIM_TYPE_DEST_USER, NABU_SLIM_ADDR_QUERY, NABU_SLIM_MANAGER_ADDR, query, sizeof(query))) {
		const uint8_t empty_ea[6] = { 0 };
		if (!nabu_ngd_receive(ngd, NABU_SLIM_TYPE_SRC_USER, NABU_SLIM_ADDR_REPLY, response)) {
			say("mic: Nabu Tavil PGD address reply timed out\n");
		} else if ((response[0] & 0x1f) < 11 || response[3] != query[0]) {
			say("mic: Nabu Tavil PGD address reply has unexpected length or transaction\n");
		} else if (memcmp(response + 4, empty_ea, sizeof(empty_ea)) == 0) {
			say("mic: Nabu SLIMbus manager reports Tavil PGD absent\n");
		} else if (memcmp(response + 4, query + 1, sizeof(empty_ea)) == 0 && response[10] != NABU_SLIM_MANAGER_ADDR) {
			say("mic: Nabu Tavil PGD logical address %#x\n", response[10]);
			if (level >= 4 && nabu_tavil_read_id(ngd, response[10]) && level >= 5 && owns_reset &&
			    nabu_tavil_init(ngd, response[10])) {
				if (level == 6) {
					nabu_slimbus_capture();
				} else if (level >= 7) {
					nabu_tavil_capture(ngd, response[10]);
				}
			}
		} else {
			say("mic: Nabu Tavil PGD address reply has unexpected device or address\n");
		}
	}
restore:
	wr(ngd + NABU_SLIM_NGD_CFG, cfg);
	wr(ngd + NABU_SLIM_NGD_RX_CFG, rx_cfg);
	hakios_barrier();
}

static void
nabu_ngd_reset_probe(vm_offset_t ngd, uint32_t status)
{
	const struct hakios_board *board = hakios_board();
	const unsigned pin = board->mic.codec_reset;

	if (!board->mic.wired || !board->pins.tlmm) {
		say("mic: Nabu Tavil reset wiring missing\n");
		return;
	}
	if (!nabu_tlmm) {
		nabu_tlmm = ml_io_map(board->pins.tlmm + (TLMM_OFFSET(pin) & ~0x3fffUL), 0x4000);
	}
	if (!nabu_tlmm) {
		say("mic: Nabu Tavil reset GPIO could not be mapped\n");
		return;
	}
	const vm_offset_t cfg = nabu_tlmm + (TLMM_OFFSET(pin) & 0x3fffUL);
	const vm_offset_t io = cfg + 4;
	const uint32_t saved_cfg = rd(cfg), saved_io = rd(io);

	say("mic: Nabu Tavil reset GPIO%u config %#x IO %#x\n", pin, saved_cfg, saved_io);
	if (saved_io & IO_PAD) {
		nabu_ngd_address_probe(ngd, status, false);
		return;
	}
	const uint32_t claim = (saved_cfg & ~CFG_GPIO_MASK) |
	    sm8150_gpio_ownership(saved_cfg) | CFG_OUTPUT | CFG_DRIVE_MA(8);
	wr(io, 0);
	wr(cfg, claim);
	hakios_barrier();
	sleep_ms(20);
	if (!stopping && !(rd(io) & IO_PAD)) {
		wr(io, IO_LATCH);
		hakios_barrier();
		sleep_ms(20);
		if (!stopping && (rd(io) & IO_PAD)) {
			say("mic: Nabu Tavil reset GPIO%u released\n", pin);
			nabu_ngd_address_probe(ngd, rd(ngd + NABU_SLIM_NGD_STATUS), true);
		} else {
			say("mic: Nabu Tavil reset GPIO%u stayed low\n", pin);
		}
	} else if (!stopping) {
		say("mic: Nabu Tavil reset GPIO%u stayed high\n", pin);
	}
	wr(io, 0);
	hakios_barrier();
	sleep_ms(20);
	wr(cfg, saved_cfg);
	wr(io, saved_io & IO_LATCH);
	hakios_barrier();
	if (level >= 8) {
		(void)nabu_tavil_clock(false);
	}
}

/* No controller register access until the DSP acknowledges the active vote. */
static void
nabu_probe_slimbus_ngd(void)
{
	const struct slim_select select = { SLIMBUS_INSTANCE_AUDIO, SLIMBUS_ADSP_MASTER };
	const uint32_t active = SLIMBUS_POWER_ACTIVE, inactive = SLIMBUS_POWER_INACTIVE;
	uint32_t node, port;

	if (!hakios_adsp_qmi_server(SLIMBUS_QMI_SERVICE, SLIMBUS_QMI_VERSION_INSTANCE, &node, &port)) {
		say("mic: Nabu SLIMbus QMI service %#x v1 instance 0 was not announced on the ADSP link\n", SLIMBUS_QMI_SERVICE);
		return;
	}
	if (!slim_qmi(node, port, SLIMBUS_QMI_SELECT, slim_select_ei, &select, "select audio instance")) {
		return;
	}
	if (slim_qmi(node, port, SLIMBUS_QMI_POWER, slim_power_ei, &active, "power active")) {
		vm_offset_t base = ml_io_map(NABU_SLIM_NGD_BASE, 0x2000);

		if (base != 0) {
			uint32_t version = rd(base + NABU_SLIM_NGD_VERSION) >> 16;
			uint32_t offset = version ? NABU_SLIM_NGD_V2 : NABU_SLIM_NGD_V1;
			uint32_t status = rd(base + offset + NABU_SLIM_NGD_STATUS);

			say("mic: Nabu SLIMbus NGD version %#x status %#x, logical address %s\n", version, status,
			    status & NABU_SLIM_NGD_HAS_ADDRESS ? "assigned" : "pending");
			if (level >= 3 && version == 0x202 && !stopping) {
				if (level >= 4) {
					nabu_ngd_reset_probe(base + offset, status);
				} else {
					nabu_ngd_address_probe(base + offset, status, false);
				}
			}
		} else {
			say("mic: Nabu SLIMbus NGD registers could not be mapped\n");
		}
	}
	(void)slim_qmi(node, port, SLIMBUS_QMI_POWER, slim_power_ei, &inactive, "power inactive");
}

/* the stream and the path, opened, mapped and routed (msm-pcm-q6 and q6adm/q6asm at a recording's open and prepare) */
static bool
dsp_path_on(uint16_t port)
{
	struct {
		uint16_t pool, regions;
		uint32_t property, low, high, size;
	} __attribute__((packed)) map = { ASM_SHMEM_4K_POOL, 1, 0, 0, 0, 0 };
	struct {
		uint16_t flags, mode, endpoint1, endpoint2;
		uint32_t topology;
		uint16_t channels, bits;
		uint32_t rate;
		uint8_t map[8];
	} __attribute__((packed)) open = { 0, ADM_PATH_LIVE_RECORDING, port, 0xffff, ADM_TOPOLOGY_NONE, 1, 16, MIC_RATE,
		                           { PCM_CHANNEL_FC } };
	struct {
		uint32_t mode, endpoint, topology, format;
		uint16_t bits, reserved;
	} __attribute__((packed)) reading = { 0, 0, ASM_TOPOLOGY_NONE, ASM_MEDIA_FMT_MULTI_CHANNEL_PCM_V2, 16, 0 };
	struct {
		uint32_t param, size, frames_per_buffer, block_size;
		uint16_t channels, bits;
		uint32_t rate;
		uint16_t is_signed, reserved;
		uint8_t map[8];
	} __attribute__((packed)) encoder = { ASM_PARAM_ID_ENCDEC_ENC_CFG_BLK_V2, 28, 0, 20, 1, 16, MIC_RATE, 1, 0, { PCM_CHANNEL_FC } };
	struct {
		uint32_t matrix, sessions;
		uint16_t session, copps;
		uint16_t copp[2];
	} __attribute__((packed)) route = { ADM_MATRIX_AUDIO_TX, 1, MIC_SESSION, 1, { 0, 0 } };
	struct hakios_apr_answer answer;
	uint32_t bytes = 0;

	if (!hakios_audio_dsp_memory(&mic_memory, &mic_address, &bytes) || bytes < MIC_PERIODS * 4096) {
		say("mic: no memory the DSP can see\n");
		return false;
	}
	memory_taken = true;
	map.low = (uint32_t)mic_address;
	map.high = (uint32_t)(mic_address >> 32);
	map.size = MIC_PERIODS * 4096;
	hakios_adsp_apr_events_second(mic_events);
	if (!command("our periods for the microphone, mapped for the DSP", APR_SVC_ASM, ASM_CMD_SHARED_MEM_MAP_REGIONS, &map,
	    sizeof(map), ASM_CMDRSP_SHARED_MEM_MAP_REGIONS, &answer)) {
		return false;
	}
	mic_mapped = true;
	mic_map_handle = answer.words[0];
	say("mic: our %u KB at %#llx are the DSP's handle %#x\n", MIC_PERIODS * 4, mic_address, mic_map_handle);
	if (!hakios_adsp_apr(APR_SVC_ASM, MIC_STREAM_PORT, 0, ASM_STREAM_CMD_OPEN_READ_V3, &reading, sizeof(reading), APR_WAIT_MS,
	    &answer) || answer.opcode != APR_BASIC_RSP_RESULT || answer.words[1] != 0) {
		say("mic: the stream, opened for reading: %s (%#x %#x)\n", "REFUSED OR NO ANSWER", answer.opcode, answer.words[1]);
		return false;
	}
	mic_stream_open = true;
	say("mic: the stream (session 2), opened for reading 16-bit linear PCM, no processing: done\n");
	if (!hakios_adsp_apr(APR_SVC_ASM, MIC_STREAM_PORT, 0, ASM_STREAM_CMD_SET_ENCDEC_PARAM, &encoder, sizeof(encoder), APR_WAIT_MS,
	    &answer) || answer.opcode != APR_BASIC_RSP_RESULT || answer.words[1] != 0) {
		say("mic: the stream's format: REFUSED OR NO ANSWER (%#x %#x)\n", answer.opcode, answer.words[1]);
		return false;
	}
	say("mic: the stream's format: 1 channel of 16 bits at 48 kHz: done\n");
	if (!hakios_adsp_apr(APR_SVC_ADM, port, 0, ADM_CMD_DEVICE_OPEN_V5, &open, sizeof(open), APR_WAIT_MS, &answer) ||
	    answer.opcode != ADM_CMDRSP_DEVICE_OPEN_V5 || answer.words[0] != 0) {
		say("mic: a device path from the port: REFUSED OR NO ANSWER (%#x %#x)\n", answer.opcode, answer.words[0]);
		return false;
	}
	mic_copp_open = true;
	mic_copp = answer.words[1] & 0xffff;
	route.copp[0] = (uint16_t)mic_copp;
	say("mic: the device path from port %#x is open: COPP %u (live recording, no processing, 1 channel, 16 bits, 48 kHz)\n",
	    port, mic_copp);
	return command("the device path routed to session 2", APR_SVC_ADM, ADM_CMD_MATRIX_MAP_ROUTINGS_V5, &route, sizeof(route), 0,
	           NULL);
}

/* the codec DMA port: TX_CDC_DMA_TX_3, one channel of 16 bits at 48 kHz from decimator 1 */
static bool
dsp_port_on(void)
{
	struct {
		uint32_t version, rate;
		uint16_t bits, format, channels, mask;
	} __attribute__((packed)) config = { 1, MIC_RATE, 16, 0, 1, 1u << 1 };
	uint16_t start[2] = { MIC_PORT, 0 };

	if (!afe_port_param(MIC_PORT, AFE_PARAM_ID_CODEC_DMA_CONFIG, &config, sizeof(config),
	    "the port TX_CDC_DMA_TX_3 (0xb037): 1 channel of 16 bits at 48 kHz, decimator 1")) {
		return false;
	}
	mic_port_on = command("the port 0xb037, started", APR_SVC_AFE, AFE_PORT_CMD_DEVICE_START, start, sizeof(start), 0, NULL);
	return mic_port_on;
}

static void
dsp_off(uint16_t port)
{
	uint16_t stop[2] = { port, 0 };

	if (mic_stream_open) {
		(void)hakios_adsp_apr(APR_SVC_ASM, MIC_STREAM_PORT, 0, ASM_STREAM_CMD_CLOSE, NULL, 0, APR_WAIT_MS, NULL);
		say("mic: the stream, closed\n");
		mic_stream_open = false;
	}
	if (mic_copp_open) {
		(void)hakios_adsp_apr(APR_SVC_ADM, (uint16_t)mic_copp, 0, ADM_CMD_DEVICE_CLOSE_V5, NULL, 0, APR_WAIT_MS, NULL);
		say("mic: the device path, closed\n");
		mic_copp_open = false;
	}
	if (mic_port_on) {
		(void)command("the capture port, stopped", APR_SVC_AFE, AFE_PORT_CMD_DEVICE_STOP, stop, sizeof(stop), 0, NULL);
		mic_port_on = false;
	}
	if (mic_mapped) {
		(void)command("our periods, unmapped", APR_SVC_ASM, ASM_CMD_SHARED_MEM_UNMAP_REGIONS, &mic_map_handle,
		    sizeof(mic_map_handle), 0, NULL);
		mic_mapped = false;
	}
	hakios_adsp_apr_events_second(NULL);
	if (memory_taken) {
		hakios_audio_dsp_memory_put();
		memory_taken = false;
	}
}

/* ---- mic=4: the microphone for Darwin ------------------------------------------------------------------- */

/*
 * What the microphone hears goes into a ring, and /dev/hakios-mic gives it to Darwin's audio server
 * (HakiosAudio.driver's device "Codec", components/audio/audio_plugin.c): 16-bit samples, one channel,
 * 48 kHz. The path is up only while the device is open (the audio server opens it when its input
 * starts and closes it when it stops), and a read never waits: it gives what has come, keeping the
 * reader about 40 ms behind the DSP (it comes in 20 ms periods), and nothing until that much is
 * there; the audio server makes up the rest with silence.
 */
#define RING_FRAMES             32768           /* 682 ms; a power of two */
#define RING_KEEP               2880            /* 60 ms: how far behind the DSP a reader is kept */
#define RING_MOST               14400           /* 300 ms: more than this waiting, and the oldest is skipped */

static LCK_MTX_DECLARE(ring_lock, &mic_lock_group);
static int16_t *ring;
static uint64_t ring_written, ring_read;
static bool ring_primed;
static uint64_t ring_skipped, ring_dry;
/* Odd while the device is open. Every close/reopen invalidates the previous capture. */
static uint32_t mic_session;
static uint32_t capture_session;

static uint32_t
mic_current_session(void)
{
	return __atomic_load_n(&mic_session, __ATOMIC_ACQUIRE);
}

static bool
mic_capture_requested(void)
{
	return mic_current_session() == capture_session;
}

static void
ring_put(const int16_t *samples, uint32_t count)
{
	lck_mtx_lock(&ring_lock);
	if (mic_capture_requested()) {
		for (uint32_t i = 0; i < count; i++) {
			ring[(ring_written + i) % RING_FRAMES] = samples[i];
		}
		ring_written += count;
	}
	lck_mtx_unlock(&ring_lock);
}

static int
mic_dev_read(__unused dev_t dev, struct uio *uio, __unused int ioflag)
{
	int16_t samples[MIC_PERIOD_FRAMES];
	uint32_t session = mic_current_session();
	uint64_t avail, count;
	int error = 0;

	if (ring == NULL || uio_resid(uio) < 2 || !(session & 1)) {
		return 0;
	}
	lck_mtx_lock(&ring_lock);
	if (session != mic_current_session()) {
		lck_mtx_unlock(&ring_lock);
		return 0;
	}
	avail = ring_written - ring_read;
	if (avail > RING_MOST) {
		ring_skipped += avail - RING_KEEP;
		ring_read = ring_written - RING_KEEP;
		avail = RING_KEEP;
	}
	if (!ring_primed && avail < RING_KEEP) {
		lck_mtx_unlock(&ring_lock);
		return 0;
	}
	count = (uint64_t)uio_resid(uio) / 2;
	ring_primed = avail >= count;
	if (!ring_primed) {
		ring_dry++;
		count = avail;
	}
	while (count != 0 && error == 0 && session == mic_current_session()) {
		uint64_t at = ring_read % RING_FRAMES;
		uint64_t chunk = MIN(count, MIN(MIC_PERIOD_FRAMES, RING_FRAMES - at));

		/* Copy a bounded chunk before touching user pages. */
		memcpy(samples, &ring[at], chunk * sizeof(int16_t));
		ring_read += chunk;
		count -= chunk;
		lck_mtx_unlock(&ring_lock);
		error = uiomove((caddr_t)samples, (int)(chunk * sizeof(int16_t)), uio);
		lck_mtx_lock(&ring_lock);
		uint64_t available = ring_written - ring_read;

		if (available < count || available >= RING_FRAMES) {
			break;
		}
	}
	lck_mtx_unlock(&ring_lock);
	return error;
}

static int
mic_dev_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	lck_mtx_lock(&ring_lock);
	uint32_t session = mic_current_session();

	if (!(session & 1)) {
		ring_read = ring_written;
		ring_primed = false;
		ring_skipped = ring_dry = 0;
		__atomic_store_n(&mic_session, session + 1, __ATOMIC_RELEASE);
	}
	lck_mtx_unlock(&ring_lock);
	return 0;
}

/* (on the last close) */
static int
mic_dev_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	lck_mtx_lock(&ring_lock);
	uint32_t session = mic_current_session();

	if (session & 1) {
		__atomic_store_n(&mic_session, session + 1, __ATOMIC_RELEASE);
	}
	lck_mtx_unlock(&ring_lock);
	return 0;
}

static const struct cdevsw mic_cdevsw = {
	.d_open = mic_dev_open, .d_close = mic_dev_close, .d_read = mic_dev_read, .d_write = eno_rdwrt,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

/* ---- listening ---------------------------------------------------------------------------------------------- */

static uint32_t mic_secs = 10;

/*
 * The stream run, read for mic_secs (for_darwin: while Darwin has the device open): how loud it is, every
 * second (for Darwin: the first three, then every 30th); into the recording with rec_sound_mic=1; for
 * Darwin into the ring.
 */
static void
listen(bool for_darwin)
{
	uint32_t run[3] = { 0, 0, 0 }, frames = 0, seconds = 0, peak = 0, periods = 0, empty = 0;
	int64_t sum = 0;
	int32_t lowest = 32767, highest = -32768;
	uint64_t squares = 0;
	unsigned next = 0;
	bool unmuted = slimbus_probe, settled = slimbus_probe;
	uint64_t began = mach_absolute_time(), now, elapsed_ms;

	struct hakios_apr_answer answer = { 0 };      /* (said when the DSP did not answer) */

	read_ready = 0;
	reads_done = read_errors = 0;
	if (!hakios_adsp_apr(APR_SVC_ASM, MIC_STREAM_PORT, 0, ASM_SESSION_CMD_RUN_V2, run, sizeof(run), APR_WAIT_MS, &answer) ||
	    answer.opcode != APR_BASIC_RSP_RESULT || answer.words[1] != 0) {
		say("mic: the session, run: REFUSED OR NO ANSWER (%#x %#x)\n", answer.opcode, answer.words[1]);
		return;
	}
	say("mic: the session 2, run: done\n");
	for (unsigned p = 0; p < MIC_PERIODS; p++) {
		if (!mic_read(p)) {
			say("mic: a read could not be sent\n");
			return;
		}
	}
	if (for_darwin) {
		say("mic: LISTENING for Darwin: %u reads of 20 ms given to the DSP\n", MIC_PERIODS);
	} else {
		say("mic: LISTENING: %u reads of 20 ms given to the DSP; for %u s\n", MIC_PERIODS, mic_secs);
	}
	for (;;) {
		absolutetime_to_nanoseconds(mach_absolute_time() - began, &now);
		elapsed_ms = now / NSEC_PER_MSEC;
		if (!unmuted && elapsed_ms >= 200) {            /* TX_MACRO_AMIC_UNMUTE_DELAY_MS */
			unmuted = dec1_unmute();
		}
		if (!settled && elapsed_ms >= 300) {            /* TX_MACRO_AMIC_HPF_DELAY_MS */
			settled = dec1_settled();
		}
		if (tap && elapsed_ms >= 2000 && elapsed_ms < 3000) {
		} else if (tap == 1 && elapsed_ms >= 3000) {
			tap = 2;
		}
		if (stopping || (for_darwin ? !mic_capture_requested() : elapsed_ms >= mic_secs * 1000ull) || broken) {
			break;
		}
		if (!(read_ready & (1u << next))) {
			if (elapsed_ms > 1500 && reads_done == 0) {
				say("mic: NO READ HAS COME BACK in 1.5 s\n");
				break;
			}
			sleep_ms(2);
			continue;
		}
		OSBitAndAtomic(~(1u << next), &read_ready);
		{
			int16_t *samples = (int16_t *)(mic_memory + 4096 * next);
			uint32_t got = read_sizes[next] / 2;
			int16_t stereo[2 * 240];

			hakios_cache_invalidate((uintptr_t)samples, (uintptr_t)samples + MIC_PERIOD_BYTES);
			got = got > MIC_PERIOD_FRAMES ? MIC_PERIOD_FRAMES : got;
			empty += got == 0;
			for (uint32_t i = 0; i < got; i++) {
				int32_t v = samples[i];
				uint32_t a = (uint32_t)(v < 0 ? -v : v);

				sum += v;
				squares += (uint64_t)((int64_t)v * v);
				peak = a > peak ? a : peak;
				lowest = v < lowest ? v : lowest;
				highest = v > highest ? v : highest;
			}
			frames += got;
			if (for_darwin) {
				ring_put(samples, got);
			}
			if (!slimbus_probe && hakios_audio_recording_mic()) {
				for (uint32_t i = 0; i < got; i += 240) {
					uint32_t n = got - i < 240 ? got - i : 240;

					for (uint32_t j = 0; j < n; j++) {
						stereo[2 * j] = stereo[2 * j + 1] = samples[i + j];
					}
					hakios_audio_record_fed(stereo, n);
				}
			}
		}
		periods++;
		(void)mic_read(next);
		next = (next + 1) % MIC_PERIODS;
		if (frames >= MIC_RATE) {
			uint64_t mean_square = squares / frames;
			uint32_t rms = 0;
			int db10 = -999;

			while ((uint64_t)(rms + 1) * (rms + 1) <= mean_square) {
				rms++;
			}
			if (rms > 0) {
				/* 20 log10(rms / 32768), in tenths, by a table of halvings: good enough to tell loud from quiet */
				uint32_t r = rms;
				int tenths = 0;

				while (r < 16384) {
					r *= 2;
					tenths -= 60;   /* 6.02 dB a halving, near enough */
				}
				db10 = tenths - (int)((32768 - r) * 60 / 16384);
			}
			seconds++;
			if (!for_darwin || seconds <= 3 || seconds % 30 == 0) {
				/* Standard deviation distinguishes microphone signal from a DC offset. */
				uint64_t sum_magnitude = sum < 0 ? (uint64_t)-sum : (uint64_t)sum;
				uint64_t variance = (squares * frames - sum_magnitude * sum_magnitude) / ((uint64_t)frames * frames);
				uint32_t ac_rms = 0;
				while ((uint64_t)(ac_rms + 1) * (ac_rms + 1) <= variance) {
					ac_rms++;
				}
				say("mic: second %u: %u frames (%u periods, %u empty), level %d.%d dBFS (rms %u), peak %u, mean %lld, AC rms %u, span %d; "
				    "reads %u, errors %u%s%s\n", seconds, frames, periods, empty, db10 / 10, db10 < 0 ? -db10 % 10 : db10 % 10,
				    rms, peak, sum / (int64_t)frames, ac_rms, highest - lowest, reads_done, read_errors, unmuted ? "" : " (muted)",
				    settled ? "" : " (settling)");
			}
			frames = periods = empty = peak = 0;
			sum = 0;
			lowest = 32767;
			highest = -32768;
			squares = 0;
		}
	}
}

static void
undo(void)
{
	dsp_off(MIC_PORT);
	dec1_off();
	va_mic_off();
	master_off();
	tx_clocks_off();
	pins_restore();
	reset_restore();
	clocks_off();
}

/* Everything up to the stream's run, in a recording's order; false (and `broken') if any of it fails. */
static bool
path_up(void)
{
	if (!clocks_on()) {
		say("mic: the clocks were not all given: the blocks are not touched\n");
		return false;
	}
	if (!reset_release() || !pins_on() || !tx_clocks_on() || !master_on()) {
		return false;
	}
	sleep_ms(5);    /* ("5 ms for SoundWire's auto-enumeration", wcd938x_bind()) */
	if ((codec_device = codec_wait()) == 0) {
		return false;
	}
	swr_write(0xf, SWRS_SCP_INT_STATUS_MASK_1, 0x04, 0xf);  /* (swrm_runtime_resume(): broadcast) */
	sleep_ms(10);
	if (!quiet) {
		codec_look();
	}
	if (level < 3) {
		return true;
	}
	/* the stream and path, the port's format and start, the codec's widgets */
	return bolero_look() && codec_init() && dsp_path_on(MIC_PORT) && dsp_port_on() && dec1_on() && (!adc_on || adc1_on()) &&
	       datapath_on();
}

/*
 * mic=4: the path up whenever Darwin opens /dev/hakios-mic, down when it closes it; after three
 * recordings that broke off, no more until the run ends.
 */
static void
for_darwin(void)
{
	int major = cdevsw_add(-1, &mic_cdevsw);
	unsigned recordings = 0, failures = 0;

	ring = kalloc_data(RING_FRAMES * sizeof(int16_t), Z_WAITOK | Z_ZERO);
	if (ring == NULL || major < 0 ||
	    devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-mic") == NULL) {
		say("mic: /dev/hakios-mic cannot be made\n");
		return;
	}
	say("mic: THE MICROPHONE IS DARWIN'S (/dev/hakios-mic) from here on, until the run ends: it listens only while Darwin records\n");
	while (!stopping) {
		uint64_t began, ns;
		bool failed;

		capture_session = mic_current_session();
		if (!(capture_session & 1)) {
			sleep_ms(20);
			continue;
		}
		lck_mtx_lock(&mic_lock);
		if (stopping) {
			lck_mtx_unlock(&mic_lock);
			break;
		}
		if (!mic_capture_requested()) {
			lck_mtx_unlock(&mic_lock);
			continue;
		}
		recordings++;
		quiet = recordings > 1;
		began = mach_absolute_time();
		say("mic: Darwin records (%u): the path up%s\n", recordings, quiet ? " (the lines that say all went well are not said again)" :
		    "");
		if (slimbus_probe) {
			const uint64_t initial = ring_written;
			nabu_probe_slimbus_ngd();
			failed = mic_capture_requested() && ring_written == initial;
		} else {
			if (path_up()) {
				listen(true);
			}
			failed = broken;
			undo();
		}
		absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns);
		lck_mtx_lock(&ring_lock);
		uint64_t skipped = ring_skipped, dry = ring_dry;
		lck_mtx_unlock(&ring_lock);
		say("mic: Darwin's recording %u %s after %llu.%llu s; last: %s; %llu frames skipped as too late, %llu reads found too little\n",
		    recordings, failed ? "BROKE OFF" : "ended", ns / NSEC_PER_SEC, ns % NSEC_PER_SEC / (NSEC_PER_SEC / 10), last_write,
		    skipped, dry);
		lck_mtx_unlock(&mic_lock);
		if (failed) {
			broken = false;
			if (++failures >= 3) {
				say("mic: three recordings broke off: the microphone stays off until the run ends\n");
				break;
			}
			/* (not again until Darwin has closed the device and opened it again) */
			while (mic_capture_requested() && !stopping) {
				sleep_ms(20);
			}
		}
	}
}

static void
mic_thread(__unused void *parameter, __unused wait_result_t result)
{
	say("mic: level %u: %s\n", level, slimbus_probe ? "Nabu SLIMbus probe" :
	    level == 1 ? "a look, after the LPASS's votes and clocks; nothing written to the codec" :
	    level == 2 ? "the codec brought up to answer on SoundWire, nothing of it set; then all undone" :
	    level == 3 ? "the main microphone, as Android records from it, listened to; then all undone" :
	    "the main microphone for Darwin (/dev/hakios-mic), up while Darwin records");
	if (slimbus_probe ? level == 9 : level == 4) {
		for_darwin();
	} else if (slimbus_probe) {
		lck_mtx_lock(&mic_lock);
		if (!stopping) {
			if (level == 1) {
				if (nabu_set_slimbus_format()) {
					say("mic: Nabu DSP accepted the SLIMbus format without starting the capture port\n");
				}
			} else {
				nabu_probe_slimbus_ngd();
			}
		}
		lck_mtx_unlock(&mic_lock);
	} else {
		lck_mtx_lock(&mic_lock);
		if (level == 1) {
			if (clocks_on()) {
				sleep_ms(10);
				look();
			} else {
				say("mic: the clocks were not all given: the blocks are not touched\n");
			}
		} else {
			if (path_up() && level >= 3) {
				listen(false);
			}
			say("mic: %s; last: %s\n", broken ? "STOPPED" : level >= 3 ? "listened" : "done", last_write);
		}
		undo();
		lck_mtx_unlock(&mic_lock);
	}
	running = false;
	say("mic: done\n");
	thread_terminate(current_thread());
}

void
hakios_mic_dsp_up(void)
{
	const struct hakios_board *board;
	thread_t thread;

	if (!PE_parse_boot_argn("mic", &level, sizeof(level)) || level == 0) {
		return;
	}
	board = hakios_board();
	/* On Nabu, mic=9 serves the top microphone on demand via /dev/hakios-mic. */
	slimbus_probe = level <= 9 && board != NULL && strcmp(board->name, "nabu") == 0;
	if (!slimbus_probe && !hakios_board_has(HAKIOS_HAS_MIC_WCD938X)) {
		/* the codec, its pins and its SoundWire wiring below are one phone's */
		say("mic: disabled: this board's board.dts lists no \"mic-wcd938x\"\n");
		level = 0;
		return;
	}
	if (!slimbus_probe && (hakios_board()->pins.tlmm == 0 || hakios_board()->lpass.tx_macro == 0)) {
		say("mic: disabled: the SoC file does not say where the pins and the audio subsystem's blocks are (pins { }, lpass { })\n");
		level = 0;
		return;
	}
	if (!slimbus_probe && !hakios_board()->mic.wired) {
		say("mic: disabled: the board file does not say which pin the codec's reset is on (mic { })\n");
		level = 0;
		return;
	}
	if (slimbus_probe) {
		nabu_mic_route = 1;
		(void)PE_parse_boot_argn("mic_route", &nabu_mic_route, sizeof(nabu_mic_route));
		if (nabu_mic_route > 1) {
			nabu_mic_route = 1;
		}
		if (level >= 6) {
			mic_secs = 3;
		}
	}
	if (!slimbus_probe) {
		blocks_from_board();
		level = level > 4 ? 4 : level;
		PE_parse_boot_argn("mic_secs", &mic_secs, sizeof(mic_secs));
		PE_parse_boot_argn("mic_input", &smic_input, sizeof(smic_input));
		PE_parse_boot_argn("mic_adc", &adc_on, sizeof(adc_on));
		PE_parse_boot_argn("mic_main", &main_timing, sizeof(main_timing));
		PE_parse_boot_argn("mic_test", &test_bits, sizeof(test_bits));
		PE_parse_boot_argn("mic_tap", &tap, sizeof(tap));
		mic_secs = mic_secs < 1 ? 1 : mic_secs > 600 ? 600 : mic_secs;
	}
	running = true;
	if (kernel_thread_start(mic_thread, NULL, &thread) != KERN_SUCCESS) {
		running = false;
		return;
	}
	thread_deallocate(thread);
}

void
hakios_mic_dsp_down(void)
{
	stopping = true;
	if (running) {
		lck_mtx_lock(&mic_lock);
		if (!slimbus_probe) {
			undo();
		}
		lck_mtx_unlock(&mic_lock);
	}
}
