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
#include <sys/errno.h>
#include <sys/board/audio.h>
#include <sys/board/input.h>
#include <sys/board/qmi.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "cache.h"
#include "board.h"
#include "display_power.h"
#include "time.h"

static LCK_GRP_DECLARE(mic_lock_group, "hakios-mic");
static LCK_MTX_DECLARE(mic_lock, &mic_lock_group);

static uint32_t level;
static bool running;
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

/* A line that says all went as it should: not said again in Darwin's later recordings (mic=9), where it is the same each time. */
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

static bool broken;
static char last_write[120] = "nothing written";

struct block {
	const char *name;
	uint32_t phys, size;
	vm_offset_t base;
};

/* ---- the DSP: votes and clocks ------------------------------------------------------------------- */

#define APR_SVC_AFE                             4
#define APR_BASIC_RSP_RESULT                    0x000110e8u
#define APR_WAIT_MS                             1000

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

/* ---- the DSP: the codec DMA port, a device path for recording, a stream that is read ------------------ */

#define APR_SVC_ASM                             7
#define APR_SVC_ADM                             8
#define AFE_PORT_CMD_DEVICE_START               0x000100e5u
#define AFE_PORT_CMD_DEVICE_STOP                0x000100e6u
#define AFE_PORT_CMD_SET_PARAM_V2               0x000100efu
#define AFE_MODULE_AUDIO_DEV_INTERFACE          0x0001020cu
#define AFE_PARAM_ID_SLIMBUS_CONFIG             0x00010212u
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
#define MIC_SESSION                             2
#define MIC_STREAM_PORT                         (MIC_SESSION << 8 | 1)
#define READ_TOKEN                              0x40000000u
#define PCM_CHANNEL_FC                          3
#define MIC_RATE                                48000
#define MIC_PERIODS                             8
#define MIC_PERIOD_FRAMES                       960
#define MIC_PERIOD_BYTES                        (MIC_PERIOD_FRAMES * 2)

static uintptr_t mic_memory;
static uint64_t mic_address;
static bool memory_taken, mic_mapped, mic_copp_open, mic_stream_open, mic_port_on;
static uint32_t mic_map_handle, mic_copp;
static volatile uint32_t read_ready, read_errors, reads_done;
static volatile uint32_t read_sizes[MIC_PERIODS];
static volatile uint64_t read_times[MIC_PERIODS];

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
		read_times[token & 0x3fffffff] = mach_absolute_time();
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
		{ 0x09, 0x01 },
		{ 0x00, 0x07 },
		{ 0x1b, 0x19 },
		{ 0x1c, 0x15, true },
		{ 0x00, 0x00 },
		{ 0x11, 0x05 }, { 0x11, 0x07 },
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
		request = clock + 4;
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
		{ r->dec_vol, 0xff, 0x09 },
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

/* ---- mic=9: the microphone for Darwin ------------------------------------------------------------------- */

/*
 * What the microphone hears goes into a ring, and /dev/hakios-mic gives it to Darwin's audio server
 * (HakiosAudio.driver's device "Codec", components/audio/audio_plugin.c): 16-bit samples, one channel,
 * 48 kHz. The path is up only while the device is open (the audio server opens it when its input
 * starts and closes it when it stops), and a read never waits: it gives what has come, keeping the
 * reader about 40 ms behind the DSP (it comes in 20 ms periods), and nothing until that much is
 * there; the audio server makes up the rest with silence.
 */
#define RING_FRAMES             65536
#define RING_KEEP               2880
#define RING_MOST               48000

static LCK_MTX_DECLARE(ring_lock, &mic_lock_group);
static int16_t *ring;
static uint64_t ring_written, ring_read;
static bool ring_primed;
static uint64_t ring_skipped, ring_dry;
static struct hakios_audio_clock mic_clock;
static uint32_t mic_clock_pending;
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
mic_clock_detach_locked(void)
{
	mic_clock.frames = 0;
	mic_clock.host_time = 0;
	mic_clock.attached = 0;
	mic_clock.generation++;
	mic_clock_pending = 0;
}

static void
ring_put(const int16_t *samples, uint32_t count, uint64_t host_time)
{
	lck_mtx_lock(&ring_lock);
	if (mic_capture_requested()) {
		for (uint32_t i = 0; i < count; i++) {
			ring[(ring_written + i) % RING_FRAMES] = samples[i];
		}
		ring_written += count;
		if (count > 0) {
			mic_clock.attached = 1;
			mic_clock_pending += count;
			if (mic_clock_pending >= HAKIOS_AUDIO_CLOCK_FRAMES) {
				uint32_t complete = mic_clock_pending - mic_clock_pending % HAKIOS_AUDIO_CLOCK_FRAMES;

				mic_clock.frames += complete;
				mic_clock.host_time = host_time != 0 ? host_time : mach_absolute_time();
				mic_clock_pending -= complete;
			}
		}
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
mic_dev_ioctl(__unused dev_t dev, u_long cmd, caddr_t data, __unused int fflag, __unused struct proc *p)
{
	if (cmd == HAKIOS_AUDIO_GET_CLOCK) {
		lck_mtx_lock(&ring_lock);
		*(struct hakios_audio_clock *)data = mic_clock;
		lck_mtx_unlock(&ring_lock);
		return 0;
	}
	return ENOTTY;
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
		mic_clock_detach_locked();
		__atomic_store_n(&mic_session, session + 1, __ATOMIC_RELEASE);
		hakios_audio_session(2, true);
		thread_wakeup(&mic_session);
	}
	lck_mtx_unlock(&ring_lock);
	hakios_audio_activity();
	return 0;
}

/* (on the last close) */
static int
mic_dev_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *p)
{
	lck_mtx_lock(&ring_lock);
	uint32_t session = mic_current_session();

	if (session & 1) {
		mic_clock_detach_locked();
		__atomic_store_n(&mic_session, session + 1, __ATOMIC_RELEASE);
		hakios_audio_session(2, false);
	}
	lck_mtx_unlock(&ring_lock);
	return 0;
}

