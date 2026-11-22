/*
 * QCA6390 AMSS IPCR (Linux ath11k/mhi.c, MHI common.h and host/main.c).
 * Polls the two gate-5 event rings. The only channel commands are START;
 * the caller stops the worker before the gate-5 MHI reset and DMA teardown.
 */
enum {
	QCA_IPCR_TX = 20, QCA_IPCR_RX = 21,
	QCA_IPCR_SLOTS = 64, QCA_IPCR_MTU = 8192,
	QCA_MHI_CMD_DB = 0x70,
	QCA_MHI_START_CHAN = 0x12, QCA_MHI_CMD_COMPLETE = 0x21, QCA_MHI_TRANSFER_EVENT = 0x22,
	QCA_MHI_SUCCESS = 1, QCA_MHI_EOT = 2,
	QCA_MHI_TRANSFER = (2 << 16) | (1 << 9), /* TRANSFER, IEOT */
};

static LCK_GRP_DECLARE(qca_ipcr_group, "qca6390-ipcr");
static LCK_MTX_DECLARE(qca_ipcr_lock, &qca_ipcr_group);
static struct qca_ipcr_ring {
	volatile struct qca_mhi_tre *tre;
	uint8_t *buffers;
	uint64_t base, buffer_base;
	unsigned read, write;
} qca_ipcr_tx, qca_ipcr_rx;

static unsigned qca_event_read[2], qca_cmd_write;
static uint64_t qca_cmd_pending;
static bool qca_cmd_done, qca_ipcr_stop, qca_ipcr_stopped, qca_ipcr_fault;

static unsigned
qca_ipcr_next(unsigned slot)
{
	return (slot + 1) % QCA_IPCR_SLOTS;
}

static uint64_t
qca_ipcr_pointer(const struct qca_ipcr_ring *ring, unsigned slot)
{
	return ring->base + slot * sizeof(*ring->tre);
}

static void
qca_ipcr_post(struct qca_ipcr_ring *ring, unsigned channel, uint32_t length)
{
	unsigned slot = ring->write;
	uint64_t wp;

	ring->tre[slot] = (struct qca_mhi_tre){
		ring->buffer_base + (uint64_t)slot * QCA_IPCR_MTU, length, QCA_MHI_TRANSFER
	};
	hakios_barrier();
	ring->write = qca_ipcr_next(slot);
	wp = qca_ipcr_pointer(ring, ring->write);
	qca_mhi.channels[channel].wp = wp;
	hakios_barrier();
}

static void
qca_ipcr_ring_db(const struct qca_ipcr_ring *ring, unsigned channel)
{
	qca_mhi_write64(qca_mhi.channel_db + channel * 8, qca_ipcr_pointer(ring, ring->write));
}

static int
qca_ipcr_send(const void *data, uint32_t length)
{
	struct qca_ipcr_ring *tx = &qca_ipcr_tx;
	int error = 0;

	if (!length || length > QCA_IPCR_MTU) {
		return EMSGSIZE;
	}
	lck_mtx_lock(&qca_ipcr_lock);
	if (__atomic_load_n(&qca_ipcr_fault, __ATOMIC_ACQUIRE)) {
		error = EIO;
	} else if (qca_ipcr_next(tx->write) == tx->read) {
		error = ENOBUFS;
	} else {
		memcpy(tx->buffers + tx->write * QCA_IPCR_MTU, data, length);
		qca_ipcr_post(tx, QCA_IPCR_TX, length);
		qca_ipcr_ring_db(tx, QCA_IPCR_TX);
	}
	lck_mtx_unlock(&qca_ipcr_lock);
	return error;
}

static bool
qca_ipcr_event(unsigned ring, struct qca_mhi_tre event)
{
	unsigned type = (event.d1 >> 16) & 0xff, channel = event.d1 >> 24;
	unsigned code = event.d0 >> 24, length = event.d0 & 0xffff;

	if (ring == 0) {
		switch (type) {
		case QCA_MHI_CMD_COMPLETE:
			if (!qca_cmd_pending || event.ptr != qca_cmd_pending || code != QCA_MHI_SUCCESS) {
				return false;
			}
			qca_cmd_done = true;
			qca_cmd_pending = 0;
			return true;
		case 0x20: /* MHI state change: READY or M0 while booting */
			return code == 1 || code == 2;
		case 0x40: /* execution environment: SBL or AMSS while booting */
			return code == 1 || code == 2;
		default:
			return false;
		}
	}
	if (type != QCA_MHI_TRANSFER_EVENT || code != QCA_MHI_EOT) {
		return false;
	}
	if (channel == QCA_IPCR_TX) {
		struct qca_ipcr_ring *tx = &qca_ipcr_tx;
		bool valid;

		lck_mtx_lock(&qca_ipcr_lock);
		valid = tx->read != tx->write && event.ptr == qca_ipcr_pointer(tx, tx->read);
		if (valid) {
			tx->read = qca_ipcr_next(tx->read);
		}
		lck_mtx_unlock(&qca_ipcr_lock);
		return valid;
	}
	struct qca_ipcr_ring *rx = &qca_ipcr_rx;
	if (channel != QCA_IPCR_RX || rx->read == rx->write ||
	    event.ptr != qca_ipcr_pointer(rx, rx->read) || !length || length > QCA_IPCR_MTU) {
		return false;
	}
	hakios_wifi_qrtr_mhi_service(rx->buffers + rx->read * QCA_IPCR_MTU, length);
	rx->read = qca_ipcr_next(rx->read);
	qca_ipcr_post(rx, QCA_IPCR_RX, QCA_IPCR_MTU);
	qca_ipcr_ring_db(rx, QCA_IPCR_RX);
	return true;
}

