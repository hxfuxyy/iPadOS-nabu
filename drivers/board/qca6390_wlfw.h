/*
 * Gate-6 WLFW messages, following Linux ath11k qmi.c/qmi.h for QCA6390
 * (dynamic firmware memory, board download and M3). Mission mode is left to
 * the PCI driver, which must own CE, shadow registers, and HTC/WMI first.
 */
enum {
	QCA_WLFW_SERVICE = 0x45, QCA_WLFW_VERSION = 1, QCA_WLFW_INSTANCE = 1,
	QCA_WLFW_IND_REGISTER = 0x20, QCA_WLFW_CAP = 0x24, QCA_WLFW_BDF = 0x25,
	QCA_WLFW_HOST_CAP = 0x34, QCA_WLFW_REQUEST_MEM = 0x35, QCA_WLFW_RESPOND_MEM = 0x36,
	QCA_WLFW_MEM_READY = 0x37, QCA_WLFW_INIT_DONE = 0x38, QCA_WLFW_M3 = 0x3c,
	QCA_WLFW_MAX_SEGMENTS = 52, QCA_WLFW_MAX_CONFIGS = 2,
	QCA_WLFW_BDF_CHUNK = 6144, QCA_WLFW_BDF_LIMIT = 256 * 1024,
};

#define WLFW_FIELD(type, structure, member, tlv) \
	{ .data_type = type, .elem_len = 1, .elem_size = sizeof(((struct structure *)0)->member), \
	  .tlv_type = tlv, .offset = offsetof(struct structure, member) }
#define WLFW_NESTED(structure, member, tlv, description) \
	{ .data_type = QMI_STRUCT, .elem_len = 1, .elem_size = sizeof(((struct structure *)0)->member), \
	  .tlv_type = tlv, .offset = offsetof(struct structure, member), .ei_array = description }
#define WLFW_COUNT(structure, member, tlv, width) \
	{ .data_type = QMI_DATA_LEN, .elem_len = 1, .elem_size = width, \
	  .tlv_type = tlv, .offset = offsetof(struct structure, member) }
#define WLFW_ARRAY(type, structure, member, tlv, description) \
	{ .data_type = type, .elem_len = sizeof(((struct structure *)0)->member) / sizeof(((struct structure *)0)->member[0]), \
	  .elem_size = sizeof(((struct structure *)0)->member[0]), .array_type = VAR_LEN_ARRAY, \
	  .tlv_type = tlv, .offset = offsetof(struct structure, member), .ei_array = description }

static const struct qmi_elem_info qca_wlfw_empty[] = {{0}};
static const struct qmi_elem_info qca_wlfw_result[] = {
	{ .data_type = QMI_STRUCT, .elem_len = 1, .elem_size = sizeof(struct qmi_response_type_v01),
	  .tlv_type = 2, .ei_array = qmi_response_type_v01_ei },
	{0},
};

struct qca_wlfw_ind_request {
	uint32_t client;
	uint8_t request_mem, mem_ready, init_done;
};
static const struct qmi_elem_info qca_wlfw_ind_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_ind_request, client, 0x15),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_ind_request, request_mem, 0x16),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_ind_request, mem_ready, 0x17),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_ind_request, init_done, 0x18),
	{0},
};

struct qca_wlfw_host_request {
	uint32_t clients;
	uint8_t clock, bdf, m3, m3_cache, cal_done, mem_mode;
};
static const struct qmi_elem_info qca_wlfw_host_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_host_request, clients, 0x10),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_host_request, clock, 0x13),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_host_request, bdf, 0x14),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_host_request, m3, 0x16),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_host_request, m3_cache, 0x17),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_host_request, cal_done, 0x1a),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_host_request, mem_mode, 0x1c),
	{0},
};

