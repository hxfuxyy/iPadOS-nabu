/* Behavioral model for the fail-stop gates, config command W1C safety and rollback.
 * One scenario per process because kernel driver state persists during a boot. */
#include "fakekernel.h"
#include "board/board.h"
#include <stdarg.h>
#include <assert.h>
#include "cmd_db_image.h"
#include "rsc_model.h"
static unsigned writes, config_reads, power_writes;
static bool bar_probe, high_probe, stuck_phy, stuck_link, no_dll, bad_id, bad_bar, stuck_clock, stuck_atu, bar32;
static bool firmware_present, boot_timeout, boot_error, bhie_error, no_irq, reset_stuck, smmu_denied, sid_busy, irq_fail, bad_hw;
static bool ipcr_start_ack, ipcr_bad_event, wlfw_available, wlfw_refuse_m3;
static unsigned irq_attached;
static bool cold_start, rail_enabled[2];
static bool phy_stopped, diagnostic_stopped;
static pthread_t boot_thread;
static void model_ipcr_command(void);
static uint64_t irqs[32];
static char trace[2*1024*1024];
static size_t trace_at;
void hakios_tl(const char *, ...) __printflike(1, 2);
void hakios_tl(const char *format, ...)
{
	va_list ap;
	va_start(ap, format);
	trace_at += (size_t)vsnprintf(trace + trace_at, sizeof(trace) - trace_at, format, ap);
	va_end(ap);
	assert(trace_at < sizeof(trace));
	if (!strcmp(format, "qca6390: %u BEGIN\n"))
		assert(!pthread_equal(pthread_self(), boot_thread));
	if (!strncmp(format, "qca6390: STOP", sizeof("qca6390: STOP") - 1) ||
	    !strncmp(format, "qca6390: FAIL quiesce;", sizeof("qca6390: FAIL quiesce;") - 1))
		__atomic_store_n(&diagnostic_stopped, true, __ATOMIC_RELEASE);
}
static struct { vm_offset_t addr; uint32_t value; } regs[2048];
static unsigned regs_count;
static uint32_t load(vm_offset_t a)
{
	for (unsigned i = 0; i < regs_count; i++) if (regs[i].addr == a) return regs[i].value;
	return 0;
}
static void store(vm_offset_t a, uint32_t v)
{
	for (unsigned i = 0; i < regs_count; i++) if (regs[i].addr == a) { regs[i].value = v; return; }
	assert(regs_count < 2048);
	regs[regs_count++] = (__typeof__(regs[0])){a, v};
}
vm_offset_t ml_io_map(vm_offset_t a, vm_size_t size __unused) { return a; }
vm_offset_t ml_io_map_wcomb(vm_offset_t a, vm_size_t size __unused)
{
	return a == 0x85f20000 ? (vm_offset_t)DB : a > 0x100000000ull ? a : 0;
}
void hakios_spmi_lock(void) {}
void hakios_spmi_unlock(void) {}
void hakios_rpmh_lock(void) {}
void hakios_rpmh_unlock(void) {}
LCK_MTX_DECLARE(hakios_smmu_lock, NULL);
uint64_t kvtophys(vm_offset_t va) { return va; }
kern_return_t gic_v3_spi_attach(uint32_t id, bool edge __unused, void (*handler)(void *, uint32_t) __unused, void *ctx __unused)
{ assert(id >= 800 && id < 832); if (irq_fail && id == 803) return KERN_FAILURE; irq_attached++; return KERN_SUCCESS; }
void gic_v3_spi_mask(uint32_t id) { assert(id >= 800 && id < 832); }
void gic_v3_spi_unmask(uint32_t id) { assert(id >= 800 && id < 832); }
void gic_v3_spi_detach(uint32_t id) { assert(id >= 800 && id < 832); assert(irq_attached); irq_attached--; }
uint64_t gic_v3_spi_count(uint32_t id) { return no_irq ? 0 : irqs[id - 800]; }
const uint8_t *hakios_image_file(const char *dir, const char *name, uint64_t *size, int *disk __unused)
{
	static uint8_t firmware[768*1024];
	assert(!strcmp(dir, "fw"));
	if (!firmware_present) return NULL;
	if (!strcmp(name,"amss.bin")) { *size = sizeof(firmware); return firmware; }
	if (!strcmp(name,"m3.bin")) { *size = 4096; return firmware; }
	if (wlfw_available && !strcmp(name, "board.bin")) { *size = 7000; return firmware; }
	return NULL;
}
static uint32_t offsets[256];
static struct hakios_board test_board = {
	.soc = "sm8150", .features = HAKIOS_HAS_WIFI_QCA6390_PCIE,
	.clocks.gcc = 0x100000,
	.pins = {.tlmm = 0x3000000, .offsets = offsets, .size = 0x100000},
	.spmi = {.core = 0xc440000, .cnfg = 0xc40a000, .observer = 0xe600000},
	.qca6390 = {
		.windows = {0x1c00000,0x4000,0x1c06000,0x1000,0x60000000,0xf1d,0x60000f20,0xa8,
		    0x60001000,0x1000,0x60100000,0x100000,0x60200000,0x100000,0x60300000,0x3d00000},
		.dma = {0x15000000,0x100000,0x100,0x1d80,0x17a00040,800,0xa0000000,0x10000000},
		.gdsc = 0x16b004, .phy_status = 0x814, .phy_status_bit = 6, .phy_power_down = 0x840,
		.phy_version = 0x83e, .wlan_en = 169, .clkreq = 36, .ep_latency_ms = 10,
		.supplies = {"ldoc3", "ldoa5"}, .supply_mv = {1200,880}
	}
};
const struct hakios_board *hakios_board(void) { return &test_board; }
bool hakios_board_has(uint32_t f) { return !!(test_board.features & f); }

