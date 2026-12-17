#ifndef HAKIOS_SLEEP_CORE_H
#define HAKIOS_SLEEP_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifndef KERNEL
#include <stdio.h>
#endif

enum hakios_wake_reason {
	HAKIOS_WAKE_UNKNOWN = 0,
	HAKIOS_WAKE_WIFI = 1,
	HAKIOS_WAKE_KEYBOARD = 2,
	HAKIOS_WAKE_COVER = 3,
	HAKIOS_WAKE_POWER_KEY = 4,
	HAKIOS_WAKE_REASON_COUNT = 5,
};

#define HAKIOS_SLEEP_WIFI_WAKE_WINDOW_NS (5000000000ULL)

struct hakios_sleep_battery {
	bool valid;
	int32_t soc_tenths;
	int32_t charge_mah;
	int32_t voltage_mv;
	int32_t current_ma;
	bool external;
};

struct hakios_sleep_stats {
	bool active;
	uint32_t seq;
	uint32_t total_wakes;
	uint64_t enter_ns;
	uint64_t psci_ok_start;
	uint64_t psci_fail_start;
	uint64_t wfi_start;
	struct hakios_sleep_battery bat_start;
	int64_t current_sum;
	uint32_t current_samples;
	uint32_t pending_reason;
	uint64_t pending_reason_ns;
	uint32_t reason_counts[HAKIOS_WAKE_REASON_COUNT];
};

