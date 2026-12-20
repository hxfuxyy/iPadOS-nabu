#ifndef HAKIOS_PD_PM8150B_H
#define HAKIOS_PD_PM8150B_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PDPHY_INT_RT_STS     0x10
#define PDPHY_INT_SET_TYPE   0x11
#define PDPHY_INT_POL_HIGH   0x12
#define PDPHY_INT_POL_LOW    0x13
#define PDPHY_INT_LATCHED_CLR 0x14
#define PDPHY_INT_EN_SET     0x15
#define PDPHY_INT_EN_CLR     0x16
#define PDPHY_INT_LATCHED_STS 0x18
#define PDPHY_INT_SIG_RX     (1u << 1)
#define PDPHY_INT_MSG_TX     (1u << 2)
#define PDPHY_INT_MSG_RX     (1u << 3)
#define PDPHY_INT_MSG_TX_FAIL (1u << 4)
#define PDPHY_INT_MSG_TX_DISCARD (1u << 5)

#define PDPHY_POLL_IRQS      (PDPHY_INT_SIG_RX | PDPHY_INT_MSG_TX | PDPHY_INT_MSG_RX | \
    PDPHY_INT_MSG_TX_FAIL | PDPHY_INT_MSG_TX_DISCARD)

#define PDPHY_MSG_CONFIG     0x40
#define PDPHY_SPEC_REV_MASK  0x03u
#define PDPHY_ROLE_MASK      0x0cu
#define PDPHY_TX_SIZE        0x42
#define PDPHY_TX_CONTROL     0x44
#define PDPHY_ENABLE         0x46
#define PDPHY_RX_SIZE        0x48
#define PDPHY_RX_STATUS      0x4a
#define PDPHY_RX_ACK         0x4b
#define PDPHY_FRAME_FILTER   0x4c
#define PDPHY_BIST_MODE      0x4e
#define PDPHY_CONTROL_ENABLE 0x01u
#define PDPHY_BIST_ENABLE    0x80u
#define PDPHY_FILTER_SOP_RESET 0x21u
#define PDPHY_TX_BUFFER      0x60
#define PDPHY_RX_BUFFER      0x80

#define PDPHY_TX_CTRL_SEND    (1u << 0)
#define PDPHY_TX_CTRL_RETRY_3 (3u << 5)
#define PDPHY_TX_CTRL_RETRY_2 (2u << 5)
#define PDPHY_TX_IRQS (PDPHY_INT_MSG_TX | PDPHY_INT_MSG_TX_FAIL | PDPHY_INT_MSG_TX_DISCARD)

#define PD_MAX_OBJECTS       7
#define PD_MAX_FRAME         (2 + 4 * PD_MAX_OBJECTS)

#define PD_CTRL_GOODCRC      0x01u
#define PD_CTRL_ACCEPT       0x03u
#define PD_CTRL_REJECT       0x04u
#define PD_CTRL_PS_RDY       0x06u
#define PD_CTRL_GET_SRC_CAP  0x07u
#define PD_CTRL_WAIT         0x0cu
#define PD_DATA_SOURCE_CAPS  0x01u
#define PD_DATA_REQUEST      0x02u

#define PD_REV_2_0           1u
#define PD_REV_3_0           2u

#define PD_SINK_MAX_MV       9000u
#define PD_SINK_MAX_MA       3000u
#define PD_PPS_HARD_MIN_MV   3300u
#define PD_PPS_HARD_MAX_MV   9800u
#define PD_PPS_HARD_MAX_MA   3000u
#define PD_RDO_NO_SUSPEND    (1u << 24)

struct pd_fixed_pdo {
	uint8_t object_pos;
	unsigned voltage_mv;
	unsigned current_ma;
};

struct pd_pps_apdo {
	uint8_t object_pos;
	unsigned min_mv;
	unsigned max_mv;
	unsigned max_ma;
	bool power_limited;
};

struct pd_frame {
	uint8_t length;
	uint8_t bytes[PD_MAX_FRAME];
};

enum pd_capture {
	PD_NO_FRAME,
	PD_FRAME,
	PD_READ_ERROR,
};

typedef bool (*pd_read_fn)(void *context, uint8_t reg, uint8_t *bytes, uint32_t count);
typedef bool (*pd_write_fn)(void *context, uint8_t reg, uint8_t value);
typedef bool (*pd_write_bytes_fn)(void *context, uint8_t reg, const uint8_t *bytes, uint32_t count);
typedef void (*pd_delay_fn)(void *context, unsigned us);

