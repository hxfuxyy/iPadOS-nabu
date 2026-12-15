#ifndef HAKIOS_CAPTURE_TIMING_H
#define HAKIOS_CAPTURE_TIMING_H

#include <stdbool.h>
#include <stdint.h>

#define HAKIOS_APPLE_HOST_HZ            24000000ull
#define HAKIOS_NSEC_PER_SEC             1000000000ll
#define HAKIOS_PTS_PAST_NS              (5 * HAKIOS_NSEC_PER_SEC)
#define HAKIOS_PTS_FUTURE_NS            (250 * 1000000ll)
#define HAKIOS_AUDIO_GAP_NS             (200 * 1000000ll)

enum hakios_pts_domain {
	HAKIOS_PTS_HOST = 0,
	HAKIOS_PTS_APPLE_BASE = 1,
	HAKIOS_PTS_UNKNOWN = 2,
};

static inline int64_t
hakios_ticks_to_ns(uint64_t ticks, uint32_t numer, uint32_t denom)
{
	if (numer == 0 || denom == 0) {
		return (int64_t)ticks;
	}
	return (int64_t)((unsigned __int128)ticks * numer / denom);
}

static inline uint64_t
hakios_ns_to_ticks(int64_t ns, uint32_t numer, uint32_t denom)
{
	if (ns <= 0) {
		return 0;
	}
	if (numer == 0 || denom == 0) {
		return (uint64_t)ns;
	}
	return (uint64_t)((unsigned __int128)ns * denom / numer);
}

static inline uint64_t
hakios_tick_hz(uint32_t numer, uint32_t denom)
{
	if (numer == 0 || denom == 0) {
		return HAKIOS_APPLE_HOST_HZ;
	}
	return (uint64_t)((unsigned __int128)HAKIOS_NSEC_PER_SEC * denom / numer);
}

static inline int64_t
hakios_apple_base_to_host_ns(int64_t ns, uint32_t numer, uint32_t denom)
{
	if (numer == 0 || denom == 0) {
		return ns;
	}
	__int128 scaled = (__int128)ns * 3 * numer;

	return (int64_t)(scaled / ((__int128)125 * denom));
}

static inline bool
hakios_pts_plausible(int64_t pts_ns, int64_t now_ns)
{
	return pts_ns >= now_ns - HAKIOS_PTS_PAST_NS && pts_ns <= now_ns + HAKIOS_PTS_FUTURE_NS;
}

static inline enum hakios_pts_domain
hakios_pts_domain_of(int64_t pts_ns, int64_t now_ns, uint32_t numer, uint32_t denom)
{
	if (hakios_pts_plausible(pts_ns, now_ns)) {
		return HAKIOS_PTS_HOST;
	}
	if (hakios_pts_plausible(hakios_apple_base_to_host_ns(pts_ns, numer, denom), now_ns)) {
		return HAKIOS_PTS_APPLE_BASE;
	}
	return HAKIOS_PTS_UNKNOWN;
}

static inline int64_t
hakios_pts_to_host_ns(int64_t pts_ns, enum hakios_pts_domain domain, uint32_t numer, uint32_t denom)
{
	return domain == HAKIOS_PTS_APPLE_BASE ? hakios_apple_base_to_host_ns(pts_ns, numer, denom) : pts_ns;
}

struct hakios_audio_timeline {
	bool started;
	uint32_t rate;
	int64_t anchor_ns;
	uint64_t frames;
	int64_t end_ns;
	uint64_t reanchors;
};

static inline int64_t
hakios_frames_to_ns(uint64_t frames, uint32_t rate)
{
	return rate == 0 ? 0 : (int64_t)((unsigned __int128)frames * HAKIOS_NSEC_PER_SEC / rate);
}

static inline int64_t
hakios_audio_timeline_place(struct hakios_audio_timeline *t, uint32_t frames, uint32_t rate, int64_t now_ns,
    bool *reanchored)
{
	int64_t duration = hakios_frames_to_ns(frames, rate);
	int64_t pts;
	bool moved = false;

	if (!t->started || rate != t->rate) {
		moved = t->started;
		t->started = true;
		t->rate = rate;
		t->frames = 0;
		t->anchor_ns = now_ns - duration;
		if (moved && t->anchor_ns < t->end_ns) {
			t->anchor_ns = t->end_ns;
		}
	}
	pts = t->anchor_ns + hakios_frames_to_ns(t->frames, rate);
	if (now_ns - (pts + duration) > HAKIOS_AUDIO_GAP_NS) {
		t->anchor_ns = now_ns - duration;
		t->frames = 0;
		pts = t->anchor_ns;
		moved = true;
	}
	t->frames += frames;
	t->end_ns = pts + duration;
	if (moved) {
		t->reanchors++;
	}
	if (reanchored != NULL) {
		*reanchored = moved;
	}
	return pts;
}

struct hakios_video_timeline {
	int64_t last_ns;
	bool started;
};

static inline int64_t
hakios_video_timeline_place(struct hakios_video_timeline *t, int64_t pts_ns, bool *bumped)
{
	bool moved = false;

	if (t->started && pts_ns <= t->last_ns) {
		pts_ns = t->last_ns + 1000;
		moved = true;
	}
	t->started = true;
	t->last_ns = pts_ns;
	if (bumped != NULL) {
		*bumped = moved;
	}
	return pts_ns;
}

#endif
