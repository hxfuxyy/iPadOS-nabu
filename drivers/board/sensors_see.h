/* The small SEE wire subset used by SLPI, shared with the workbench. */
#ifndef HAKIOS_SENSORS_SEE_H
#define HAKIOS_SENSORS_SEE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEE_SERVICE 400
#define SEE_PACKET_MAX 128
#define SEE_DISABLE_REQUEST 10
#define SEE_SUID_REQUEST 512
#define SEE_SUID_EVENT 768
#define SEE_STREAM_CONFIG 513
#define SEE_ON_CHANGE_CONFIG 514
#define SEE_SAMPLE_EVENT 1025

struct see_stream_power {
	bool target_paused;
	uint64_t retry_at;
};

static inline bool
see_power_due(const struct see_stream_power *power, bool paused, uint64_t now)
{
	return power->target_paused != paused || (power->retry_at && now >= power->retry_at);
}

static inline void
see_power_result(struct see_stream_power *power, bool paused, bool acknowledged, uint64_t now)
{
	power->target_paused = paused;
	power->retry_at = acknowledged ? 0 : now + 2000000;
}

struct see_bytes {
	const uint8_t *data;
	size_t size;
};

struct see_suid {
	uint64_t low, high;
};

extern const struct see_suid see_lookup_suid;

struct see_qmi {
	uint8_t type;
	uint16_t txn, id, result, error;
	uint32_t sensor_result;
	struct see_bytes report;
};

typedef bool (*see_event_fn)(void *, struct see_suid, uint32_t, uint64_t, struct see_bytes);

size_t see_lookup(uint8_t out[SEE_PACKET_MAX], uint16_t txn, const char *name);
size_t see_config(uint8_t out[SEE_PACKET_MAX], uint16_t txn, struct see_suid suid, bool on_change);
size_t see_disable(uint8_t out[SEE_PACKET_MAX], uint16_t txn, struct see_suid suid);
bool see_parse_qmi(struct see_bytes packet, struct see_qmi *qmi);
bool see_events(struct see_bytes report, see_event_fn callback, void *context);
bool see_parse_lookup(struct see_bytes payload, struct see_bytes *name, struct see_suid *suid);
bool see_parse_sample(struct see_bytes payload, uint32_t values[], unsigned wanted);
bool see_scale_sample(uint32_t bits, int32_t *milli);

static inline bool
see_suid_equal(struct see_suid a, struct see_suid b)
{
	return a.low == b.low && a.high == b.high;
}

struct sensor_rotation {
	uint64_t since, last;
	int candidate, published;
};

int sensor_rotation_sample(struct sensor_rotation *, uint64_t time, const int32_t milli[3]);

#endif
