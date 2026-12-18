/*
 * The speakers' guard: what samples pass through on their way to the two amplifiers
 * (bsd/dev/board/sound.c's feeder), in place of the speaker protection Android runs in the audio
 * DSP.
 *
 * Under Android the DSP runs Awinic's algorithm (SKTune, "aw882xx_rx_switch") with per-speaker
 * calibration and current/voltage feedback. None of that runs here and the speakers' parameters are
 * unknown (the readable Android files have none; the device tree gives 4 to 9 ohms of calibrated
 * resistance). So the guard holds levels to what is safe for small phone speakers in general,
 * measured from the samples and the amplifiers' level, well under Android's maximum:
 *
 *   high-pass  second-order Butterworth at 200 Hz: below resonance (several hundred Hz) a phone
 *              speaker gives almost nothing, and the signal there only moves the cone and heats the coil
 *   power      power at the speaker averaged over 0.2 s (cone and coil), 3 s (voice coil heating) and
 *              60 s (magnet and frame); the level is turned down so none exceeds its limit: 3, 6 and
 *              9 dB under a full-scale sine at Android's level. Ordinary loudness never gets near; a
 *              sustained full-scale tone is cut to the first at once, the second after seconds, the
 *              third over a minute, and recovers as the averages fall. They keep falling while the
 *              amplifiers are off.
 *   peaks      no sample above 3 dB under full scale at Android's level: a limiter that acts at the
 *              sample that would exceed it and releases with a 43 ms time constant
 *   monitor    further reduction requested by the amplifiers' watch (board/speaker.c: Android's
 *              table for a cold amplifier, and a low battery)
 *
 * First a gain (sound_gain, at most 12 dB): Darwin's processing for the iPhone X speaker keeps a
 * full-scale tone 12.6 to 14.3 dB under full scale at top volume, so without it Darwin would stay
 * that much under Android. What it pushes over full scale is held by the peak limiter, never
 * clipped.
 *
 * Limits are relative to the speakers: full scale at Android's level (the loudest ever set) is 0
 * dB. With the amplifiers turned down (sound_below) the guard acts correspondingly later. Integer
 * arithmetic only (kernel threads do no floating point); fractions are Q30 unless stated.
 *
 * One caller at a time (the feeder); hakios_guard_attenuation() and hakios_guard_monitor() may be
 * called from another thread.
 */
#include <stdbool.h>
#include <stdint.h>
#include <sys/board/audio.h>

#define ONE                     (1ll << 30)
#define FULL_SCALE              32768

/* The limits, in eighths of a dB under full scale at Android's level (powers: under a full-scale square wave's) */
#define PEAK_LIMIT              (3 * 8)
#define RMS_LIMIT               (6 * 8)
#define FAST_LIMIT              (9 * 8)
#define SLOW_LIMIT              (12 * 8)
/* ... and the averages' time constants, in frames (48 kHz) */
#define RMS_FRAMES              9600
#define FAST_FRAMES             144000
#define SLOW_FRAMES             2880000
#define RELEASE_SHIFT           11
#define MAX_FRAMES              1024

/* 10^(-n/160), n = 0..47, in Q30: an attenuation of n eighths of a dB, as a factor of amplitude */
static const uint32_t eighths[48] = {
	1073741824, 1058400094, 1043277569, 1028371116, 1013677647, 999194121, 984917536, 970844937, 956973408, 943300077,
	929822112, 916536722, 903441154, 890532697, 877808678, 865266461, 852903448, 840717079, 828704830, 816864213,
	805192776, 793688102, 782347808, 771169545, 760150998, 749289885, 738583957, 728030996, 717628817, 707375265,
	697268218, 687305580, 677485290, 667805313, 658263644, 648858308, 639587356, 630448869, 621440953, 612561743,
	603809400, 595182112, 586678091, 578295576, 570032831, 561888146, 553859832, 545946228,
};
#define SIX_DB                  538145694

/* the high-pass filter, 200 Hz at 48 kHz, Q = 1/sqrt(2): b0, b1, b2, a1, a2 in Q30 (RBJ's cookbook) */
static const int64_t hpf_b0 = 1054047540, hpf_b1 = -2108095079, hpf_b2 = 1054047540;
static const int64_t hpf_a1 = -2107733822, hpf_a2 = 1034714513;

