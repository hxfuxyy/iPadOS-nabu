/*
 * /dev/hakios-audio: the sound that Darwin plays (see sys/board/audio.h).
 *
 * What is written goes two ways:
 *
 *   to a sink   a driver that plays it: speaker output on the tablet (board/sound.c).
 *
 *   into a recording, with boot-arg rec_sound=N: the first N seconds of sound are also kept
 *               in one piece of memory that is left in place when the kernel returns to the
 *               loader, which writes it to storage, where tools/sound.py makes a WAV file of it. Only what is played
 *               takes room, the silence in between does not: every write is stored with the
 *               time it was made.
 *
 *                 struct rec_header, then per write: struct rec_block, frames * 4 bytes
 *
 *               With rec_sound_fed=1 as well, the recording has instead what the speakers' guard
 *               let through (board/guard.c): what reaches the amplifiers. With
 *               rec_sound_mic=1, what the main microphone hears (board/mic.c, mic=3), in both
 *               channels.
 *
 * When the writer has stopped, a line in the log says how long it wrote, at what rate, how much
 * of it was not silence and how loud: the only way to "hear" a machine one cannot listen to.
 * (The audio server writes for as long as its device runs, a second or two beyond the sound.)
 */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread_call.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/board/audio.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>

#include "kernel.h"
#include "display_power.h"

#define CHUNK_FRAMES    1024
#define QUIET_MS        500
#define SILENCE         8
#define REC_MAX_SECONDS 1200

struct rec_header {
	char     magic[8];
	uint32_t rate, channels;
	uint32_t blocks;
	uint32_t reserved;
};
struct rec_block {
	uint64_t nanoseconds;
	uint32_t frames;
	uint32_t reserved;
};

/* { physical address, bytes, kernel address } of the recording, for the loader: osfmk/arm64/loader_return.c */
extern uint64_t loader_sound[3];

static LCK_GRP_DECLARE(audio_lck_grp, "hakios-audio");
static LCK_MTX_DECLARE(audio_lock, &audio_lck_grp);

#define AUDIO_SINK_STACK_MAX 4

struct audio_sink_entry {
	const char *name;
	hakios_audio_sink_t sink;
	bool clocked;
};

static hakios_audio_sink_t audio_sink;
static struct audio_sink_entry audio_base_sink = { .name = "nothing" };
static struct audio_sink_entry audio_sink_stack[AUDIO_SINK_STACK_MAX];
static uint32_t audio_sink_depth;
static struct hakios_audio_clock audio_clock;
static uint32_t clock_pending;

static hakios_audio_sink_t usb_audio_sink;
static hakios_audio_source_t usb_audio_source;
static struct hakios_audio_clock usb_audio_clock;
static uint32_t usb_clock_pending;
static struct hakios_usb_audio_info usb_audio_info;
static uint32_t usb_volume_below, usb_volume_generation;
static bool usb_volume_muted;

static uint8_t *rec_base;
static bool rec_fed;                    /* boot-arg rec_sound_fed=1: what the guard let through is recorded, not what was written */
static bool rec_mic;                    /* boot-arg rec_sound_mic=1: what the microphone hears (board/mic.c) */
static uint64_t rec_size, rec_used;
static uint64_t rec_frames, rec_frames_max;

/* the stretch of writing in progress */
static uint64_t stretch_first, stretch_last;
static uint64_t stretch_frames, stretch_latest;
static uint64_t stretch_sound, stretch_lost;
static uint32_t stretch_peak;
static thread_call_t report_call;
static bool report_armed;

