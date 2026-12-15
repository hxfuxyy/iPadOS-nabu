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
	for (uint32_t i = 0; i < frames; i++) {
		int16_t cur = mono[i];
		int16_t delayed = state->history[state->pos];

		state->history[state->pos] = cur;
		state->pos = (state->pos + 1u) % HAKIOS_MIC_BEAM_DELAY_SAMPLES;
		interleaved[i * channels] = cur;
		for (uint32_t c = 1; c < channels; c++) {
			interleaved[i * channels + c] = delayed;
		}
	}
}

#endif