static struct {
	bool hpf;
	uint64_t gain;
	volatile uint32_t attenuation;
	volatile uint32_t monitor;
	int64_t x1[2], x2[2], y1[2], y2[2];
	uint64_t rms[2], fast[2], slow[2];
	uint64_t level;
	uint64_t envelope;
	struct hakios_guard_report report;
} guard = { .hpf = true, .attenuation = HAKIOS_GUARD_SILENT, .gain = ONE, .level = ONE, .report = { .least_gain = ONE, .least_peak_gain = 65536 } };

static int32_t work[2 * MAX_FRAMES];

/* 10^(-n/160) in Q30: n eighths of a dB under, as a factor of amplitude */
static uint64_t
amplitude(uint32_t n)
{
	uint64_t value = eighths[n % 48];

	for (uint32_t i = 0; i < n / 48 && value != 0; i++) {
		value = value * SIX_DB >> 30;
	}
	return value;
}

static uint64_t
isqrt(uint64_t value)
{
	uint64_t root = 0, bit = 1ull << 62;

	while (bit > value) {
		bit >>= 2;
	}
	while (bit != 0) {
		if (value >= root + bit) {
			value -= root + bit;
			root = (root >> 1) + bit;
		} else {
			root >>= 1;
		}
		bit >>= 2;
	}
	return root;
}

/* how much of `limit' a power is, as the square of the gain that would bring it down to it (Q30, at most 1) */
static uint64_t
headroom(uint64_t power, uint64_t limit)
{
	if (power <= limit) {
		return ONE;
	}
	return (limit << 30) / power;
}

void
hakios_guard_configure(bool hpf, uint32_t gain)
{
	guard.hpf = hpf;

	guard.gain = (1ull << 60) / amplitude(gain > HAKIOS_GUARD_MAX_GAIN ? HAKIOS_GUARD_MAX_GAIN : gain);
}

void
hakios_guard_attenuation(uint32_t below)
{
	guard.attenuation = below;
}

void
hakios_guard_monitor(uint32_t below)
{
	guard.monitor = below;
}

