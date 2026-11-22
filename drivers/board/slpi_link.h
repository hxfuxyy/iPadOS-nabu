/* Private to slpi.c. The GLINK ring and QRTR frame helpers are shared with ADSP. */
#define SLPI_INTENT_REUSE 1
#define SLPI_INTENT_MAX 0x4400
#define SLPI_QRTR_PORT 0x4000

struct slpi_channel {
	const char *name;
	uint16_t id, peer;
	bool asked, acknowledged, open, requesting, failed;
	struct { uint32_t id, size; bool busy; } remote[64];
	struct { uint8_t *data; uint32_t size, used, left; } local[16];
};

static struct slpi_channel channels[] = {
	{ .name = "IPCRTR", .id = 1 },
	{ .name = "fastrpcglink-apps-dsp", .id = 2 },
};
#define qrtr_channel channels[0]
#define rpc_channel channels[1]

static struct {
	uint32_t descriptor, tx, rx, tx_size, rx_size;
	uint32_t features;
	bool agreed, broken;
} link = { .features = SLPI_INTENT_REUSE };

static struct {
	uint32_t head, count;
	struct {
		uint32_t length;
		uint8_t data[sizeof(struct qrtr_header) + SEE_PACKET_MAX];
	} frame[16];
} tx_queue;

static uint32_t qrtr_node, see_node, see_port;
static bool qrtr_hello, see_departed;
static void see_receive(const uint8_t *data, uint32_t size);

static bool
glink_prepare(void)
{
	hakios_say("SLPI: 2 GLINK SMEM prepare PID %u items %u/%u/%u\n",
	    SLPI_HOST, SLPI_GLINK_DESC, SLPI_GLINK_TX, SLPI_GLINK_RX);
	link.descriptor = edge_alloc(SLPI_GLINK_DESC, GLINK_DESCRIPTOR_SIZE);
	if (!link.descriptor) {
		hakios_say("SLPI: 2 could not allocate AP GLINK descriptor\n");
		return false;
	}
	link.tx_size = 16 * 1024;
	link.tx = edge_alloc(SLPI_GLINK_TX, link.tx_size);
	if (!link.tx) {
		hakios_say("SLPI: 2 could not allocate AP GLINK TX FIFO\n");
		return false;
	}
	hakios_say("SLPI: 2 GLINK initialize AP descriptor marks at %#x\n", link.descriptor);
	smem_write(link.descriptor + GLINK_OUR_HEAD, 0);
	smem_write(link.descriptor + GLINK_THEIR_TAIL, 0);
	hakios_barrier();
	hakios_say("SLPI: 2 GLINK AP descriptor marks initialized\n");
	return true;
}

static void
glink_release(void)
{
	for (unsigned c = 0; c < sizeof(channels) / sizeof(channels[0]); c++) {
		struct slpi_channel *channel = &channels[c];
		for (unsigned i = 0; i < sizeof(channel->local) / sizeof(channel->local[0]); i++) {
			if (channel->local[i].data) {
				kfree_data(channel->local[i].data, channel->local[i].size);
			}
		}
	}
}

static bool
glink_put(const void *first, uint32_t first_size, const void *second, uint32_t second_size)
{
	uint32_t head = smem_read(link.descriptor + GLINK_OUR_HEAD);
	uint32_t tail = smem_read(link.descriptor + GLINK_OUR_TAIL);
	if (glink_queue_room(head, tail, link.tx_size) < ((first_size + second_size + 7) & ~7u)) {
		return false;
	}
	uint32_t used = glink_queue_put((volatile uint8_t *)smem.at + link.tx, link.tx_size,
	    head, first, first_size, second, second_size);
	hakios_barrier();
	smem_write(link.descriptor + GLINK_OUR_HEAD, glink_queue_after(head, used, link.tx_size));
	ring(SLPI_GLINK_BIT);
	return true;
}

static bool
glink_command(uint16_t id, uint16_t channel, uint32_t param, const void *body, uint32_t size)
{
	const struct glink_message message = { id, channel, param };
	if (!glink_put(&message, sizeof(message), body, size)) {
		hakios_say("SLPI: 2 GLINK TX FIFO full sending command %u\n", id);
		link.broken = true;
		return false;
	}
	return true;
}

static bool
glink_intent(struct slpi_channel *channel, uint32_t size)
{
	if (!size || size > SLPI_INTENT_MAX) {
		return false;
	}
	for (unsigned i = 0; i < sizeof(channel->local) / sizeof(channel->local[0]); i++) {
		if (channel->local[i].data) {
			continue;
		}
		uint8_t *data = kalloc_data(size, Z_WAITOK);
		if (!data) {
			return false;
		}
		uint32_t words[] = { size, i + 1 };
		if (!glink_command(GLINK_INTENT, channel->id, 1, words, sizeof(words))) {
			kfree_data(data, size);
			return false;
		}
		channel->local[i] = (__typeof__(channel->local[i])){ .data = data, .size = size };
		return true;
	}
	return false;
}

