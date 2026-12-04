/* Passive reading of the firmware-owned PM8150B PD PHY. */
#ifndef HAKIOS_PD_PM8150B_H
#define HAKIOS_PD_PM8150B_H

#include <stdbool.h>
#include <stdint.h>

#define PDPHY_ENABLE         0x46
#define PDPHY_RX_SIZE        0x48
#define PDPHY_RX_STATUS      0x4a
#define PDPHY_RX_ACK         0x4b
#define PDPHY_FRAME_FILTER   0x4c
#define PDPHY_RX_BUFFER      0x80

#define PD_MAX_OBJECTS       7
#define PD_MAX_FRAME         (2 + 4 * PD_MAX_OBJECTS)

#define PD_CTRL_GOODCRC      0x01u
#define PD_CTRL_ACCEPT       0x03u
#define PD_CTRL_PS_RDY       0x06u
#define PD_DATA_SOURCE_CAPS  0x01u
#define PD_DATA_REQUEST      0x02u

#define PD_REV_2_0           1u
#define PD_REV_3_0           2u

#define PD_SINK_MAX_MV       9000u
#define PD_SINK_MAX_MA       3000u
#define PD_RDO_NO_SUSPEND    (1u << 24)

struct pd_fixed_pdo {
	uint8_t object_pos;
	unsigned voltage_mv;
	unsigned current_ma;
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

static inline void
pd_build_goodcrc(struct pd_frame *frame, uint8_t msg_id, uint8_t spec_rev)
{
	uint16_t header = (uint16_t)(((msg_id & 7u) << 9) | ((spec_rev & 3u) << 6) |
	    PD_CTRL_GOODCRC);
	frame->bytes[0] = (uint8_t)header;
	frame->bytes[1] = (uint8_t)(header >> 8);
	frame->length = 2;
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
