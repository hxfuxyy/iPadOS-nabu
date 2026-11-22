/* Use wcn3990_services_test.py to compile the MPSS handlers with host I/O shims. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define __unused __attribute__((unused))
#define __DECONST(type, data) ((type)(uintptr_t)(data))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define Z_WAITOK 0
#define Z_ZERO 1
#define kalloc_data(size, flags) ((flags) & Z_ZERO ? calloc(1, size) : malloc(size))
#define kfree_data(data, size) do { free(data); (data) = NULL; } while (0)
#define os_atomic_store(p, v, order) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define strnstr(haystack, needle, length) memmem(haystack, length, needle, strlen(needle))
#define HAKIOS_QRTR_MAX 8192

static bool wcn3990 = true;
int hakios_bt_bringup_done = 1;
static bool link_runs;
static uint64_t clock_us;
static uint64_t now_us(void) { return clock_us; }
static bool option(__unused const char *name) { return false; }
static bool PE_parse_boot_argn(__unused const char *name, __unused void *val, __unused int size) { return false; }
static void sleep_ms(unsigned ms) { clock_us += ms * 1000ull; }
static void settle(void) {}
static void rmtfs_stop(void) {}

static char failure_report[400], last_words[400], qdss_report[400];
static unsigned last_words_reads;
static char crash_item[300];
static uint32_t crash_size;
#define ITEM_CRASH_REASON 421

static void
tell(const char *format, ...)
{
	char line[400];
	va_list args;

	va_start(args, format);
	vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	if (strstr(line, "process failure report for")) {
		strcpy(failure_report, line);
	}
	if (strstr(line, "SMEM item 421 last words")) {
		strcpy(last_words, line);
	}
	if (strstr(line, "AOSS QMP qdss clock vote")) {
		strcpy(qdss_report, line);
	}
	fputs(line, stdout);
}

static uint32_t
smem_item(uint16_t item, uint32_t *size)
{
	assert(item == ITEM_CRASH_REASON);
	last_words_reads++;
	*size = crash_size;
	return crash_size != 0;
}

static bool
smem_peek(uint32_t offset, void *out, uint32_t size)
{
	assert(offset == 1 && size <= crash_size && size <= 256);
	memcpy(out, crash_item, size);
	return true;
}

#define CMD_DB_VRM 4
#define CMD_DB_ARC 3
#define CMD_DB_SIZE 1024
static const char *cmd_db;
static const struct { uintptr_t base; } rsc = { 0x1000 };
static const struct { struct { uint32_t tcs_offset; } rpmh; } board = { { 0xd00 } };
#define hakios_board() (&board)

static const struct { const char *name; uint32_t address, value; } resources[] = {
	{ "ldoa1", 0x40100, 752 }, { "ldoa7", 0x40200, 1800 },
	{ "ldoc2", 0x40300, 1304 }, { "ldoc11", 0x40400, 3312 },
	{ "xo.lvl", 0x30090, 3 }, { "rfclka1", 0x43100, 1 }, { "rfclka2", 0x43200, 1 },
};
static unsigned rpmh_batches, fail_batch, qmp_messages;
static bool rpmh_locked, rf_missing, rf2_missing, qmp_refused;

static bool
mailbox_send(const char *text)
{
	assert(!rpmh_locked && strcmp(text, "{class: clock, res: qdss, val: 1}") == 0);
	qmp_messages++;
	return !qmp_refused;
}

static uint32_t
hakios_cmd_db_address(__unused const char *db, __unused uint32_t size, const char *name)
{
	for (unsigned i = 0; i < sizeof(resources) / sizeof(resources[0]); i++) {
		if (strcmp(name, resources[i].name) == 0) {
			return (rf_missing && i == 5) || (rf2_missing && i == 6) ? 0 : resources[i].address;
		}
	}
	return 0;
}

static void hakios_rpmh_lock(void) { assert(!rpmh_locked); rpmh_locked = true; }
static void hakios_rpmh_unlock(void) { assert(rpmh_locked); rpmh_locked = false; }

static const char *
hakios_rpmh_send_rsc(uintptr_t base, uint32_t tcs, const uint32_t *address, const uint32_t *value, unsigned count)
{
	unsigned batch = rpmh_batches++;

	assert(rpmh_locked && base == rsc.base && tcs == board.rpmh.tcs_offset);
	assert(batch <= 4 && address[0] == resources[batch].address && value[0] == resources[batch].value);
	if (batch < 4) {
		assert(count == 3 && address[1] == address[0] + 8 && value[1] == 7);
		assert(address[2] == address[0] + 4 && value[2] == 1);
	} else {
		assert(count == 3 && address[1] == resources[5].address + 4 && value[1] == resources[5].value);
		assert(address[2] == resources[6].address + 4 && value[2] == resources[6].value);
	}
	return fail_batch == rpmh_batches ? "test timeout" : NULL;
}

static size_t
host_strlcpy(char *out, const char *in, size_t capacity)
{
	size_t size = strlen(in), copied = MIN(size, capacity - 1);

	memcpy(out, in, copied);
	out[copied] = 0;
	return size;
}

#define strlcpy host_strlcpy

typedef void (*receive_fn)(void *, uint32_t, uint32_t, const void *, size_t);
struct hakios_qrtr_port { receive_fn receive; void *context; };
static struct hakios_qrtr_port service, transfers[4];
static struct {
	struct hakios_qrtr_port *from;
	uint8_t bytes[HAKIOS_QRTR_MAX];
	size_t size;
} sent[128];
static unsigned sends;

static struct hakios_qrtr_port *
qrtr_open(receive_fn receive, __unused void *server, void *context)
{
	for (unsigned i = 0; i < 4; i++) {
		if (transfers[i].receive == NULL) {
			transfers[i] = (struct hakios_qrtr_port){ receive, context };
			return &transfers[i];
		}
	}
	return NULL;
}

static void
qrtr_close(struct hakios_qrtr_port *port)
{
	assert(port >= transfers && port < transfers + 4);
	port->receive = NULL;
}

static int
qrtr_send(struct hakios_qrtr_port *port, uint32_t node, uint32_t peer, const void *data, size_t size)
{
	assert(port && node == 0 && (peer == 2 || peer == 3) &&
	    sends < sizeof(sent) / sizeof(sent[0]) && size <= sizeof(sent[0].bytes));
	sent[sends].from = port;
	memcpy(sent[sends].bytes, data, size);
	sent[sends++].size = size;
	return 0;
}

static const uint8_t *
service_firmware(const char *name, uint64_t *size)
{
	static const char root[] = "{\"soc\":\"msm\",\"domain\":\"modem\",\"subdomain\":\"root_pd\","
	    "\"qmi_instance_id\":180,\"sr_service\":[{\"provider\":\"tms\",\"service\":\"pdr_enabled\"}]}";
	static const char wlan[] = "{\"soc\":\"msm\",\"domain\":\"modem\",\"subdomain\":\"wlan_pd\","
	    "\"qmi_instance_id\":180,\"sr_service\":[{\"provider\":\"wlan\",\"service\":\"fw\"}]}";
	const char *data = NULL;

	if (strcmp(name, "image/modemr.jsn") == 0) {
		data = root;
	} else if (strcmp(name, "image/modemuw.jsn") == 0) {
		data = wlan;
	} else if (strcmp(name, "image/regdb.bin") == 0) {
		data = "0123456789ABCDEF";
	} else if (strcmp(name, "image/wlanmdsp.mbn") == 0) {
		data = "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"
		    "0123456789ABCDEF0123456789ABCDEF012345";
	}
	if (data == NULL) {
		return NULL;
	}
	*size = strlen(data);
	uint8_t *buffer = malloc(*size);
	assert(buffer);
	memcpy(buffer, data, *size);
	return buffer;
}

static unsigned rmtfs_requests, rmtfs_reads, rmtfs_writes, rmtfs_sectors_read, rmtfs_sectors_written, rmtfs_refused;
static unsigned tftp_requests, tftp_served, tftp_refused, servreg_requests;
static struct hakios_qrtr_port *tftp_port = &service, *servreg_port = &service;

#include "qrtr_control.inc"
static struct {
	uint32_t service, instance, port;
} our_servers[] = { { 14, 1, 0x4000 }, { 4096, 1, 0x4001 }, { 64, 257, 0x4002 } };
static struct {
	uint32_t service, instance, node, port;
	bool there;
} qrtr_servers[4];
static struct qrtr_control control_sent[8];
static unsigned controls, qrtr_peer, qrtr_hellos, qrtr_lookups;
static bool qrtr_peer_known;
#define lck_mtx_lock(lock) ((void)0)
#define lck_mtx_unlock(lock) ((void)0)
static void qrtr_announce(uint32_t node, unsigned server, bool end);
static void qrtr_announce_all(uint32_t node);

static void
qrtr_tell(__unused uint32_t service, __unused uint32_t instance, __unused uint32_t node,
    __unused uint32_t port, __unused bool arrived)
{
}

static int
qrtr_out_packet(uint32_t type, uint32_t from, uint32_t node, uint32_t to, const void *data, uint32_t length)
{
	assert(from == QRTR_CONTROL && to == QRTR_CONTROL && node == 0);
	assert(length == sizeof(control_sent[0]) && controls < 8);
	memcpy(&control_sent[controls], data, length);
	assert(control_sent[controls++].command == type);
	return 0;
}

#include "handlers.inc"

static uint8_t *
last_packet(void)
{
	assert(sends != 0);
	return sent[sends - 1].bytes;
}

static void
test_rmtfs(void)
{
	uint8_t disk[1024] = { 0 }, window[1024] = { 0 };
	const uint8_t open[] = { 0, 1, 0, 1, 0, 18, 0, 1, 15, 0,
	    '/', 'b', 'o', 'o', 't', '/', 'm', 'o', 'd', 'e', 'm', '_', 'f', 's', '1' };
	const uint8_t alloc[] = { 0, 2, 0, 4, 0, 14, 0, 1, 4, 0, 1, 0, 0, 0, 2, 4, 0, 0, 4, 0, 0 };
	uint8_t io[] = { 0, 3, 0, 3, 0, 39, 0, 1, 4, 0, 1, 0, 0, 0, 2, 1, 0, 1, 3, 25, 0, 2,
	    0, 0, 0, 0, 0, 0, 0, 0xc0, 1, 0, 0, 0,
	    2, 0, 0, 0, 0, 2, 0, 0xc0, 1, 0, 0, 0 };

	rmtfs_port = &service;
	rmtfs_files[0].data = disk;
	rmtfs_files[0].size = sizeof(disk);
	rmtfs_buffer_size = sizeof(window);
	rmtfs_buffer_pa = 0xc0000000;
	rmtfs_buffer = 1;
	rmtfs_window = window;
	rmtfs_shared = true;
	rmtfs_receive(NULL, 0, 2, open, sizeof(open));
	assert(last_packet()[10] == 0 && last_packet()[17] == 1);
	rmtfs_receive(NULL, 0, 2, alloc, sizeof(alloc));
	assert(last_packet()[10] == 0 && le32(last_packet() + 17) == rmtfs_buffer_pa);

	memset(window, 0xa5, sizeof(window));
	rmtfs_receive(NULL, 0, 2, io, sizeof(io));
	assert(last_packet()[10] == 1 && disk[0] == 0 && disk[511] == 0);
	io[34] = 1;
	rmtfs_receive(NULL, 0, 2, io, sizeof(io));
	assert(last_packet()[10] == 0 && disk[0] == 0xa5 && disk[1023] == 0xa5);
	io[17] = 0;
	memset(window, 0, sizeof(window));
	rmtfs_receive(NULL, 0, 2, io, sizeof(io));
	assert(last_packet()[10] == 0 && memcmp(window, disk, sizeof(window)) == 0);
	assert(rmtfs_writes == 1 && rmtfs_reads == 1 && rmtfs_requests == 5 && rmtfs_refused == 1);
	assert(rmtfs_sectors_read == 2 && rmtfs_sectors_written == 2);
}

static void
test_pdmap(void)
{
	uint8_t req[] = { 0, 1, 0, 0x21, 0, 17, 0, 1, 7, 0, 'w', 'l', 'a', 'n', '/', 'f', 'w',
	    0x10, 4, 0, 0, 0, 0, 0 };
	uint8_t ind[] = { 4, 0, 0, 0x22, 0, 32, 0, 1, 4, 0, 0xff, 0xff, 0xff, 0x1f,
	    2, 17, 0, 'm', 's', 'm', '/', 'm', 'o', 'd', 'e', 'm', '/', 'w', 'l', 'a', 'n', '_', 'p', 'd',
	    3, 2, 0, 0x34, 0x12 };

	servreg_load();
	assert(servreg_maps == 2);
	servreg_receive(NULL, 0, 2, req, sizeof(req));
	const uint8_t *reply = last_packet();
	assert(reply[10] == 0 && reply[17] == 1 && reply[24] == 0x12 && reply[27] == 1);
	assert(reply[28] == 17 && memcmp(reply + 29, "msm/modem/wlan_pd", 17) == 0 && le32(reply + 46) == 180);
	req[20] = 1;
	servreg_receive(NULL, 0, 2, req, sizeof(req));
	assert(last_packet()[17] == 1 && sent[sends - 1].size == 24 && servreg_requests == 2);

	wcn3990_pdr_port = &service;
	wcn3990_pdr_server(NULL, true, 66, 1, 180, 0, 2);
	assert(sent[sends - 2].bytes[3] == 0x20 && sent[sends - 2].bytes[10] == 1);
	assert(memcmp(sent[sends - 2].bytes + 14, "msm/modem/root_pd", 17) == 0);
	assert(last_packet()[3] == 0x20 && memcmp(last_packet() + 14, "msm/modem/wlan_pd", 17) == 0);
	uint8_t root_reply[] = { 2, sent[sends - 2].bytes[1], sent[sends - 2].bytes[2], 0x20, 0, 14, 0,
	    2, 4, 0, 0, 0, 0, 0, 0x10, 4, 0, 0xff, 0xff, 0xff, 0x1f };

	wcn3990_pdr_receive(NULL, 0, 2, root_reply, sizeof(root_reply));
	assert(wcn3990_domains[0].state_valid && wcn3990_domains[0].state == 0x1fffffff);
	wcn3990_pdr_receive(NULL, 0, 2, ind, sizeof(ind));
	assert(wcn3990_domains[1].state_valid && wcn3990_domains[1].state == 0x1fffffff);
	assert(last_packet()[3] == 0x23 && last_packet()[30] == 0x34 && last_packet()[31] == 0x12);
	assert(!wcn3990_wlan_pd_lost && last_words_reads == 0);

	uint8_t pfr[] = { 0, 4, 0, 0x24, 0, 24, 0,
	    1, 12, 0, 'w', 'l', 'a', 'n', '_', 'p', 'r', 'o', 'c', 'e', 's', 's',
	    2, 6, 0, 'a', 's', 's', 'e', 'r', 't' };
	servreg_receive(NULL, 0, 2, pfr, sizeof(pfr));
	assert(last_packet()[3] == 0x24 && last_packet()[10] == 0);
	assert(strstr(failure_report, "\"wlan_process\": assert") != NULL);
	assert(last_words_reads == 1 && strstr(last_words, "unavailable") != NULL);

	pfr[5] = 15;
	servreg_receive(NULL, 0, 2, pfr, 7 + pfr[5]);
	assert(last_packet()[10] == 0 && strstr(failure_report, "reason unavailable") != NULL);
	assert(last_words_reads == 2);

	memset(crash_item, 'x', sizeof(crash_item));
	memcpy(crash_item, "wlan assert at ", sizeof("wlan assert at ") - 1);
	crash_size = sizeof(crash_item);
	ind[13] = 0x0f;
	wcn3990_pdr_receive(NULL, 0, 2, ind, sizeof(ind));
	assert(wcn3990_wlan_pd_lost && last_packet()[3] == 0x23);
	assert(last_words_reads == 3 && strstr(last_words, "msm/modem/wlan_pd") != NULL);
	char *text = strchr(last_words, '"');
	assert(text != NULL && strncmp(text + 1, "wlan assert at ", sizeof("wlan assert at ") - 1) == 0);
	assert(text[257] == '"');
	wcn3990_pdr_receive(NULL, 0, 2, ind, sizeof(ind));
	assert(last_words_reads == 3 && last_packet()[3] == 0x23);
	wcn3990_pdr_server(NULL, false, 66, 1, 180, 0, 2);
	assert(!wcn3990_domains[1].state_valid);
}

static void
test_power(void)
{
	uint64_t before = clock_us;

	assert(wcn3990_power() && rpmh_batches == 5 && qmp_messages == 1 && !rpmh_locked && clock_us == before + 5000);
	assert(strstr(qdss_report, "qdss clock vote: taken"));
	before = clock_us;
	rpmh_batches = qmp_messages = 0;
	qmp_refused = true;
	assert(!wcn3990_power() && rpmh_batches == 5 && qmp_messages == 1 && clock_us == before);
	assert(strstr(qdss_report, "qdss clock vote: not taken"));
	qmp_refused = false;
	rpmh_batches = qmp_messages = 0;
	fail_batch = 2;
	assert(!wcn3990_power() && rpmh_batches == 2 && qmp_messages == 0 && !rpmh_locked && clock_us == before);
	rpmh_batches = 0;
	fail_batch = 5;
	assert(!wcn3990_power() && rpmh_batches == 5 && qmp_messages == 0 && !rpmh_locked && clock_us == before);
	rpmh_batches = 0;
	fail_batch = 0;
	rf2_missing = true;
	assert(!wcn3990_power() && rpmh_batches == 0 && qmp_messages == 0 && !rpmh_locked && clock_us == before);
	rf2_missing = false;
	rf_missing = true;
	assert(!wcn3990_power() && rpmh_batches == 0 && !rpmh_locked && clock_us == before);
}

static void
test_name_service(void)
{
	const struct qrtr_header remote = { .from_node = 0, .from_port = QRTR_CONTROL };
	const struct qrtr_control hello = { .command = QRTR_HELLO };
	const struct qrtr_control lookup = { .command = QRTR_NEW_LOOKUP, .words = { 14, 1 } };

	qrtr_control(&remote, &hello);
	assert(qrtr_peer_known && qrtr_peer == 0 && controls == 4);
	assert(control_sent[0].command == QRTR_HELLO && control_sent[1].words[0] == 14);
	assert(control_sent[2].words[0] == 4096 && control_sent[3].words[0] == 64);
	qrtr_control(&remote, &hello);
	assert(controls == 4);
	qrtr_control(&remote, &lookup);
	assert(controls == 6 && control_sent[4].words[0] == 14 && control_sent[5].words[0] == 0);
	qrtr_control(&remote, &control_sent[5]);
	assert(!qrtr_servers[0].there);
}

static void
expect_packet(const void *expected, size_t size)
{
	assert(sent[sends - 1].size == size);
	assert(memcmp(last_packet(), expected, size) == 0);
}

static struct hakios_qrtr_port *
tftp_request(uint32_t peer, const char *request, size_t size)
{
	unsigned before = tftp_requests;

	tftp_receive(NULL, 0, peer, request, size);
	assert(sends != 0 && tftp_requests == before + 1);
	return sent[sends - 1].from;
}

static void
tftp_reply(struct hakios_qrtr_port *port, uint32_t peer, uint8_t opcode, uint16_t block,
    const void *data, size_t size)
{
	uint8_t packet[HAKIOS_QRTR_MAX] = { 0, opcode, (uint8_t)(block >> 8), (uint8_t)block };

	assert(port->receive != NULL && size <= sizeof(packet) - 4);
	if (size != 0) {
		memcpy(packet + 4, data, size);
	}
	port->receive(port->context, 0, peer, packet, size + 4);
}

static void
test_tqftp_read(void)
{
	static const char rrq[] = "\0\1/modem-part/image/regdb.bin\0octet\0blksize\0008\0wsize\0002\0rsize\00016";
	static const char oack[] = "\0\6blksize\0008\0timeoutms\0001000\0wsize\0002\0rsize\00016";
	static const char missing[] = "\0\1/readonly/vendor/firmware/bdwlan.bff\0octet";
	static const char readonly[] = "\0\2/readonly/firmware/image/bdwlan.bin\0octet";
	static const char bad_path[] = "\0\2/readwrite/../server_check.txt\0octet";
	static const char bad_timeout[] = "\0\2/readwrite/server_check.txt\0octet\0timeoutms\000255001";

	struct hakios_qrtr_port *port = tftp_request(2, rrq, sizeof(rrq));
	assert(port != &service);
	expect_packet(oack, sizeof(oack));
	clock_us += 1000000;
	tftp_poll();
	expect_packet(oack, sizeof(oack));
	tftp_reply(port, 2, TFTP_ACK, 0, NULL, 0);
	assert(last_packet()[1] == TFTP_DATA && last_packet()[3] == 2);
	assert(memcmp(last_packet() + 4, "89ABCDEF", 8) == 0);
	tftp_reply(port, 2, TFTP_ACK, 3, NULL, 0);
	assert(port->receive != NULL); /* An ACK beyond the sent window cannot complete a transfer. */
	tftp_reply(port, 2, TFTP_ACK, 2, NULL, 0);
	assert(last_packet()[3] == 3 && sent[sends - 1].size == 4);
	tftp_reply(port, 2, TFTP_ACK, 3, NULL, 0);
	assert(port->receive == NULL && tftp_served == 1);
	tftp_request(2, missing, sizeof(missing));
	assert(last_packet()[1] == TFTP_ERROR && last_packet()[3] == TFTP_ENOENT);
	tftp_request(2, readonly, sizeof(readonly));
	assert(last_packet()[1] == TFTP_ERROR && last_packet()[3] == TFTP_EACCESS);
	tftp_request(2, bad_path, sizeof(bad_path));
	assert(last_packet()[3] == TFTP_EACCESS);
	tftp_request(2, bad_timeout, sizeof(bad_timeout));
	assert(last_packet()[3] == TFTP_EOPTNEG && tftp_refused == 4);
	assert(tftp_file_of("/readonly/firmware/image/../regdb.bin") == NULL);
	assert(tftp_file_of("/readonly/firmware/image//regdb.bin") == NULL);
}