static void
audio_report(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	uint64_t frames, latest, sound, lost, deadline, since = 0, lasted = 0;
	uint32_t loudest;

	lck_mtx_lock(&audio_lock);
	absolutetime_to_nanoseconds(mach_absolute_time() - stretch_last, &since);
	if (since < QUIET_MS * NSEC_PER_MSEC) {
		clock_interval_to_deadline(2 * QUIET_MS, NSEC_PER_MSEC, &deadline);
		thread_call_enter_delayed(report_call, deadline);
		lck_mtx_unlock(&audio_lock);
		return;
	}
	absolutetime_to_nanoseconds(stretch_last - stretch_first, &lasted);
	frames = stretch_frames;
	latest = stretch_latest;
	sound = stretch_sound;
	lost = stretch_lost;
	loudest = stretch_peak;
	stretch_frames = stretch_sound = stretch_lost = 0;
	stretch_peak = 0;
	report_armed = false;
	lck_mtx_unlock(&audio_lock);

	printf("hakios-audio: %llu.%02llu s written", frames / HAKIOS_AUDIO_RATE,
	    frames % HAKIOS_AUDIO_RATE * 100 / HAKIOS_AUDIO_RATE);
	if (lasted >= NSEC_PER_SEC) {
		printf(" at %llu frames a second", (frames - latest) * NSEC_PER_SEC / lasted);
	}
	printf(", %llu.%02llu s of it sound, peak %u%% of full scale", sound / HAKIOS_AUDIO_RATE,
	    sound % HAKIOS_AUDIO_RATE * 100 / HAKIOS_AUDIO_RATE, loudest * 100 / 32768);
	if (lost) {
		printf(", %llu ms lost (the sink was full)", lost * 1000 / HAKIOS_AUDIO_RATE);
	}
	printf("\n");
}

/* With audio_lock held. */
static void
audio_record(const int16_t *frames, uint32_t count)
{
	struct rec_header *header = (struct rec_header *)rec_base;
	struct rec_block block = { .frames = count };
	uint64_t bytes = (uint64_t)count * HAKIOS_AUDIO_FRAME;

	if (rec_base == NULL || rec_frames >= rec_frames_max || rec_used + sizeof(block) + bytes > rec_size) {
		return;
	}

	absolutetime_to_nanoseconds(mach_absolute_time(), &block.nanoseconds);
	memcpy(rec_base + rec_used, &block, sizeof(block));
	memcpy(rec_base + rec_used + sizeof(block), frames, bytes);
	rec_used += sizeof(block) + bytes;
	rec_frames += count;
	header->blocks++;
	loader_sound[1] = rec_used;
	if (rec_frames >= rec_frames_max) {
		printf("hakios-audio: recording finished: %llu s in %u writes\n", rec_frames / HAKIOS_AUDIO_RATE, header->blocks);
	}
}

bool
hakios_audio_recording_fed(void)
{
	return rec_fed && rec_base != NULL && rec_frames < rec_frames_max;
}

bool
hakios_audio_recording_mic(void)
{
	return rec_mic && rec_base != NULL && rec_frames < rec_frames_max;
}

/* From the speakers' feeder: what the guard let through, into the recording (rec_sound_fed=1). */
void
hakios_audio_record_fed(const int16_t *frames, uint32_t count)
{
	lck_mtx_lock(&audio_lock);
	audio_record(frames, count);
	lck_mtx_unlock(&audio_lock);
}

static void
audio_play(const int16_t *frames, uint32_t count)
{
	uint32_t loudest = 0, taken = 0;
	uint64_t deadline;

	for (uint32_t i = 0; i < count * HAKIOS_AUDIO_CHANNELS; i++) {
		uint32_t level = frames[i] < 0 ? -(int32_t)frames[i] : frames[i];

		if (level > loudest) {
			loudest = level;
		}
	}
	lck_mtx_lock(&audio_lock);
	if (!rec_fed && !rec_mic) {
		audio_record(frames, count);
	}
	if (audio_sink != NULL) {
		taken = audio_sink(frames, count);
		stretch_lost += count - taken;
	}
	stretch_last = mach_absolute_time();
	if (stretch_frames == 0) {
		stretch_first = stretch_last;
	}
	stretch_frames += count;
	stretch_latest = count;
	if (loudest > SILENCE) {
		stretch_sound += count;
	}
	if (loudest > stretch_peak) {
		stretch_peak = loudest;
	}
	if (!report_armed && report_call != NULL) {
		report_armed = true;
		clock_interval_to_deadline(2 * QUIET_MS, NSEC_PER_MSEC, &deadline);
		thread_call_enter_delayed(report_call, deadline);
	}
	lck_mtx_unlock(&audio_lock);
}

static void
audio_apply_sink_locked(const struct audio_sink_entry *entry)
{
	audio_sink = entry->sink;
	audio_clock.frames = audio_clock.host_time = 0;
	audio_clock.generation++;
	audio_clock.attached = entry->clocked && entry->sink != NULL;
	clock_pending = 0;
}