static bool
qrtr_send(uint32_t type, uint32_t from, uint32_t node, uint32_t port, const void *payload, uint32_t size)
{
	unsigned count = sizeof(tx_queue.frame) / sizeof(tx_queue.frame[0]);

	if (tx_queue.count == count || size > SEE_PACKET_MAX) {
		hakios_say("SLPI: 2 QRTR transmit queue full or packet too large\n");
		link.broken = true;
		return false;
	}
	unsigned slot = (tx_queue.head + tx_queue.count++) % count;
	struct qrtr_header header = { 1, type, QRTR_US, from, 0, size, node, port };
	uint32_t padded = (size + 3) & ~3u;
	uint8_t *packet = tx_queue.frame[slot].data;
	memcpy(packet, &header, sizeof(header));
	memcpy(packet + sizeof(header), payload, size);
	bzero(packet + sizeof(header) + size, padded - size);
	tx_queue.frame[slot].length = sizeof(header) + padded;
	return true;
}

static void
qrtr_receive(const uint8_t *data, uint32_t size)
{
	struct qrtr_header h;
	uint32_t offset;

	if (qrtr_frame(data, size, &h, &offset) != QRTR_FRAME_OK ||
	    (h.to_node != QRTR_US && h.to_node != UINT32_MAX && (h.version != 2 || h.to_node != UINT16_MAX))) {
		return;
	}
	if (h.confirm) {
		struct qrtr_control resume = { QRTR_RESUME_TX, { h.to_node, h.to_port } };
		qrtr_send(QRTR_RESUME_TX, h.to_port, h.from_node, h.from_port, &resume, sizeof(resume));
	}
	if (h.type == QRTR_DATA && h.to_port == SLPI_QRTR_PORT) {
		if (see_port && h.from_node == see_node && h.from_port == see_port) {
			see_receive(data + offset, h.size);
		}
		return;
	}
	struct qrtr_control ctl = { 0 };
	if (h.size < sizeof(ctl.command) || (h.to_port != QRTR_CONTROL && h.type != QRTR_HELLO && h.type != QRTR_BYE)) {
		return;
	}
	memcpy(&ctl, data + offset, h.size < sizeof(ctl) ? h.size : sizeof(ctl));
	switch (ctl.command) {
	case QRTR_HELLO:
		if (!qrtr_hello) {
			const struct qrtr_control hello = { .command = QRTR_HELLO };
			qrtr_node = h.from_node;
			qrtr_hello = true;
			qrtr_send(QRTR_HELLO, QRTR_CONTROL, qrtr_node, QRTR_CONTROL, &hello, sizeof(hello));
			hakios_say("SLPI: 2 QRTR HELLO from node %u\n", qrtr_node);
		}
		break;
	case QRTR_NEW_SERVER:
		if (h.size >= sizeof(ctl) && ctl.words[0] == SEE_SERVICE && ctl.words[3] &&
		    ctl.words[3] != QRTR_CONTROL && !see_port) {
			see_node = ctl.words[2];
			see_port = ctl.words[3];
			hakios_say("SLPI: 3 SEE service 400 version %u instance %u at %u:%u\n",
			    ctl.words[1] & 0xff, ctl.words[1] >> 8, see_node, see_port);
		}
		break;
	case QRTR_NEW_LOOKUP: {
		const struct qrtr_control end = { .command = QRTR_NEW_SERVER };
		qrtr_send(QRTR_NEW_SERVER, QRTR_CONTROL, h.from_node, h.from_port, &end, sizeof(end));
		break;
	}
	case QRTR_DEL_SERVER:
		if (h.size >= sizeof(ctl) && see_port && ctl.words[2] == see_node && ctl.words[3] == see_port) {
			see_departed = true;
		}
		break;
	case QRTR_BYE:
		if (qrtr_hello && h.from_node == qrtr_node) {
			link.broken = true;
			hakios_say("SLPI: 2 QRTR BYE from node %u\n", h.from_node);
		}
		break;
	default:
		break;
	}
}