static inline uint16_t
pd_header(const struct pd_frame *frame)
{
	return frame->bytes[0] | ((uint16_t)frame->bytes[1] << 8);
}

static inline unsigned
pd_object_count(uint16_t header)
{
	return (header >> 12) & 7u;
}

static inline uint8_t
pd_msg_id(uint16_t header)
{
	return (uint8_t)((header >> 9) & 7u);
}

static inline uint8_t
pd_spec_rev(uint16_t header)
{
	return (uint8_t)((header >> 6) & 3u);
}

static inline bool
pd_is_ctrl_msg(uint16_t header, uint8_t msg_type)
{
	return (header & 0x8000u) == 0 && pd_object_count(header) == 0 &&
	    (header & 0x1fu) == (msg_type & 0x1fu);
}

enum pd_request_reply {
	PD_REPLY_OTHER,
	PD_REPLY_ACCEPT,
	PD_REPLY_READY,
	PD_REPLY_FAILED,
};

static inline enum pd_request_reply
pd_request_reply(uint16_t header, uint8_t rev, bool sent, bool accepted)
{
	if (!(header & 0x100u) || pd_spec_rev(header) != rev) {
		return PD_REPLY_FAILED;
	}
	if (pd_is_ctrl_msg(header, PD_CTRL_ACCEPT)) {
		return sent ? PD_REPLY_ACCEPT : PD_REPLY_FAILED;
	}
	if (pd_is_ctrl_msg(header, PD_CTRL_PS_RDY)) {
		return sent && accepted ? PD_REPLY_READY : PD_REPLY_FAILED;
	}
	if (pd_is_ctrl_msg(header, PD_CTRL_REJECT) || pd_is_ctrl_msg(header, PD_CTRL_WAIT)) {
		return PD_REPLY_FAILED;
	}
	return PD_REPLY_OTHER;
}

static inline bool
pd_source_caps(uint16_t header)
{
	return (header & 0x811fu) == 0x0101u && pd_object_count(header) != 0;
}

static inline bool
pd_fixed_supply(const struct pd_frame *frame, unsigned index, unsigned *mv, unsigned *ma)
{
	uint16_t header = pd_header(frame);
	unsigned count = pd_object_count(header);
	if (!pd_source_caps(header) || frame->length != 2 + 4 * count || index >= count) {
		return false;
	}
	const uint8_t *p = frame->bytes + 2 + index * 4;
	uint32_t pdo = p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	if (pdo >> 30) {
		return false;
	}
	*mv = ((pdo >> 10) & 0x3ffu) * 50;
	*ma = (pdo & 0x3ffu) * 10;
	return *mv != 0 && *ma != 0;
}

static inline unsigned
pd_parse_source_caps(const struct pd_frame *frame, struct pd_fixed_pdo *out, unsigned max_out)
{
	uint16_t header = pd_header(frame);
	unsigned count = pd_object_count(header);
	if (!pd_source_caps(header) || frame->length != 2 + 4 * count) {
		return 0;
	}
	unsigned found = 0;
	for (unsigned i = 0; i < count && found < max_out; i++) {
		unsigned mv, ma;
		if (pd_fixed_supply(frame, i, &mv, &ma)) {
			out[found].object_pos = (uint8_t)(i + 1u);
			out[found].voltage_mv = mv;
			out[found].current_ma = ma;
			found++;
		}
	}
	return found;
}

static inline bool
pd_select_best_fixed_pdo(const struct pd_fixed_pdo *pdos, unsigned count,
    unsigned max_mv, unsigned max_ma, struct pd_fixed_pdo *best)
{
	bool have = false;
	uint64_t best_uw = 0;

	for (unsigned i = 0; i < count; i++) {
		if (pdos[i].object_pos == 0 || pdos[i].object_pos > PD_MAX_OBJECTS ||
		    pdos[i].voltage_mv == 0 || pdos[i].current_ma == 0 ||
		    pdos[i].voltage_mv > max_mv) {
			continue;
		}
		unsigned ma = pdos[i].current_ma > max_ma ? max_ma : pdos[i].current_ma;
		uint64_t uw = (uint64_t)pdos[i].voltage_mv * ma;
		if (!have || uw > best_uw ||
		    (uw == best_uw && pdos[i].voltage_mv > best->voltage_mv)) {
			*best = pdos[i];
			best->current_ma = ma;
			best_uw = uw;
			have = true;
		}
	}
	return have;
}