static void
test_tftp_server_check(void)
{
	static const char wrq[] = "\0\2/readwrite/server_check.txt\0OcTeT\0blksize\0008\0tsize\00011"
	    "\0timeoutms\00025\0rsize\00011\0wsize\00010\0seek\0000\0unknown\0ignored";
	static const char wrq_oack[] = "\0\6blksize\0008\0timeoutms\00025\0tsize\00011\0wsize\00010"
	    "\0rsize\00011\0seek\0000";
	static const char replace[] = "\0\2/readwrite/server_check.txt\0octet";
	static const char rrq[] = "\0\1/readwrite/server_check.txt\0octet\0tsize\0000";
	static const char rrq_oack[] = "\0\6blksize\000512\0timeoutms\0001000\0tsize\00011\0wsize\0001";
	static const char firmware_stat[] = "\0\1/readonly/firmware/image/wlanmdsp.mbn\0octet"
	    "\0blksize\0007680\0timeoutms\0001000\0tsize\0000\0wsize\00010";
	static const char firmware_oack[] = "\0\6blksize\0007680\0timeoutms\0001000\0tsize\00086\0wsize\00010";
	static const char firmware_read[] = "\0\1/readonly/firmware/image/wlanmdsp.mbn\0octet"
	    "\0blksize\0008\0wsize\00010\0rsize\00085\0seek\0001";
	static const uint8_t ack0[] = { 0, TFTP_ACK, 0, 0 };
	static const uint8_t ack2[] = { 0, TFTP_ACK, 0, 2 };

	struct hakios_qrtr_port *writer = tftp_request(2, wrq, sizeof(wrq));
	assert(writer != &service);
	expect_packet(wrq_oack, sizeof(wrq_oack));
	clock_us += 25000;
	tftp_poll();
	expect_packet(wrq_oack, sizeof(wrq_oack));
	unsigned before = sends;
	tftp_reply(writer, 2, TFTP_DATA, 1, "server c", 8);
	assert(sends == before);
	tftp_request(3, rrq, sizeof(rrq));
	assert(last_packet()[3] == TFTP_ENOENT); /* Readers see only complete writes. */
	tftp_reply(writer, 2, TFTP_DATA, 2, "hek", 3);
	expect_packet(ack2, sizeof(ack2));
	tftp_reply(writer, 2, TFTP_DATA, 2, "hek", 3); /* Lost final ACK. */
	expect_packet(ack2, sizeof(ack2));

	struct hakios_qrtr_port *reader = tftp_request(3, rrq, sizeof(rrq));
	expect_packet(rrq_oack, sizeof(rrq_oack));
	writer = tftp_request(2, replace, sizeof(replace));
	expect_packet(ack0, sizeof(ack0));
	tftp_reply(writer, 2, TFTP_DATA, 1, "new", 3);
	tftp_reply(reader, 3, TFTP_ACK, 0, NULL, 0);
	expect_packet("\0\3\0\1server chek", 15);
	tftp_reply(reader, 3, TFTP_ACK, 1, NULL, 0);
	assert(reader->receive == NULL);

	reader = tftp_request(2, firmware_stat, sizeof(firmware_stat));
	expect_packet(firmware_oack, sizeof(firmware_oack));
	tftp_reply(reader, 2, TFTP_ERROR, TFTP_END_OF_TRANSFER, NULL, 0);
	assert(reader->receive == NULL);
	reader = tftp_request(2, firmware_read, sizeof(firmware_read));
	before = sends;
	tftp_reply(reader, 2, TFTP_ACK, 0, NULL, 0);
	assert(sends == before + 10 && last_packet()[3] == 10);
	assert(memcmp(sent[before].bytes + 4, "12345678", 8) == 0);
	tftp_reply(reader, 2, TFTP_ACK, 10, NULL, 0);
	assert(sent[sends - 1].size == 9 && last_packet()[3] == 11);
	assert(memcmp(last_packet() + 4, "12345", 5) == 0);
	tftp_reply(reader, 2, TFTP_ACK, 11, NULL, 0);
	assert(reader->receive == NULL);

	tftp_reset();
	assert(tftp_ram_used == 0);
	tftp_request(2, rrq, sizeof(rrq));
	assert(last_packet()[3] == TFTP_ENOENT);
}

