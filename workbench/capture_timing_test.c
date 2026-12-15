/* Host tests for the capture timestamp conversions of components/camera (capture_timing.h). */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../components/audio/audio_zero_stamp.h"
#include "../components/camera/src/capture_timing.h"

static unsigned failures;

#define CHECK(cond, ...)                                                                \
	do {                                                                            \
		if (!(cond)) {                                                          \
			failures++;                                                     \
			printf("FAIL %s:%d: ", __FILE__, __LINE__);                     \
			printf(__VA_ARGS__);                                            \
			printf("\n");                                                   \
		}                                                                       \
	} while (0)

#define MS 1000000ll
#define SEC 1000000000ll

static int64_t
diff(int64_t a, int64_t b)
{
	return a > b ? a - b : b - a;
}

static void
test_timebase(void)
{
	CHECK(hakios_tick_hz(625, 12) == 19200000ull, "19.2 MHz from 625/12: %llu", (unsigned long long)hakios_tick_hz(625, 12));
	CHECK(hakios_tick_hz(125, 3) == 24000000ull, "24 MHz from 125/3");
	CHECK(hakios_ticks_to_ns(6198688794ull, 625, 12) == 322848374687ll, "DMA host ticks at 19.2 MHz: %lld",
	    (long long)hakios_ticks_to_ns(6198688794ull, 625, 12));
	CHECK(hakios_ticks_to_ns(19200000ull * 60, 625, 12) == 60 * SEC, "a minute of ticks");
	CHECK(hakios_ns_to_ticks(60 * SEC, 625, 12) == 19200000ull * 60, "a minute back to ticks");
	CHECK(hakios_ticks_to_ns(48000ull * 400, 625, 12) == SEC, "400 ticks a frame at 48 kHz");
	CHECK(hakios_ticks_to_ns(1ull << 62, 625, 12) > 0, "no overflow for large tick counts");
}

static void
test_apple_base(void)
{
	uint64_t ticks = 6198688794ull;
	int64_t honest = hakios_ticks_to_ns(ticks, 625, 12);
	int64_t wrong = hakios_ticks_to_ns(ticks, 125, 3);

	CHECK(diff(hakios_apple_base_to_host_ns(wrong, 625, 12), honest) <= 1, "24 MHz seconds back to host: %lld vs %lld",
	    (long long)hakios_apple_base_to_host_ns(wrong, 625, 12), (long long)honest);
	CHECK(hakios_apple_base_to_host_ns(wrong, 125, 3) == wrong, "nothing to undo on a 24 MHz timebase");
	CHECK(diff(hakios_apple_base_to_host_ns(258521000000ll, 625, 12), 323151250000ll) <= 1,
	    "n27-t6b-keep.log:5499's 258.521 s is 323.151 s of host time");
}

static void
test_domain(void)
{
	int64_t now = 323200 * MS;

	CHECK(hakios_pts_domain_of(323151 * MS, now, 625, 12) == HAKIOS_PTS_HOST, "host PTS kept");
	CHECK(hakios_pts_domain_of(258521 * MS, now, 625, 12) == HAKIOS_PTS_APPLE_BASE, "24 MHz PTS found");
	CHECK(diff(hakios_pts_to_host_ns(258521 * MS, HAKIOS_PTS_APPLE_BASE, 625, 12), 323151250 * 1000ll) <= 1,
	    "24 MHz PTS converted");
	CHECK(hakios_pts_domain_of(192250 * MS, now, 625, 12) == HAKIOS_PTS_UNKNOWN, "0.6x audio PTS is neither");
	CHECK(hakios_pts_domain_of(258521 * MS, 258600 * MS, 125, 3) == HAKIOS_PTS_HOST, "24 MHz system: host");
	CHECK(hakios_pts_domain_of(now + 300 * MS, now, 625, 12) == HAKIOS_PTS_UNKNOWN, "future PTS refused");
	CHECK(hakios_pts_domain_of(now - 4 * SEC, now, 625, 12) == HAKIOS_PTS_HOST, "encoder latency allowed");
}