struct qca_wlfw_mem_config { uint64_t offset; uint32_t size; uint8_t secure; };
struct qca_wlfw_mem_segment {
	uint32_t size, type, count;
	struct qca_wlfw_mem_config configs[QCA_WLFW_MAX_CONFIGS];
};
struct qca_wlfw_mem_request {
	uint32_t count;
	struct qca_wlfw_mem_segment segments[QCA_WLFW_MAX_SEGMENTS];
};
static const struct qmi_elem_info qca_wlfw_mem_config_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_8_BYTE, qca_wlfw_mem_config, offset, 0),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_mem_config, size, 0),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_mem_config, secure, 0),
	{0},
};
static const struct qmi_elem_info qca_wlfw_mem_segment_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_mem_segment, size, 0),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_mem_segment, type, 0),
	WLFW_COUNT(qca_wlfw_mem_segment, count, 0, 1),
	WLFW_ARRAY(QMI_STRUCT, qca_wlfw_mem_segment, configs, 0, qca_wlfw_mem_config_ei),
	{0},
};
static const struct qmi_elem_info qca_wlfw_mem_request_ei[] = {
	WLFW_COUNT(qca_wlfw_mem_request, count, 1, 1),
	WLFW_ARRAY(QMI_STRUCT, qca_wlfw_mem_request, segments, 1, qca_wlfw_mem_segment_ei),
	{0},
};

struct qca_wlfw_mem_mapping { uint64_t address; uint32_t size, type; uint8_t restore; };
struct qca_wlfw_mem_response {
	uint32_t count;
	struct qca_wlfw_mem_mapping mappings[QCA_WLFW_MAX_SEGMENTS];
};
static const struct qmi_elem_info qca_wlfw_mem_mapping_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_8_BYTE, qca_wlfw_mem_mapping, address, 0),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_mem_mapping, size, 0),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_mem_mapping, type, 0),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_mem_mapping, restore, 0),
	{0},
};
static const struct qmi_elem_info qca_wlfw_mem_response_ei[] = {
	WLFW_COUNT(qca_wlfw_mem_response, count, 1, 1),
	WLFW_ARRAY(QMI_STRUCT, qca_wlfw_mem_response, mappings, 1, qca_wlfw_mem_mapping_ei),
	{0},
};

struct qca_wlfw_chip { uint32_t id, family; };
struct qca_wlfw_cap {
	struct qmi_response_type_v01 result;
	struct qca_wlfw_chip chip;
	uint32_t board;
	uint8_t chip_valid, board_valid;
};
static const struct qmi_elem_info qca_wlfw_chip_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_chip, id, 0),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_chip, family, 0),
	{0},
};
static const struct qmi_elem_info qca_wlfw_cap_ei[] = {
	WLFW_NESTED(qca_wlfw_cap, result, 0x02, qmi_response_type_v01_ei),
	WLFW_FIELD(QMI_OPT_FLAG, qca_wlfw_cap, chip_valid, 0x10),
	WLFW_NESTED(qca_wlfw_cap, chip, 0x10, qca_wlfw_chip_ei),
	WLFW_FIELD(QMI_OPT_FLAG, qca_wlfw_cap, board_valid, 0x11),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_cap, board, 0x11),
	{0},
};

struct qca_wlfw_bdf {
	uint32_t file, remaining, segment, length;
	uint8_t valid, end, type, data[QCA_WLFW_BDF_CHUNK];
};
static const struct qmi_elem_info qca_wlfw_bdf_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_bdf, valid, 0x01),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_bdf, file, 0x10),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_bdf, remaining, 0x11),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_bdf, segment, 0x12),
	WLFW_COUNT(qca_wlfw_bdf, length, 0x13, 2),
	WLFW_ARRAY(QMI_UNSIGNED_1_BYTE, qca_wlfw_bdf, data, 0x13, NULL),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_bdf, end, 0x14),
	WLFW_FIELD(QMI_UNSIGNED_1_BYTE, qca_wlfw_bdf, type, 0x15),
	{0},
};