/* On Nabu these accesses may stall the CPU instead of returning an error. */
static void check_rc_access(vm_offset_t a)
{
	bool controller = (a >= 0x1c00000 && a < 0x1c04000) ||
	    (a >= 0x60000000 && a < 0x64000000);
	bool phy = a >= 0x1c06000 && a < 0x1c07000;
	if (controller || phy) {
		assert(load(0x16b004) & 0x80000000u);
		assert(!phy_stopped);
		assert(!(load(phy ? 0x16c01c : 0x16b000) & 1));
	}
}

uint32_t hakios_test_rd(vm_offset_t a)
{
	check_rc_access(a);
	if (rsc.base && a >= rsc.base && a < rsc.base + 0x2a0)
		return rsc_model_rd(a);
	if (a >= 0xe600000 && a < 0xe600100) {
		unsigned channel = (unsigned)(a - 0xe600000) / 0x80;
		unsigned off = (unsigned)(a - 0xe600000) % 0x80;
		unsigned reg = (load(0xe600000 + channel*0x80) >> 4) & 0xff;
		if (off == 8) return 1;
		bool enabled = !cold_start || rail_enabled[channel];
		if (off == 0x18) return reg == 4 ? (channel ? 0x6c04 : 0x6b04) : reg == 8 ? (enabled ? 0x80 : 0) : channel ? 880 : 1200;
		if (off == 0x1c) return enabled ? 0x00800700 : 0;
	}
	if (a == 0x16b01c && stuck_clock) return 0x80000000u;
	if (cold_start && a == 0x16b020 && (load(0x15200c) & 8)) return 0;
	if (a == 0x60001004 && stuck_atu) return 0;
	if (a == 0x1c06814) return stuck_phy ? 0x40 : 0;
	if (a == 0x3000000 + offsets[169] + 4) return load(a) | ((load(a) >> 1) & 1);
	if (a == 0x60000f28)
		return !stuck_link && (load(0x1c001b0) & 0x100) ? 0x11400 : 0x1000;
	if (a == 0x60000080)
		return load(a) | (!stuck_link && !no_dll && (load(0x1c001b0) & 0x100) ? 1u << 29 : 0);
	if (a == 0x6000072c) return 0x8200000; /* DEBUG1 alone does not certify link-up */
	if (a >= 0x60100000 && a < 0x60101000) {
		config_reads++;
		assert(load(0x60001004) & 0x80000000u);
		assert(!stuck_link);
		if (a == 0x60100000) return bad_id ? 0xffffffffu : 0x110117cb;
		if (a == 0x60100010 && bar_probe) return bad_bar ? 0 : bar32 ? 0xffe00000 : 0xffe00004;
		if (a == 0x60100014 && high_probe) return 0xffffffffu;
	}
	if (smmu_denied && a == 0x15000800) return 0;
	if (a == 0x60400224 && bad_hw) return 0x100;
	return load(a);
}
void hakios_test_wr(vm_offset_t a, uint32_t v)
{
	check_rc_access(a);
	if (a == 0x1c06840 && v == 0) {
		assert(!(load(0x1c001b0) & 0x100));
		assert(!(load(0x3000000 + offsets[169] + 4) & 2));
		assert(load(0x1c06800) == 1 && load(0x1c06844) == 0);
		phy_stopped = true;
	}
	if (a == 0x1c001b0 && (v & 0x100)) {
		assert(load(0x3000000 + offsets[169] + 4) & 2);
		assert(load(0x3000000 + offsets[36]) == 7);
		assert(load(0x1c00000) == 0x365e && load(0x1c061ac) == 0xb9);
	}
	writes++;
	if (a >= 0xe600000 && a < 0xe600100) {
		assert(((v >> 27) & 0x1f) == 1); /* read request only */
	} else power_writes++;
	if (rsc.base && a >= rsc.base && a < rsc.base + 0x2a0) {
		if (a == rsc.base + 0x14 && (v & (1u << 24))) {
			for (unsigned i = 0; i < COMMANDS; i++) {
				if (rsc.enabled & (1u << i)) {
					if (rsc.address[i] == 0x41e04) rail_enabled[0] = rsc.data[i] != 0;
					if (rsc.address[i] == 0x40b04) rail_enabled[1] = rsc.data[i] != 0;
				}
			}
		}
		rsc_model_wr(a, v);
		return;
	}
	if (cold_start && a == 0x16b004) {
		v = (v & ~0x80000000u) | ((v & 1) ? 0 : 0x80000000u);
		store(0x16b008, (v & 1) ? (1u << 15) : (1u << 16));
	}
	if (cold_start && (a == 0x16f02c || a == 0x16f030 || a == 0x16f004))
		v = (v & ~0x80000000u) | ((v & 1) ? 0 : 0x80000000u);
	if (a == 0x16b02c || a == 0x16f014)
		v &= ~1u;
	if (a == 0x60100004) {
		assert(!(v & 0xffff0000u)); /* never acknowledge W1C status */
		assert(!(v & 4) || firmware_present); /* DMA only after firmware preflight */
	}
	if (a == 0x60100010) bar_probe = v == 0xffffffffu;
	if (a == 0x60100014) high_probe = v == 0xffffffffu;
	if (a == 0x15080058) v = 0; /* context fault W1C */
	if (a == 0x60410018 && !boot_timeout) { store(0x6041002c, boot_error ? 0xc0000000 : 0x80000000); store(0x60410028, 1); store(0x60400048, 1); irqs[0]++; }
	if (a == 0x60400038 && v == 0x200) store(0x60400048, 0x201);
	if (a == 0x6042003c) { store(0x60420044, bhie_error ? 0xc0000000 : 0x80000000); store(0x60410028, 2); irqs[1]++; }
	if (a == 0x60400038 && (v & 2) && !reset_stuck) v = 0;
	store(a, v);
	if (a == 0x60400070 && ipcr_start_ack) {
		model_ipcr_command();
	}
}
#define HAKIOS_MMIO_TEST 1
#include "board/qca6390.c"

