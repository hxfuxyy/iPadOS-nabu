/*
 * The queue between the touch and key drivers and Darwin (drivers/board/input.c, /dev/hakios-touch),
 * run as a host program: what a driver posts reaches a reader whole and in order, a queue nobody reads
 * keeps the newest, and the way out of a run with five fingers held is a driver's fingers' alone -- a
 * program that writes samples to the device (inject.c does) cannot end the run with them.
 *
 *   input_queue_test SCENARIO      one scenario a process: the driver keeps its state in statics
 */
#include <unistd.h>

#include "fakekernel.h"
#include <sys/board/input.h>

extern char log_text[];

/* what the driver calls on the way out */
static volatile unsigned returned, gpu_stopped;
void loader_return(void) { returned++; }
void hakios_adreno_stop(void) { gpu_stopped++; }
void hakios_end_run(const char *reason) { (void)reason; hakios_adreno_stop(); loader_return(); }
void hakios_touch_post(uint32_t type, uint32_t finger, uint32_t x, uint32_t y);
void hakios_input_init(void);

/* (the loader's log, where the latency lines go, is the fake kernel's loader_log_line: kept where
 * logged() looks) */

/* (the kernel's printf takes %llu for a uint64_t, which on this host is an unsigned long of the same size) */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat"
#include "board/input.c"
#pragma GCC diagnostic pop

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

#define WAIT_FOR(cond, ms) do { for (int waited = 0; !(cond) && waited < (ms); waited += 5) usleep(5000); } while (0)
#define RECORD          sizeof(struct hakios_touch)
#define NODE            "hakios-touch"

/* n records read by a program, and how many came */
static unsigned
take(struct hakios_touch *out, unsigned n)
{
	size_t done = 0;

	CHECK(fake_dev_pread(NODE, out, n * RECORD, 0, &done) == 0, "a read");
	return (unsigned)(done / RECORD);
}

static int
inject(uint32_t type, uint32_t finger, uint32_t x, uint32_t y)
{
	struct hakios_touch t = { .type = type, .finger = finger, .x = x, .y = y };

	return fake_dev_write(NODE, &t, sizeof(t));
}

/* ---- scenarios ------------------------------------------------------------------------------------ */

/* what is posted arrives whole and in order, with its time; a read takes as many records as it has room for */
static void
in_order(void)
{
	struct hakios_touch got[8];
	uint64_t before;

	hakios_input_init();
	before = mach_absolute_time();
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 0, 100, 200);
	hakios_touch_post(HAKIOS_TOUCH_MOVE, 0, 110, 210);
	hakios_touch_post(HAKIOS_TOUCH_UP, 0, 120, 220);
	CHECK(take(got, 2) == 2, "two records into room for two");
	CHECK(got[0].type == HAKIOS_TOUCH_DOWN && got[0].x == 100 && got[0].y == 200 && got[1].type == HAKIOS_TOUCH_MOVE && got[1].x == 110,
	    "the first two, in order");
	CHECK(got[0].time >= before && got[1].time >= got[0].time && hakios_touch_last >= got[0].time, "with their times");
	CHECK(take(got, 8) == 1 && got[0].type == HAKIOS_TOUCH_UP && got[0].y == 220, "then the third");
	/* a key, as the keys' driver posts one */
	hakios_touch_post(HAKIOS_BUTTON_DOWN, HAKIOS_BUTTON_VOLUME_UP, 0, 0);
	CHECK(take(got, 1) == 1 && got[0].type == HAKIOS_BUTTON_DOWN && got[0].finger == HAKIOS_BUTTON_VOLUME_UP, "a key");
	/* a position past the panel is held at its edge */
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 1, 70000, 1u << 31);
	CHECK(take(got, 1) == 1 && got[0].x == 65535 && got[0].y == 65535, "past the edge: %u, %u", got[0].x, got[0].y);
}