struct qca_wlfw_m3 { uint64_t address; uint32_t size; };
static const struct qmi_elem_info qca_wlfw_m3_ei[] = {
	WLFW_FIELD(QMI_UNSIGNED_8_BYTE, qca_wlfw_m3, address, 1),
	WLFW_FIELD(QMI_UNSIGNED_4_BYTE, qca_wlfw_m3, size, 2),
	{0},
};
#undef WLFW_FIELD
#undef WLFW_NESTED
#undef WLFW_COUNT
#undef WLFW_ARRAY

/* The IPCR thread publishes each indication once. The gate thread owns the requests. */
static struct {
	struct qmi_handle handle;
	struct qca_wlfw_mem_request requested;
	uint32_t node, port;
	bool connected, gone, memory_requested, memory_ready, init_done;
} qca_wlfw;

static int
qca_wlfw_connect(struct qmi_handle *qmi, struct qmi_service *service)
{
	if (__atomic_load_n(&qca_wlfw.connected, __ATOMIC_RELAXED)) {
		return -EBUSY;
	}
	int error = hakios_qmi_connect(qmi->sock, service->node, service->port);
	if (error == 0) {
		qca_wlfw.node = service->node;
		qca_wlfw.port = service->port;
		hakios_tl("qca6390: 6 WLFW instance %u at %u:%u\n", service->instance, service->node, service->port);
		__atomic_store_n(&qca_wlfw.connected, true, __ATOMIC_RELEASE);
	}
	return error;
}

static void
qca_wlfw_disconnect(__unused struct qmi_handle *qmi, struct qmi_service *service)
{
	if (service->node == qca_wlfw.node && service->port == qca_wlfw.port) {
		__atomic_store_n(&qca_wlfw.gone, true, __ATOMIC_RELEASE);
	}
}

static void
qca_wlfw_indication(__unused struct qmi_handle *qmi, struct sockaddr_qrtr *from,
    __unused struct qmi_txn *txn, const void *decoded)
{
	if (from->sq_node == qca_wlfw.node && from->sq_port == qca_wlfw.port &&
	    !__atomic_load_n(&qca_wlfw.memory_requested, __ATOMIC_RELAXED)) {
		qca_wlfw.requested = *(const struct qca_wlfw_mem_request *)decoded;
		__atomic_store_n(&qca_wlfw.memory_requested, true, __ATOMIC_RELEASE);
	}
}

static void
qca_wlfw_mem_ready(__unused struct qmi_handle *qmi, struct sockaddr_qrtr *from,
    __unused struct qmi_txn *txn, __unused const void *decoded)
{
	if (from->sq_node == qca_wlfw.node && from->sq_port == qca_wlfw.port) {
		__atomic_store_n(&qca_wlfw.memory_ready, true, __ATOMIC_RELEASE);
	}
}

static void
qca_wlfw_init_done(__unused struct qmi_handle *qmi, struct sockaddr_qrtr *from,
    __unused struct qmi_txn *txn, __unused const void *decoded)
{
	if (from->sq_node == qca_wlfw.node && from->sq_port == qca_wlfw.port) {
		__atomic_store_n(&qca_wlfw.init_done, true, __ATOMIC_RELEASE);
	}
}

static const struct qmi_ops qca_wlfw_service = {
	.new_server = qca_wlfw_connect, .del_server = qca_wlfw_disconnect,
};
static const struct qmi_msg_handler qca_wlfw_handlers[] = {
	{QMI_INDICATION, QCA_WLFW_REQUEST_MEM, qca_wlfw_mem_request_ei, sizeof(struct qca_wlfw_mem_request), qca_wlfw_indication},
	{QMI_INDICATION, QCA_WLFW_MEM_READY, qca_wlfw_empty, 1, qca_wlfw_mem_ready},
	{QMI_INDICATION, QCA_WLFW_INIT_DONE, qca_wlfw_empty, 1, qca_wlfw_init_done},
	{0},
};