static void
audio_set_sink(const char *name, hakios_audio_sink_t sink, bool clocked)
{
	const char *label = name != NULL ? name : "nothing";
	bool active = false;

	lck_mtx_lock(&audio_lock);
	audio_base_sink.name = label;
	audio_base_sink.sink = sink;
	audio_base_sink.clocked = clocked;
	if (audio_sink_depth == 0) {
		audio_apply_sink_locked(&audio_base_sink);
		active = true;
	}
	lck_mtx_unlock(&audio_lock);
	if (active) {
		printf("hakios-audio: sound goes to %s\n", label);
	}
}

void
hakios_audio_set_sink(const char *name, hakios_audio_sink_t sink)
{
	audio_set_sink(name, sink, false);
}

void
hakios_audio_set_clocked_sink(const char *name, hakios_audio_sink_t sink)
{
	audio_set_sink(name, sink, true);
}

void
hakios_audio_push_clocked_sink(const char *name, hakios_audio_sink_fn sink)
{
	const char *label = name != NULL ? name : "nothing";

	if (sink == NULL) {
		return;
	}
	lck_mtx_lock(&audio_lock);
	for (uint32_t i = 0; i < audio_sink_depth; i++) {
		if (audio_sink_stack[i].sink == sink) {
			for (uint32_t j = i; j + 1 < audio_sink_depth; j++) {
				audio_sink_stack[j] = audio_sink_stack[j + 1];
			}
			audio_sink_depth--;
			break;
		}
	}
	if (audio_sink_depth < AUDIO_SINK_STACK_MAX) {
		audio_sink_depth++;
	}
	audio_sink_stack[audio_sink_depth - 1] = (struct audio_sink_entry){
		.name = label,
		.sink = sink,
		.clocked = true,
	};
	audio_apply_sink_locked(&audio_sink_stack[audio_sink_depth - 1]);
	lck_mtx_unlock(&audio_lock);
	printf("hakios-audio: sound goes to %s\n", label);
}

void
hakios_audio_pop_sink(hakios_audio_sink_fn sink)
{
	const char *next_name = NULL;

	if (sink == NULL) {
		return;
	}
	lck_mtx_lock(&audio_lock);
	for (uint32_t i = audio_sink_depth; i > 0; i--) {
		uint32_t idx = i - 1;
		if (audio_sink_stack[idx].sink == sink) {
			bool was_top = (idx == audio_sink_depth - 1);
			for (uint32_t j = idx; j + 1 < audio_sink_depth; j++) {
				audio_sink_stack[j] = audio_sink_stack[j + 1];
			}
			audio_sink_depth--;
			if (was_top) {
				const struct audio_sink_entry *next = audio_sink_depth > 0
				    ? &audio_sink_stack[audio_sink_depth - 1]
				    : &audio_base_sink;
				audio_apply_sink_locked(next);
				next_name = next->name != NULL ? next->name : "nothing";
			}
			break;
		}
	}
	lck_mtx_unlock(&audio_lock);
	if (next_name != NULL) {
		printf("hakios-audio: sound goes to %s\n", next_name);
	}
}

void
hakios_audio_sink_period_complete(hakios_audio_sink_fn sink, uint32_t frames)
{
	uint64_t completed_at = mach_absolute_time();

	lck_mtx_lock(&audio_lock);
	if (audio_clock.attached && audio_sink == sink) {
		clock_pending += frames;
		if (clock_pending >= HAKIOS_AUDIO_CLOCK_FRAMES) {
			uint32_t whole = (clock_pending / HAKIOS_AUDIO_CLOCK_FRAMES) *
			    HAKIOS_AUDIO_CLOCK_FRAMES;
			uint32_t rem = clock_pending - whole;
			uint64_t rem_ticks = 0;

			if (rem > 0u) {
				nanoseconds_to_absolutetime(((uint64_t)rem * NSEC_PER_SEC) /
				    HAKIOS_AUDIO_RATE, &rem_ticks);
			}
			audio_clock.frames += whole;
			audio_clock.host_time = completed_at > rem_ticks ?
			    completed_at - rem_ticks : completed_at;
			clock_pending = rem;
		}
	}
	lck_mtx_unlock(&audio_lock);
}

void
hakios_audio_period_complete(uint32_t frames)
{
	uint64_t completed_at = mach_absolute_time();

	lck_mtx_lock(&audio_lock);
	if (audio_clock.attached && audio_sink_depth == 0) {
		clock_pending += frames;
		if (clock_pending >= HAKIOS_AUDIO_CLOCK_FRAMES) {
			audio_clock.frames += clock_pending;
			audio_clock.host_time = completed_at;
			clock_pending = 0;
		}
	}
	lck_mtx_unlock(&audio_lock);
}