static void
block(int16_t *frames, uint32_t count)
{
	uint32_t attenuation = guard.attenuation;
	struct hakios_guard_report *r = &guard.report;
	uint64_t to_speaker = attenuation == HAKIOS_GUARD_SILENT ? 0 : amplitude(2 * attenuation);
	uint64_t sum[2] = { 0, 0 }, g2 = ONE, g, start = guard.level, ceiling;
	uint32_t binding = 0;

	for (uint32_t i = 0; i < 2 * count; i++) {
		unsigned c = i & 1;
		int64_t x = (int64_t)frames[i] * (int64_t)guard.gain >> 22, y;
		uint32_t level = frames[i] < 0 ? (uint32_t)-frames[i] : (uint32_t)frames[i];

		if (level > r->peak_in) {
			r->peak_in = level;
		}
		if (guard.hpf) {
			y = (hpf_b0 * x + hpf_b1 * guard.x1[c] + hpf_b2 * guard.x2[c] - hpf_a1 * guard.y1[c] - hpf_a2 * guard.y2[c]) >> 30;
			guard.x2[c] = guard.x1[c];
			guard.x1[c] = x;
			guard.y2[c] = guard.y1[c];
			guard.y1[c] = y;
		} else {
			y = x;
		}
		work[i] = (int32_t)((y + 128) >> 8);
		sum[c] += (uint64_t)((int64_t)work[i] * work[i]);
	}

	for (unsigned c = 0; c < 2; c++) {
		uint64_t power = (uint64_t)((unsigned __int128)(sum[c] / count) * to_speaker >> 30), h;

		guard.rms[c] = (uint64_t)((int64_t)guard.rms[c] + ((int64_t)power - (int64_t)guard.rms[c]) * count / RMS_FRAMES);
		guard.fast[c] = (uint64_t)((int64_t)guard.fast[c] + ((int64_t)power - (int64_t)guard.fast[c]) * count / FAST_FRAMES);
		guard.slow[c] = (uint64_t)((int64_t)guard.slow[c] + ((int64_t)power - (int64_t)guard.slow[c]) * count / SLOW_FRAMES);
		if ((h = headroom(guard.rms[c], amplitude(2 * RMS_LIMIT))) < g2) {
			g2 = h;
			binding = 1;
		}
		if ((h = headroom(guard.fast[c], amplitude(2 * FAST_LIMIT))) < g2) {
			g2 = h;
			binding = 2;
		}
		if ((h = headroom(guard.slow[c], amplitude(2 * SLOW_LIMIT))) < g2) {
			g2 = h;
			binding = 3;
		}
	}
	g = isqrt(g2 << 30) * amplitude(guard.monitor) >> 30;
	if (g > ONE) {
		g = ONE;
	}
	r->blocks++;
	if (binding == 1) {
		r->rms_blocks++;
	} else if (binding == 2) {
		r->fast_blocks++;
	} else if (binding == 3) {
		r->slow_blocks++;
	}
	if (g < r->least_gain) {
		r->least_gain = g;
	}

	ceiling = FULL_SCALE - 1;
	if (attenuation != HAKIOS_GUARD_SILENT && attenuation < PEAK_LIMIT) {
		ceiling = (uint64_t)FULL_SCALE * amplitude(PEAK_LIMIT - attenuation) >> 30;
	}
	for (uint32_t f = 0; f < count; f++) {
		uint64_t gain = (uint64_t)((int64_t)start + ((int64_t)g - (int64_t)start) * (int64_t)(f + 1) / (int64_t)count);
		int64_t y[2];
		uint64_t level, peak_gain = 65536;

		for (unsigned c = 0; c < 2; c++) {
			y[c] = (int64_t)work[2 * f + c] * (int64_t)gain >> 30;
		}
		level = (uint64_t)(y[0] < 0 ? -y[0] : y[0]);
		if ((uint64_t)(y[1] < 0 ? -y[1] : y[1]) > level) {
			level = (uint64_t)(y[1] < 0 ? -y[1] : y[1]);
		}
		guard.envelope -= guard.envelope >> RELEASE_SHIFT;
		if (level << 16 > guard.envelope) {
			guard.envelope = level << 16;
		}
		if (guard.envelope > ceiling << 16) {
			peak_gain = (ceiling << 32) / guard.envelope;
			r->limited_frames++;
			if (peak_gain < r->least_peak_gain) {
				r->least_peak_gain = (uint32_t)peak_gain;
			}
		}
		for (unsigned c = 0; c < 2; c++) {
			int64_t out = y[c] * (int64_t)peak_gain >> 16;
			uint32_t magnitude;

			out = out > FULL_SCALE - 1 ? FULL_SCALE - 1 : out < -FULL_SCALE ? -FULL_SCALE : out;
			frames[2 * f + c] = (int16_t)out;
			magnitude = (uint32_t)(out < 0 ? -out : out);
			if (magnitude > r->peak_out) {
				r->peak_out = magnitude;
			}
		}
	}
	guard.level = g;
	r->gain = g;
	r->rms = guard.rms[0] > guard.rms[1] ? guard.rms[0] : guard.rms[1];
	r->fast = guard.fast[0] > guard.fast[1] ? guard.fast[0] : guard.fast[1];
	r->slow = guard.slow[0] > guard.slow[1] ? guard.slow[0] : guard.slow[1];
}

void
hakios_guard_process(int16_t *frames, uint32_t count)
{
	while (count > 0) {
		uint32_t n = count < MAX_FRAMES ? count : MAX_FRAMES;

		block(frames, n);
		frames += 2 * n;
		count -= n;
	}
}

/* What has happened since the last call (and the averages and the gain as they are now). */
void
hakios_guard_take_report(struct hakios_guard_report *report)
{
	*report = guard.report;
	guard.report = (struct hakios_guard_report){ .least_gain = ONE, .least_peak_gain = 65536 };
}

/* 10 log10 of a Q30 ratio, in tenths of a dB (for what is said) */
int
hakios_guard_decibels(uint64_t ratio)
{
	static const uint16_t fraction[17] = {
		0, 5732, 11136, 16248, 21098, 25711, 30109, 34312, 38336, 42196, 45904, 49472, 52911, 56229, 59434, 62534, 65535,
	};
	int64_t log2;
	unsigned top = 63;

	if (ratio == 0) {
		return -999;
	}
	while (!(ratio >> top)) {
		top--;
	}
	{
		uint64_t mantissa = top >= 16 ? ratio >> (top - 16) : ratio << (16 - top);
		unsigned index = (unsigned)(mantissa >> 12) & 15, within = (unsigned)mantissa & 4095;

		log2 = ((int64_t)top - 30) * 65536 + fraction[index] + (int64_t)(fraction[index + 1] - fraction[index]) * within / 4096;
	}
	return (int)(log2 * 30103 / 65536 / 1000);
}
