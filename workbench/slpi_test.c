/*
 * clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
 *     workbench/slpi_test.c drivers/board/sensors_see.c -o /tmp/slpi_test
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../drivers/board/sensors_see.h"

#define BYTES(array) ((struct see_bytes){ array, sizeof(array) })
#define LOOKUP_UID 0x0a, 18, 0x09, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab, \
    0x11, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab, 0xab
#define ACCEL_UID 0x0a, 18, 0x09, 1, 2, 3, 4, 5, 6, 7, 8, 0x11, 9, 10, 11, 12, 13, 14, 15, 16

static const uint8_t accel_lookup[] = {
	0, 0x34, 0x12, 0x20, 0, 55, 0, 1, 48, 0, 46, 0,
	LOOKUP_UID, 0x15, 0x00, 0x02, 0, 0, 0x1a, 4, 8, 1, 0x10, 0,
	0x22, 13, 0x12, 11, 0x0a, 5, 'a', 'c', 'c', 'e', 'l', 0x10, 1, 0x18, 1,
	0x10, 1, 0, 1,
};
static const uint8_t accel_config[] = {
	0, 2, 0, 0x20, 0, 49, 0, 1, 42, 0, 40, 0,
	ACCEL_UID, 0x15, 0x01, 0x02, 0, 0, 0x1a, 4, 8, 1, 0x10, 0,
	0x22, 7, 0x12, 5, 0x0d, 0, 0, 0xc8, 0x41, 0x10, 1, 0, 1,
};
static const uint8_t als_config[] = {
	0, 3, 0, 0x20, 0, 44, 0, 1, 37, 0, 35, 0,
	ACCEL_UID, 0x15, 0x02, 0x02, 0, 0, 0x1a, 4, 8, 1, 0x10, 0,
	0x22, 2, 0x12, 0, 0x10, 1, 0, 1,
};
static const uint8_t lookup_reply[] = {
	4, 0, 0, 0x22, 0, 70, 0,
	2, 67, 0, 65, 0,
	LOOKUP_UID,
	0x12, 43, 0x0d, 0x00, 0x03, 0, 0, 0x11, 1, 0, 0, 0, 0, 0, 0, 0,
	0x1a, 27, 0x0a, 5, 'a', 'c', 'c', 'e', 'l',
	0x12, 18, 0x09, 1, 2, 3, 4, 5, 6, 7, 8, 0x11, 9, 10, 11, 12, 13, 14, 15, 16,
};
static const uint8_t stream_reply[] = {
	2, 2, 0, 0x20, 0, 14, 0, 2, 4, 0, 0, 0, 0, 0, 0x11, 4, 0, 0, 0, 0, 0,
};
static const uint8_t stream_packet[] = {
	4, 0, 0, 0x21, 0, 92, 0, 2, 89, 0, 87, 0,
	/* Events precede the UID. One is packed and the other uses repeated fixed32 fields. */
	0x12, 32, 0x0d, 0x01, 0x04, 0, 0, 0x11, 1, 0, 0, 0, 0, 0, 0, 0,
	0x1a, 16, 0x0a, 12, 0, 0, 0, 0, 0, 0, 0x20, 0x41, 0, 0, 0, 0, 0x10, 3,
	0x12, 31, 0x1a, 15, 0x0d, 0, 0, 0, 0, 0x0d, 0, 0, 0x20, 0x41,
	0x0d, 0, 0, 0, 0x80, 0x11, 2, 0, 0, 0, 0, 0, 0, 0, 0x0d, 0x01, 0x04, 0, 0,
	ACCEL_UID,
};

struct simulation {
	struct see_suid accel;
	unsigned events;
};

static bool
lookup_event(void *context, struct see_suid uid, uint32_t id, uint64_t ticks, struct see_bytes payload)
{
	struct simulation *sim = context;
	struct see_bytes name;
	assert(see_suid_equal(uid, see_lookup_suid));
	assert(id == 768 && ticks == 1);
	assert(see_parse_lookup(payload, &name, &sim->accel));
	assert(name.size == 5 && memcmp(name.data, "accel", 5) == 0);
	assert(sim->accel.low == 0x0807060504030201ULL && sim->accel.high == 0x100f0e0d0c0b0a09ULL);
	return true;
}

