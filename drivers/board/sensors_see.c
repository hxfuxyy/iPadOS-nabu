#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <string.h>
#endif

#include "sensors_see.h"

enum { SEE_QMI_REQUEST = 0x20, SEE_QMI_REPORT = 0x21, SEE_QMI_JUMBO_REPORT = 0x22 };
const struct see_suid see_lookup_suid = { 0xababababababababULL, 0xababababababababULL };

static uint64_t
read_le(const uint8_t *data, unsigned n)
{
	uint64_t value = 0;
	for (unsigned i = 0; i < n; i++) {
		value |= (uint64_t)data[i] << (8 * i);
	}
	return value;
}

static void
write_le(uint8_t *data, uint64_t value, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		data[i] = (uint8_t)(value >> (8 * i));
	}
}

/* All outgoing embedded messages are under 128 bytes. */
static uint8_t *
put_bytes(uint8_t *out, unsigned field, const void *data, uint8_t size)
{
	*out++ = (uint8_t)((field << 3) | 2);
	*out++ = size;
	if (size != 0) {
		memcpy(out, data, size);
	}
	return out + size;
}

static size_t
request(uint8_t out[SEE_PACKET_MAX], uint16_t txn, struct see_suid suid, uint32_t id,
    const uint8_t *payload, uint8_t size)
{
	uint8_t uid[18] = { 0x09, [9] = 0x11 };
	const uint8_t config[] = { 0x08, 1, 0x10, 0 }; /* APSS, wakeup delivery */
	uint8_t body[48];
	uint8_t *body_end = put_bytes(body, 2, payload, size);
	uint8_t *protobuf = out + 12, *at;

	write_le(uid + 1, suid.low, 8);
	write_le(uid + 10, suid.high, 8);
	at = put_bytes(protobuf, 1, uid, sizeof(uid));
	*at++ = 0x15; /* fixed32 message ID */
	write_le(at, id, 4);
	at += 4;
	at = put_bytes(at, 3, config, sizeof(config));
	at = put_bytes(at, 4, body, (uint8_t)(body_end - body));

	out[0] = 0; /* QMI request */
	write_le(out + 1, txn, 2);
	write_le(out + 3, SEE_QMI_REQUEST, 2);
	write_le(out + 5, (size_t)(at - (out + 7)) + 4, 2);
	out[7] = 1; /* mandatory counted byte array */
	write_le(out + 8, (size_t)(at - protobuf) + 2, 2);
	write_le(out + 10, (size_t)(at - protobuf), 2);
	*at++ = 0x10; /* request jumbo report support */
	*at++ = 1;
	*at++ = 0;
	*at++ = 1;
	return (size_t)(at - out);
}

size_t
see_lookup(uint8_t out[SEE_PACKET_MAX], uint16_t txn, const char *name)
{
	uint8_t payload[40];
	size_t len = strlen(name);
	if (!len || len > sizeof(payload) - 6) {
		return 0;
	}
	uint8_t *at = put_bytes(payload, 1, name, (uint8_t)len);
	*at++ = 0x10; /* register updates while the sensor PD starts */
	*at++ = 1;
	*at++ = 0x18; /* select the default SUID */
	*at++ = 1;
	return request(out, txn, see_lookup_suid, SEE_SUID_REQUEST, payload, (uint8_t)(at - payload));
}

size_t
see_config(uint8_t out[SEE_PACKET_MAX], uint16_t txn, struct see_suid suid, bool on_change)
{
	const uint8_t rate[] = { 0x0d, 0, 0, 0xc8, 0x41 }; /* 25 Hz as IEEE 754 */
	return request(out, txn, suid, on_change ? SEE_ON_CHANGE_CONFIG : SEE_STREAM_CONFIG,
	    rate, on_change ? 0 : sizeof(rate));
}