static bool
glink_send(struct slpi_channel *channel, const void *packet, uint32_t length)
{
	if (!channel->open || channel->failed || link.broken) {
		return false;
	}
	unsigned chosen = 0;
	uint32_t best = UINT32_MAX;
	for (unsigned i = 0; i < sizeof(channel->remote) / sizeof(channel->remote[0]); i++) {
		if (channel->remote[i].size >= length && !channel->remote[i].busy &&
		    channel->remote[i].size < best) {
			chosen = i;
			best = channel->remote[i].size;
		}
	}
	if (best == UINT32_MAX) {
		if (!channel->requesting && glink_command(GLINK_INTENT_REQUEST, channel->id, length, NULL, 0)) {
			channel->requesting = true;
		}
		return false;
	}
	struct {
		struct glink_message message;
		uint32_t length, left;
	} header = { { GLINK_DATA, channel->id, channel->remote[chosen].id }, length, 0 };
	if (!glink_put(&header, sizeof(header), packet, length)) {
		return false;
	}
	channel->remote[chosen].busy = true;
	return true;
}

static bool
slpi_fastrpc_send(const void *packet, uint32_t length)
{
	return glink_send(&rpc_channel, packet, length);
}

static void
glink_flush(void)
{
	while (tx_queue.count) {
		unsigned slot = tx_queue.head;
		if (!glink_send(&qrtr_channel, tx_queue.frame[slot].data, tx_queue.frame[slot].length)) {
			break;
		}
		tx_queue.head = (slot + 1) % (sizeof(tx_queue.frame) / sizeof(tx_queue.frame[0]));
		tx_queue.count--;
	}
	if (rpc_channel.open && !rpc_channel.failed && !link.broken &&
	    !fastrpc_slpi_poll(slpi_fastrpc_send)) {
		rpc_channel.failed = true;
	}
}

static void
glink_peek(uint32_t tail, uint32_t offset, void *data, uint32_t size)
{
	glink_queue_peek(smem.at + link.rx, link.rx_size, tail, offset, data, size);
}

static void
glink_rx_data(struct slpi_channel *channel, struct glink_message message, uint32_t tail, uint32_t chunk, uint32_t left)
{
	unsigned slot = message.param2 - 1;
	if (slot >= sizeof(channel->local) / sizeof(channel->local[0]) || !channel->local[slot].data) {
		hakios_say("SLPI: 2 %s RX on unknown intent %u\n", channel->name, message.param2);
		channel->failed = true;
		link.broken |= channel == &qrtr_channel;
		return;
	}
	__typeof__(channel->local[0]) *intent = &channel->local[slot];
	if (chunk == 0 || chunk > intent->size - intent->used || left > intent->size - intent->used - chunk ||
	    (message.command == GLINK_DATA ? intent->used != 0 : intent->used == 0 || chunk + left != intent->left)) {
		hakios_say("SLPI: 2 invalid %s GLINK data fragment\n", channel->name);
		channel->failed = true;
		link.broken |= channel == &qrtr_channel;
		return;
	}
	glink_peek(tail, 16, intent->data + intent->used, chunk);
	intent->used += chunk;
	intent->left = left;
	if (!left) {
		if (channel == &qrtr_channel) {
			qrtr_receive(intent->data, intent->used);
		} else {
			fastrpc_slpi_receive(intent->data, intent->used);
		}
		intent->used = 0;
		bool reuse = (link.features & SLPI_INTENT_REUSE) != 0;
		glink_command(reuse ? GLINK_DONE_REUSE : GLINK_DONE, channel->id, message.param2, NULL, 0);
		if (!reuse) {
			uint32_t size = intent->size;
			kfree_data(intent->data, size);
			*intent = (__typeof__(*intent)){ 0 };
			if (!glink_intent(channel, size)) {
				channel->failed = true;
				link.broken |= channel == &qrtr_channel;
			}
		}
	}
}

static struct slpi_channel *
glink_channel(uint16_t id, bool local)
{
	for (unsigned i = 0; id && i < sizeof(channels) / sizeof(channels[0]); i++) {
		if (id == (local ? channels[i].id : channels[i].peer)) {
			return &channels[i];
		}
	}
	return NULL;
}