static bool
accel_event(void *context, struct see_suid uid, uint32_t id, uint64_t ticks, struct see_bytes payload)
{
	struct simulation *sim = context;
	uint32_t xyz[3];
	int32_t milli[3];
	assert(see_suid_equal(uid, sim->accel));
	assert(id == 1025 && ticks == ++sim->events);
	assert(see_parse_sample(payload, xyz, 3));
	for (unsigned i = 0; i < 3; i++) {
		assert(see_scale_sample(xyz[i], &milli[i]));
	}
	assert(milli[0] == 0 && milli[1] == 10000 && milli[2] == 0);
	return true;
}

static void
protocol(void)
{
	struct simulation sim = { 0 };
	struct see_qmi qmi;
	uint8_t out[SEE_PACKET_MAX], malformed[sizeof(stream_packet)];

	assert(see_lookup(out, 0x1234, "accel") == sizeof(accel_lookup));
	assert(memcmp(out, accel_lookup, sizeof(accel_lookup)) == 0);
	assert(see_lookup(out, 1, "") == 0);
	assert(see_parse_qmi(BYTES(lookup_reply), &qmi) && qmi.type == 4 && qmi.id == 0x22);
	assert(see_events(qmi.report, lookup_event, &sim));

	assert(see_config(out, 2, sim.accel, false) == sizeof(accel_config));
	assert(memcmp(out, accel_config, sizeof(accel_config)) == 0);
	assert(see_config(out, 3, sim.accel, true) == sizeof(als_config));
	assert(memcmp(out, als_config, sizeof(als_config)) == 0);
	assert(see_parse_qmi(BYTES(stream_reply), &qmi));
	assert(qmi.type == 2 && qmi.txn == 2 && qmi.result == 0 && qmi.error == 0 && qmi.sensor_result == 0);

	memcpy(malformed, stream_reply, sizeof(stream_reply));
	malformed[10] = 1;
	malformed[12] = 7;
	malformed[17] = 3;
	assert(see_parse_qmi((struct see_bytes){ malformed, sizeof(stream_reply) }, &qmi));
	assert(qmi.result == 1 && qmi.error == 7 && qmi.sensor_result == 3);

	assert(see_parse_qmi(BYTES(stream_packet), &qmi) && qmi.type == 4 && qmi.id == 0x21);
	assert(see_events(qmi.report, accel_event, &sim) && sim.events == 2);

	for (size_t i = 0; i < sizeof(stream_packet); i++) {
		assert(!see_parse_qmi((struct see_bytes){ stream_packet, i }, &qmi));
	}
	memcpy(malformed, stream_packet, sizeof(stream_packet));
	malformed[10]++;
	assert(!see_parse_qmi(BYTES(malformed), &qmi));
	malformed[10]--;
	malformed[46] = 0xff;
	assert(see_parse_qmi(BYTES(malformed), &qmi));
	assert(!see_events(qmi.report, accel_event, &sim) && sim.events == 2);

	const uint8_t empty_lookup[] = { 0x0a, 3, 'm', 'a', 'g' };
	struct see_bytes name;
	struct see_suid uid;
	assert(see_parse_lookup(BYTES(empty_lookup), &name, &uid) && name.size == 3 && !uid.low && !uid.high);
	const uint8_t invalid_varint[] = { 0x0a, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 2 };
	assert(!see_parse_lookup(BYTES(invalid_varint), &name, &uid));

	const uint8_t als[] = { 0x0a, 8, 0, 0, 0xf7, 0x42, 0, 0, 0x20, 0x41 };
	uint32_t lux;
	int32_t mlx;
	assert(see_parse_sample(BYTES(als), &lux, 1) && see_scale_sample(lux, &mlx) && mlx == 123500);
	const uint8_t bad_packed[] = { 0x0a, 5, 0, 0, 0, 0, 0 };
	assert(!see_parse_sample(BYTES(bad_packed), &lux, 1));
	assert(!see_scale_sample(0x7fc00000, &mlx));
	assert(!see_scale_sample(0x7f800000, &mlx));
	assert(!see_scale_sample(0x4a800000, &mlx));
	assert(see_scale_sample(0x80000001, &mlx) && mlx == 0);
}