/* nobody reads: the queue keeps the newest 512, and a reader that comes later gets those */
static void
nobody_reads(void)
{
	static struct hakios_touch got[600];
	unsigned n;

	hakios_input_init();
	for (unsigned i = 0; i < 600; i++) {
		hakios_touch_post(HAKIOS_TOUCH_MOVE, 0, i, i);
	}
	n = take(got, 600);
	CHECK(n == 512, "%u records kept", n);
	CHECK(got[0].x == 88 && got[511].x == 599, "the newest: %u to %u", got[0].x, got[511].x);
}

/* a program may write samples, as the window server's injector does; something that is not one is refused */
static void
written_samples(void)
{
	struct hakios_touch got[4], two[2] = { { .type = HAKIOS_TOUCH_DOWN, .x = 5 }, { .type = HAKIOS_TOUCH_UP, .x = 6 } };

	hakios_input_init();
	CHECK(fake_dev_write(NODE, two, sizeof(two)) == 0, "two samples written");
	CHECK(take(got, 4) == 2 && got[0].x == 5 && got[1].x == 6, "and read");
	CHECK(inject(0, 0, 0, 0) == EINVAL && inject(HAKIOS_BUTTON_UP + 1, 0, 0, 0) == EINVAL, "a type there is not: refused");
	CHECK(inject(HAKIOS_BUTTON_DOWN, HAKIOS_BUTTON_LOCK, 0, 0) == 0 && take(got, 4) == 1, "a key, written");
	CHECK(inject(HAKIOS_BUTTON_UP, HAKIOS_BUTTON_LOCK, 0, 0) == 0 && take(got, 4) == 1 && got[0].type == HAKIOS_BUTTON_UP,
	    "and let go: the last of the types, written");
}

/* five of a driver's fingers held for a second and a half end the run: the GPU first, then back to the loader */
static void
five_fingers_end_the_run(void)
{
	hakios_input_init();
	fake_delay_divisor = 2;                 /* 1.5 s: 750 ms here (wide: a busy machine's sleeps overrun) */
	for (unsigned f = 0; f < 5; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 100 * f, 100);
	}
	EVENTUALLY(returned == 1, 3000, "the run ends: %u", returned);
	CHECK(gpu_stopped == 1, "with the GPU given back first");
}

/* ... not if one lifts before the time is up, nor with four */
static void
lifted_in_time(void)
{
	hakios_input_init();
	fake_delay_divisor = 2;                 /* the hold: 750 ms here */
	for (unsigned f = 0; f < 5; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 0, 0);
	}
	usleep(100 * 1000);
	hakios_touch_post(HAKIOS_TOUCH_UP, 3, 0, 0);
	usleep(1200 * 1000);
	CHECK(returned == 0, "one lifted well before the time: nothing ends, long after");
	/* four stay down, a fifth lands again: the time starts over */
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 3, 0, 0);
	usleep(100 * 1000);
	CHECK(returned == 0, "a little after it landed again: not yet");
	EVENTUALLY(returned == 1, 3000, "then the run ends");
}

/* a sixth finger landing while five are held does not put the end off: the time runs from the fifth */
static void
a_sixth_finger_changes_nothing(void)
{
	hakios_input_init();                    /* (the hold: 1.5 s) */
	for (unsigned f = 0; f < 5; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 0, 0);
	}
	usleep(1000 * 1000);
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 5, 0, 0);
	usleep(900 * 1000);                     /* 1.9 s from the fifth; 0.9 s from the sixth */
	CHECK(returned == 1, "the run ended 1.5 s after the fifth finger, not the sixth: %u", returned);
}

/* six held and one lifted: five are still held, and the run ends all the same */
static void
six_and_one_lifted(void)
{
	hakios_input_init();
	fake_delay_divisor = 2;                 /* the hold: 750 ms here */
	for (unsigned f = 0; f < 6; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 0, 0);
	}
	hakios_touch_post(HAKIOS_TOUCH_UP, 5, 0, 0);
	EVENTUALLY(returned == 1, 3000, "five still held: the run ends: %u", returned);
}

/* a finger numbered past the 32 a driver can number is no finger: four and that one do not end the run */
static void
finger_32_is_none(void)
{
	hakios_input_init();
	fake_delay_divisor = 2;
	for (unsigned f = 1; f < 5; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 0, 0);
	}
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 32, 0, 0);
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 33, 0, 0);
	usleep(1500 * 1000);
	CHECK(returned == 0, "four fingers and two that are none: nothing ends");
}