static bool
qca_ipcr_poll(void)
{
	uint32_t status = qca_poll_read(qca_bar + 0x48);
	if ((status & 0xff04) != (2u << 8) ||
	    (qca_poll_read(qca_dma.cb + SMMU_CB_FSR) & SMMU_FSR_ALL)) {
		hakios_tl("qca6390: 6 FAIL IPCR state changed or DMA fault, MHISTATUS=%#x\n", status);
		return false;
	}
	for (unsigned ring = 0; ring < 2; ring++) {
		volatile struct qca_mhi_context *ctx = &qca_mhi.events[ring];
		const unsigned slots = ring == 0 ? 32 : 256;
		uint64_t rp = ctx->rp, base = ctx->base;
		unsigned *read = &qca_event_read[ring];
		uint64_t offset = rp - base;

		if (rp < base || offset >= slots * sizeof(struct qca_mhi_tre) || (offset & 15)) {
			hakios_tl("qca6390: 6 FAIL event ring %u invalid RP=%#llx\n", ring, (unsigned long long)rp);
			return false;
		}
		unsigned end = (unsigned)(offset / sizeof(struct qca_mhi_tre));
		if (*read == end) {
			continue;
		}
		hakios_barrier();
		while (*read != end) {
			struct qca_mhi_tre event = qca_mhi.event_rings[ring][*read];
			if (!qca_ipcr_event(ring, event)) {
				hakios_tl("qca6390: 6 FAIL event ring %u ptr=%#llx d0=%#x d1=%#x\n",
				    ring, (unsigned long long)event.ptr, event.d0, event.d1);
				return false;
			}
			*read = (*read + 1) % slots;
		}
		uint64_t wp = base + ((*read + slots - 1) % slots) * sizeof(struct qca_mhi_tre);
		ctx->wp = wp;
		hakios_barrier();
		qca_mhi_write64(qca_mhi.event_db + ring * 8, wp);
	}
	return true;
}

static bool
qca_ipcr_start_channel(unsigned channel, struct qca_ipcr_ring *ring, unsigned direction)
{
	volatile struct qca_mhi_context *ctx = &qca_mhi.channels[channel];
	volatile struct qca_mhi_context *cmd = qca_mhi.command;
	unsigned slot = qca_cmd_write;

	*ctx = (struct qca_mhi_context){
		.config = (2 << 8) | 1, /* burst disabled, enabled */
		.type = direction, .event = 1,
		.base = ring->base, .length = QCA_IPCR_SLOTS * sizeof(*ring->tre),
		.rp = ring->base, .wp = ring->base,
	};
	qca_mhi.commands[slot] = (struct qca_mhi_tre){0, 0, channel << 24 | QCA_MHI_START_CHAN << 16};
	qca_cmd_done = false;
	qca_cmd_pending = cmd->base + slot * sizeof(*qca_mhi.commands);
	qca_cmd_write = (slot + 1) % 128;
	cmd->wp = cmd->base + qca_cmd_write * sizeof(*qca_mhi.commands);
	hakios_barrier();
	qca_mhi_write64(QCA_MHI_CMD_DB, cmd->wp);
	for (unsigned ms = 0; ms < 2000; ms++) {
		if (!qca_ipcr_poll()) {
			__atomic_store_n(&qca_ipcr_fault, true, __ATOMIC_RELEASE);
			break;
		}
		if (qca_cmd_done) {
			hakios_tl("qca6390: 6 IPCR channel %u START acknowledged\n", channel);
			return true;
		}
		sleep_ms(1);
	}
	hakios_tl("qca6390: 6 FAIL IPCR channel %u START did not complete\n", channel);
	return false;
}

static bool
qca_ipcr_start(void)
{
	struct qca_ipcr_ring *rings[] = {&qca_ipcr_tx, &qca_ipcr_rx};

	for (unsigned i = 0; i < sizeof(rings) / sizeof(rings[0]); i++) {
		struct qca_ipcr_ring *ring = rings[i];

		ring->tre = qca_mhi_ipcr_alloc(QCA_IPCR_SLOTS * sizeof(*ring->tre), &ring->base);
		ring->buffers = qca_mhi_ipcr_alloc(QCA_IPCR_SLOTS * QCA_IPCR_MTU, &ring->buffer_base);
		if (!ring->tre || !ring->buffers) {
			hakios_tl("qca6390: 6 FAIL IPCR DMA allocation\n");
			return false;
		}
	}
	if (!qca_ipcr_start_channel(QCA_IPCR_TX, &qca_ipcr_tx, 1) ||
	    !qca_ipcr_start_channel(QCA_IPCR_RX, &qca_ipcr_rx, 2)) {
		return false;
	}
	for (unsigned i = 0; i < QCA_IPCR_SLOTS - 1; i++) {
		qca_ipcr_post(&qca_ipcr_rx, QCA_IPCR_RX, QCA_IPCR_MTU);
	}
	qca_ipcr_ring_db(&qca_ipcr_rx, QCA_IPCR_RX);
	return true;
}

static void
qca_ipcr_worker(__unused void *arg, __unused wait_result_t result)
{
	while (!__atomic_load_n(&qca_ipcr_stop, __ATOMIC_ACQUIRE)) {
		if (!qca_ipcr_poll()) {
			__atomic_store_n(&qca_ipcr_fault, true, __ATOMIC_RELEASE);
			break;
		}
		hakios_wifi_qrtr_mhi_service(NULL, 0);
		sleep_ms(1);
	}
	__atomic_store_n(&qca_ipcr_stopped, true, __ATOMIC_RELEASE);
	thread_terminate(current_thread());
}
