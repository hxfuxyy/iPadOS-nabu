#ifndef HAKIOS_CAPTURE_TIMING_H
#define HAKIOS_CAPTURE_TIMING_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define HAKIOS_NSEC_PER_SEC             1000000000ll
#define HAKIOS_AUDIO_GAP_NS             (200 * 1000000ll)

struct hakios_audio_timeline {
	uintptr_t clock;
	int64_t epoch;
	bool started;
	uint32_t rate;
	int64_t anchor_ns;
	uint64_t frames;
	int64_t end_ns;
	uint64_t reanchors;
};

static inline void
hakios_audio_timeline_clock(struct hakios_audio_timeline *t, uintptr_t clock, int64_t epoch)
{
	if (t->clock != clock || t->epoch != epoch) {
		*t = (struct hakios_audio_timeline){ .clock = clock, .epoch = epoch };
	}
}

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

#endif