static const struct cdevsw mic_cdevsw = {
	.d_open = mic_dev_open, .d_close = mic_dev_close, .d_read = mic_dev_read, .d_write = eno_rdwrt,
	.d_ioctl = mic_dev_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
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
	uint64_t began = mach_absolute_time(), now, elapsed_ms;

	struct hakios_apr_answer answer = { 0 };

	uint32_t queued = 0;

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
		queued |= 1u << p;
	}
	if (for_darwin) {
		say("mic: LISTENING for Darwin: %u reads of 20 ms given to the DSP\n", MIC_PERIODS);
	} else {
		say("mic: LISTENING: %u reads of 20 ms given to the DSP; for %u s\n", MIC_PERIODS, mic_secs);
	}
	for (;;) {
		absolutetime_to_nanoseconds(mach_absolute_time() - began, &now);
		elapsed_ms = now / NSEC_PER_MSEC;
		if (stopping || (for_darwin ? !mic_capture_requested() : elapsed_ms >= mic_secs * 1000ull) || broken) {
			break;
		}
		if (queued != (1u << MIC_PERIODS) - 1) {
			for (unsigned p = 0; p < MIC_PERIODS; p++) {
				if (!(queued & (1u << p)) && mic_read(p)) {
					queued |= 1u << p;
				}
			}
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
		queued &= ~(1u << next);
		{
			int16_t *samples = (int16_t *)(mic_memory + 4096 * next);
			uint32_t got = read_sizes[next] / 2;
			uint64_t done_time = read_times[next];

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
				ring_put(samples, got, done_time);
			}
		}
		periods++;
		if (mic_read(next)) {
			queued |= 1u << next;
		}
		next = (next + 1) % MIC_PERIODS;
		if (frames >= MIC_RATE) {
			uint64_t mean_square = squares / frames;
			uint32_t rms = 0;
			int db10 = -999;

			while ((uint64_t)(rms + 1) * (rms + 1) <= mean_square) {
				rms++;
			}
			if (rms > 0) {
				uint32_t r = rms;
				int tenths = 0;

				while (r < 16384) {
					r *= 2;
					tenths -= 60;
				}
				db10 = tenths - (int)((32768 - r) * 60 / 16384);
			}
			seconds++;
			if (!for_darwin || seconds <= 3 || seconds % 10 == 0) {
				uint64_t sum_magnitude = sum < 0 ? (uint64_t)-sum : (uint64_t)sum;
				uint64_t variance = (squares * frames - sum_magnitude * sum_magnitude) / ((uint64_t)frames * frames);
				uint32_t ac_rms = 0;
				while ((uint64_t)(ac_rms + 1) * (ac_rms + 1) <= variance) {
					ac_rms++;
				}
				say("mic: second %u: %u frames (%u periods, %u empty), level %d.%d dBFS (rms %u), peak %u, mean %lld, AC rms %u, span %d; "
				    "reads %u, errors %u\n", seconds, frames, periods, empty, db10 / 10, db10 < 0 ? -db10 % 10 : db10 % 10,
				    rms, peak, sum / (int64_t)frames, ac_rms, highest - lowest, reads_done, read_errors);
			}
			frames = periods = empty = peak = 0;
			sum = 0;
			lowest = 32767;
			highest = -32768;
			squares = 0;
		}
	}
	if (for_darwin) {
		lck_mtx_lock(&ring_lock);
		mic_clock_detach_locked();
		lck_mtx_unlock(&ring_lock);
	}
}

#define MIC_IDLE_DARK_MS 5000

static void
mic_wait_open(void)
{
	static bool dark_said;
	bool dark = hakios_display_dark();

	if (dark && !dark_said) {
		dark_said = true;
		say("sleep_key: mic idle wait %u ms while dark (an open wakes it)\n", MIC_IDLE_DARK_MS);
	}
	assert_wait_timeout(&mic_session, THREAD_UNINT, dark ? MIC_IDLE_DARK_MS : 20, NSEC_PER_MSEC);
	if ((mic_current_session() & 1) || stopping) {
		clear_wait(current_thread(), THREAD_AWAKENED);
		return;
	}
	thread_block(THREAD_CONTINUE_NULL);
}

/*
 * mic=9: the path up whenever Darwin opens /dev/hakios-mic, down when it closes it; after three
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
			mic_wait_open();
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
		const uint64_t initial = ring_written;
		nabu_probe_slimbus_ngd();
		failed = mic_capture_requested() && ring_written == initial;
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

			while (mic_capture_requested() && !stopping) {
				sleep_ms(20);
			}
		}
	}
}

static void
mic_thread(__unused void *parameter, __unused wait_result_t result)
{
	say("mic: level %u: Nabu SLIMbus probe\n", level);
	if (level == 9) {
		for_darwin();
	} else {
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
	if (level > 9 || board == NULL || strcmp(board->name, "nabu") != 0) {
		say("mic: disabled: mic=1..9 is for nabu\n");
		level = 0;
		return;
	}
	nabu_mic_route = 1;
	(void)PE_parse_boot_argn("mic_route", &nabu_mic_route, sizeof(nabu_mic_route));
	if (nabu_mic_route > 1) {
		nabu_mic_route = 1;
	}
	if (level >= 6) {
		mic_secs = 3;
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
		lck_mtx_unlock(&mic_lock);
	}
}