void
hakios_usb_audio_attach(const char *name, uint32_t vid_pid, uint32_t rate,
    uint32_t out_channels, hakios_audio_sink_t out_sink,
    uint32_t in_channels, hakios_audio_source_t in_source)
{
	const char *label = (name != NULL && name[0] != '\0') ? name : "USB Audio";

	lck_mtx_lock(&audio_lock);
	hakios_audio_session(1, false);
	usb_audio_sink = out_sink;
	usb_audio_source = in_source;
	usb_audio_clock.frames = 0;
	usb_audio_clock.host_time = 0;
	usb_audio_clock.generation++;
	usb_audio_clock.attached = out_sink != NULL ? 1u : 0u;
	usb_clock_pending = 0;
	usb_audio_info.connected = 1u;
	usb_audio_info.generation++;
	usb_audio_info.has_output = out_sink != NULL ? 1u : 0u;
	usb_audio_info.has_input = in_source != NULL ? 1u : 0u;
	usb_audio_info.rate = rate != 0u ? rate : HAKIOS_AUDIO_RATE;
	usb_audio_info.out_channels = out_channels;
	usb_audio_info.in_channels = in_channels;
	usb_audio_info.vid_pid = vid_pid;
	snprintf(usb_audio_info.name, sizeof(usb_audio_info.name), "%s", label);
	lck_mtx_unlock(&audio_lock);
	printf("hakios-audio: USB audio attached: %s (out=%uch in=%uch)\n",
	    label, out_channels, in_channels);
}

void
hakios_usb_audio_detach(hakios_audio_sink_t out_sink)
{
	bool detached = false;

	lck_mtx_lock(&audio_lock);
	if (usb_audio_info.connected && (out_sink == NULL || usb_audio_sink == out_sink)) {
		usb_audio_sink = NULL;
		usb_audio_source = NULL;
		hakios_audio_session(1, false);
		usb_audio_clock.frames = 0;
		usb_audio_clock.host_time = 0;
		usb_audio_clock.generation++;
		usb_audio_clock.attached = 0u;
		usb_clock_pending = 0;
		usb_audio_info.connected = 0u;
		usb_audio_info.generation++;
		usb_audio_info.has_output = 0u;
		usb_audio_info.has_input = 0u;
		usb_audio_info.out_channels = 0u;
		usb_audio_info.in_channels = 0u;
		usb_audio_info.vid_pid = 0u;
		usb_audio_info.name[0] = '\0';
		detached = true;
	}
	lck_mtx_unlock(&audio_lock);
	if (detached) {
		printf("hakios-audio: USB audio detached\n");
	}
}

void
hakios_usb_audio_period_complete(hakios_audio_sink_t out_sink, uint32_t frames)
{
	uint64_t completed_at = mach_absolute_time();

	lck_mtx_lock(&audio_lock);
	if (usb_audio_clock.attached && usb_audio_sink == out_sink) {
		usb_clock_pending += frames;
		if (usb_clock_pending >= HAKIOS_AUDIO_CLOCK_FRAMES) {
			uint32_t whole = (usb_clock_pending / HAKIOS_AUDIO_CLOCK_FRAMES) *
			    HAKIOS_AUDIO_CLOCK_FRAMES;
			uint32_t rem = usb_clock_pending - whole;
			uint32_t rate = usb_audio_info.rate != 0u ?
			    usb_audio_info.rate : HAKIOS_AUDIO_RATE;
			uint64_t rem_ticks = 0;

			if (rem > 0u) {
				nanoseconds_to_absolutetime(((uint64_t)rem * NSEC_PER_SEC) / rate,
				    &rem_ticks);
			}
			usb_audio_clock.frames += whole;
			usb_audio_clock.host_time = completed_at > rem_ticks ?
			    completed_at - rem_ticks : completed_at;
			usb_clock_pending = rem;
		}
	}
	lck_mtx_unlock(&audio_lock);
}

bool
hakios_usb_audio_volume(uint32_t *below, bool *muted, uint32_t *generation)
{
	lck_mtx_lock(&audio_lock);
	*below = usb_volume_below;
	*muted = usb_volume_muted;
	*generation = usb_volume_generation;
	lck_mtx_unlock(&audio_lock);
	return *generation != 0;
}

