#ifndef HAKIOS_SLEEP_CORE_H
#define HAKIOS_SLEEP_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum hakios_wake_reason {
	HAKIOS_WAKE_UNKNOWN = 0,
	HAKIOS_WAKE_WIFI = 1,
	HAKIOS_WAKE_KEYBOARD = 2,
	HAKIOS_WAKE_COVER = 3,
	HAKIOS_WAKE_POWER_KEY = 4,
	HAKIOS_WAKE_REASON_COUNT = 5,
};

#define HAKIOS_SLEEP_WIFI_WAKE_WINDOW_NS (5000000000ULL)

struct hakios_sleep_stats {
	bool active;
	uint32_t seq;
	uint64_t enter_ns;
	uint64_t psci_ok_start;
	uint64_t psci_fail_start;
	uint64_t wfi_start;
	uint32_t pending_reason;
	uint64_t pending_reason_ns;
	uint32_t reason_counts[HAKIOS_WAKE_REASON_COUNT];
};

struct hakios_sleep_summary {
	uint32_t seq;
	uint64_t asleep_ms;
	uint32_t reason;
	uint32_t reason_count;
	uint64_t psci_ok;
	uint64_t psci_fail;
	uint64_t wfi;
	bool ddr_floor;
	bool tcs_ok;
};

static inline const char *
hakios_wake_reason_name(uint32_t reason)
{
	switch (reason) {
	case HAKIOS_WAKE_POWER_KEY:
		return "power-key";
	case HAKIOS_WAKE_COVER:
		return "cover";
	case HAKIOS_WAKE_KEYBOARD:
		return "keyboard";
	case HAKIOS_WAKE_WIFI:
		return "wifi";
	default:
		return "alarm/notif";
	}
}

static inline bool
hakios_psci_select_standby(uint32_t features, uint32_t attempt, uint32_t *state_out)
{
	uint32_t powerdown_bit = (features & (1u << 1)) != 0 ? (1u << 30) : (1u << 16);
	uint32_t candidate;

	if (state_out == NULL) {
		return false;
	}
	if ((features & (1u << 1)) != 0) {
		if (attempt == 0) {
			candidate = 0x00000001u;
		} else if (attempt == 1) {
			candidate = 0x00000000u;
		} else {
			return false;
		}
	} else {
		if (attempt == 0) {
			candidate = 0x00000000u;
		} else {
			return false;
		}
	}
	if ((candidate & powerdown_bit) != 0) {
		return false;
	}
	*state_out = candidate;
	return true;
}

static inline void
hakios_sleep_state_enter(struct hakios_sleep_stats *st, uint64_t now_ns,
    uint64_t psci_ok, uint64_t psci_fail, uint64_t wfi)
{
	if (st == NULL) {
		return;
	}
	st->active = true;
	st->enter_ns = now_ns;
	st->psci_ok_start = psci_ok;
	st->psci_fail_start = psci_fail;
	st->wfi_start = wfi;
	st->pending_reason = HAKIOS_WAKE_UNKNOWN;
	st->pending_reason_ns = 0;
}

static inline void
hakios_sleep_state_note_wake(struct hakios_sleep_stats *st, uint32_t reason, uint64_t now_ns)
{
	if (st == NULL || !st->active || reason >= HAKIOS_WAKE_REASON_COUNT || reason == HAKIOS_WAKE_UNKNOWN) {
		return;
	}
	if (reason >= st->pending_reason) {
		st->pending_reason = reason;
		st->pending_reason_ns = now_ns;
	}
}

static inline bool
hakios_sleep_state_exit(struct hakios_sleep_stats *st, uint64_t now_ns,
    uint64_t psci_ok, uint64_t psci_fail, uint64_t wfi,
    bool ddr_floor, bool tcs_ok, struct hakios_sleep_summary *out)
{
	uint32_t reason;
	uint64_t elapsed_ns;

	if (st == NULL || !st->active || out == NULL) {
		return false;
	}
	st->active = false;
	st->seq++;
	elapsed_ns = now_ns >= st->enter_ns ? now_ns - st->enter_ns : 0;
	reason = st->pending_reason;
	if (reason == HAKIOS_WAKE_WIFI &&
	    (now_ns < st->pending_reason_ns || now_ns - st->pending_reason_ns > HAKIOS_SLEEP_WIFI_WAKE_WINDOW_NS)) {
		reason = HAKIOS_WAKE_UNKNOWN;
	}
	if (reason >= HAKIOS_WAKE_REASON_COUNT) {
		reason = HAKIOS_WAKE_UNKNOWN;
	}
	st->reason_counts[reason]++;

	out->seq = st->seq;
	out->asleep_ms = elapsed_ns / 1000000ULL;
	out->reason = reason;
	out->reason_count = st->reason_counts[reason];
	out->psci_ok = psci_ok >= st->psci_ok_start ? psci_ok - st->psci_ok_start : 0;
	out->psci_fail = psci_fail >= st->psci_fail_start ? psci_fail - st->psci_fail_start : 0;
	out->wfi = wfi >= st->wfi_start ? wfi - st->wfi_start : 0;
	out->ddr_floor = ddr_floor;
	out->tcs_ok = tcs_ok;
	return true;
}

#endif
