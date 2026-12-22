#ifndef HAKIOS_MIC_BEAM_DELAY_H
#define HAKIOS_MIC_BEAM_DELAY_H

#include <stddef.h>
#include <stdint.h>

#define HAKIOS_MIC_BEAM_DELAY_SAMPLES 3u

struct hakios_mic_beam_delay {
	int16_t history[HAKIOS_MIC_BEAM_DELAY_SAMPLES];
	uint32_t pos;
};

static inline void
hakios_mic_beam_delay_reset(struct hakios_mic_beam_delay *state)
{
	for (uint32_t i = 0; i < HAKIOS_MIC_BEAM_DELAY_SAMPLES; i++) {
		state->history[i] = 0;
	}
	state->pos = 0;
}

static inline void
hakios_mic_beam_delay_expand(struct hakios_mic_beam_delay *state, const int16_t *mono, int16_t *interleaved,
    uint32_t frames, uint32_t channels)
{
	(void)state;
	for (uint32_t i = 0; i < frames; i++) {
		interleaved[i * channels] = mono[i];
		for (uint32_t c = 1; c < channels; c++) {
			interleaved[i * channels + c] = 0;
		}
	}
}

#endif