static int
audio_open(__unused dev_t dev, __unused int flags, __unused int devtype, __unused struct proc *p)
{
	return 0;
}

static int
audio_close(dev_t dev, __unused int flags, __unused int devtype, __unused struct proc *p)
{
	lck_mtx_lock(&audio_lock);
	hakios_audio_session(minor(dev) == 1, false);
	lck_mtx_unlock(&audio_lock);
	return 0;
}

static int
audio_read(dev_t dev, struct uio *uio, __unused int ioflag)
{
	if (minor(dev) != 1) {
		return ENODEV;
	}
	if (uio_resid(uio) >= (user_ssize_t)sizeof(int16_t)) hakios_audio_activity();
	int16_t samples[CHUNK_FRAMES];
	int error = 0;

	while (uio_resid(uio) >= (user_ssize_t)sizeof(int16_t)) {
		user_ssize_t want_bytes = uio_resid(uio);
		if (want_bytes > (user_ssize_t)sizeof(samples)) {
			want_bytes = (user_ssize_t)sizeof(samples);
		}
		uint32_t max_frames = (uint32_t)(want_bytes / (user_ssize_t)sizeof(int16_t));
		uint32_t got = 0;

		lck_mtx_lock(&audio_lock);
		if (usb_audio_source != NULL) {
			got = usb_audio_source(samples, max_frames);
		}
		lck_mtx_unlock(&audio_lock);
		if (got == 0u) {
			break;
		}
		error = uiomove((caddr_t)samples, (int)(got * sizeof(int16_t)), uio);
		if (error != 0) {
			break;
		}
	}
	return error;
}

static int
audio_write(dev_t dev, struct uio *uio, __unused int ioflag)
{
	int16_t frames[CHUNK_FRAMES * HAKIOS_AUDIO_CHANNELS];
	int error = 0;

	if (uio_resid(uio) >= HAKIOS_AUDIO_FRAME) hakios_audio_activity();
	if (minor(dev) == 1) {
		while (uio_resid(uio) >= HAKIOS_AUDIO_FRAME) {
			user_ssize_t bytes = uio_resid(uio);

			if (bytes > (user_ssize_t)sizeof(frames)) {
				bytes = sizeof(frames);
			}
			bytes -= bytes % HAKIOS_AUDIO_FRAME;
			error = uiomove((caddr_t)frames, (int)bytes, uio);
			if (error) {
				break;
			}
			lck_mtx_lock(&audio_lock);
			if (usb_audio_sink != NULL) {
				(void)usb_audio_sink(frames, (uint32_t)(bytes / HAKIOS_AUDIO_FRAME));
			} else {
				error = ENXIO;
			}
			lck_mtx_unlock(&audio_lock);
			if (error) {
				break;
			}
		}
		return error;
	}

	while (uio_resid(uio) >= HAKIOS_AUDIO_FRAME) {
		user_ssize_t bytes = uio_resid(uio);

		if (bytes > (user_ssize_t)sizeof(frames)) {
			bytes = sizeof(frames);
		}
		bytes -= bytes % HAKIOS_AUDIO_FRAME;
		error = uiomove((caddr_t)frames, (int)bytes, uio);
		if (error) {
			break;
		}
		audio_play(frames, (uint32_t)(bytes / HAKIOS_AUDIO_FRAME));
	}
	return error;
}

/* the speakers' volume, as Darwin sets it (sys/board/audio.h): kept for the sink's driver to look at */
static uint32_t volume_below, volume_generation;
static bool volume_muted;