static void
glink_rx_command(struct glink_message m, uint32_t tail, const uint32_t words[2])
{
	struct slpi_channel *channel = glink_channel(m.param1, false);

	switch (m.command) {
	case GLINK_VERSION:
		if (m.param1 == GLINK_VERSION_1) {
			link.features &= m.param2;
		}
		glink_command(GLINK_VERSION_ACK, GLINK_VERSION_1, link.features, NULL, 0);
		break;
	case GLINK_VERSION_ACK:
		if (m.param1 != GLINK_VERSION_1) {
			hakios_say("SLPI: 2 GLINK unsupported version %u\n", m.param1);
			link.broken = true;
		} else if (m.param2 == link.features) {
			link.agreed = true;
		} else {
			link.features &= m.param2;
			glink_command(GLINK_VERSION, GLINK_VERSION_1, link.features, NULL, 0);
		}
		break;
	case GLINK_OPEN: {
		char name[32];
		if (!m.param1 || !m.param2 || m.param2 > sizeof(name)) {
			break;
		}
		glink_peek(tail, sizeof(m), name, m.param2);
		for (unsigned i = 0; i < sizeof(channels) / sizeof(channels[0]); i++) {
			struct slpi_channel *candidate = &channels[i];
			if ((!channel || channel == candidate) && (!candidate->peer || candidate->peer == m.param1) &&
			    m.param2 == strlen(candidate->name) + 1 && !memcmp(name, candidate->name, m.param2)) {
				candidate->peer = m.param1;
				glink_command(GLINK_OPEN_ACK, m.param1, 0, NULL, 0);
				break;
			}
		}
		break;
	}
	case GLINK_OPEN_ACK:
		channel = glink_channel(m.param1, true);
		if (channel) {
			channel->acknowledged = true;
		}
		break;
	case GLINK_INTENT:
		if (channel != NULL) {
			for (uint32_t i = 0; i < m.param2; i++) {
				uint32_t raw[2];
				glink_peek(tail, 8 + 8 * i, raw, sizeof(raw));
				if (!raw[0] || !raw[1]) {
					continue;
				}
				unsigned capacity = sizeof(channel->remote) / sizeof(channel->remote[0]);
				unsigned free = capacity, j;
				for (j = 0; j < capacity; j++) {
					if (channel->remote[j].size && channel->remote[j].id == raw[1]) {
						break;
					}
					if (!channel->remote[j].size && free == capacity) {
						free = j;
					}
				}
				if (j == capacity && free < capacity) {
					channel->remote[free] =
					    (__typeof__(channel->remote[free])){ .id = raw[1], .size = raw[0] };
				}
			}
		}
		break;
	case GLINK_DONE:
	case GLINK_DONE_REUSE:
		if (channel != NULL) {
			for (unsigned i = 0; i < sizeof(channel->remote) / sizeof(channel->remote[0]); i++) {
				if (channel->remote[i].size && channel->remote[i].id == m.param2) {
					channel->remote[i].busy = false;
					if (m.command == GLINK_DONE) {
						channel->remote[i].size = 0;
					}
					break;
				}
			}
		}
		break;
	case GLINK_INTENT_REQUEST:
		if (channel != NULL) {
			bool granted = !channel->failed && glink_intent(channel, m.param2);
			glink_command(GLINK_INTENT_REQUEST_ACK, channel->id, granted, NULL, 0);
		}
		break;
	case GLINK_INTENT_REQUEST_ACK:
		if (channel && channel->requesting) {
			channel->requesting = false;
			if (!m.param2) {
				hakios_say("SLPI: 2 peer declined a %s TX intent\n", channel->name);
				channel->failed = true;
				link.broken |= channel == &qrtr_channel;
			}
		}
		break;
	case GLINK_DATA:
	case GLINK_DATA_MORE:
		if (channel && !channel->failed) {
			glink_rx_data(channel, m, tail, words[0], words[1]);
		}
		break;
	case GLINK_CLOSE:
		glink_command(GLINK_CLOSE_ACK, m.param1, 0, NULL, 0);
		if (channel != NULL) {
			channel->failed = true;
			glink_command(GLINK_CLOSE, channel->id, 0, NULL, 0);
			link.broken |= channel == &qrtr_channel;
			hakios_say("SLPI: 2 peer closed %s\n", channel->name);
		}
		break;
	case GLINK_CLOSE_ACK:
	case GLINK_SIGNALS:
	case GLINK_READ_NOTIFY:
		break;
	default:
		link.broken = true;
		hakios_say("SLPI: 2 unsupported GLINK command %u\n", m.command);
		break;
	}
}