bool
see_parse_qmi(struct see_bytes packet, struct see_qmi *qmi)
{
	const uint8_t *data = packet.data;
	bool found = false, sensor_result = false;

	if (packet.size < 7 || read_le(data + 5, 2) != packet.size - 7) {
		return false;
	}
	*qmi = (struct see_qmi){ .type = data[0], .txn = (uint16_t)read_le(data + 1, 2),
	    .id = (uint16_t)read_le(data + 3, 2) };
	bool response = qmi->type == 2 && qmi->id == SEE_QMI_REQUEST;
	bool report = qmi->type == 4 && (qmi->id == SEE_QMI_REPORT || qmi->id == SEE_QMI_JUMBO_REPORT);
	if (!response && !report) {
		return false;
	}
	for (size_t i = 7; i < packet.size;) {
		if (packet.size - i < 3) {
			return false;
		}
		uint8_t tag = data[i];
		size_t len = (size_t)read_le(data + i + 1, 2);
		i += 3;
		if (len > packet.size - i) {
			return false;
		}
		if (tag == 2) {
			if (found) {
				return false;
			}
			found = true;
			if (response && len == 4) {
				qmi->result = (uint16_t)read_le(data + i, 2);
				qmi->error = (uint16_t)read_le(data + i + 2, 2);
			} else if (report && len >= 2 && read_le(data + i, 2) == len - 2) {
				qmi->report = (struct see_bytes){ data + i + 2, len - 2 };
			} else {
				return false;
			}
		} else if (response && tag == 0x11) {
			if (sensor_result || len != 4) {
				return false;
			}
			sensor_result = true;
			qmi->sensor_result = (uint32_t)read_le(data + i, 4);
		}
		i += len;
	}
	return found;
}

struct pb_field {
	unsigned number, wire;
	uint64_t value;
	struct see_bytes bytes;
};

static bool
pb_take(struct see_bytes *in, size_t count, struct see_bytes *out)
{
	if (count > in->size) {
		return false;
	}
	*out = (struct see_bytes){ in->data, count };
	in->data += count;
	in->size -= count;
	return true;
}

static bool
pb_varint(struct see_bytes *in, uint64_t *value)
{
	*value = 0;
	for (unsigned shift = 0; in->size && shift < 64; shift += 7) {
		uint8_t byte = *in->data++;
		in->size--;
		if (shift == 63 && byte > 1) {
			return false;
		}
		*value |= (uint64_t)(byte & 0x7f) << shift;
		if (!(byte & 0x80)) {
			return true;
		}
	}
	return false;
}

static bool
pb_next(struct see_bytes *in, struct pb_field *field)
{
	uint64_t tag, size;

	if (!pb_varint(in, &tag) || tag < 8 || tag > UINT32_MAX) {
		return false;
	}
	*field = (struct pb_field){ .number = (unsigned)(tag >> 3), .wire = (unsigned)(tag & 7) };
	switch (field->wire) {
	case 0:
		return pb_varint(in, &field->value);
	case 2:
		return pb_varint(in, &size) && size <= in->size && pb_take(in, (size_t)size, &field->bytes);
	case 1:
	case 5:
		size = field->wire == 1 ? 8 : 4;
		if (!pb_take(in, (size_t)size, &field->bytes)) {
			return false;
		}
		field->value = read_le(field->bytes.data, (unsigned)size);
		return true;
	default:
		return false;
	}
}

static bool
parse_suid(struct see_bytes in, struct see_suid *suid)
{
	struct pb_field field;
	unsigned seen = 0;

	while (in.size) {
		if (!pb_next(&in, &field)) {
			return false;
		}
		if (field.number == 1 && field.wire == 1) {
			suid->low = field.value;
			seen |= 1;
		} else if (field.number == 2 && field.wire == 1) {
			suid->high = field.value;
			seen |= 2;
		}
	}
	return seen == 3;
}

bool
see_parse_lookup(struct see_bytes in, struct see_bytes *name, struct see_suid *suid)
{
	struct pb_field field;

	*name = (struct see_bytes){ 0 };
	*suid = (struct see_suid){ 0 };
	while (in.size) {
		if (!pb_next(&in, &field)) {
			return false;
		}
		if (field.number == 1 && field.wire == 2) {
			*name = field.bytes;
		} else if (field.number == 2 && field.wire == 2) {
			struct see_suid entry;
			if (!parse_suid(field.bytes, &entry)) {
				return false;
			}
			if (!(suid->low || suid->high)) {
				*suid = entry;
			}
		}
	}
	return name->size != 0;
}

