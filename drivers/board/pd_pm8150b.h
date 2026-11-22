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

static inline bool
pd_source_caps(uint16_t header)
{
	/* Unextended Source_Capabilities data message from a power source. */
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
