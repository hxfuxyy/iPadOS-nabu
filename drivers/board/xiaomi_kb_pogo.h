#ifndef HAKIOS_XIAOMI_KB_POGO_H
#define HAKIOS_XIAOMI_KB_POGO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KB_POGO_COMMAND_IF       2u
#define KB_POGO_NOTIFY_IF        3u
#define KB_POGO_REPLY_ID         0x24u
#define KB_POGO_NOTIFY_ID        0x26u
#define KB_POGO_FRAME_SIZE       64u
#define KB_POGO_DEBOUNCE_MS      100u
#define KB_POGO_POLL_MS          5000u
#define KB_POGO_REPLY_MS         1000u

static const uint8_t kb_pogo_query[32] = {
	0x4e, 0x31, 0x80, 0x38, 0xa1, 0x01, 0x01, 0xda,
};

enum kb_pogo_status {
	KB_POGO_INVALID,
	KB_POGO_ABSENT,
	KB_POGO_FAULT,
	KB_POGO_READY,
};

static inline enum kb_pogo_status
kb_pogo_parse(const uint8_t *report, size_t len, uint8_t id)
{
	if (report == NULL || len != KB_POGO_FRAME_SIZE || report[0] != id ||
	    report[1] != 0x31u || report[2] != 0x38u || report[3] != 0x80u ||
	    report[4] != 0xa2u || report[5] != 13u) {
		return KB_POGO_INVALID;
	}
	uint8_t sum = 0;
	for (size_t i = 0; i < 19u; i++) {
		sum += report[i];
	}
	if (sum != report[19]) {
		return KB_POGO_INVALID;
	}
	uint8_t flags = report[9];
	if (report[18] != 0) {
		return KB_POGO_FAULT;
	}
	if ((flags & 0x63u) == 0x23u) {
		return KB_POGO_READY;
	}
	return (flags & 0x03u) == 0 ? KB_POGO_ABSENT : KB_POGO_FAULT;
}

struct kb_pogo_gate {
	bool attached;
	bool confirming;
	uint64_t confirm_at;
};

static inline bool
kb_pogo_confirm(struct kb_pogo_gate *gate, enum kb_pogo_status status, uint64_t now)
{
	bool ready = status == KB_POGO_READY;
	if (ready == gate->attached) {
		gate->confirming = false;
		return false;
	}
	if (!gate->confirming) {
		gate->confirming = true;
		gate->confirm_at = now + KB_POGO_DEBOUNCE_MS;
		return false;
	}
	if (now < gate->confirm_at) {
		return false;
	}
	gate->confirming = false;
	gate->attached = ready;
	return true;
}

#endif