static inline bool
pd_build_request(struct pd_frame *frame, uint8_t msg_id, uint8_t spec_rev,
    uint8_t object_pos, unsigned operating_ma, unsigned max_ma)
{
	if (object_pos == 0 || object_pos > PD_MAX_OBJECTS ||
	    operating_ma == 0 || max_ma < operating_ma) {
		frame->length = 0;
		return false;
	}
	unsigned op_units = operating_ma / 10u;
	unsigned max_units = max_ma / 10u;
	if (op_units == 0 || op_units > 0x3ffu || max_units > 0x3ffu) {
		frame->length = 0;
		return false;
	}
	uint16_t header = (uint16_t)((1u << 12) | ((msg_id & 7u) << 9) |
	    ((spec_rev & 3u) << 6) | PD_DATA_REQUEST);
	uint32_t rdo = ((uint32_t)(object_pos & 7u) << 28) | PD_RDO_NO_SUSPEND |
	    ((op_units & 0x3ffu) << 10) | (max_units & 0x3ffu);

	frame->bytes[0] = (uint8_t)header;
	frame->bytes[1] = (uint8_t)(header >> 8);
	frame->bytes[2] = (uint8_t)rdo;
	frame->bytes[3] = (uint8_t)(rdo >> 8);
	frame->bytes[4] = (uint8_t)(rdo >> 16);
	frame->bytes[5] = (uint8_t)(rdo >> 24);
	frame->length = 6;
	return true;
}

static inline bool
pd_pps_apdo(const struct pd_frame *frame, unsigned index, struct pd_pps_apdo *out)
{
	uint16_t header = pd_header(frame);
	unsigned count = pd_object_count(header);
	if (!pd_source_caps(header) || frame->length != 2 + 4 * count || index >= count || out == NULL) {
		return false;
	}
	const uint8_t *p = frame->bytes + 2 + index * 4;
	uint32_t pdo = p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
	if (pd_spec_rev(header) != PD_REV_3_0 || (pdo >> 30) != 3u || ((pdo >> 28) & 3u) != 0u) {
		return false;
	}
	unsigned max_mv = ((pdo >> 17) & 0xffu) * 100u;
	unsigned min_mv = ((pdo >> 8) & 0xffu) * 100u;
	unsigned max_ma = (pdo & 0x7fu) * 50u;
	if (min_mv == 0 || max_mv < min_mv || max_ma == 0) {
		return false;
	}
	out->object_pos = (uint8_t)(index + 1u);
	out->min_mv = min_mv;
	out->max_mv = max_mv;
	out->max_ma = max_ma;
	out->power_limited = ((pdo >> 27) & 1u) != 0;
	return true;
}

static inline unsigned
pd_parse_pps_apdos(const struct pd_frame *frame, struct pd_pps_apdo *out, unsigned max_out)
{
	uint16_t header = pd_header(frame);
	unsigned count = pd_object_count(header);
	if (!pd_source_caps(header) || frame->length != 2 + 4 * count || out == NULL) {
		return 0;
	}
	unsigned found = 0;
	for (unsigned i = 0; i < count && found < max_out; i++) {
		if (pd_pps_apdo(frame, i, &out[found])) {
			found++;
		}
	}
	return found;
}

static inline bool
pd_select_best_pps_apdo(const struct pd_pps_apdo *apdos, unsigned count,
    unsigned want_mv, unsigned max_ma, struct pd_pps_apdo *best)
{
	bool have = false;
	unsigned best_ma = 0;

	if (apdos == NULL || best == NULL || want_mv < PD_PPS_HARD_MIN_MV ||
	    want_mv > PD_PPS_HARD_MAX_MV || max_ma == 0) {
		return false;
	}
	for (unsigned i = 0; i < count; i++) {
		if (apdos[i].object_pos == 0 || apdos[i].object_pos > PD_MAX_OBJECTS ||
		    apdos[i].min_mv > want_mv || apdos[i].max_mv < want_mv ||
		    apdos[i].max_ma == 0) {
			continue;
		}
		unsigned ma = apdos[i].max_ma > max_ma ? max_ma : apdos[i].max_ma;
		if (!have || ma > best_ma) {
			*best = apdos[i];
			best->max_ma = ma;
			best_ma = ma;
			have = true;
		}
	}
	return have;
}