/* fingers a driver says before the input path is set up are counted for nothing, and harm nothing */
static void
fingers_before_the_start(void)
{
	for (unsigned f = 0; f < 5; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 0, 0);
	}
	hakios_input_init();
	fake_delay_divisor = 2;
	usleep(1500 * 1000);
	CHECK(returned == 0, "nothing ends of what came before the start");
}

/* a program writing five fingers down does not end the run */
static void
written_fingers_do_not_count(void)
{
	hakios_input_init();
	fake_delay_divisor = 10;                /* the hold: 150 ms here; waited for many times over */
	for (unsigned f = 0; f < 5; f++) {
		CHECK(inject(HAKIOS_TOUCH_DOWN, f, 0, 0) == 0, "finger %u written", f);
	}
	usleep(500 * 1000);
	CHECK(returned == 0 && gpu_stopped == 0, "three times the hold, and the run goes on");
	/* nor do they add to a driver's: four from a driver and one written */
	for (unsigned f = 0; f < 4; f++) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, f, 0, 0);
	}
	CHECK(inject(HAKIOS_TOUCH_DOWN, 4, 0, 0) == 0, "a fifth written");
	usleep(500 * 1000);
	CHECK(returned == 0, "four of a driver's and one written: the run goes on");
}

/* a read whose buffer stops being writable halfway gets what was moved before it, and no error */
static void
a_fault_halfway(void)
{
	struct hakios_touch got[3];

	hakios_input_init();
	for (unsigned i = 0; i < 3; i++) {
		hakios_touch_post(HAKIOS_TOUCH_MOVE, 0, i, i);
	}
	fake_uiomove_fault_at = fake_uiomove_calls + 2;
	CHECK(take(got, 3) == 1 && got[0].x == 0, "the first record, and the read does not fail");
}

/* without touch_lat, or with touch_lat=0: no such lines */
static void
latency_lines_off(const char *arguments)
{
	boot_args = arguments;
	hakios_input_init();
	hakios_touch_post(HAKIOS_TOUCH_MOVE, 2, 300, 400);
	CHECK(!logged("tl: "), "\"%s\": no line: %s", boot_args, log_text);
}

static void latency_lines_not_asked(void) { latency_lines_off(""); }
static void latency_lines_zero(void) { latency_lines_off("touch_lat=0"); }

/* touch_lat=1: a line for every sample, for the latency tool */
static void
latency_lines_on(void)
{
	boot_args = "touch_lat=1";
	hakios_input_init();
	hakios_touch_post(HAKIOS_TOUCH_MOVE, 2, 300, 400);
	CHECK(logged("tl: p 2 2 300 400 at "), "the line: %s", log_text);
}