static bool
qca_wlfw_wait(const bool *flag, const char *what)
{
	for (unsigned i = 0; i < 5000; i++) {
		if (__atomic_load_n(&qca_wlfw.gone, __ATOMIC_ACQUIRE) ||
		    __atomic_load_n(&qca_ipcr_fault, __ATOMIC_ACQUIRE)) {
			break;
		}
		if (__atomic_load_n(flag, __ATOMIC_ACQUIRE)) {
			hakios_tl("qca6390: 6 WLFW %s received\n", what);
			return true;
		}
		sleep_ms(1);
	}
	hakios_tl("qca6390: 6 FAIL WLFW waiting for %s\n", what);
	return false;
}

static bool
qca_wlfw_ask(unsigned message, size_t limit, const struct qmi_elem_info *request_ei, const void *request,
    const struct qmi_elem_info *reply_ei, struct qmi_response_type_v01 *reply)
{
	struct qmi_response_type_v01 result = {UINT16_MAX, UINT16_MAX};
	struct qmi_txn txn;
	int ret;

	if (!reply) {
		reply = &result;
		reply_ei = qca_wlfw_result;
	}
	*reply = result;
	ret = qmi_txn_init(&qca_wlfw.handle, &txn, reply_ei, reply);
	if (ret >= 0) {
		ret = qmi_send_request(&qca_wlfw.handle, NULL, &txn, (int)message, limit, request_ei, request);
		if (ret < 0) {
			qmi_txn_cancel(&txn);
		} else {
			ret = hakios_qmi_txn_wait_ms(&txn, 5000);
		}
	}
	if (ret < 0 || reply->result != QMI_RESULT_SUCCESS_V01 || reply->error != QMI_ERR_NONE_V01) {
		hakios_tl("qca6390: 6 FAIL WLFW request %#x transport=%d result=%u error=%u\n",
		    message, ret, reply->result, reply->error);
		return false;
	}
	if (message != QCA_WLFW_BDF) {
		hakios_tl("qca6390: 6 WLFW request %#x accepted\n", message);
	}
	return true;
}

static bool
qca_wlfw_memory(void)
{
	static struct qca_wlfw_mem_response response;
	const struct qca_wlfw_mem_request *request = &qca_wlfw.requested;

	if (!request->count || request->count > QCA_WLFW_MAX_SEGMENTS) {
		hakios_tl("qca6390: 6 FAIL WLFW invalid segment count %u\n", request->count);
		return false;
	}
	response.count = request->count;
	for (unsigned i = 0; i < request->count; i++) {
		const struct qca_wlfw_mem_segment *segment = &request->segments[i];
		struct qca_wlfw_mem_mapping *mapping = &response.mappings[i];

		if (!segment->size || segment->count > QCA_WLFW_MAX_CONFIGS) {
			hakios_tl("qca6390: 6 FAIL WLFW invalid segment %u size=%u configurations=%u\n",
			    i, segment->size, segment->count);
			return false;
		}
		for (unsigned j = 0; j < segment->count; j++) {
			const struct qca_wlfw_mem_config *cfg = &segment->configs[j];

			if (cfg->secure || cfg->offset > segment->size || cfg->size > segment->size - cfg->offset) {
				hakios_tl("qca6390: 6 FAIL WLFW segment %u has unsupported memory configuration\n", i);
				return false;
			}
		}
		if (!qca_mhi_ipcr_alloc(segment->size, &mapping->address)) {
			hakios_tl("qca6390: 6 FAIL WLFW segment %u DMA allocation (%u bytes, type %u)\n",
			    i, segment->size, segment->type);
			return false;
		}
		mapping->size = segment->size;
		mapping->type = segment->type;
	}
	hakios_barrier();
	return qca_wlfw_ask(QCA_WLFW_RESPOND_MEM, 888, qca_wlfw_mem_response_ei, &response, NULL, NULL);
}

