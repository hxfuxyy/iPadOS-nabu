#ifndef HAKIOS_DISPLAY_POWER_H
#define HAKIOS_DISPLAY_POWER_H

#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <stdbool.h>
#include <stdint.h>

#include "sleep_core.h"

extern int hakios_display_wake_event;
bool hakios_display_dark(void);
bool hakios_audio_busy(void);
void hakios_audio_activity(void);
void hakios_audio_session(unsigned route, bool running);

static inline bool
hakios_audio_idle_dark(void)
{
	return hakios_display_dark() && !hakios_audio_busy();
}

static inline void
hakios_audio_idle_sleep_ms(uint32_t ms)
{
	assert_wait_timeout(&hakios_display_wake_event, THREAD_UNINT, ms, NSEC_PER_MSEC);
	if (!hakios_audio_idle_dark()) {
		clear_wait(current_thread(), THREAD_AWAKENED);
		return;
	}
	thread_block(THREAD_CONTINUE_NULL);
}
bool hakios_display_scanout_suspended(void);
uint32_t hakios_display_sleep_generation(void);
void hakios_display_wait_scanout(void);
void hakios_sleep_note_current(int32_t ma);
void hakios_sleep_note_wake(uint32_t reason);

static inline void
hakios_display_wait_wake(void)
{
	while (hakios_display_dark()) {
		assert_wait(&hakios_display_wake_event, THREAD_UNINT);
		if (!hakios_display_dark()) {
			clear_wait(current_thread(), THREAD_AWAKENED);
			break;
		}
		thread_block(THREAD_CONTINUE_NULL);
	}
}

static inline void
hakios_display_sleep_ms(uint32_t ms)
{
	bool dark = hakios_display_dark();

	assert_wait_timeout(&hakios_display_wake_event, THREAD_UNINT, ms, NSEC_PER_MSEC);
	if (dark && !hakios_display_dark()) {
		clear_wait(current_thread(), THREAD_AWAKENED);
		return;
	}
	thread_block(THREAD_CONTINUE_NULL);
}

#endif