static inline bool
pd_build_pps_request(struct pd_frame *frame, uint8_t msg_id, uint8_t object_pos,
    unsigned target_mv, unsigned target_ma)
{
	if (frame == NULL || object_pos == 0 || object_pos > PD_MAX_OBJECTS ||
	    target_mv < PD_PPS_HARD_MIN_MV || target_mv > PD_PPS_HARD_MAX_MV ||
	    target_ma < 500u || target_ma > PD_PPS_HARD_MAX_MA) {
		if (frame != NULL) {
			frame->length = 0;
		}
		return false;
	}
	unsigned v_units = target_mv / 20u;
	unsigned i_units = target_ma / 50u;
	if (v_units == 0 || v_units > 0x7ffu || i_units == 0 || i_units > 0x7fu) {
		frame->length = 0;
		return false;
	}
	uint16_t header = (uint16_t)((1u << 12) | ((msg_id & 7u) << 9) |
	    (PD_REV_3_0 << 6) | PD_DATA_REQUEST);
	uint32_t rdo = ((uint32_t)(object_pos & 7u) << 28) | PD_RDO_NO_SUSPEND |
	    ((v_units & 0x7ffu) << 9) | (i_units & 0x7fu);

	frame->bytes[0] = (uint8_t)header;
	frame->bytes[1] = (uint8_t)(header >> 8);
	frame->bytes[2] = (uint8_t)rdo;
	frame->bytes[3] = (uint8_t)(rdo >> 8);
	frame->bytes[4] = (uint8_t)(rdo >> 16);
	frame->bytes[5] = (uint8_t)(rdo >> 24);
	frame->length = 6;
	return true;
}

static inline void
pd_build_ctrl_msg(struct pd_frame *frame, uint8_t msg_id, uint8_t spec_rev, uint8_t msg_type)
{
	uint16_t header = (uint16_t)(((msg_id & 7u) << 9) | ((spec_rev & 3u) << 6) |
	    (msg_type & 0x1fu));
	frame->bytes[0] = (uint8_t)header;
	frame->bytes[1] = (uint8_t)(header >> 8);
	frame->length = 2;
}

static inline void
pd_build_goodcrc(struct pd_frame *frame, uint8_t msg_id, uint8_t spec_rev)
{
	pd_build_ctrl_msg(frame, msg_id, spec_rev, PD_CTRL_GOODCRC);
}

#define PD_CAPS_MAX_ATTEMPTS 3u
#define PDPHY_SUPPLY_MV      3072u
#define PDPHY_SUPPLY_LPM     4u

static inline bool
pd_caps_pending(bool capable, bool have_caps, unsigned attempts)
{
	return capable && !have_caps && attempts < PD_CAPS_MAX_ATTEMPTS;
}

static inline bool
pd_phy_configure_sink(pd_read_fn read, pd_write_fn write, void *context, uint8_t rev)
{
	uint8_t config;
	if ((rev != PD_REV_2_0 && rev != PD_REV_3_0) ||
	    !read(context, PDPHY_MSG_CONFIG, &config, 1)) {
		return false;
	}
	uint8_t value = (config & ~(PDPHY_ROLE_MASK | PDPHY_SPEC_REV_MASK)) | rev;
	return config == value ||
	    (write(context, PDPHY_MSG_CONFIG, value) &&
	    read(context, PDPHY_MSG_CONFIG, &config, 1) && config == value);
}

static inline bool
pd_phy_supply_ready(unsigned mv, uint8_t status, uint8_t enable)
{
	return mv == PDPHY_SUPPLY_MV && (status & enable & 0x80u) != 0;
}

static inline void
pd_phy_disable(pd_write_fn write, void *context)
{
	(void)write(context, PDPHY_INT_EN_CLR, PDPHY_POLL_IRQS);
	(void)write(context, PDPHY_TX_CONTROL, 0);
	(void)write(context, PDPHY_FRAME_FILTER, 0);
	(void)write(context, PDPHY_ENABLE, 0);
}

static inline bool
pd_phy_poll_irqs(pd_read_fn read, pd_write_fn write, void *context)
{
	uint8_t irq[3], enabled;
	return read(context, PDPHY_INT_SET_TYPE, irq, sizeof(irq)) &&
	    write(context, PDPHY_INT_SET_TYPE, irq[0] | PDPHY_POLL_IRQS) &&
	    write(context, PDPHY_INT_POL_HIGH, irq[1] | PDPHY_POLL_IRQS) &&
	    write(context, PDPHY_INT_POL_LOW, irq[2] & ~PDPHY_POLL_IRQS) &&
	    write(context, PDPHY_INT_EN_SET, PDPHY_POLL_IRQS) &&
	    read(context, PDPHY_INT_EN_SET, &enabled, 1) &&
	    (enabled & PDPHY_POLL_IRQS) == PDPHY_POLL_IRQS;
}