static void
test_audio_timeline(void)
{
	struct hakios_audio_timeline t = { 0 };
	int64_t now = 320400 * MS, last_end = 0, first;
	bool moved = true;
	uint64_t total = 0;

	first = hakios_audio_timeline_place(&t, 960, 48000, now, &moved);
	CHECK(!moved && first == now - 20 * MS, "first buffer ends now: %lld", (long long)(now - first));
	last_end = first + 20 * MS;
	total = 960;
	for (int i = 1; i < 3000; i++) {
		int64_t jitter = (i % 7) * MS;
		int64_t pts;

		now += 20 * MS;
		pts = hakios_audio_timeline_place(&t, 960, 48000, now + jitter, &moved);
		CHECK(!moved && pts == last_end, "buffer %d contiguous: %lld vs %lld", i, (long long)pts, (long long)last_end);
		last_end = pts + 20 * MS;
		total += 960;
	}
	CHECK(last_end - first == hakios_frames_to_ns(total, 48000), "60 s of samples span 60 s: %lld",
	    (long long)(last_end - first));
	CHECK(diff(last_end, now) <= 20 * MS, "still on the host clock after 60 s: %lld", (long long)(now - last_end));

	now += SEC;
	int64_t after_gap = hakios_audio_timeline_place(&t, 960, 48000, now, &moved);
	CHECK(moved && after_gap == now - 20 * MS && after_gap >= last_end, "a gap moves the timeline forward");
	CHECK(t.reanchors == 1, "one re-anchor: %llu", (unsigned long long)t.reanchors);
	last_end = after_gap + 20 * MS;

	int64_t early = hakios_audio_timeline_place(&t, 480, 48000, now - 15 * MS, &moved);
	CHECK(!moved && early == last_end, "an early burst stays contiguous");
	last_end = early + 10 * MS;

	int64_t rate_change = hakios_audio_timeline_place(&t, 441, 44100, now - 30 * MS, &moved);
	CHECK(moved && rate_change >= last_end, "a rate change never goes back: %lld vs %lld", (long long)rate_change,
	    (long long)last_end);
}

static void
test_video_timeline(void)
{
	struct hakios_video_timeline t = { 0 };
	bool bumped = true;

	CHECK(hakios_video_timeline_place(&t, 100 * MS, &bumped) == 100 * MS && !bumped, "first frame kept");
	CHECK(hakios_video_timeline_place(&t, 166 * MS, &bumped) == 166 * MS && !bumped, "later frame kept");
	CHECK(hakios_video_timeline_place(&t, 166 * MS, &bumped) > 166 * MS && bumped, "equal frame moved forward");
	CHECK(hakios_video_timeline_place(&t, 120 * MS, &bumped) > 166 * MS && bumped, "older frame moved forward");
}

static void
test_zero_stamp(void)
{
	struct hakios_zero_stamp z = { .periods = 1, .residue = 0, .host = 6164446629ull };
	uint64_t host = z.host;
	const double tpf = 400.0;

	for (int i = 0; i < 50; i++) {
		host += 960 * 400;
		hakios_zero_stamp_advance(&z, 960, host, 960, tpf);
	}
	CHECK(z.periods == 51 && z.residue == 0 && z.host == host, "whole periods: %llu", (unsigned long long)z.periods);
	host += 1024 * 400;
	hakios_zero_stamp_advance(&z, 1024, host, 960, tpf);
	CHECK(z.periods == 52 && z.residue == 64 && z.host == host - 64 * 400, "a 1024-frame period keeps 64: %llu %llu",
	    (unsigned long long)z.residue, (unsigned long long)(host - z.host));
	for (int i = 0; i < 14; i++) {
		host += 1024 * 400;
		hakios_zero_stamp_advance(&z, 1024, host, 960, tpf);
	}
	CHECK(z.periods * 960 + z.residue == 52 * 960 + 64 + 14 * 1024, "no frame lost: %llu",
	    (unsigned long long)(z.periods * 960 + z.residue));
	CHECK(hakios_zero_stamp_ticks_per_frame(6164446629ull, z.host, 960, z.periods * 960) == 400.0,
	    "sample and host stay paired: %.4f", hakios_zero_stamp_ticks_per_frame(6164446629ull, z.host, 960, z.periods * 960));
	CHECK(hakios_zero_stamp_ticks_per_frame(6164446629ull, 6172891002ull, 960, 22080) > 399.0 &&
	    hakios_zero_stamp_ticks_per_frame(6164446629ull, 6172891002ull, 960, 22080) < 401.0,
	    "n27-t6b-keep.log:5428/5459 mic DMA runs at 400 ticks a frame (19.2 MHz)");
}

int
main(void)
{
	test_zero_stamp();
	test_timebase();
	test_apple_base();
	test_domain();
	test_audio_timeline();
	test_video_timeline();
	if (failures != 0) {
		printf("capture_timing_test: %u failures\n", failures);
		return 1;
	}
	printf("capture_timing_test: ok\n");
	return 0;
}