/* Read one aligned board-2 information element, rejecting truncated padding. */
static bool
qca_board_ie(const uint8_t **cursor, uint64_t *remaining, uint32_t *id, const uint8_t **data, uint32_t *len)
{
	if (*remaining < 8) {
		return false;
	}
	memcpy(id, *cursor, 4);
	memcpy(len, *cursor + 4, 4);
	uint64_t padded = ((uint64_t)*len + 3) & ~3ull;
	if (padded > *remaining - 8) {
		return false;
	}
	*data = *cursor + 8;
	*cursor += 8 + padded;
	*remaining -= 8 + padded;
	return true;
}

static const uint8_t *
qca_board_lookup(const uint8_t *data, uint64_t size, const char *key, uint64_t *length)
{
	static const char magic[] = "QCA-ATH11K-BOARD";
	const size_t header_size = (sizeof(magic) + 3) & ~3u;
	const size_t key_size = strlen(key);
	const uint8_t *selected = NULL;

	if (size < header_size || memcmp(data, magic, sizeof(magic)) != 0) {
		return NULL;
	}
	data += header_size;
	size -= header_size;
	while (size != 0) {
		uint32_t id, len;
		const uint8_t *record;

		if (!qca_board_ie(&data, &size, &id, &record, &len)) {
			return NULL;
		}
		if (id != 0) { /* board record */
			continue;
		}
		uint64_t rest = len;
		bool match = false;
		while (rest != 0) {
			const uint8_t *value;

			if (!qca_board_ie(&record, &rest, &id, &value, &len)) {
				return NULL;
			}
			if (id == 0) { /* board name */
				match |= len == key_size && memcmp(value, key, len) == 0;
			} else if (id == 1 && match) { /* board data */
				if (selected || len < 4 || len > QCA_WLFW_BDF_LIMIT) {
					return NULL;
				}
				selected = value;
				*length = len;
				match = false;
			}
		}
	}
	return selected;
}

static bool
qca_wlfw_board(const struct qca_wlfw_cap *cap)
{
	static struct qca_wlfw_bdf request;
	static const uint8_t elf[] = {0x7f, 'E', 'L', 'F'};
	uint32_t subsystem = rd(qca_win[5] + 0x2c), board = cap->board_valid ? cap->board : 0xff;
	uint64_t container_size, length = 0;
	const uint8_t *container = qca_firmware("board-2.bin", &container_size);
	const uint8_t *bdf = NULL;
	char key[128];

	snprintf(key, sizeof(key), "bus=pci,vendor=17cb,device=1101,subsystem-vendor=%04x,subsystem-device=%04x,qmi-chip-id=%u,qmi-board-id=%u",
	    subsystem & 0xffff, subsystem >> 16, cap->chip.id, board);
	hakios_tl("qca6390: 6 WLFW board key %s\n", key);
	if (container && cap->chip_valid && subsystem != UINT32_MAX) {
		bdf = qca_board_lookup(container, container_size, key, &length);
	}
	const char *file = "board-2.bin";
	if (!bdf) {
		file = "board.bin";
		bdf = qca_firmware(file, &length);
	}
	if (!bdf || length < 4 || length > QCA_WLFW_BDF_LIMIT ||
	    (length >= sizeof("QCA-ATH11K-BOARD") && memcmp(bdf, "QCA-ATH11K-BOARD", sizeof("QCA-ATH11K-BOARD")) == 0)) {
		hakios_tl("qca6390: 6 FAIL WLFW no exact board-2.bin match or usable device-provided board.bin\n");
		return false;
	}

	request.valid = 1;
	request.file = board;
	request.type = memcmp(bdf, elf, sizeof(elf)) == 0 ? 1 : 0;
	request.remaining = (uint32_t)length;
	for (request.segment = 0; request.remaining; request.segment++) {
		request.length = request.remaining > QCA_WLFW_BDF_CHUNK ? QCA_WLFW_BDF_CHUNK : request.remaining;
		request.end = request.length == request.remaining;
		memcpy(request.data, bdf, request.length);
		if (!qca_wlfw_ask(QCA_WLFW_BDF, 6182, qca_wlfw_bdf_ei, &request, NULL, NULL)) {
			hakios_tl("qca6390: 6 FAIL WLFW BDF at segment %u\n", request.segment);
			return false;
		}
		bdf += request.length;
		request.remaining -= request.length;
	}
	hakios_tl("qca6390: 6 WLFW BDF accepted from fw/%s bytes=%llu\n", file, (unsigned long long)length);
	return true;
}