static inline bool
pd_phy_enable_rx(pd_read_fn read, pd_write_fn write, pd_delay_fn delay, void *context)
{
	uint8_t enabled, filter, bist;
	if (!read || !write || !delay) {
		return false;
	}
	if (!write(context, PDPHY_INT_EN_CLR, PDPHY_POLL_IRQS) ||
	    !write(context, PDPHY_TX_CONTROL, 0) ||
	    !write(context, PDPHY_FRAME_FILTER, 0) ||
	    !write(context, PDPHY_BIST_MODE, 0) ||
	    !write(context, PDPHY_ENABLE, 0) ||
	    !read(context, PDPHY_ENABLE, &enabled, 1) || (enabled & PDPHY_CONTROL_ENABLE)) {
		goto failed;
	}
	delay(context, 500u);
	if (!pd_phy_configure_sink(read, write, context, PD_REV_2_0) ||
	    !write(context, PDPHY_ENABLE, PDPHY_CONTROL_ENABLE) ||
	    !read(context, PDPHY_ENABLE, &enabled, 1) || !(enabled & PDPHY_CONTROL_ENABLE) ||
	    !write(context, PDPHY_RX_ACK, 1) ||
	    !write(context, PDPHY_INT_LATCHED_CLR, PDPHY_POLL_IRQS) ||
	    !pd_phy_poll_irqs(read, write, context) ||
	    !write(context, PDPHY_FRAME_FILTER, PDPHY_FILTER_SOP_RESET) ||
	    !read(context, PDPHY_FRAME_FILTER, &filter, 1) || filter != PDPHY_FILTER_SOP_RESET ||
	    !read(context, PDPHY_BIST_MODE, &bist, 1) || (bist & PDPHY_BIST_ENABLE) ||
	    !write(context, PDPHY_RX_ACK, 0)) {
		goto failed;
	}
	return true;
failed:
	pd_phy_disable(write, context);
	return false;
}

static inline bool
pd_phy_tx_idle(pd_read_fn read, pd_write_fn write, void *context)
{
	uint8_t control;
	return write(context, PDPHY_TX_CONTROL, 0) &&
	    read(context, PDPHY_TX_CONTROL, &control, 1) && control == 0;
}

static inline bool
pd_phy_send_frame(pd_read_fn read, pd_write_fn write, pd_write_bytes_fn write_bytes,
    pd_delay_fn delay, void *context, const struct pd_frame *frame)
{
	uint8_t token, status, size;
	if (!frame || frame->length < 2 || frame->length > PD_MAX_FRAME ||
	    frame->length != 2u + 4u * pd_object_count(pd_header(frame))) {
		return false;
	}
	if (!read(context, PDPHY_RX_ACK, &token, 1) || token ||
	    !pd_phy_tx_idle(read, write, context) ||
	    !write(context, PDPHY_INT_LATCHED_CLR, PDPHY_TX_IRQS) ||
	    !write_bytes(context, PDPHY_TX_BUFFER, frame->bytes, 2)) {
		return false;
	}
	for (unsigned at = 2; at < frame->length; at += 8u) {
		unsigned remaining = frame->length - at;
		if (!write_bytes(context, (uint8_t)(PDPHY_TX_BUFFER + at), frame->bytes + at,
		    remaining > 8u ? 8u : remaining)) {
			return false;
		}
	}
	if (!write(context, PDPHY_TX_SIZE, (uint8_t)(frame->length - 1u)) ||
	    !read(context, PDPHY_TX_SIZE, &size, 1) || size != frame->length - 1u ||
	    !pd_phy_tx_idle(read, write, context)) {
		return false;
	}
	delay(context, 3u);
	uint8_t retry = pd_spec_rev(pd_header(frame)) == PD_REV_3_0 ? PDPHY_TX_CTRL_RETRY_2 : PDPHY_TX_CTRL_RETRY_3;
	return read(context, PDPHY_RX_ACK, &token, 1) && !token &&
	    read(context, PDPHY_INT_LATCHED_STS, &status, 1) && !(status & PDPHY_INT_SIG_RX) &&
	    write(context, PDPHY_TX_CONTROL, PDPHY_TX_CTRL_SEND | retry);
}

static inline bool
pd_phy_tx_status(pd_read_fn read, void *context, uint8_t *latched_out)
{
	if (read == NULL || latched_out == NULL) {
		return false;
	}
	return read(context, PDPHY_INT_LATCHED_STS, latched_out, 1);
}