static void
test_tftp_ram_limit_and_expiry(void)
{
	static const char stalled[] = "\0\2/readwrite/stalled\0octet\0wsize\0002";
	static const char large[] = "\0\2/readwrite/large\0octet\0blksize\0008188\0wsize\00065535";
	static const uint8_t bytes[TFTP_MAX_BLOCK] = { 0 };
	uint16_t block = 1;

	struct hakios_qrtr_port *writer = tftp_request(3, stalled, sizeof(stalled));
	tftp_reply(writer, 3, TFTP_DATA, 1, bytes, 512);
	tftp_reply(writer, 3, TFTP_DATA, 2, bytes, 512);
	expect_packet("\0\4\0\2", 4);
	tftp_reply(writer, 3, TFTP_DATA, 2, bytes, 512);
	expect_packet("\0\4\0\2", 4);
	size_t reserved = tftp_ram_used;

	assert(reserved == sizeof(struct tftp_blob) + sizeof(struct tftp_chunk));
	struct hakios_qrtr_port *large_writer = tftp_request(2, large, sizeof(large));
	assert(large_writer != writer);
	while (large_writer->receive != NULL) {
		tftp_reply(large_writer, 2, TFTP_DATA, block++, bytes, sizeof(bytes));
		assert(tftp_ram_used <= TFTP_RAM_LIMIT);
		assert(block < 520);
	}
	assert(block > 500 && last_packet()[1] == TFTP_ERROR && last_packet()[3] == TFTP_ENOSPACE);
	assert(tftp_ram_used == reserved && tftp_ram_file("/readwrite/large", false) == NULL);
	for (unsigned retry = 0; retry < 4; retry++) {
		clock_us += 1000000;
		tftp_poll();
	}
	assert(writer->receive == NULL && tftp_ram_used == 0);
}