static void model_ipcr_command(void)
{
	volatile struct qca_mhi_context *event = &qca_mhi.events[0];
	unsigned slot = (unsigned)((event->rp - event->base) / sizeof(struct qca_mhi_tre));
	unsigned channel = qca_mhi.commands[qca_cmd_write - 1].d1 >> 24;

	assert(channel == (slot == 0 ? QCA_IPCR_TX : QCA_IPCR_RX));
	assert(qca_mhi.channels[channel].event == 1);
	qca_mhi.event_rings[0][slot] = (struct qca_mhi_tre){
		.ptr = qca_cmd_pending + (ipcr_bad_event ? 16 : 0),
		.d0 = QCA_MHI_SUCCESS << 24,
		.d1 = QCA_MHI_CMD_COMPLETE << 16,
	};
	event->rp += sizeof(struct qca_mhi_tre);
}

struct hakios_qrtr_port {
	hakios_qrtr_receive_t receive;
	hakios_qrtr_server_t server;
	void *context;
};
static struct hakios_qrtr_port model_port;
static unsigned model_request_index;

static struct hakios_qrtr_port *
model_open(hakios_qrtr_receive_t receive, hakios_qrtr_server_t server, void *context)
{
	assert(wlfw_available);
	model_port = (struct hakios_qrtr_port){receive, server, context};
	return &model_port;
}

