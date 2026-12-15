#ifndef HAKIOS_AUDIO_ZERO_STAMP_H
#define HAKIOS_AUDIO_ZERO_STAMP_H

#include <stdint.h>

struct hakios_zero_stamp {
	uint64_t periods;
	uint64_t residue;
	uint64_t host;
};

static inline void
hakios_zero_stamp_advance(struct hakios_zero_stamp *z, uint64_t completed, uint64_t host_time, uint32_t period,
    double ticks_per_frame)
{
	uint64_t frames = completed + z->residue;
	uint64_t back;

	z->periods += frames / period;
	z->residue = frames % period;
	back = (uint64_t)((double)z->residue * ticks_per_frame + 0.5);
	z->host = host_time > back ? host_time - back : host_time;
}

static inline double
hakios_zero_stamp_ticks_per_frame(uint64_t host_from, uint64_t host_to, uint64_t sample_from, uint64_t sample_to)
{
	if (sample_to <= sample_from || host_to <= host_from) {
		return 0;
	}
	return (double)(host_to - host_from) / (double)(sample_to - sample_from);
}

#endif