static inline bool
pd_phy_contract_quiet(pd_read_fn read, void *context)
{
	uint8_t token, status, enabled;
	return read && read(context, PDPHY_ENABLE, &enabled, 1) && (enabled & 1u) &&
	    read(context, PDPHY_RX_ACK, &token, 1) && token == 0 &&
	    pd_phy_tx_status(read, context, &status) &&
	    !(status & (PDPHY_INT_SIG_RX | PDPHY_INT_MSG_TX_FAIL | PDPHY_INT_MSG_TX_DISCARD));
}

static inline enum pd_capture
pd_phy_rx_pop(pd_read_fn read, pd_write_fn write, void *context, struct pd_frame *frame)
{
	uint8_t meta[5], enabled;

	frame->length = 0;
	if (!read || !write || !read(context, PDPHY_ENABLE, &enabled, 1) ||
	    !read(context, PDPHY_RX_SIZE, meta, sizeof(meta))) {
		return PD_READ_ERROR;
	}
	if (!(enabled & 1u) || !(meta[3] & 1u)) {
		return PD_NO_FRAME;
	}
	if (!(meta[4] & 1u) || (meta[2] & 7u) || meta[0] < 1 || meta[0] >= PD_MAX_FRAME) {
		return write(context, PDPHY_INT_LATCHED_CLR, PDPHY_INT_MSG_RX) &&
		    write(context, PDPHY_RX_ACK, 0) ? PD_NO_FRAME : PD_READ_ERROR;
	}
	unsigned length = meta[0] + 1u;
	for (unsigned at = 0; at < length; at += 8u) {
		unsigned chunk = length - at;
		if (chunk > 8u) {
			chunk = 8u;
		}
		if (!read(context, (uint8_t)(PDPHY_RX_BUFFER + at), frame->bytes + at, chunk)) {
			return PD_READ_ERROR;
		}
	}
	if (!write(context, PDPHY_INT_LATCHED_CLR, PDPHY_INT_MSG_RX) ||
	    !write(context, PDPHY_RX_ACK, 0)) {
		return PD_READ_ERROR;
	}
	if (length != 2u + 4u * pd_object_count(pd_header(frame))) {
		return PD_NO_FRAME;
	}
	frame->length = (uint8_t)length;
	return PD_FRAME;
}

/*
 * The RX token can change under us when firmware handles a packet. Check the
 * metadata twice and compare two copies of the payload. There is no sequence
 * counter here, so this is a best-effort observation of a pending packet.
 */
static inline enum pd_capture
pd_peek(pd_read_fn read, void *context, struct pd_frame *frame)
{
	/* Size, reserved byte, frame type, RX token, SOP filter. */
	uint8_t first[5], last[5], enabled;
	uint8_t copy[8];

	frame->length = 0;
	if (!read(context, PDPHY_ENABLE, &enabled, 1) ||
	    !read(context, PDPHY_RX_SIZE, first, sizeof(first))) {
		return PD_READ_ERROR;
	}
	if (!(enabled & 1u) || !(first[4] & 1u) || !(first[3] & 1u) || (first[2] & 7u) ||
	    first[0] < 1 || first[0] >= PD_MAX_FRAME) {
		return PD_NO_FRAME;
	}
	unsigned length = first[0] + 1u;
	for (unsigned pass = 0; pass < 2; pass++) {
		for (unsigned at = 0; at < length; at += sizeof(copy)) {
			unsigned chunk = length - at;
			if (chunk > sizeof(copy)) {
				chunk = sizeof(copy);
			}
			if (!read(context, PDPHY_RX_BUFFER + at, copy, chunk)) {
				return PD_READ_ERROR;
			}
			for (unsigned i = 0; i < chunk; i++) {
				if (pass == 0) {
					frame->bytes[at + i] = copy[i];
				} else if (frame->bytes[at + i] != copy[i]) {
					return PD_NO_FRAME;
				}
			}
		}
	}
	if (!read(context, PDPHY_RX_SIZE, last, sizeof(last))) {
		return PD_READ_ERROR;
	}
	if (first[0] != last[0] || (last[2] & 7u) || !(last[3] & 1u) || !(last[4] & 1u) ||
	    length != 2 + 4 * pd_object_count(pd_header(frame))) {
		return PD_NO_FRAME;
	}
	frame->length = (uint8_t)length;
	return PD_FRAME;
}

#endif