static int
model_lookup(struct hakios_qrtr_port *port, uint32_t service, uint32_t version, uint32_t instance)
{
	assert(service == QCA_WLFW_SERVICE && version == 1 && instance == 1);
	port->server(port->context, true, service, version, instance, 2, 0x4001);
	return 0;
}

static void
model_close(struct hakios_qrtr_port *port)
{
	assert(port == &model_port);
	assert(model_request_index == 7);
}

static void
model_message(struct hakios_qrtr_port *port, unsigned type, unsigned message, unsigned txn,
    const struct qmi_elem_info *ei, const void *data)
{
	uint8_t packet[QCA_IPCR_MTU];
	int length = hakios_qmi_encode(type, message, txn, ei, data, packet, sizeof(packet));

	assert(length >= QMI_HEADER_SIZE);
	port->receive(port->context, 2, 0x4001, packet, (size_t)length);
}

static int
model_send(struct hakios_qrtr_port *port, uint32_t node, uint32_t target, const void *data, size_t length)
{
	const uint8_t *header = data;
	unsigned request = header[3] | header[4] << 8, txn = header[1] | header[2] << 8;
	static const unsigned order[] = {0x20, 0x34, 0x36, 0x24, 0x25, 0x25, 0x3c};
	struct qmi_response_type_v01 result = {0};
	bool last_bdf = model_request_index == 5;

	assert(node == 2 && target == 0x4001 && header[0] == QMI_REQUEST);
	assert(model_request_index < sizeof(order) / sizeof(order[0]));
	assert(request == order[model_request_index++]);
	switch (request) {
	case QCA_WLFW_HOST_CAP: {
		const uint8_t clients_tlv[] = {0x10, 4, 0, 1, 0, 0, 0};
		struct qca_wlfw_mem_request memory = {.count = 1, .segments = {{.size = 4096, .type = 1}}};

		assert(length >= QMI_HEADER_SIZE + sizeof(clients_tlv));
		assert(memcmp(header + QMI_HEADER_SIZE, clients_tlv, sizeof(clients_tlv)) == 0);
		model_message(port, QMI_INDICATION, QCA_WLFW_REQUEST_MEM, 0, qca_wlfw_mem_request_ei, &memory);
		break;
	}
	case QCA_WLFW_RESPOND_MEM: {
		struct qca_wlfw_mem_response memory = {0};

		assert(hakios_qmi_decode(data, length, qca_wlfw_mem_response_ei, &memory) > 0);
		assert(memory.count == 1 && memory.mappings[0].size == 4096 && memory.mappings[0].type == 1);
		assert(memory.mappings[0].address >= test_board.qca6390.dma[6]);
		assert(memory.mappings[0].address < test_board.qca6390.dma[6] + test_board.qca6390.dma[7]);
		model_message(port, QMI_INDICATION, QCA_WLFW_MEM_READY, 0, qca_wlfw_empty, NULL);
		break;
	}
	case QCA_WLFW_CAP: {
		const struct qca_wlfw_cap cap = {.chip_valid = 1, .board_valid = 1, .chip.id = 1, .board = 42};

		model_message(port, QMI_RESPONSE, request, txn, qca_wlfw_cap_ei, &cap);
		return 0;
	}
	case QCA_WLFW_BDF: {
		struct qca_wlfw_bdf bdf = {0};

		assert(hakios_qmi_decode(data, length, qca_wlfw_bdf_ei, &bdf) > 0);
		assert(bdf.file == 42 && bdf.segment == (unsigned)last_bdf && bdf.end == (unsigned)last_bdf);
		assert(bdf.length == (last_bdf ? 7000 - QCA_WLFW_BDF_CHUNK : QCA_WLFW_BDF_CHUNK));
		break;
	}
	case QCA_WLFW_M3: {
		struct qca_wlfw_m3 m3 = {0};

		assert(hakios_qmi_decode(data, length, qca_wlfw_m3_ei, &m3) > 0);
		assert(m3.address == qca_mhi.m3_iova && m3.size == 4096);
		if (wlfw_refuse_m3) {
			result.result = 1;
			result.error = 3;
		} else {
			model_message(port, QMI_INDICATION, QCA_WLFW_INIT_DONE, 0, qca_wlfw_empty, NULL);
		}
		break;
	}
	}
	model_message(port, QMI_RESPONSE, request, txn, qca_wlfw_result, &result);
	return 0;
}