static void
rotation_hysteresis(void)
{
	const uint64_t period = 40 * 19200;
	const int32_t portrait[] = { 0, 9800, 0 };
	const int32_t near_landscape[] = { 7300, 6500, 0 };
	const int32_t landscape[] = { 7500, 6300, 0 };
	const int32_t near_portrait[] = { 6500, 7300, 0 };
	const int32_t back_to_portrait[] = { 6300, 7500, 0 };
	struct sensor_rotation state = { .candidate = -1, .published = -1 };
	uint64_t t = 0;

	for (unsigned i = 0; i < 7; i++) {
		assert(sensor_rotation_sample(&state, t += period, portrait) == -1);
	}
	assert(sensor_rotation_sample(&state, t += period, portrait) == 0);
	for (unsigned i = 0; i < 10; i++) {
		assert(sensor_rotation_sample(&state, t += period, near_landscape) == -1);
	}
	for (unsigned i = 0; i < 7; i++) {
		assert(sensor_rotation_sample(&state, t += period, landscape) == -1);
	}
	assert(sensor_rotation_sample(&state, t += period, near_landscape) == -1);
	for (unsigned i = 0; i < 7; i++) {
		assert(sensor_rotation_sample(&state, t += period, landscape) == -1);
	}
	assert(sensor_rotation_sample(&state, t += period, landscape) == 1);
	for (unsigned i = 0; i < 10; i++) {
		assert(sensor_rotation_sample(&state, t += period, near_portrait) == -1);
	}
	for (unsigned i = 0; i < 7; i++) {
		assert(sensor_rotation_sample(&state, t += period, back_to_portrait) == -1);
	}
	assert(sensor_rotation_sample(&state, t += period, back_to_portrait) == 0);
}

static void
rotation(void)
{
	const int32_t portrait[] = { 0, 9800, 0 }, landscape[] = { 9800, 0, 0 };
	const int32_t inverted[] = { 0, -9800, 0 }, right[] = { -9800, 0, 0 };
	const int32_t flat[] = { 0, 0, 9800 }, diagonal[] = { 6800, 6800, 0 };
	const int32_t moving[] = { 9800, 0, 11000 };
	struct sensor_rotation state = { .candidate = -1, .published = -1 };
	uint64_t t = 0;

	for (unsigned i = 0; i < 12; i++) {
		assert(sensor_rotation_sample(&state, t += 769000, flat) == -1);
		assert(sensor_rotation_sample(&state, t += 769000, diagonal) == -1);
		assert(sensor_rotation_sample(&state, t += 769000, moving) == -1);
	}
	const int32_t *const states[] = { portrait, landscape, inverted, right };
	for (int j = 0; j < 4; j++) {
		for (unsigned i = 0; i < 7; i++) {
			assert(sensor_rotation_sample(&state, t += 769000, states[j]) == -1);
		}
		assert(sensor_rotation_sample(&state, t += 769000, states[j]) == j);
		assert(sensor_rotation_sample(&state, t += 769000, states[j]) == -1);
	}
	assert(sensor_rotation_sample(&state, t += 769000, portrait) == -1);
	assert(sensor_rotation_sample(&state, t += 5000000, portrait) == -1);
}

static void
disable_wire(void)
{
	uint8_t packet[SEE_PACKET_MAX];
	struct see_suid uid = { 0x1122334455667788ULL, 0x99aabbccddeeff00ULL };
	size_t n = see_disable(packet, 42, uid);

	assert(n > 12 && n <= SEE_PACKET_MAX);
	assert(packet[0] == 0);
	assert(packet[1] == 42 && packet[2] == 0);
	assert(packet[3] == 0x20 && packet[4] == 0);
	assert(packet[12 + 20] == 0x15);
	assert(packet[12 + 21] == SEE_DISABLE_REQUEST);
	assert(packet[12 + 22] == 0 && packet[12 + 23] == 0 && packet[12 + 24] == 0);
}

int
main(void)
{
	struct see_stream_power power = {0};
	assert(!see_power_due(&power, false, 0));
	assert(see_power_due(&power, true, 1));
	see_power_result(&power, true, false, 2);
	assert(!see_power_due(&power, true, 3));
	assert(see_power_due(&power, false, 3));
	assert(see_power_due(&power, true, 2000002));
	see_power_result(&power, true, true, 2000003);
	assert(!see_power_due(&power, true, 5000000));
	see_power_result(&power, false, false, 5000001);
	assert(see_power_due(&power, false, 7000001));
	see_power_result(&power, false, true, 7000002);
	assert(!see_power_due(&power, false, 9999999));
	protocol();
	disable_wire();
	rotation();
	rotation_hysteresis();
	puts("SLPI SEE wire simulation and rotation checks passed");
}