static void
test_tftp_large_window(void)
{
	static const char wrq[] = "\0\2/readwrite/subdir/calibration\0octet\0blksize\0008192";
	static const char rrq[] = "\0\1/readwrite/subdir/calibration\0octet"
	    "\0blksize\000256\0wsize\00032\0seek\0004000";
	static const char oack[] = "\0\6blksize\0008188\0timeoutms\0001000\0wsize\0001";
	uint8_t bytes[TFTP_MAX_BLOCK];

	memset(bytes, 0xa5, sizeof(bytes));
	struct hakios_qrtr_port *writer = tftp_request(2, wrq, sizeof(wrq));
	expect_packet(oack, sizeof(oack));
	tftp_reply(writer, 2, TFTP_DATA, 1, bytes, sizeof(bytes));
	expect_packet("\0\4\0\1", 4);
	tftp_reply(writer, 2, TFTP_DATA, 2, NULL, 0);
	expect_packet("\0\4\0\2", 4);

	struct hakios_qrtr_port *reader = tftp_request(3, rrq, sizeof(rrq));
	unsigned first = sends;
	tftp_reply(reader, 3, TFTP_ACK, 0, NULL, 0);
	assert(sends == first + 16 && last_packet()[3] == 16);
	assert(memcmp(sent[first].bytes + 4, bytes, 256) == 0); /* Across two RAM chunks. */
	tftp_poll();
	assert(sends == first + 17 && last_packet()[3] == 17);
	assert(sent[sends - 1].size == 4 + sizeof(bytes) - 4000 - 16 * 256);
	tftp_reply(reader, 3, TFTP_ACK, 17, NULL, 0);
	assert(reader->receive == NULL);
	tftp_reset();
	assert(tftp_ram_used == 0);
}

int
main(void)
{
	test_name_service();
	test_rmtfs();
	test_pdmap();
	test_power();
	test_tqftp_read();
	test_tftp_server_check();
	test_tftp_ram_limit_and_expiry();
	test_tftp_large_window();
	puts("WCN3990 host service packet checks passed");
	return 0;
}