/* Exercise DMA-facing transfer rings before the polling thread starts. */
static const uint8_t model_ipcr_data[] = {1, 2, 3, 4};

static void
model_ipcr_transfer(void)
{
	const uint32_t eot = QCA_MHI_EOT << 24 | sizeof(model_ipcr_data);
	uint64_t tx = qca_ipcr_tx.base, rx = qca_ipcr_rx.base;

	assert(qca_ipcr_send(model_ipcr_data, sizeof(model_ipcr_data)) == 0);
	assert(qca_ipcr_tx.tre[0].ptr == qca_ipcr_tx.buffer_base);
	assert(qca_ipcr_tx.tre[0].d0 == sizeof(model_ipcr_data));
	assert(memcmp(qca_ipcr_tx.buffers, model_ipcr_data, sizeof(model_ipcr_data)) == 0);
	assert(qca_mhi.channels[QCA_IPCR_TX].wp == tx + 16);
	memcpy(qca_ipcr_rx.buffers, model_ipcr_data, sizeof(model_ipcr_data));
	qca_mhi.event_rings[1][0] = (struct qca_mhi_tre){tx, eot, QCA_IPCR_TX << 24 | QCA_MHI_TRANSFER_EVENT << 16};
	qca_mhi.event_rings[1][1] = (struct qca_mhi_tre){rx, eot, QCA_IPCR_RX << 24 | QCA_MHI_TRANSFER_EVENT << 16};
	qca_mhi.events[1].rp += 32;
	assert(qca_ipcr_poll());
	assert(qca_ipcr_tx.read == 1 && qca_ipcr_rx.read == 1 && qca_ipcr_rx.write == 0);
	assert(qca_mhi.channels[QCA_IPCR_RX].wp == rx);
	assert(qca_mhi.events[1].wp == qca_mhi.events[1].base + 16);
}

const struct hakios_qrtr_ops *
hakios_wifi_qrtr_mhi_start(int (*send)(const void *, uint32_t))
{
	static const struct hakios_qrtr_ops ops = {
		.open = model_open, .lookup = model_lookup, .close = model_close, .send = model_send,
	};

	assert(send == qca_ipcr_send);
	assert(qca_ipcr_rx.write == QCA_IPCR_SLOTS - 1);
	model_ipcr_transfer();
	return &ops;
}

void hakios_wifi_qrtr_mhi_service(const uint8_t *data, uint32_t length)
{
	if (data) {
		assert(length == sizeof(model_ipcr_data));
		assert(memcmp(data, model_ipcr_data, length) == 0);
	} else {
		assert(length == 0);
	}
}

void hakios_wifi_qrtr_mhi_stop(void) {}

static void model_board_selection(void)
{
	const uint8_t container[] = {
		'Q','C','A','-','A','T','H','1','1','K','-','B','O','A','R','D',0,0,0,0,
		0,0,0,0, 24,0,0,0,
		0,0,0,0, 3,0,0,0, 'p','c','i',0,
		1,0,0,0, 4,0,0,0, 0x7f,'E','L','F',
	};
	uint64_t length = 0;

	assert(qca_board_lookup(container, sizeof(container), "pci", &length) == container + sizeof(container) - 4);
	assert(length == 4);
	assert(qca_board_lookup(container, sizeof(container), "pcie", &length) == NULL);
	assert(qca_board_lookup(container, sizeof(container) - 1, "pci", &length) == NULL);
}