static int
audio_ioctl(dev_t dev, u_long command, caddr_t data, __unused int flags, __unused struct proc *p)
{
	const struct hakios_audio_volume *volume = (const struct hakios_audio_volume *)data;
	bool is_usb = minor(dev) == 1;

	if (command == HAKIOS_AUDIO_SET_IO) {
		const struct hakios_audio_io *io = (const struct hakios_audio_io *)data;

		lck_mtx_lock(&audio_lock);
		if (is_usb && (!usb_audio_info.connected || io->generation != usb_audio_info.generation)) {
			lck_mtx_unlock(&audio_lock);
			return ENXIO;
		}
		hakios_audio_session(is_usb, io->running != 0);
		lck_mtx_unlock(&audio_lock);
		if (io->running) {
			hakios_audio_activity();
		}
		return 0;
	}
	if (command == HAKIOS_AUDIO_GET_USB_INFO) {
		lck_mtx_lock(&audio_lock);
		*(struct hakios_usb_audio_info *)data = usb_audio_info;
		lck_mtx_unlock(&audio_lock);
		return 0;
	}
	if (command == HAKIOS_AUDIO_GET_CLOCK) {
		lck_mtx_lock(&audio_lock);
		*(struct hakios_audio_clock *)data = is_usb ? usb_audio_clock : audio_clock;
		lck_mtx_unlock(&audio_lock);
		return 0;
	}
	if (command != HAKIOS_AUDIO_SET_VOLUME) {
		return ENOTTY;
	}
	lck_mtx_lock(&audio_lock);
	if (is_usb) {
		usb_volume_below = volume->below;
		usb_volume_muted = volume->muted != 0;
		usb_volume_generation++;
	} else {
		volume_below = volume->below;
		volume_muted = volume->muted != 0;
		volume_generation++;
	}
	lck_mtx_unlock(&audio_lock);
	printf("hakios-audio: %s volume: %s%u.%03u dB under the loudest\n",
	    is_usb ? "USB" : "the", volume->muted ? "muted; " : "", volume->below / 8,
	    volume->below % 8 * 125);
	return 0;
}

bool
hakios_audio_volume(uint32_t *below, bool *muted, uint32_t *generation)
{
	lck_mtx_lock(&audio_lock);
	*below = volume_below;
	*muted = volume_muted;
	*generation = volume_generation;
	lck_mtx_unlock(&audio_lock);
	return *generation != 0;
}

static const struct cdevsw audio_cdevsw = {
	.d_open = audio_open, .d_close = audio_close, .d_read = audio_read, .d_write = audio_write,
	.d_ioctl = audio_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0
};

static void
audio_recording_init(void)
{
	struct rec_header *header;
	uint32_t seconds = 0, fed = 0;
	vm_offset_t memory = 0;
	uint64_t size;

	if (!PE_parse_boot_argn("rec_sound", &seconds, sizeof(seconds)) || seconds == 0) {
		return;
	}
	if (seconds > REC_MAX_SECONDS) {
		seconds = REC_MAX_SECONDS;
	}

	size = sizeof(*header) + (uint64_t)seconds * (HAKIOS_AUDIO_RATE * HAKIOS_AUDIO_FRAME + 100 * sizeof(struct rec_block));
	size = round_page(size);

	if (kmem_alloc_contig(kernel_map, &memory, size, PAGE_MASK, 0, 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
	    VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		printf("hakios-audio: no memory for a recording of %u s (%llu MB)\n", seconds, size >> 20);
		return;
	}
	header = (struct rec_header *)memory;
	memcpy(header->magic, "RWSND001", 8);
	header->rate = HAKIOS_AUDIO_RATE;
	header->channels = HAKIOS_AUDIO_CHANNELS;
	rec_size = size;
	rec_used = sizeof(*header);
	rec_frames_max = (uint64_t)seconds * HAKIOS_AUDIO_RATE;
	rec_base = (uint8_t *)memory;
	loader_sound[0] = kvtophys(memory);
	loader_sound[1] = rec_used;
	loader_sound[2] = (uint64_t)memory;
	PE_parse_boot_argn("rec_sound_fed", &fed, sizeof(fed));
	rec_fed = fed != 0;
	fed = 0;
	PE_parse_boot_argn("rec_sound_mic", &fed, sizeof(fed));
	rec_mic = fed != 0;
	printf("hakios-audio: recording the first %u s of sound%s, into %llu MB at %#llx\n", seconds,
	    rec_fed ? " as the speakers' guard lets it through" : rec_mic ? " the microphone hears (in both channels)" : "", size >> 20,
	    loader_sound[0]);
}

void
hakios_audio_init(void)
{
	int major = cdevsw_add(-1, &audio_cdevsw);

	if (major < 0 || devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-audio") == NULL) {
		printf("hakios-audio: cannot create the device\n");
		return;
	}
	if (devfs_make_node(makedev(major, 1), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666, "hakios-usb-audio") == NULL) {
		printf("hakios-audio: cannot create /dev/hakios-usb-audio\n");
	}
	report_call = thread_call_allocate(audio_report, NULL);
	audio_recording_init();
}