static bool
parse_event(struct see_bytes in, uint32_t *id, uint64_t *timestamp, struct see_bytes *payload)
{
	struct pb_field field;
	unsigned seen = 0;

	while (in.size) {
		if (!pb_next(&in, &field)) {
			return false;
		}
		if (field.number == 1 && field.wire == 5) {
			*id = (uint32_t)field.value;
			seen |= 1;
		} else if (field.number == 2 && field.wire == 1) {
			*timestamp = field.value;
			seen |= 2;
		} else if (field.number == 3 && field.wire == 2) {
			*payload = field.bytes;
			seen |= 4;
		}
	}
	return seen == 7;
}

bool
see_events(struct see_bytes report, see_event_fn callback, void *context)
{
	struct see_bytes in = report;
	struct pb_field field;
	struct see_suid uid = { 0 };
	bool found = false;

	/* Fields may be reordered. Validate all wrappers before delivering any samples. */
	while (in.size) {
		if (!pb_next(&in, &field)) {
			return false;
		}
		if (field.number == 1 && field.wire == 2) {
			if (found || !parse_suid(field.bytes, &uid)) {
				return false;
			}
			found = true;
		}
	}
	if (!found) {
		return false;
	}
	for (unsigned pass = 0; pass < 2; pass++) {
		in = report;
		while (in.size) {
			if (!pb_next(&in, &field)) {
				return false;
			}
			if (field.number == 2 && field.wire == 2) {
				uint32_t id;
				uint64_t timestamp;
				struct see_bytes payload;
				if (!parse_event(field.bytes, &id, &timestamp, &payload) ||
				    (pass && !callback(context, uid, id, timestamp, payload))) {
					return false;
				}
			}
		}
	}
	return true;
}

bool
see_parse_sample(struct see_bytes in, uint32_t values[], unsigned wanted)
{
	struct pb_field field;
	unsigned n = 0;

	while (in.size) {
		if (!pb_next(&in, &field)) {
			return false;
		}
		if (field.number != 1) {
			continue; /* sample quality is optional on some sensor streams */
		}
		if (field.wire == 5) {
			if (n < wanted) {
				values[n++] = (uint32_t)field.value;
			}
		} else if (field.wire == 2 && !(field.bytes.size % 4)) {
			for (size_t i = 0; i < field.bytes.size && n < wanted; i += 4) {
				values[n++] = (uint32_t)read_le(field.bytes.data + i, 4);
			}
		} else {
			return false;
		}
	}
	return n == wanted;
}

/* IEEE 754 single to thousandths without using floating-point registers. */
bool
see_scale_sample(uint32_t bits, int32_t *milli)
{
	unsigned exponent = (bits >> 23) & 0xff;
	if (exponent == 255 || exponent > 148) {
		return false;
	}
	uint64_t scaled = (uint64_t)((bits & 0x7fffff) | 0x800000) * 1000;
	scaled = exponent < 100 ? 0 : scaled >> (150 - exponent);
	if (scaled > INT32_MAX) {
		return false;
	}
	*milli = bits >> 31 ? -(int32_t)scaled : (int32_t)scaled;
	return true;
}

int
sensor_rotation_sample(struct sensor_rotation *state, uint64_t time, const int32_t xyz[3])
{
	const uint64_t ticks_per_ms = 19200;
	const int64_t axis_ratio_percent = 115;
	int64_t x = xyz[0], y = xyz[1], z = xyz[2];
	int64_t ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, az = z < 0 ? -z : z;
	int candidate = -1;
	if (ax < 14000 && ay < 14000 && az < 6500) {
		int64_t planar_squared = x * x + y * y;
		if (planar_squared >= 6500LL * 6500 && planar_squared + z * z < 14000LL * 14000) {
			if (ay * 100 >= ax * axis_ratio_percent) {
				candidate = y > 0 ? 0 : 2;
			} else if (ax * 100 >= ay * axis_ratio_percent) {
				candidate = x > 0 ? 1 : 3;
			}
		}
	}
	if (state->candidate != candidate || time <= state->last || time - state->last > 200 * ticks_per_ms) {
		state->since = time;
		state->candidate = candidate;
	}
	state->last = time;
	if (candidate < 0 || candidate == state->published || time - state->since < 250 * ticks_per_ms) {
		return -1;
	}
	state->published = candidate;
	return candidate;
}