int main(int argc, char **argv)
{
	if (argc == 1) {
		puts("off invalid wrong-board survey power-only rails gdsc cold cold-clock-timeout cold-inherited-refgen cold-active-refgen active phy-timeout link-timeout cold-link-timeout link-no-dll clock-timeout atu-timeout bad-id bad-bar bar32 success bad-hw dma smmu-denied sid-busy irq-fail missing-fw mhi bhi-error bhie-error mhi-no-irq mhi-reset-stuck later-gate ipcr-bad-event wlfw wlfw-later-gates wlfw-m3-refused");
		return 0;
	}
	assert(argc == 2);
	const char *s = argv[1];
	bool active_refgen = !strcmp(s, "cold-active-refgen");
	bool inherited_refgen = active_refgen || !strcmp(s, "cold-inherited-refgen");
	for (unsigned i = 0; i < 256; i++) offsets[i] = i*0x1000;
	store(0xc440000, 0x50000000); store(0xc440004, 2);
	store(0xc440900, 0x54200); store(0xc440904, 0x14400);
	store(0x16b004, 0x80000000u); store(0x16b030, 1); store(0x16f018, 1);
	store(0x60000034, 0x70); store(0x60000070, 0x10);
	store(0x60100010, 4);
	store(0x60400224, 0x200);
	store(0x15000020, 0x08000008); store(0x15000024, 0x60000008); /* 128 4K pages + 128 context pages */
	store(0x60100034, 0x40); store(0x60100040, 0x008a7005); /* MSI64 -> PCIe capability, 32 capable */
	store(0x60100070, 0x10);
	store(0x60400000, 0x80000); store(0x60400028, 0x10000); store(0x6040002c, 0x20000);
	store(0x60400018, 0x30000); store(0x60400020, 0x30800); store(0x60100004, 0xa5a50000);
	store(0x15200c, 0x40000000u); /* another consumer's shared clock vote */
	boot_args = "qca6390_step=3";
	if (!strcmp(s,"off")) boot_args = "";
	else if (!strcmp(s,"invalid")) boot_args = "qca6390_step=10";
	else if (!strcmp(s,"wrong-board")) test_board.features = 0;
	else if (!strcmp(s,"survey")) boot_args = "qca6390_step=1";
	else if (!strcmp(s,"power-only")) boot_args = "qca6390_step=2";
	else if (!strcmp(s,"rails")) test_board.spmi.core = 0;
	else if (!strcmp(s,"gdsc")) store(0x16b004, 0);
	else if (!strcmp(s, "cold") || !strcmp(s, "cold-clock-timeout") ||
	    !strcmp(s, "cold-link-timeout") || inherited_refgen) {
		static const struct resource rails[] = { {"ldoc3", 0x41e00, NULL, 0}, {"ldoa5", 0x40b00, NULL, 0} };
		cold_start = true;
		stuck_clock = !strcmp(s, "cold-clock-timeout");
		stuck_link = !strcmp(s, "cold-link-timeout");
		empty();
		slave(0, 4, rails, 2);
		test_board.rpmh.cmd_db = 0x85f20000;
		test_board.rpmh.cmd_db_size = SIZE;
		test_board.rpmh.rsc = 0x18220000;
		test_board.rpmh.tcs_offset = 0xd00;
		rsc.base = 0x18220d00;
		store(0x100000, 0xd010003d);
		store(0x16b004, 0x222001);
		store(0x16b008, 1u << 15);
		store(0x16b030, 0);
		store(0x16b020, 0x80000000);
		store(0x16f004, 0x80000000);
		store(0x16f018, 0x100000);
		store(0x16f02c, inherited_refgen ? 1 : 0x80000000);
		store(0x16f030, inherited_refgen ? 1 : 0x80000000);
		store(0x18d004, active_refgen ? 0x80222000 : 0x222001);
		store(0x18d008, active_refgen ? (1u << 16) : (1u << 15));
	}
	else if (!strcmp(s,"active")) store(0x3000000 + offsets[169] + 4, 3);
	else if (!strcmp(s,"phy-timeout")) stuck_phy = true;
	else if (!strcmp(s,"link-timeout")) stuck_link = true;
	else if (!strcmp(s,"link-no-dll")) no_dll = true;
	else if (!strcmp(s,"clock-timeout")) stuck_clock = true;
	else if (!strcmp(s,"atu-timeout")) stuck_atu = true;
	else if (!strcmp(s,"bar32")) { bar32 = true; store(0x60100010, 0); }
	else if (!strcmp(s,"bad-id")) bad_id = true;
	else if (!strcmp(s,"bad-bar")) bad_bar = true;
	else if (!strcmp(s,"bad-hw")) bad_hw = true;
	else if (!strcmp(s,"dma")) boot_args = "qca6390_step=4";
	else if (!strcmp(s,"smmu-denied")) { boot_args = "qca6390_step=4"; smmu_denied = true; }
	else if (!strcmp(s,"sid-busy")) { boot_args = "qca6390_step=4"; sid_busy = true; store(0x15000800, 0x80001d81); }
	else if (!strcmp(s,"irq-fail")) { boot_args = "qca6390_step=4"; irq_fail = true; }
	else if (!strcmp(s,"missing-fw")) boot_args = "qca6390_step=5";
	else if (!strcmp(s,"mhi")) { boot_args = "qca6390_step=5"; firmware_present = true; }
	else if (!strcmp(s,"bhi-error")) { boot_args = "qca6390_step=5"; firmware_present = true; boot_error = true; }
	else if (!strcmp(s,"bhie-error")) { boot_args = "qca6390_step=5"; firmware_present = true; bhie_error = true; }
	else if (!strcmp(s,"mhi-no-irq")) { boot_args = "qca6390_step=5"; firmware_present = true; no_irq = true; }
	else if (!strcmp(s,"mhi-reset-stuck")) { boot_args = "qca6390_step=5"; firmware_present = true; reset_stuck = true; }
	else if (!strcmp(s,"later-gate")) { boot_args = "qca6390_step=9"; firmware_present = true; }
	else if (!strcmp(s,"ipcr-bad-event")) {
		boot_args = "qca6390_step=6"; firmware_present = ipcr_start_ack = ipcr_bad_event = true;
	} else if (!strcmp(s, "wlfw") || !strcmp(s, "wlfw-later-gates") || !strcmp(s, "wlfw-m3-refused")) {
		boot_args = !strcmp(s, "wlfw") ? "qca6390_step=6" : "qca6390_step=9";
		firmware_present = ipcr_start_ack = wlfw_available = true;
		wlfw_refuse_m3 = !strcmp(s, "wlfw-m3-refused");
		model_board_selection();
	}
	else assert(!strcmp(s,"success"));
	boot_thread = pthread_self();
	hakios_qca6390_init();
	hakios_qca6390_init(); /* even diagnostics may be requested only once per boot */
	if (!strcmp(s,"off") || !strcmp(s,"invalid") || !strcmp(s,"wrong-board")) {
		assert(writes == 0 && fake_threads_started == 0);
	} else {
		for (unsigned i = 0; i < 15000 && !__atomic_load_n(&diagnostic_stopped, __ATOMIC_ACQUIRE); i++)
			nanosleep(&(struct timespec){.tv_nsec = 1000000}, NULL);
		assert(__atomic_load_n(&diagnostic_stopped, __ATOMIC_ACQUIRE));
		const char *first = strstr(trace, "qca6390: 1 BEGIN");
		assert(first && !strstr(first + 1, "qca6390: 1 BEGIN"));
	}
	if (!strcmp(s,"survey") || !strcmp(s,"rails") || !strcmp(s,"gdsc") || !strcmp(s,"active")) assert(power_writes == 0);
	if (stuck_phy || stuck_link || no_dll || stuck_clock || stuck_atu) assert(config_reads == 0);
	if (!strcmp(s, "power-only")) {
		assert(strstr(trace, "STOP requested=2 completed=2 result=PASS") && phy_stopped);
		assert(!strstr(trace, "WLAN_EN GPIO") && !strstr(trace, "W32 pa=0x60001004"));
	}
	if (stuck_link || no_dll) {
		assert(strstr(trace, "3 FAIL link timeout") && phy_stopped);
		assert(strstr(trace, "rollback end; RC0 power release complete"));
		assert(strstr(trace, "STOP requested=3 completed=2 result=FAIL-STOP"));
		assert(!strstr(trace, "W32 pa=0x60001004"));
		assert(load(0x60000018) == 0);
	}
	if (stuck_clock) assert(!qca_owned);
	if (active_refgen) {
		assert(power_writes == 0);
		assert(strstr(trace, "BLOCKED: incompatible REFGEN with RC1 potentially active"));
	} else if (cold_start) {
		assert(rsc.triggers == 4 && !rsc.changed_while_sent && !rsc.elsewhere);
		assert(!rail_enabled[0] && !rail_enabled[1]);
		assert(load(0x16b004) == 0x222001);
		assert(load(0x16b030) == 0 && load(0x16f018) == 0x100000);
		assert(load(0x16f02c) == (inherited_refgen ? 1u : 0x80000000u));
		assert(load(0x16f030) == (inherited_refgen ? 1u : 0x80000000u));
		assert(strstr(trace, stuck_clock || stuck_link ? "result=FAIL-STOP" : "3 PASS expected endpoint"));
	}
	if (bad_id) assert(!bar_probe && !high_probe);
	if (!strcmp(s,"success") || bar32) {
		assert(strstr(trace,"3 PASS expected endpoint"));
		assert(strstr(trace,"size=0x200000"));
	}
	if (!strcmp(s,"bad-bar")) assert(strstr(trace,"result=FAIL-STOP"));
	if (getenv("QCA_TEST_TRACE")) fputs(trace, stderr);
	if (!strcmp(s,"dma")) assert(strstr(trace,"4 PASS configured RID"));
	if (!strcmp(s,"mhi")) assert(strstr(trace,"STOP requested=5 completed=5 result=PASS"));
	if (!strcmp(s,"later-gate")) {
		assert(strstr(trace,"6 FAIL IPCR channel 20 START"));
		assert(strstr(trace,"STOP requested=9 completed=5 result=FAIL-STOP"));
	}
	if (ipcr_bad_event) assert(strstr(trace, "6 FAIL event ring 0"));
	if (wlfw_refuse_m3) {
		assert(strstr(trace, "6 FAIL WLFW request 0x3c"));
		assert(strstr(trace, "7 BLOCKED: requires successful WLFW gate 6"));
		assert(strstr(trace, "STOP requested=9 completed=5 result=FAIL-STOP"));
	} else if (wlfw_available) {
		assert(strstr(trace, "6 PASS IPCR/QRTR, WLFW memory, BDF, M3 and firmware init done"));
		if (!strcmp(s, "wlfw")) {
			assert(strstr(trace, "STOP requested=6 completed=6 result=PASS"));
		} else {
			assert(strstr(trace, "7 BLOCKED: ath11k PCI runtime"));
			assert(strstr(trace, "8 BLOCKED: WPA2 join and DHCP"));
			assert(strstr(trace, "9 BLOCKED: ifnet and Apple80211"));
			assert(strstr(trace, "STOP requested=9 completed=6 result=FAIL-STOP"));
		}
	}
	if (boot_error || bhie_error || no_irq || smmu_denied || sid_busy || irq_fail || bad_hw) assert(strstr(trace,"result=FAIL-STOP"));
	if (!strcmp(s,"missing-fw")) assert(strstr(trace,"5 BLOCKED: need fw/amss.bin"));
	if (reset_stuck) {
		assert(strstr(trace,"FAIL quiesce; mappings/power retained"));
		assert(load(0x15080000) & 1); assert(load(0x15200c) != 0x40000000u);
		puts("qca6390 mhi-reset-stuck: PASS (retained translations and power)"); return 0;
	}
	assert(irq_attached == 0);
	assert(load(0x15080000) == 0);
	assert(load(0x15000800) == (sid_busy ? 0x80001d81u : 0));
	assert(load(0x15200c) == 0x40000000u);
	assert(!(load(0x1c001b0) & 0x100));
	assert(!(load(0x60001004) & 0x80000000u));
	assert(load(0x60100010) == (bar32 ? 0u : 4u) && load(0x60100014) == 0);
	assert(!(load(0x3000000 + offsets[169] + 4) & 2) || !strcmp(s,"active"));
	printf("qca6390 %s: PASS (%u writes, %u config reads)\n", s, writes, config_reads);
	return 0;
}
