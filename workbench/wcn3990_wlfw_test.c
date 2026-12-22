/* Host check of the MSS WLFW client with the production QMI codec and scripted QRTR replies. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HAKIOS_QMI_NO_KERNEL_CONNECT
#include <sys/board/qmi.h>
#include <sys/board/qrtr.h>

#define __unused __attribute__((unused))
#define os_atomic_load(p, order) __atomic_load_n(p, __ATOMIC_##order)
#define os_atomic_store(p, v, order) __atomic_store_n(p, v, __ATOMIC_##order)
#define os_atomic_xchg(p, v, order) __atomic_exchange_n(p, v, __ATOMIC_##order)
#define os_atomic_inc(p, order) __atomic_add_fetch(p, 1, __ATOMIC_##order)
#define __ATOMIC_acquire __ATOMIC_ACQUIRE
#define __ATOMIC_release __ATOMIC_RELEASE
#define __ATOMIC_relaxed __ATOMIC_RELAXED
#define tell printf

static const struct hakios_qrtr_ops qrtr_ops;
static int qrtr_send(struct hakios_qrtr_port *, uint32_t, uint32_t, const void *, size_t);
static int qrtr_lookup(struct hakios_qrtr_port *, uint32_t, uint32_t, uint32_t);
static void qrtr_close(struct hakios_qrtr_port *);
static bool link_runs = true;
static bool wcn3990_msa_attempted, wcn3990_wlan_pd_lost;
static void sleep_ms(unsigned ms);
static uint64_t test_us;
static uint64_t now_us(void) { return test_us; }
static unsigned power_calls;
static bool wcn3990_power(void) { power_calls++; return true; }

static const uint8_t *service_firmware(const char *name, uint64_t *size);
static bool PE_parse_boot_arg_str(const char *name, char *value, int size);
#define Z_WAITOK 0
#define Z_ZERO 0
#define kalloc_data(size, flags) calloc(1, size)
#define kfree_data(ptr, size) free((void *)(ptr))

#include "../drivers/board/wcn3990_wlfw.h"
#include "../drivers/board/wcn3990_htc.h"
#include "../drivers/board/wcn3990_wmi.h"

enum scenario {
	NORMAL, READY, WRONG_INSTANCE, REFUSED, BAD_REGION, BAD_COUNT, SEND_ERROR, NO_RESULT, DAEMON_REFUSED,
	OVERLAP, BAD_ALIGNMENT, ASSIGN_FAILED, READY_REFUSED, READY_TIMEOUT, CFG_REFUSED, MODE_REFUSED, LATE_DISCOVERY,
	BDF_REGDB, BDF_REJECTED, BDF_MISSING, BDF_ELF, BDF_FINAL_CRC, BDF_CRC_TIMEOUT, BDF_CHINA, BDF_OVERRIDE,
	BDF_BAD_OVERRIDE, MSA_IND_LATE, MSA_IND_ABSENT, MSA_STATUS, DAEMON_READY, DAEMON_ALREADY, CAL_REFUSED, CAL_DOWNLOAD,
	EARLY_BDF_READY, PIN_RESULT, PIN_RESULT_LATE, INI_REFUSED, PD_CRASH, PD_CRASH_BDF, SCENARIO_COUNT,
};
static enum scenario scenario;
static unsigned kernel_requests, daemon_requests, shares, ini_requests;
static bool configured, mission, off;
static unsigned bdf_segments, regdb_segments, cal_reports, cal_downloads;

static bool
PE_parse_boot_arg_str(const char *name, char *value, int size)
{
	const char *arg = NULL;

	if (strcmp(name, "androidboot.hwc") == 0) {
		arg = scenario == BDF_CHINA || scenario == BDF_OVERRIDE ? "CHINA" : NULL;
	} else {
		assert(strcmp(name, "wifi_bdf") == 0);
		switch (scenario) {
		case BDF_ELF: arg = "custom.elf"; break;
		case BDF_OVERRIDE: arg = "bdwlan.bin"; break;
		case BDF_BAD_OVERRIDE: arg = "../bdwlan.bin"; break;
		default: break;
		}
	}
	if (arg == NULL) {
		return false;
	}
	snprintf(value, (size_t)size, "%s", arg);
	return true;
}

static const uint8_t *
service_firmware(const char *name, uint64_t *size)
{
	bool regdb = strcmp(name, "image/regdb.bin") == 0;
	bool variant = scenario == BDF_ELF;
	uint8_t *data;

	if (regdb) {
		if (scenario != BDF_REGDB) {
			return NULL;
		}
		*size = 13;
	} else {
		const char *expected = variant ? "image/custom.elf" : scenario == BDF_CHINA ? "image/bd_k82c.bin" :
		    scenario == BDF_OVERRIDE ? "image/bdwlan.bin" : "image/bd_k82g.bin";
		assert(strcmp(name, expected) == 0);
		if (scenario == BDF_MISSING) {
			return NULL;
		}
		*size = 26328;
	}
	data = malloc(*size);
	assert(data != NULL);
	for (unsigned i = 0; i < *size; i++) {
		data[i] = (uint8_t)(i ^ (i >> 8));
	}
	if (variant) {
		memcpy(data, "\177ELF", 4);
	}
	return data;
}

static bool
wcn3990_assign(const struct wcn3990_region *region)
{
	assert(region->size == 0xc0000);
	assert(region->address == WCN3990_MSA_BASE + (region->secure ? 0 : 0xc0000));
	assert(wcn3990_msa_attempted && region->secure == (shares == 0));
	shares++;
	return scenario != ASSIGN_FAILED || shares == 1;
}

static struct hakios_qrtr_port {
	hakios_qrtr_receive_t receive;
	hakios_qrtr_server_t server;
	void *context;
} kernel_port, daemon_port;

static void
indicate(struct hakios_qrtr_port *p, uint8_t message)
{
	const uint8_t ind[] = { 4, 0, 0, message, 0, 0, 0 };
	p->receive(p->context, 3, 17, ind, sizeof(ind));
}

static void
indicate_pins(void)
{
	const uint8_t pin[] = { 4, 0, 0, 0x2c, 0, 14, 0,
	    0x10, 4, 0, 1, 2, 3, 4, 0x12, 4, 0, 5, 6, 7, 8 };
	kernel_port.receive(kernel_port.context, 3, 17, pin, sizeof(pin));
}

static void
sleep_ms(unsigned ms)
{
	test_us += ms * 1000ull;
	if (scenario == LATE_DISCOVERY && test_us == 55000000) {
		kernel_port.server(kernel_port.context, true, 0x45, 1, 0, 3, 17);
	}
	if (scenario == MSA_IND_LATE && test_us == 60000) {
		indicate(&daemon_port, WCN3990_MSA_READY_IND);
	}
	if (scenario == PIN_RESULT_LATE && test_us == 60000) {
		indicate_pins();
	}
}

static struct hakios_qrtr_port *
open_port(hakios_qrtr_receive_t receive, hakios_qrtr_server_t server, void *context)
{
	struct hakios_qrtr_port *p = kernel_port.context == NULL ? &kernel_port : &daemon_port;
	assert(p->context == NULL);
	*p = (struct hakios_qrtr_port){ receive, server, context };
	return p;
}

static int
qrtr_lookup(struct hakios_qrtr_port *p, uint32_t service, uint32_t version, uint32_t instance)
{
	assert(p == &kernel_port && service == 0x45 && version == 1 && instance == 0);
	if (scenario != LATE_DISCOVERY) {
		p->server(p->context, true, service, version, scenario == WRONG_INSTANCE ? 1 : 0, 3, 17);
	}
	return 0;
}

static unsigned
le16(const uint8_t *bytes)
{
	return bytes[0] | bytes[1] << 8;
}

static void
verify_cfg(const uint8_t *tlv, size_t length)
{
	assert(length == 244 + 256 + 52);
	assert(tlv[0] == 0x11 && le16(tlv + 1) == 241 && tlv[3] == 12);
	const uint8_t ce0[] = { 0,0,0,0, 2,0,0,0, 32,0,0,0, 0,8,0,0, 0,0,0,0 };
	const uint8_t ce4[] = { 4,0,0,0, 2,0,0,0, 0,1,0,0, 0,1,0,0, 8,0,0,0 };
	assert(memcmp(tlv + 4, ce0, sizeof(ce0)) == 0);
	assert(memcmp(tlv + 4 + 4 * sizeof(ce0), ce4, sizeof(ce4)) == 0);
	for (unsigned i = 0; i < 12; i++) {
		assert(tlv[4 + i * 20] == i);
	}
	tlv += 244;
	assert(tlv[0] == 0x12 && le16(tlv + 1) == 253 && tlv[3] == 21);
	const uint8_t htc_htt[] = {
	    1,0,0,0, 2,0,0,0, 0,0,0,0, 1,0,0,0, 1,0,0,0, 2,0,0,0,
	    0,3,0,0, 2,0,0,0, 4,0,0,0, 0,3,0,0, 1,0,0,0, 1,0,0,0,
	};
	assert(memcmp(tlv + 4 + 10 * 12, htc_htt, 24) == 0);
	assert(memcmp(tlv + 4 + 14 * 12, htc_htt + 24, 24) == 0);
	for (unsigned i = 0; i < 12; i++) {
		assert(tlv[4 + 20 * 12 + i] == 0);
	}
	tlv += 256;
	assert(tlv[0] == 0x13 && le16(tlv + 1) == 49 && tlv[3] == 12);
	assert(tlv[4] == 0 && tlv[6] == 0x3c && tlv[48] == 11 && tlv[50] == 0x40);
}

static int
qrtr_send(struct hakios_qrtr_port *p, uint32_t node, uint32_t to_port, const void *data, size_t length)
{
	const uint8_t *request = data;
	uint8_t reply[96] = { 2, request[1], request[2], request[3], request[4], 7, 0, 2, 4, 0, 0, 0, 0, 0 };
	size_t reply_size = 14;
	bool daemon = p == &daemon_port;
	unsigned requests = daemon ? ++daemon_requests : ++kernel_requests;

	assert(node == 3 && to_port == 17 && length == (size_t)le16(request + 5) + 7 && request[4] == 0);
	switch (request[3]) {
	case 0x20: {
		const uint8_t kernel_tlvs[] = {
			0x10, 1, 0, 1, 0x13, 1, 0, 1, 0x14, 1, 0, 1, 0x15, 4, 0, 0x4c, 0x45, 0x4e, 0x4b,
		};
		const uint8_t daemon_tlvs[] = {
			0x10, 1, 0, 1, 0x11, 1, 0, 1, 0x12, 1, 0, 1, 0x13, 1, 0, 1,
			0x15, 4, 0, 0x4e, 0x4f, 0x4d, 0x44,
		};
		size_t expected = daemon ? sizeof(daemon_tlvs) : sizeof(kernel_tlvs);
		assert(requests == 1 && length == 7 + expected);
		assert(memcmp(request + 7, daemon ? daemon_tlvs : kernel_tlvs, expected) == 0);
		if (scenario == REFUSED || (daemon && scenario == DAEMON_REFUSED)) {
			reply[10] = 1;
			reply[12] = 94;
		} else if (scenario == READY || daemon) {
			uint8_t status[] = { 0x10, 8, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
			status[3] = scenario == MSA_STATUS ? 4 : scenario == READY ? 2 :
			    scenario == DAEMON_READY ? 3 : scenario == DAEMON_ALREADY ? 1 : 0;
			memcpy(reply + reply_size, status, sizeof(status));
			reply_size += sizeof(status);
		}
		if (scenario == SEND_ERROR) {
			return EIO;
		}
		if (scenario == NO_RESULT) {
			reply_size = 7;
		}
		break;
	}
	case 0x2d: {
		const uint8_t memory_tlvs[] = { 1, 8, 0, 0, 0, 0xc0, 0x8b, 0, 0, 0, 0, 2, 4, 0, 0, 0, 0x18, 0 };
		uint8_t region_tlv[] = {
			3, 27, 0, 2,
			0, 0, 0xc0, 0x8b, 0, 0, 0, 0, 0, 0, 0x0c, 0, 1,
			0, 0, 0xcc, 0x8b, 0, 0, 0, 0, 0, 0, 0x0c, 0, 0,
		};
		assert(!daemon && requests == 2 && daemon_requests == 1 && length == 7 + sizeof(memory_tlvs));
		assert(memcmp(request + 7, memory_tlvs, sizeof(memory_tlvs)) == 0);
		if (scenario == BAD_REGION) {
			region_tlv[6] = 0xbc;
		}
		if (scenario == BAD_COUNT) {
			region_tlv[3] = 3;
		}
		if (scenario == OVERLAP) {
			region_tlv[19] = 0xc0;
		}
		if (scenario == BAD_ALIGNMENT) {
			region_tlv[4] = 1;
		}
		memcpy(reply + reply_size, region_tlv, sizeof(region_tlv));
		reply_size += sizeof(region_tlv);
		break;
	}
	case 0x2e:
		assert(!daemon && requests == 3 && length == 7 && shares == 2 && power_calls == 1);
		if (scenario == READY_REFUSED) {
			reply[10] = 1;
			reply[12] = 94;
		} else if (scenario != MSA_IND_LATE && scenario != MSA_IND_ABSENT && scenario != MSA_STATUS) {
			indicate(&daemon_port, WCN3990_MSA_READY_IND);
		}
		break;
	case 0x24: {
		const uint8_t cap_tlvs[] = { 0x10, 8, 0, 1, 0, 0, 0, 2, 0, 0, 0, 0x11, 4, 0, 0x0a, 0, 0, 0 };
		unsigned cap_size = scenario == BDF_OVERRIDE ? sizeof(cap_tlvs) : 11;
		assert(requests == (daemon || scenario == READY || scenario == DAEMON_READY ? 2u : 4u) && length == 7);
		assert(!daemon || wcn3990_msa_ready_seen);
		memcpy(reply + reply_size, cap_tlvs, cap_size);
		reply_size += cap_size;
		if (scenario == NORMAL && daemon) {
			reply[reply_size] = 0x1f;
			reply[reply_size + 1] = 52;
			reply_size += 55;
		}
		break;
	}
	case 0x25: {
		const uint8_t *tlv = request + 7;
		unsigned bytes = le16(tlv + 28), end = tlv[33 + bytes], type = tlv[37 + bytes];
		bool regdb = type == 4;
		unsigned segment = regdb ? regdb_segments++ : bdf_segments++;
		unsigned offset = segment * 6144, total = regdb ? 13 : 26328;
		unsigned expected_type = scenario == BDF_ELF ? 1 : 0;
		uint8_t prefix[] = {
			1, 1, 0, 1, 0x10, 4, 0, 0, 0, 0, 0,
			0x11, 4, 0, total & 255, total >> 8, 0, 0,
			0x12, 4, 0, segment, 0, 0, 0, 0x13,
		};
		assert(daemon && !configured && cal_reports == 0 && (scenario != BDF_REGDB || regdb_segments == 1));
		assert((regdb && scenario == BDF_REGDB && bdf_segments == 0) || type == expected_type);
		assert(length == 7 + 38 + bytes && bytes == (total - offset > 6144 ? 6144 : total - offset));
		assert(!memcmp(tlv, prefix, sizeof(prefix)) && le16(tlv + 26) == bytes + 2);
		uint8_t suffix[] = { 0x14, 1, 0, offset + bytes == total, 0x15, 1, 0, type };
		assert(!memcmp(tlv + 30 + bytes, suffix, sizeof(suffix)));
		for (unsigned i = 0; i < bytes; i++) {
			unsigned index = offset + i;
			uint8_t value = scenario == BDF_ELF && index < 4 ? "\177ELF"[index] : (uint8_t)(index ^ (index >> 8));
			assert(tlv[30 + i] == value);
		}
		if (scenario == BDF_REJECTED && segment == 1) {
			reply[10] = 1;
			reply[12] = 94;
		}
		if (scenario == PD_CRASH_BDF && segment == 1) {
			wcn3990_wlan_pd_lost = true;
		}
		if (end && (scenario == BDF_FINAL_CRC || scenario == BDF_CRC_TIMEOUT)) {
			reply[10] = 1;
			reply[12] = 1;
		}
		if (!regdb && end && scenario == EARLY_BDF_READY) {
			indicate(&kernel_port, WCN3990_FW_READY);
		}
		break;
	}
	case 0x26: {
		const uint8_t report[] = { 1, 1, 0, 0, 0x11, 1, 0, 0 };
		assert(daemon && bdf_segments == 5 && ini_requests == 1 && cal_reports++ == 0 && length == 7 + sizeof(report));
		assert(memcmp(request + 7, report, sizeof(report)) == 0);
		if (scenario == CAL_REFUSED) {
			reply[10] = 1;
			reply[12] = 94;
		} else if (scenario == CAL_DOWNLOAD) {
			const uint8_t ind[] = { 4, 0, 0, 0x28, 0, 7, 0, 1, 4, 0, 3, 0, 0, 0 };
			p->receive(p->context, node, to_port, ind, sizeof(ind));
		} else if (scenario == PD_CRASH) {
			wcn3990_wlan_pd_lost = true;
		} else if (scenario != READY_TIMEOUT && scenario != BDF_CRC_TIMEOUT && scenario != EARLY_BDF_READY) {
			indicate(&kernel_port, WCN3990_FW_READY);
		}
		break;
	}
	case 0x27: {
		const uint8_t no_cal[] = { 1, 1, 0, 0, 0x11, 4, 0, 0, 0, 0, 0 };
		assert(daemon && scenario == CAL_DOWNLOAD && cal_reports == 1 && cal_downloads++ == 0);
		assert(length == 7 + sizeof(no_cal) && memcmp(request + 7, no_cal, sizeof(no_cal)) == 0);
		indicate(&kernel_port, WCN3990_FW_READY);
		break;
	}
	case 0x2f: {
		const uint8_t ini[] = { 0x10, 1, 0, 1 };
		assert(!daemon && bdf_segments == 5 && cal_reports == 0 && ini_requests++ == 0);
		assert(length == 7 + sizeof(ini) && memcmp(request + 7, ini, sizeof(ini)) == 0);
		if (scenario == PIN_RESULT) {
			indicate_pins();
		} else if (scenario == INI_REFUSED) {
			reply[10] = 1;
			reply[12] = 94;
		}
		break;
	}
	case 0x23:
		assert(!daemon && !configured && os_atomic_load(&wcn3990_ready, acquire));
		verify_cfg(request + 7, length - 7);
		configured = true;
		if (scenario == CFG_REFUSED) {
			reply[10] = 1;
			reply[12] = 94;
		}
		break;
	case 0x22: {
		const uint8_t mode_tlvs[] = { 1, 4, 0, request[10], 0, 0, 0, 0x10, 1, 0, 0 };
		assert(!daemon && configured && length == 7 + sizeof(mode_tlvs));
		assert(memcmp(request + 7, mode_tlvs, sizeof(mode_tlvs)) == 0);
		if (!mission) {
			assert(request[10] == 0);
			mission = true;
			if (scenario == MODE_REFUSED) {
				reply[10] = 1;
				reply[12] = 94;
			}
		} else {
			assert(!off && request[10] == 4);
			off = true;
		}
		break;
	}
	default:
		assert(!"unexpected WLFW message");
	}
	reply[5] = (uint8_t)(reply_size - 7);
	p->receive(p->context, node, to_port, reply, reply_size);

	return 0;
}

static void
qrtr_close(struct hakios_qrtr_port *p)
{
	assert(p == &kernel_port || p == &daemon_port);
	memset(p, 0, sizeof(*p));
}

static const struct hakios_qrtr_ops qrtr_ops = { open_port, qrtr_send, qrtr_lookup, qrtr_close };

static void
verify_htc(void)
{
	const uint8_t wmi[] = { 0, 0, 8, 0, 0, 0, 0, 0, 2, 0, 0, 1, 0, 24, 0, 0 };
	const uint8_t htt[] = { 0, 0, 8, 0, 0, 0, 0, 0, 2, 0, 0, 3, 8, 0, 0, 0 };
	const uint8_t ready[] = { 0, 0, 8, 0, 0, 0, 0, 0, 1, 0, 24, 0, 0, 8, 9, 0 };
	uint8_t reply[] = { 0, 2, 12, 0, 4, 0, 0, 0, 3, 0, 0, 1, 0, 2, 0, 8, 0, 0, 0, 0 };
	uint8_t request[WCN3990_HTC_SETUP_FRAME];
	const uint8_t setup[20] = { 0, 0, 12, 0, 0, 0, 0, 0, 5 };

	wcn3990_htc_setup_frame(request);
	assert(memcmp(request, setup, sizeof(setup)) == 0);

	wcn3990_htc_connect_frame(request, WCN3990_HTC_WMI, 24);
	assert(memcmp(request, wmi, sizeof(wmi)) == 0);
	wcn3990_htc_connect_frame(request, WCN3990_HTC_HTT, 24);
	assert(memcmp(request, htt, sizeof(htt)) == 0);
	assert(wcn3990_htc_control(ready, sizeof(ready), WCN3990_HTC_READY) == ready + 8);
	assert(wcn3990_htc_control(ready, sizeof(ready) - 1, WCN3990_HTC_READY) == NULL);
	assert(wcn3990_htc_control(reply, sizeof(reply), WCN3990_HTC_RESPONSE) == reply + 8);
	assert(wcn3990_htc_control(reply, sizeof(reply), WCN3990_HTC_READY) == NULL);
	reply[4] = 5;
	assert(wcn3990_htc_control(reply, sizeof(reply), WCN3990_HTC_RESPONSE) == NULL);
	reply[4] = 4;
	reply[0] = 2;
	assert(wcn3990_htc_control(reply, sizeof(reply), WCN3990_HTC_RESPONSE) == NULL);
}

static void
verify_wmi(void)
{
	uint8_t event[4 + 104 + 4 + 68 + 4 + 20] = {
		[0] = 104, [2] = 32, [4] = 0x83, [11] = 1, [12] = 99,
		[16] = 'Q', [17] = 'C', [18] = 'A', [19] = '_', [20] = 'M', [21] = 'L',
		[76] = 1,
		[108] = 68, [110] = 16, [176] = 2,
		[180] = 20, [182] = 18, [184] = 16, [186] = 34, [188] = 3, [192] = 5, [196] = 2,
	};
	struct wcn3990_wmi_service svc;
	uint8_t init[WCN3990_WMI_INIT_MAX];
	unsigned used;
	assert(wcn3990_wmi_service_parse(event, sizeof(event), &svc));
	assert(svc.build == 0x83 && svc.abi_revision == 99 && svc.count == 1 && svc.full_reorder);
	assert(!wcn3990_wmi_service_parse(event, sizeof(event) - 1, &svc));
	assert(wcn3990_wmi_service_parse(event, sizeof(event), &svc));
	assert(wcn3990_wmi_init_frame(init, 2, &svc, 0xa0048000, 271, &used) == 0);
	assert(wcn3990_wmi_init_frame(init, 2, &svc, 0xa0048000, 272, &used) == 248 && used == 272);
	assert(init[0] == 2 && init[1] == 1 && le16(init + 2) == 240);
	assert(wcn3990_le32(init + 8) == 1 && wcn3990_le32(init + 12) == 0x004a001c);
	assert(wcn3990_le32(init + 16) == 0x01000000 && wcn3990_le32(init + 20) == 53);
	assert(wcn3990_le32(init + 40) == 1 && wcn3990_le32(init + 44) == 0x004b00b0);
	assert(wcn3990_le32(init + 56) == 4 && wcn3990_le32(init + 60) == 4);
	assert(wcn3990_le32(init + 224) == 0x00120014 && wcn3990_le32(init + 228) == 0x004c0010);
	assert(wcn3990_le32(init + 232) == 3 && wcn3990_le32(init + 236) == 0xa0048000);
	assert(wcn3990_le32(init + 240) == 272 && wcn3990_le32(init + 244) == 0);

	uint8_t two_requests[40];
	memcpy(two_requests, svc.mem, 20);
	memcpy(two_requests + 20, svc.mem, 20);
	two_requests[24] = 4;
	svc.mem = two_requests;
	svc.count = 2;
	assert(wcn3990_wmi_init_frame(init, 2, &svc, 0xa0048000, 4367, &used) == 0);
	assert(wcn3990_wmi_init_frame(init, 2, &svc, 0xa0048000, 4368, &used) == 268 && used == 4368);
	assert(wcn3990_le32(init + 252) == 4 && wcn3990_le32(init + 256) == 0xa0049000);

	svc.build = WCN3990_NABU_WMI_BUILD;
	svc.rf_chains = 2;
	assert(wcn3990_wmi_init_frame(init, 2, &svc, 0xa0048000, 4368, &used) == 396 && used == 4368);
	assert(le16(init + 2) == 388 && wcn3990_le32(init + 20) == 0x427);
	assert(wcn3990_le32(init + 44) == 0x004b0130);
	assert(wcn3990_le32(init + 76) == 3 && wcn3990_le32(init + 80) == 3);
	assert(wcn3990_le32(init + 100) == 2 && wcn3990_le32(init + 104) == 8);
	assert(wcn3990_le32(init + 108) == 3 && wcn3990_le32(init + 112) == 3);
	assert(wcn3990_le32(init + 136) == 3 && wcn3990_le32(init + 156) == 3);
	for (unsigned i = 224; i < 352; i += 4) {
		assert(wcn3990_le32(init + i) == 0);
	}
	assert(wcn3990_le32(init + 352) == 0x00120028);
	assert(wcn3990_le32(init + 380) == 4 && wcn3990_le32(init + 384) == 0xa0049000);

	uint8_t ready[40] = { [0] = 36, [2] = 35, [8] = 99, [28] = 2, [33] = 0x42 };
	uint8_t mac[6];
	uint32_t revision, status;
	assert(wcn3990_wmi_ready_parse(ready, sizeof(ready), mac, &revision, &status));
	assert(revision == 99 && status == 0 && mac[0] == 2 && mac[5] == 0x42);
	ready[36] = 1;
	assert(wcn3990_wmi_ready_parse(ready, sizeof(ready), mac, &revision, &status) && status == 1);
	assert(!wcn3990_wmi_ready_parse(ready, sizeof(ready) - 1, mac, &revision, &status));
}

int
main(void)
{
	for (scenario = NORMAL; scenario < SCENARIO_COUNT; scenario++) {
		bool discovered = scenario != WRONG_INSTANCE && scenario != REFUSED && scenario != SEND_ERROR &&
		    scenario != NO_RESULT && scenario != DAEMON_REFUSED && scenario != DAEMON_ALREADY;
		bool msa_ok = discovered && scenario != BAD_REGION && scenario != BAD_COUNT && scenario != OVERLAP && scenario != BAD_ALIGNMENT;
		bool started = msa_ok && scenario != ASSIGN_FAILED && scenario != READY_REFUSED && scenario != MSA_IND_ABSENT;

		test_us = 0;
		kernel_requests = daemon_requests = shares = ini_requests = power_calls = bdf_segments = regdb_segments = 0;
		cal_reports = cal_downloads = wcn3990_cal_pending = 0;
		configured = mission = off = wcn3990_mode_attempted = false;
		wcn3990_connected = wcn3990_gone = wcn3990_ready = wcn3990_msa_ready_seen = false;
		wcn3990_msa_attempted = wcn3990_wlan_pd_lost = wcn3990_pin_seen = false;
		wcn3990_msa_assigned = wcn3990_powered = false;
		memset(&wcn3990_msa_layout, 0, sizeof(wcn3990_msa_layout));
		memset(&wcn3990_msa_assigned_layout, 0, sizeof(wcn3990_msa_assigned_layout));
		assert(wcn3990_discover(true) == discovered);
		assert(test_us == (scenario == WRONG_INSTANCE ? 60000000u : scenario == LATE_DISCOVERY ? 55000000u : 0u));
		assert(power_calls == (scenario == WRONG_INSTANCE ? 0u : 1u));
		if (discovered) {
			assert(wcn3990_msa() == msa_ok);
		}
		if (msa_ok) {
			assert(wcn3990_start_firmware() == started);
		}
		if (scenario == MSA_IND_LATE || scenario == MSA_IND_ABSENT) {
			assert(test_us == (scenario == MSA_IND_LATE ? 60000u : 10000000u));
		}
		if (started) {
			bool already_ready = scenario == READY || scenario == DAEMON_READY;
			bool no_bdf = already_ready || scenario == BDF_MISSING || scenario == BDF_BAD_OVERRIDE;
			bool short_bdf = scenario == BDF_REJECTED || scenario == PD_CRASH_BDF;
			bool ready = scenario != READY_TIMEOUT && !short_bdf &&
			    scenario != BDF_MISSING && scenario != BDF_CRC_TIMEOUT && scenario != CAL_REFUSED &&
			    scenario != BDF_BAD_OVERRIDE && scenario != PD_CRASH;
			assert(wcn3990_wait_ready() == ready);
			assert((scenario != PD_CRASH && scenario != PD_CRASH_BDF) || test_us == 0);
			assert(scenario != PIN_RESULT_LATE || test_us == 60000);
			assert(scenario != NORMAL || test_us == WCN3990_PIN_GRACE_US);
			assert(wcn3990_pin_seen == (scenario == PIN_RESULT || scenario == PIN_RESULT_LATE));
			assert(bdf_segments == (no_bdf ? 0u : short_bdf ? 2u : 5u));
			assert(regdb_segments == (scenario == BDF_REGDB ? 1u : 0u));
			assert(cal_reports == (no_bdf || short_bdf ? 0u : 1u));
			assert(ini_requests == cal_reports);
			assert(cal_downloads == (scenario == CAL_DOWNLOAD ? 1u : 0u));
			if (ready) {
				assert(wcn3990_radio_on() == (scenario != CFG_REFUSED && scenario != MODE_REFUSED));
				assert(wcn3990_mode_attempted == (scenario != CFG_REFUSED));
				if (wcn3990_mode_attempted) {
					assert(wcn3990_set_mode(WCN3990_OFF) && off);
				}
			}
		}
		qmi_handle_release(&wcn3990_daemon_qmi);
		qmi_handle_release(&wcn3990_qmi);
		assert(kernel_port.context == NULL && daemon_port.context == NULL);
		assert(wcn3990_msa_attempted == (shares != 0));
	}
	scenario = NORMAL;
	wcn3990_wlfw_reset();
	wcn3990_msa_attempted = wcn3990_wlan_pd_lost = false;
	wcn3990_msa_assigned = wcn3990_powered = false;
	memset(&wcn3990_msa_assigned_layout, 0, sizeof(wcn3990_msa_assigned_layout));
	shares = power_calls = 0;
	assert(wcn3990_discover(true) && wcn3990_msa() && wcn3990_start_firmware() && shares == 2u && power_calls == 1u);
	wcn3990_wlfw_reset();
	shares = power_calls = 0;
	assert(wcn3990_discover(true) && wcn3990_msa() && wcn3990_start_firmware() && shares == 0u && power_calls == 0u);
	qmi_handle_release(&wcn3990_daemon_qmi);
	qmi_handle_release(&wcn3990_qmi);
	printf("WCN3990 WLFW: %u scenarios passed\n", SCENARIO_COUNT);
	verify_htc();
	verify_wmi();
	puts("WCN3990 HTC/WMI: wire checks passed");
	return 0;
}