/* Geometry used by both RGB/YUV presentation, plus the real input queue's inverse. */
static void
aspect_fit(void)
{
	struct hakios_display_fit t = hakios_display_fit_make(1620, 2160, 1600, 2560);
	struct hakios_touch got[8];
	CHECK(t.numerator == 1600 && t.denominator == 1620, "one rational scale");
	CHECK(t.x == 0 && t.y == 213 && t.right == 1600 && t.bottom == 2346, "centred raster bounds");
	CHECK(hakios_display_fit_axis(&t, 810, 0) == 800 && hakios_display_fit_axis(&t, 1080, 1) == 1279,
	    "a subrectangle uses the global transform");
	CHECK(hakios_display_fit_axis(&t, -81, 0) == -80 && hakios_display_fit_axis(&t, 2160, 1) == 2346,
	    "offscreen and full-height destinations");
	uint32_t previous = 0;
	for (uint32_t y = 0; y <= 65535; y++) {
		uint32_t mapped = hakios_display_fit_touch(&t, y, 1);
		CHECK(mapped >= previous, "inverse is monotonic");
		previous = mapped;
	}
	/* Round trips allow the one panel pixel lost to rasterization and normalized input rounding. */
	for (int y = 0; y <= 2160; y += 27) {
		int panel = hakios_display_fit_axis(&t, y, 1);
		int mapped = (int) hakios_display_fit_touch(&t, (uint32_t) panel * 65535 / 2560, 1);
		int expected = y * 65535 / 2160;
		CHECK(abs(mapped - expected) <= 32, "forward/inverse round trip at %d", y);
	}
	hakios_input_init();
	hakios_touch_set_display(1620, 2160, 1600, 2560);
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 0, 32767, 0);
	hakios_touch_post(HAKIOS_TOUCH_MOVE, 0, 32767, 32767);
	hakios_touch_post(HAKIOS_TOUCH_UP, 0, 32767, 65535);
	hakios_touch_post(HAKIOS_BUTTON_DOWN, HAKIOS_BUTTON_LOCK, 0, 0);
	CHECK(take(got, 8) == 4, "all contacts including bar UP survive");
	CHECK(got[0].x == 32767 && got[0].y == 0 && got[1].y == 32777 && got[2].y == 65535,
	    "bar clamp and inverse scale in the queue");
	CHECK(got[3].x == 0 && got[3].y == 0, "buttons bypass the transform");
	CHECK(inject(HAKIOS_TOUCH_MOVE, 1, 1234, 5678) == 0 && take(got, 1) == 1 && got[0].y == 5678,
	    "injected logical coordinates bypass the transform");
	t = hakios_display_fit_make(2160, 1620, 2560, 1600);
	CHECK(t.x == 213 && t.y == 0 && t.right == 2346 && t.bottom == 1600, "landscape pillarboxing");
	CHECK(hakios_display_fit_touch(&t, 0, 0) == 0 && hakios_display_fit_touch(&t, 65535, 0) == 65535,
	    "landscape bar clamp");
	t = hakios_display_fit_make(1000, 1000, 1000, 1010);
	CHECK(!t.numerator, "within one percent keeps old behaviour");
	t = hakios_display_fit_make(1000, 1000, 1000, 1011);
	CHECK(t.numerator, "above one percent fits");
	t = hakios_display_fit_make(750, 1334, 1080, 1920);
	CHECK(!t.numerator, "near-matching phone aspect uses old independent ratios");
	for (int v = -100; v < 1500; v++) {
		CHECK(hakios_display_fit_axis(&t, v, 0) == (int64_t) v * 1080 / 750 &&
		    hakios_display_fit_axis(&t, v, 1) == (int64_t) v * 1920 / 1334, "old rounding preserved");
	}
	t = hakios_display_fit_make(750, 1334, 750, 1334);
	CHECK(!t.numerator, "phone keeps its original geometry");
	for (int v = -100; v < 1500; v++) {
		CHECK(hakios_display_fit_axis(&t, v, 1) == v && hakios_display_fit_touch(&t, v < 0 ? 0 : v, 1) ==
		    (uint32_t) (v < 0 ? 0 : v), "phone coordinates unchanged");
	}
}

static void
sleep_filter(void)
{
	extern bool fake_display_dark;
	struct hakios_touch got[8];
	hakios_input_init();
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 0, 100, 200); /* queued before sleep */
	fake_display_dark = true;
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 1, 100, 200);
	CHECK(inject(HAKIOS_TOUCH_DOWN, 2, 100, 200) == 0, "dark injected contact handled");
	hakios_touch_post(HAKIOS_BUTTON_DOWN, HAKIOS_BUTTON_LOCK, 0, 0);
	hakios_touch_post(HAKIOS_BUTTON_UP, HAKIOS_BUTTON_LOCK, 0, 0);
	CHECK(inject(HAKIOS_COVER_STATE, 0, 0, 0) == EINVAL, "cover records are kernel only");
	hakios_touch_post(HAKIOS_COVER_STATE, 0, 0, 0);
	CHECK(take(got, 8) == 3 && got[0].type == HAKIOS_BUTTON_DOWN && got[1].type == HAKIOS_BUTTON_UP &&
	    got[2].type == HAKIOS_COVER_STATE && got[2].finger == 0, "power and cover edges escape the dark queue");
	fake_display_dark = false;
	hakios_touch_post(HAKIOS_TOUCH_MOVE, 1, 200, 300); /* held across wake */
	hakios_touch_post(HAKIOS_TOUCH_UP, 1, 200, 300);
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 1, 200, 300);
	CHECK(take(got, 8) == 2 && got[0].type == HAKIOS_TOUCH_UP && got[1].type == HAKIOS_TOUCH_DOWN,
	    "dark contact must lift before the next lit touch");
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 3, 100, 200);
	hakios_touch_post(HAKIOS_TOUCH_UP, 3, 100, 200);
	fake_display_dark = true;
	CHECK(take(got, 8) == 1 && got[0].type == HAKIOS_TOUCH_UP, "queued contact releases while dark");
	fake_display_dark = false;
	hakios_touch_post(HAKIOS_TOUCH_DOWN, 3, 100, 200);
	CHECK(take(got, 8) == 1 && got[0].type == HAKIOS_TOUCH_DOWN, "queued release clears quarantine");
}