struct hakios_sleep_summary {
	uint32_t seq;
	uint64_t asleep_ms;
	uint32_t reason;
	uint32_t reason_count;
	uint32_t total_wakes;
	uint32_t top_reason[2];
	uint32_t top_count[2];
	uint64_t psci_ok;
	uint64_t psci_fail;
	uint64_t wfi;
	bool ddr_floor;
	bool tcs_ok;
	bool bat_valid;
	int32_t soc_start_tenths;
	int32_t soc_end_tenths;
	int32_t charge_start_mah;
	int32_t charge_end_mah;
	int32_t mah_drop;
	int32_t avg_ma;
	uint32_t avg_ma_samples;
	int32_t mv_start;
	int32_t mv_end;
	bool external;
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
hakios_sleep_state_enter_bat(struct hakios_sleep_stats *st, uint64_t now_ns,
    uint64_t psci_ok, uint64_t psci_fail, uint64_t wfi,
    const struct hakios_sleep_battery *bat)
{
	if (st == NULL) {
		return;
	}
	st->active = true;
	st->current_sum = 0;
	st->current_samples = 0;
	st->enter_ns = now_ns;
	st->psci_ok_start = psci_ok;
	st->psci_fail_start = psci_fail;
	st->wfi_start = wfi;
	if (bat != NULL && bat->valid) {
		st->bat_start = *bat;
	} else {
		st->bat_start.valid = false;
		st->bat_start.soc_tenths = -1;
		st->bat_start.charge_mah = -1;
		st->bat_start.voltage_mv = -1;
		st->bat_start.current_ma = 0;
		st->bat_start.external = false;
	}
	st->pending_reason = HAKIOS_WAKE_UNKNOWN;
	st->pending_reason_ns = 0;
}

static inline void
hakios_sleep_state_enter(struct hakios_sleep_stats *st, uint64_t now_ns,
    uint64_t psci_ok, uint64_t psci_fail, uint64_t wfi)
{
	hakios_sleep_state_enter_bat(st, now_ns, psci_ok, psci_fail, wfi, NULL);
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

static inline void
hakios_sleep_top_reasons(const uint32_t counts[HAKIOS_WAKE_REASON_COUNT],
    uint32_t top_reason[2], uint32_t top_count[2])
{
	top_reason[0] = HAKIOS_WAKE_UNKNOWN;
	top_reason[1] = HAKIOS_WAKE_UNKNOWN;
	top_count[0] = 0;
	top_count[1] = 0;
	for (uint32_t i = 0; i < HAKIOS_WAKE_REASON_COUNT; i++) {
		uint32_t c = counts[i];
		if (c == 0) {
			continue;
		}
		if (c > top_count[0]) {
			top_reason[1] = top_reason[0];
			top_count[1] = top_count[0];
			top_reason[0] = i;
			top_count[0] = c;
		} else if (c > top_count[1]) {
			top_reason[1] = i;
			top_count[1] = c;
		}
	}
}

static inline void
hakios_sleep_state_sample(struct hakios_sleep_stats *st, int32_t ma)
{
	if (!st->active || st->current_samples == UINT32_MAX) return;
	st->current_sum += ma;
	st->current_samples++;
}

static inline bool
hakios_sleep_state_exit_bat(struct hakios_sleep_stats *st, uint64_t now_ns,
    uint64_t psci_ok, uint64_t psci_fail, uint64_t wfi,
    bool ddr_floor, bool tcs_ok,
    const struct hakios_sleep_battery *bat_end,
    struct hakios_sleep_summary *out)
{
	uint32_t reason;
	uint64_t elapsed_ns;

	if (st == NULL || !st->active || out == NULL) {
		return false;
	}
	st->active = false;
	st->seq++;
	st->total_wakes++;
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
	out->total_wakes = st->total_wakes;
	hakios_sleep_top_reasons(st->reason_counts, out->top_reason, out->top_count);
	out->psci_ok = psci_ok >= st->psci_ok_start ? psci_ok - st->psci_ok_start : 0;
	out->psci_fail = psci_fail >= st->psci_fail_start ? psci_fail - st->psci_fail_start : 0;
	out->wfi = wfi >= st->wfi_start ? wfi - st->wfi_start : 0;
	out->ddr_floor = ddr_floor;
	out->tcs_ok = tcs_ok;
	if (st->bat_start.valid && bat_end != NULL && bat_end->valid) {
		out->bat_valid = true;
		out->soc_start_tenths = st->bat_start.soc_tenths;
		out->soc_end_tenths = bat_end->soc_tenths;
		out->charge_start_mah = st->bat_start.charge_mah;
		out->charge_end_mah = bat_end->charge_mah;
		out->mah_drop = (st->bat_start.charge_mah >= 0 && bat_end->charge_mah >= 0) ?
		    st->bat_start.charge_mah - bat_end->charge_mah : 0;
		out->mv_start = st->bat_start.voltage_mv;
		out->mv_end = bat_end->voltage_mv;
		out->external = st->bat_start.external || bat_end->external;
		if (st->current_samples) {
			out->avg_ma = (int32_t)(st->current_sum / st->current_samples);
			out->avg_ma_samples = st->current_samples;
		} else if (out->asleep_ms >= 60000ULL && st->bat_start.charge_mah >= 0 && bat_end->charge_mah >= 0) {
			out->avg_ma = (int32_t)(-((int64_t)out->mah_drop * 3600000LL) / (int64_t)out->asleep_ms);
			out->avg_ma_samples = 0;
		} else {
			out->avg_ma = bat_end->current_ma;
			out->avg_ma_samples = 0;
		}
	} else {
		out->bat_valid = false;
		out->soc_start_tenths = -1;
		out->soc_end_tenths = -1;
		out->charge_start_mah = -1;
		out->charge_end_mah = -1;
		out->mah_drop = 0;
		out->avg_ma = 0;
		out->avg_ma_samples = 0;
		out->mv_start = -1;
		out->mv_end = -1;
		out->external = false;
	}
	return true;
}

static inline bool
hakios_sleep_state_exit(struct hakios_sleep_stats *st, uint64_t now_ns,
    uint64_t psci_ok, uint64_t psci_fail, uint64_t wfi,
    bool ddr_floor, bool tcs_ok, struct hakios_sleep_summary *out)
{
	return hakios_sleep_state_exit_bat(st, now_ns, psci_ok, psci_fail, wfi,
	    ddr_floor, tcs_ok, NULL, out);
}

static inline int
hakios_sleep_format_summary(const struct hakios_sleep_summary *s, char *buf, size_t size)
{
	char top[64];
	char bat[128];

	if (s == NULL || buf == NULL || size == 0) {
		return 0;
	}
	if (s->top_count[1] > 0) {
		snprintf(top, sizeof(top), "%s:%u,%s:%u",
		    hakios_wake_reason_name(s->top_reason[0]), s->top_count[0],
		    hakios_wake_reason_name(s->top_reason[1]), s->top_count[1]);
	} else if (s->top_count[0] > 0) {
		snprintf(top, sizeof(top), "%s:%u",
		    hakios_wake_reason_name(s->top_reason[0]), s->top_count[0]);
	} else {
		snprintf(top, sizeof(top), "none");
	}
	if (s->bat_valid) {
		int32_t s0 = s->soc_start_tenths >= 0 ? s->soc_start_tenths : 0;
		int32_t s1 = s->soc_end_tenths >= 0 ? s->soc_end_tenths : 0;
		snprintf(bat, sizeof(bat), "soc=%d.%d->%d.%d%% mah=%d->%d(drop=%d) avg=%dmA(%u) mv=%d->%d ext=%u",
		    s0 / 10, s0 % 10, s1 / 10, s1 % 10,
		    s->charge_start_mah, s->charge_end_mah, s->mah_drop,
		    s->avg_ma, s->avg_ma_samples, s->mv_start, s->mv_end,
		    s->external ? 1u : 0u);
	} else {
		snprintf(bat, sizeof(bat), "bat=n/a");
	}
	return snprintf(buf, size,
	    "sleep_key: sleep #%u woke after %llu ms (reason=%s count=%u wakes=%u top=%s, %s, psci=%llu fail=%llu wfi=%llu, ddr=%s tcs=%s)\n",
	    s->seq, (unsigned long long)s->asleep_ms,
	    hakios_wake_reason_name(s->reason), s->reason_count, s->total_wakes, top, bat,
	    (unsigned long long)s->psci_ok, (unsigned long long)s->psci_fail,
	    (unsigned long long)s->wfi,
	    s->ddr_floor ? "floor" : "active",
	    s->tcs_ok ? "armed" : "off");
}

#endif