static bool
qca_wlfw_exchange(void)
{
	const struct qca_wlfw_ind_request ind = {.client = 0x4b4e454c, .request_mem = 1, .mem_ready = 1, .init_done = 1};
	/* Advertise the internal sleep clock; this diagnostic does not enter D3cold. */
	const struct qca_wlfw_host_request host = {.clients = 1, .clock = 0x06, .bdf = 1, .m3 = 1, .m3_cache = 1};
	const struct qca_wlfw_m3 m3 = {.address = qca_mhi.m3_iova, .size = qca_mhi.m3_size};
	struct qca_wlfw_cap cap = {0};

	int ret = qmi_add_lookup(&qca_wlfw.handle, QCA_WLFW_SERVICE, QCA_WLFW_VERSION, QCA_WLFW_INSTANCE);
	if (ret < 0) {
		hakios_tl("qca6390: 6 FAIL WLFW lookup: %d\n", ret);
		return false;
	}
	return qca_wlfw_wait(&qca_wlfw.connected, "service announcement") &&
	       qca_wlfw_ask(QCA_WLFW_IND_REGISTER, 54, qca_wlfw_ind_ei, &ind, NULL, NULL) &&
	       qca_wlfw_ask(QCA_WLFW_HOST_CAP, 261, qca_wlfw_host_ei, &host, NULL, NULL) &&
	       qca_wlfw_wait(&qca_wlfw.memory_requested, "memory request") && qca_wlfw_memory() &&
	       qca_wlfw_wait(&qca_wlfw.memory_ready, "memory ready") &&
	       qca_wlfw_ask(QCA_WLFW_CAP, 0, qca_wlfw_empty, NULL, qca_wlfw_cap_ei, &cap.result) &&
	       qca_wlfw_board(&cap) &&
	       qca_wlfw_ask(QCA_WLFW_M3, 18, qca_wlfw_m3_ei, &m3, NULL, NULL) &&
	       qca_wlfw_wait(&qca_wlfw.init_done, "firmware init done");
}

static bool
qca_wlfw_gate(void)
{
	thread_t worker;
	bool ok = false;

	if (!qca_ipcr_start()) {
		return false;
	}
	const struct hakios_qrtr_ops *transport = hakios_wifi_qrtr_mhi_start(qca_ipcr_send);
	int error = hakios_qmi_handle_init_transport(&qca_wlfw.handle, QCA_IPCR_MTU - 32 - QMI_HEADER_SIZE,
	    &qca_wlfw_service, qca_wlfw_handlers, transport);
	if (error < 0) {
		hakios_tl("qca6390: 6 FAIL WLFW QMI handle: %d\n", error);
	} else if (kernel_thread_start(qca_ipcr_worker, NULL, &worker) != KERN_SUCCESS) {
		hakios_tl("qca6390: 6 FAIL IPCR polling thread did not start\n");
		qmi_handle_release(&qca_wlfw.handle);
	} else {
		thread_deallocate(worker);
		ok = qca_wlfw_exchange();
		qmi_handle_release(&qca_wlfw.handle);
		__atomic_store_n(&qca_ipcr_stop, true, __ATOMIC_RELEASE);
		while (!__atomic_load_n(&qca_ipcr_stopped, __ATOMIC_ACQUIRE)) {
			sleep_ms(1);
		}
		ok = ok && !__atomic_load_n(&qca_ipcr_fault, __ATOMIC_ACQUIRE);
	}
	hakios_wifi_qrtr_mhi_stop();
	if (ok) {
		hakios_tl("qca6390: 6 PASS IPCR/QRTR, WLFW memory, BDF, M3 and firmware init done\n");
	}
	return ok;
}