static void
rotate_sysctl(void)
{
	int old = -2, value;
	struct sysctl_req req = { .oldptr = &old, .oldlen = sizeof(old) };

	boot_args = "";
	CHECK(sysctl_orientation(NULL, NULL, 0, &req) == ENOENT, "rotate absent");
	boot_args = "rotate=0";
	CHECK(sysctl_orientation(NULL, NULL, 0, &req) == ENOENT, "rotate disabled");
	boot_args = "rotate=1";
	CHECK(sysctl_orientation(NULL, NULL, 0, &req) == 0 && old == -1, "unknown before the first orientation");
	for (value = -1; value <= 4; value++) {
		req = (struct sysctl_req) { .newptr = &value, .newlen = sizeof(value) };
		int error = sysctl_orientation(NULL, NULL, 0, &req);
		CHECK(error == (value < 0 || value > 3 ? EINVAL : 0), "set orientation %d", value);
		req = (struct sysctl_req) { .oldptr = &old, .oldlen = sizeof(old) };
		CHECK(sysctl_orientation(NULL, NULL, 0, &req) == 0 &&
		    old == (value > 3 ? 3 : value), "read orientation");
	}
	for (value = 0; value < 4; value++) {
		CHECK(hakios_orientation_advance() == value, "advance orientation to %d", value);
		CHECK(sysctl_orientation(NULL, NULL, 0, &req) == 0 && old == value,
		    "read orientation after advancing to %d", value);
	}
}

int
main(int argc, char **argv)
{
	static const struct { const char *name; void (*run)(void); } scenarios[] = {
		{ "sleep_filter", sleep_filter }, { "aspect_fit", aspect_fit }, { "in_order", in_order }, { "nobody_reads", nobody_reads }, { "written_samples", written_samples },
		{ "five_fingers_end_the_run", five_fingers_end_the_run }, { "lifted_in_time", lifted_in_time },
		{ "written_fingers_do_not_count", written_fingers_do_not_count }, { "latency_lines_on", latency_lines_on },
		{ "a_sixth_finger_changes_nothing", a_sixth_finger_changes_nothing }, { "a_fault_halfway", a_fault_halfway },
		{ "six_and_one_lifted", six_and_one_lifted }, { "finger_32_is_none", finger_32_is_none },
		{ "fingers_before_the_start", fingers_before_the_start }, { "latency_lines_not_asked", latency_lines_not_asked },
		{ "latency_lines_zero", latency_lines_zero },
		{ "rotate_sysctl", rotate_sysctl },
	};

	if (argc < 2) {
		for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
			printf("%s\n", scenarios[i].name);
		}
		return 0;
	}
	for (unsigned i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
		if (strcmp(argv[1], scenarios[i].name) == 0) {
			if (freopen("/dev/null", "w", stdout) == NULL) {
				return 2;
			}
			scenarios[i].run();
			fprintf(stderr, "%-30s %s\n", argv[1], failures ? "FAILED" : "ok");
			return failures ? 1 : 0;
		}
	}
	fprintf(stderr, "no scenario %s\n", argv[1]);
	return 2;
}