static void
glink_pump(void)
{
	for (unsigned budget = 0; budget < 128 && !link.broken; budget++) {
		uint32_t head = smem_read(link.descriptor + GLINK_THEIR_HEAD);
		uint32_t tail = smem_read(link.descriptor + GLINK_THEIR_TAIL);
		if (head >= link.rx_size || tail >= link.rx_size || ((head | tail) & 7)) {
			hakios_say("SLPI: 2 invalid GLINK RX FIFO marks\n");
			link.broken = true;
			break;
		}
		hakios_barrier();
		uint32_t waiting = glink_queue_unread(head, tail, link.rx_size);
		struct glink_message m;
		uint32_t words[2] = { 0 };

		if (waiting < sizeof(m)) {
			break;
		}
		glink_peek(tail, 0, &m, sizeof(m));
		if (m.command == GLINK_OPEN) {
			m.param2 &= 0xffff; /* length occupies the low half, priority the high half */
		}
		if (m.command == GLINK_DATA || m.command == GLINK_DATA_MORE) {
			if (waiting < 16) {
				break;
			}
			glink_peek(tail, 8, words, sizeof(words));
		}
		uint64_t length = glink_message_length(&m, words[0]);
		if (length > link.rx_size - 8) {
			hakios_say("SLPI: 2 invalid GLINK command length\n");
			link.broken = true;
			break;
		}
		if (waiting < length) {
			break;
		}
		glink_rx_command(m, tail, words);
		hakios_barrier();
		smem_write(link.descriptor + GLINK_THEIR_TAIL, glink_queue_after(tail, (uint32_t)length, link.rx_size));
		if (m.command == GLINK_READ_NOTIFY) {
			ring(SLPI_GLINK_BIT);
		}
		for (unsigned i = 0; link.agreed && i < sizeof(channels) / sizeof(channels[0]); i++) {
			struct slpi_channel *channel = &channels[i];
			if (!channel->asked) {
				uint32_t bytes = (uint32_t)strlen(channel->name) + 1;
				channel->asked = glink_command(GLINK_OPEN, channel->id, bytes, channel->name, bytes);
			}
			if (!channel->acknowledged || !channel->peer || channel->open) {
				continue;
			}
			channel->open = true;
			hakios_say("SLPI: 2 GLINK VERSION 1 features=%#x %s open (%u:%u)\n",
			    link.features, channel->name, channel->id, channel->peer);
			const uint32_t qrtr_sizes[] = { 0x800, 0x800, 0x800, 0x800, 0x800,
			    0x2000, 0x2000, 0x2000, SLPI_INTENT_MAX, SLPI_INTENT_MAX };
			const uint32_t rpc_sizes[] = { 100, 100, 100, 100 };
			const uint32_t *sizes = channel == &qrtr_channel ? qrtr_sizes : rpc_sizes;
			unsigned count = channel == &qrtr_channel ? sizeof(qrtr_sizes) / sizeof(qrtr_sizes[0]) :
			    sizeof(rpc_sizes) / sizeof(rpc_sizes[0]);
			for (unsigned j = 0; j < count; j++) {
				if (!glink_intent(channel, sizes[j])) {
					hakios_say("SLPI: 2 could not advertise %s intents\n", channel->name);
					channel->failed = true;
					link.broken |= channel == &qrtr_channel;
					break;
				}
			}
		}
	}
	glink_flush();
}

static bool
slpi_poll(void)
{
	uint32_t state = smp_state();
	if (state & SLPI_FATAL) {
		hakios_say("SLPI: SMP2P fatal state=%#x\n", state);
		crash_reason();
		return false;
	}
	glink_pump();
	if (rpc_channel.failed) {
		hakios_say("fastrpc: SLPI FastRPC stopped\n");
		link.broken = true;
	}
	if (see_departed) {
		hakios_say("SLPI: 3 SEE service withdrawn\n");
	}
	return !link.broken && !see_departed;
}

static bool
link_start(void)
{
	hakios_say("SLPI: 2 start GLINK and QRTR\n");
	if (!glink_command(GLINK_VERSION, GLINK_VERSION_1, link.features, NULL, 0)) {
		return false;
	}
	hakios_say("SLPI: 2 GLINK VERSION published, wait for peer FIFO %u\n", SLPI_GLINK_RX);
	uint64_t until = now_us() + 5000000;
	while (now_us() < until) {
		link.rx = edge_item(SLPI_GLINK_RX, &link.rx_size);
		if (link.rx && glink_queues_usable(link.tx_size, link.rx_size)) {
			break;
		}
		sleep_ms(2);
	}
	if (!link.rx || !glink_queues_usable(link.tx_size, link.rx_size)) {
		hakios_say("SLPI: 2 no usable peer GLINK FIFO 480 after VERSION\n");
		return false;
	}
	hakios_say("SLPI: 2 GLINK peer FIFO at %#x size %#x, poll for QRTR HELLO\n", link.rx, link.rx_size);
	until = now_us() + 5000000;
	while (now_us() < until && slpi_poll()) {
		if (qrtr_hello) {
			return true;
		}
		sleep_ms(2);
	}
	hakios_say("SLPI: 2 link failed: version=%u IPCRTR=%u QRTR HELLO=%u\n",
	    link.agreed, qrtr_channel.open, qrtr_hello);
	return false;
}
