#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "capture_timing.h"

static int torch = -1;                  /* /dev/hakios-torch */
static Class device_class, stream_class;
static Ivar device_ivar, stream_ivar;
static unsigned level_said;

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *pool);

static void
say(const char *format, ...) __printflike(1, 2);
static void preview_path(void);

static void
say(const char *format, ...)
{
	char line[384];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 1) {
		n = (int)sizeof(line) - 1;
	}
	if (n > 0) {
		write(2, line, (size_t)n);
	}
}

/* a method's type encoding without the offsets ("B16@0:8" -> "B@:") */
static bool
types_are(Method m, const char *want)
{
	const char *t = m ? method_getTypeEncoding(m) : NULL;
	char out[48];
	size_t n = 0;

	if (t == NULL) {
		return false;
	}
	for (; *t != '\0' && n + 2 < sizeof(out); t++) {
		if (*t == '{') {                /* a structure by its braces only: "^{opaqueCMSampleBuffer=}" -> "^{}" */
			int depth = 1;

			out[n++] = '{';
			while (depth > 0 && t[1] != '\0') {
				t++;
				depth += *t == '{' ? 1 : *t == '}' ? -1 : 0;
			}
			out[n++] = '}';
		} else if (*t < '0' || *t > '9') {
			out[n++] = *t;
		}
	}
	out[n] = '\0';
	return strcmp(out, want) == 0;
}

static void
torch_set(uint32_t level)
{
	ssize_t written = write(torch, &level, sizeof(level));

	if (written != (ssize_t)sizeof(level) || level_said < 40) {
		level_said++;
		say("hakios: cameracaptured: the flashlight at %u of 1000%s\n", level,
		    written == (ssize_t)sizeof(level) ? "" : " (NOT TAKEN by /dev/hakios-torch)");
	}
}

/* ---- our device and stream ------------------------------------------------------------------------ */

/* the stream's -supportedProperties: none of the optional ones FigFlashlightLocal sets up */
static id
stream_properties(__unused id self, __unused SEL selector)
{
	static CFDictionaryRef none;

	if (none == NULL) {
		none = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	}
	return (id)none;
}

/* the stream's -setProperty:value: -- "TorchLevel", 0 to 1, as thousandths to the kernel */
static int
stream_set(__unused id self, __unused SEL selector, id key, id value)
{
	float level = 0;

	if (key != NULL && CFGetTypeID((CFTypeRef)key) == CFStringGetTypeID() && CFEqual((CFTypeRef)key, CFSTR("TorchLevel"))) {
		if (value != NULL && CFGetTypeID((CFTypeRef)value) == CFNumberGetTypeID()) {
			CFNumberGetValue((CFNumberRef)value, kCFNumberFloatType, &level);
		}
		level = level < 0 ? 0 : level > 1 ? 1 : level;
		torch_set((uint32_t)(level * 1000 + 0.5f));
	}
	return 0;
}

/* anything else asked of our device or stream: 0, and its name once */
static long
answer_zero(id self, SEL selector)
{
	static char said[16][96];
	static unsigned count;
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	const char *name = sel_getName(selector);
	bool known = false;

	pthread_mutex_lock(&lock);
	for (unsigned i = 0; i < count && !known; i++) {
		known = strncmp(said[i], name, sizeof(said[i]) - 1) == 0;
	}
	if (!known && count < 16) {
		strlcpy(said[count++], name, sizeof(said[0]));
		say("hakios: cameracaptured: the flashlight's %s was asked -%s: answered 0\n", class_getName(object_getClass(self)), name);
	}
	pthread_mutex_unlock(&lock);
	return 0;
}

/* +resolveInstanceMethod: of our classes: every selector they lack answers 0 (answer_zero) */
static BOOL
resolve(Class cls, __unused SEL cmd, SEL selector)
{
	return class_addMethod(cls, selector, (IMP)answer_zero, "q@:");
}

static Class
make_class(const char *name, bool stream)
{
	Class made = objc_allocateClassPair(objc_getClass("NSObject"), name, 0);

	if (made == NULL) {
		return objc_getClass(name);
	}
	if (stream) {
		class_addMethod(made, sel_registerName("supportedProperties"), (IMP)stream_properties, "@@:");
		class_addMethod(made, sel_registerName("setProperty:value:"), (IMP)stream_set, "i@:@@");
	}
	class_addMethod(object_getClass((id)made), sel_registerName("resolveInstanceMethod:"), (IMP)resolve, "B@::");
	objc_registerClassPair(made);
	return made;
}

/* ---- FigFlashlightLocal --------------------------------------------------------------------------- */

typedef int (*int_fn)(id, SEL);
static int_fn original_create;

/* -[FigFlashlightLocal _createDeviceAndStream]: ours, set where Apple's would be */
static int
create_device_and_stream(id self, SEL selector)
{
	id device, stream;

	if (torch < 0) {
		return original_create(self, selector);
	}
	device = class_createInstance(device_class, 0);
	stream = class_createInstance(stream_class, 0);
	/*
	 * Retained there as Apple's own would be: object_setIvar() stores without retaining where the runtime
	 * does not know the ivar to be strong -- it did not here -- and the release below then freed our stream
	 * under FigFlashlightLocal: cameracaptured died in objc_msgSend at its first message to it (far 0x10, the
	 * freed object's class zeroed).
	 */
	object_setIvarWithStrongDefault(self, device_ivar, device);
	object_setIvarWithStrongDefault(self, stream_ivar, stream);
	((void (*)(id, SEL))objc_msgSend)(device, sel_registerName("release"));
	((void (*)(id, SEL))objc_msgSend)(stream, sel_registerName("release"));
	say("hakios: cameracaptured: a flashlight client gets the kernel's flashlight\n");
	return 0;
}

static BOOL
is_available(__unused id self, __unused SEL selector)
{
	return YES;
}

static BOOL
is_overheated(__unused id self, __unused SEL selector)
{
	return NO;
}

static float
max_torch_level(__unused id self, __unused SEL selector)
{
	return 1.0f;
}

static bool
replace(const char *class_name, const char *selector, const char *types, IMP with, IMP *original)
{
	Class cls = objc_getClass(class_name);
	Method m = cls ? class_getInstanceMethod(cls, sel_registerName(selector)) : NULL;

	if (!types_are(m, types)) {
		say("hakios: cameracaptured: no -[%s %s] of type %s: left alone\n", class_name, selector, types);
		return false;
	}
	if (original != NULL) {
		*original = method_getImplementation(m);
	}
	method_setImplementation(m, with);
	return true;
}

static void
flashlight_init(void)
{
	Class local = objc_getClass("FigFlashlightLocal");
	IMP was;

	device_ivar = local ? class_getInstanceVariable(local, "_device") : NULL;
	stream_ivar = local ? class_getInstanceVariable(local, "_stream") : NULL;
	if (device_ivar == NULL || stream_ivar == NULL) {
		say("hakios: cameracaptured: FigFlashlightLocal has no _device and _stream: the flashlight is left alone\n");
		return;
	}
	device_class = make_class("HakiosFlashlightDevice", false);
	stream_class = make_class("HakiosFlashlightStream", true);
	if (!replace("FigFlashlightLocal", "_createDeviceAndStream", "i@:", (IMP)create_device_and_stream, &was)) {
		return;
	}
	original_create = (int_fn)was;
	replace("FigFlashlightLocal", "isAvailable", "B@:", (IMP)is_available, NULL);
	replace("FigFlashlightLocal", "isOverheated", "B@:", (IMP)is_overheated, NULL);
	replace("FigCaptureThermalMonitor", "maxTorchLevel", "f@:", (IMP)max_torch_level, NULL);
	say("hakios: cameracaptured: the flashlight is the kernel's (/dev/hakios-torch)\n");
}

/* ---- the camera ----------------------------------------------------------------------------------- */

static bool camera;                     /* /dev/hakios-camera is there */
extern OSStatus hakios_camera_device_create(CFAllocatorRef allocator, CFDictionaryRef options, void **out);

typedef id (*factory_fn)(Class, SEL, void *);
static factory_fn original_factory;

/* +[BWFigCaptureDeviceVendor sharedCaptureDeviceVendorWithDefaultDeviceCreateFunction:]: ours where none is given */
static id
vendor_factory(Class self, SEL selector, void *create)
{
	static bool said;

	if (create == NULL && camera) {
		create = (void *)hakios_camera_device_create;
		if (!said) {
			said = true;
			say("hakios: cameracaptured: the camera's device vendor is made with our capture device (camera_device.c)\n");
		}
	}
	return original_factory(self, selector, create);
}

/*
 * Video stabilization, of which this hardware has none: the capture graph's VIS pipeline needs the ISP's
 * processing session, and without it the graph is torn down -- the preview too. 0 is "none", in the
 * method the stack computes it by and in the type the application's configuration brings.
 */
static int
no_stabilization(__unused id self, __unused SEL selector)
{
	return 0;
}

static BOOL
no_stabilization_arg(__unused id self, __unused SEL selector, __unused int mode)
{
	return NO;
}

/*
 * When the input route is unavailable, keep the camera preview and still capture running.
 * Always try the real audio source first so an available microphone is used normally.
 */
#define ERROR_NO_SUCH_THING     1852797029      /* 'nope' */
#define ERROR_RESOURCE_MISSING  561145203       /* '!res' */

typedef BOOL (*start_fn)(id, SEL, id *);
static start_fn original_audio_start;

static BOOL
audio_source_start(id self, SEL selector, id *error)
{
	BOOL started = original_audio_start(self, selector, error);
	if (started) {
		say("hakios: cameracaptured: capture audio input started\n");
		return started;
	}
	if (error == NULL || *error == nil) {
		return started;
	}

	long code = ((long (*)(id, SEL))objc_msgSend)(*error, sel_registerName("code"));
	if (code != ERROR_NO_SUCH_THING) {
#if defined(HAKIOS_CAMERA_IPAD9)
		CFStringRef domain = (CFStringRef)((id (*)(id, SEL))objc_msgSend)(*error, sel_registerName("domain"));
		if (code != ERROR_RESOURCE_MISSING || domain == NULL ||
		    !CFEqual(domain, CFSTR("NSOSStatusErrorDomain"))) {
			return started;
		}
#else
		return started;
#endif
	}

	*error = nil;
	static bool said;
	if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED)) {
		say("hakios: cameracaptured: unavailable audio input (%ld), continuing camera without audio\n", code);
	}
	return YES;
}

/* A photograph's quality prioritization, "speed" at the most: one frame, no SIS bracket nothing here fuses */
typedef int (*int_getter)(id, SEL);
static int_getter original_quality;

static int
quality_prioritization(id self, SEL selector)
{
	int asked = original_quality(self, selector);

	return asked > 1 ? 1 : asked;
}

/*
 * A photograph's noise reduction and fusion scheme, 2 at the most: N104's plist says 4 (unified bracketing), and
 * the graph had FigCaptureStillImageUnifiedBracketingSinkPipeline make its BWUBNode, whose processor coordinator
 * is NRF's: NRF's DenoiseFusePipeline needs kernels with imageblock inputs (adjustEvmPyramidColor), which a GPU
 * without tile shaders has no way to run, so the coordinator failed when the graph went live, and every
 * photograph with it (-16808, "Processor coordinator setup previously failed"; logs/235342-run.log in
 * hakios-sm7325). Scheme 2 is what iOS 16.5 had for this phone (D22's plist): FigCaptureStillImageSinkPipeline,
 * whose noise reduction is BWGNRNode -- passed by below, as it was there.
 */
static int_getter original_scheme;

static int
fusion_scheme(id self, SEL selector)
{
	int asked = original_scheme(self, selector);
	static bool said;

	if (asked > 2 && !said) {
		said = true;
		say("hakios: cameracaptured: a photograph's noise reduction and fusion scheme %d taken as 2 (GNR, as on 16.5)\n",
		    asked);
	}
	return asked > 2 ? 2 : asked;
}

/*
 * N104's formats give their photographs as packed 10-bit buffers ('pf20', "UsesPacked10BitFirmwareStillImage
 * OutputPixelFormat"), which the camera's ISP here does not write (camera_device.c: 420f, 420v, BGRA): the
 * photograph's buffer stayed empty ("StillImage: 4224x2376 pf20 buffers are not for this ISP"). 8-bit stills.
 */
static BOOL
no_packed_stills(__unused id self, __unused SEL selector)
{
	static bool said;

	if (!said) {
		said = true;
		say("hakios: cameracaptured: a photograph's buffers are 8-bit, not packed 10-bit\n");
	}
	return NO;
}

/*
 * No HDR photographs: with scheme 2 the still image pipeline put a BWHDRNode before the noise reduction wherever
 * the format says HDR (N104's do), and the node's sample buffer processor is the iPhone's, which is not here:
 * -[BWHDRNode _setupSampleBufferProcessor] read through NULL when the graph went live, and cameracaptured died of
 * it at every start of the camera (SIGSEGV, far 8; logs/092322-run.log in hakios-sm7325). A bracket of exposures
 * has nothing to fuse it here anyway. (The pipeline's configuration takes it with a direct setter, -setHdrSupported:,
 * which the runtime does not see: the format's answer is where it comes from.)
 */
static BOOL
no_hdr(__unused id self, __unused SEL selector)
{
	static bool said;

	if (!said) {
		said = true;
		say("hakios: cameracaptured: no HDR photographs (no HDR processor here)\n");
	}
	return NO;
}

/* A photograph's noise reduction (BWGNRNode) is the iPhone's and never hands the picture back: passed by */
static void
gnr_render(id self, __unused SEL selector, void *sample_buffer, __unused id input)
{
	id output = ((id (*)(id, SEL))objc_msgSend)(self, sel_registerName("output"));

	if (output != nil) {
		((void (*)(id, SEL, void *))objc_msgSend)(output, sel_registerName("emitSampleBuffer:"), sample_buffer);
	}
}

static void
passed_by(const char *class_name)
{
	Class cls = objc_getClass(class_name);
	SEL render = sel_registerName("renderSampleBuffer:forInput:");
	Method m = cls != NULL ? class_getInstanceMethod(cls, render) : NULL;

	if (!types_are(m, "v@:^{}@")) {
		say("hakios: cameracaptured: no -[%s renderSampleBuffer:forInput:]: left alone\n", class_name);
		return;
	}
	class_replaceMethod(cls, render, (IMP)gnr_render, method_getTypeEncoding(m));
	say("hakios: cameracaptured: %s passes its buffers by\n", class_name);
}

/* No sample buffer at all (the silent audio source's) is not passed on: nodes take it into arrays and abort */
typedef void (*emit_fn)(id, SEL, void *);
static emit_fn original_emit;

static void
sample_audio_level(CMSampleBufferRef sample, CMFormatDescriptionRef format, int *peak_out, int *rms_out,
    double *rate_out, uint32_t *ch_out)
{
	const AudioStreamBasicDescription *asbd = CMAudioFormatDescriptionGetStreamBasicDescription(format);
	if (asbd == NULL) {
		return;
	}
	if (rate_out != NULL) {
		*rate_out = asbd->mSampleRate;
	}
	if (ch_out != NULL) {
		*ch_out = asbd->mChannelsPerFrame;
	}
	if (asbd->mFormatID != kAudioFormatLinearPCM) {
		return;
	}
	CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
	char *data = NULL;
	size_t len = 0;
	if (block == NULL || CMBlockBufferGetDataPointer(block, 0, NULL, &len, &data) != kCMBlockBufferNoErr ||
	    data == NULL || len == 0) {
		return;
	}
	int peak = 0;
	double sum_sq = 0.0;
	size_t count = 0;
	if ((asbd->mFormatFlags & kAudioFormatFlagIsFloat) != 0 && asbd->mBitsPerChannel == 32) {
		const float *p = (const float *)data;
		count = len / sizeof(float);
		for (size_t i = 0; i < count; i++) {
			float v = p[i];
			int scaled = (int)(fabsf(v) * 32767.0f);
			if (scaled > 32768) {
				scaled = 32768;
			}
			if (scaled > peak) {
				peak = scaled;
			}
			sum_sq += (double)scaled * (double)scaled;
		}
	} else if ((asbd->mFormatFlags & kAudioFormatFlagIsSignedInteger) != 0 && asbd->mBitsPerChannel == 16) {
		const int16_t *p = (const int16_t *)data;
		count = len / sizeof(int16_t);
		for (size_t i = 0; i < count; i++) {
			int scaled = p[i] < 0 ? -(int)p[i] : (int)p[i];
			if (scaled > peak) {
				peak = scaled;
			}
			sum_sq += (double)scaled * (double)scaled;
		}
	}
	if (count > 0) {
		if (peak_out != NULL) {
			*peak_out = peak;
		}
		if (rms_out != NULL) {
			*rms_out = (int)sqrt(sum_sq / (double)count);
		}
	}
}

static bool
sample_is_sync(CMSampleBufferRef sample)
{
	CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
	if (attachments == NULL || CFArrayGetCount(attachments) == 0) {
		return true;
	}
	CFDictionaryRef dict = CFArrayGetValueAtIndex(attachments, 0);
	if (dict == NULL || CFGetTypeID(dict) != CFDictionaryGetTypeID()) {
		return true;
	}
	return CFDictionaryGetValue(dict, kCMSampleAttachmentKey_NotSync) != kCFBooleanTrue;
}

static pthread_mutex_t timing_lock = PTHREAD_MUTEX_INITIALIZER;
static mach_timebase_info_data_t timing_base;
static struct hakios_audio_timeline audio_line;
static struct hakios_video_timeline video_line;
static enum hakios_pts_domain video_domain = HAKIOS_PTS_HOST;
static bool video_domain_known;
static uint64_t video_bumps;
static Class audio_source_class, video_compressor_class;

static int64_t
cmtime_ns(CMTime t)
{
	return CMTimeConvertScale(t, 1000000000, kCMTimeRoundingMethod_RoundHalfAwayFromZero).value;
}

static int64_t
host_clock_ns(void)
{
	return cmtime_ns(CMClockGetTime(CMClockGetHostTimeClock()));
}

static bool
output_of(id output, Class cls)
{
	if (cls == Nil || output == nil) {
		return false;
	}
	id node = ((id (*)(id, SEL))objc_msgSend)(output, sel_registerName("node"));

	return node != nil && ((BOOL (*)(id, SEL, Class))objc_msgSend)(node, sel_registerName("isKindOfClass:"), cls);
}

static CMSampleBufferRef
copy_with_timing(CMSampleBufferRef sample, const CMSampleTimingInfo *timing)
{
	CMSampleBufferRef out = NULL;

	if (CMSampleBufferCreateCopyWithNewTiming(kCFAllocatorDefault, sample, 1, timing, &out) != noErr) {
		return NULL;
	}
	return out;
}

static CMSampleBufferRef
audio_on_host_clock(CMSampleBufferRef sample, CMFormatDescriptionRef format, CMTime raw, int64_t *placed_ns)
{
	const AudioStreamBasicDescription *asbd = CMAudioFormatDescriptionGetStreamBasicDescription(format);
	uint32_t rate = asbd != NULL && asbd->mSampleRate > 0 ? (uint32_t)llround(asbd->mSampleRate) : 0;
	uint32_t frames = (uint32_t)CMSampleBufferGetNumSamples(sample);
	static bool said;
	bool moved = false;
	int64_t now, pts;

	if (rate == 0 || frames == 0 || asbd->mFormatID != kAudioFormatLinearPCM) {
		return NULL;
	}
	now = host_clock_ns();
	pthread_mutex_lock(&timing_lock);
	pts = hakios_audio_timeline_place(&audio_line, frames, rate, now, &moved);
	uint64_t reanchors = audio_line.reanchors;
	pthread_mutex_unlock(&timing_lock);
	*placed_ns = pts;
	if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED)) {
		say("hakios: cameracaptured: audio on the host clock: %u frames at %u Hz, source pts %.3f s -> %.3f s (host %.3f s, timebase %u/%u = %llu Hz, CoreAudio assumes 24000000 Hz)\n",
		    frames, rate, CMTimeGetSeconds(raw), (double)pts / 1e9, (double)now / 1e9, timing_base.numer,
		    timing_base.denom, (unsigned long long)hakios_tick_hz(timing_base.numer, timing_base.denom));
	} else if (moved && reanchors <= 8) {
		say("hakios: cameracaptured: audio gap: timeline moved to %.3f s (host %.3f s, source pts %.3f s, %llu moves)\n",
		    (double)pts / 1e9, (double)now / 1e9, CMTimeGetSeconds(raw), (unsigned long long)reanchors);
	}
	CMSampleTimingInfo timing = {
		.duration = CMTimeMake(1, (int32_t)rate),
		.presentationTimeStamp = CMTimeMake(pts, 1000000000),
		.decodeTimeStamp = kCMTimeInvalid,
	};
	return copy_with_timing(sample, &timing);
}

static CMSampleBufferRef
video_on_host_clock(CMSampleBufferRef sample, CMTime raw, int64_t *placed_ns)
{
	CMSampleTimingInfo timing;
	int64_t now = host_clock_ns(), raw_ns = cmtime_ns(raw), host_ns;
	enum hakios_pts_domain was, domain;
	bool bumped = false, changed = false;

	if (CMSampleBufferGetSampleTimingInfo(sample, 0, &timing) != noErr || !CMTIME_IS_NUMERIC(raw)) {
		*placed_ns = raw_ns;
		return NULL;
	}
	pthread_mutex_lock(&timing_lock);
	was = video_domain;
	if (!video_domain_known ||
	    !hakios_pts_plausible(hakios_pts_to_host_ns(raw_ns, video_domain, timing_base.numer, timing_base.denom), now)) {
		domain = hakios_pts_domain_of(raw_ns, now, timing_base.numer, timing_base.denom);
		if (domain != HAKIOS_PTS_UNKNOWN) {
			changed = !video_domain_known || domain != video_domain;
			video_domain = domain;
			video_domain_known = true;
		}
	}
	domain = video_domain;
	host_ns = hakios_pts_to_host_ns(raw_ns, domain, timing_base.numer, timing_base.denom);
	host_ns = hakios_video_timeline_place(&video_line, host_ns, &bumped);
	if (bumped) {
		video_bumps++;
	}
	uint64_t bumps = video_bumps;
	pthread_mutex_unlock(&timing_lock);
	*placed_ns = host_ns;
	if (changed) {
		say("hakios: cameracaptured: encoded video pts %.3f s are %s (was %s): %.3f s on the host clock (host %.3f s)\n",
		    (double)raw_ns / 1e9, domain == HAKIOS_PTS_APPLE_BASE ? "24 MHz host seconds" : "host clock seconds",
		    was == HAKIOS_PTS_APPLE_BASE ? "24 MHz" : "host", (double)host_ns / 1e9, (double)now / 1e9);
	}
	if (bumped && bumps <= 8) {
		say("hakios: cameracaptured: encoded video pts %.3f s not after the last: moved to %.6f s (%llu moved)\n",
		    (double)raw_ns / 1e9, (double)host_ns / 1e9, (unsigned long long)bumps);
	}
	if (host_ns == raw_ns) {
		return NULL;
	}
	if (domain == HAKIOS_PTS_APPLE_BASE && CMTIME_IS_NUMERIC(timing.duration)) {
		timing.duration = CMTimeMake(hakios_apple_base_to_host_ns(cmtime_ns(timing.duration), timing_base.numer,
		    timing_base.denom), 1000000000);
	}
	if (CMTIME_IS_NUMERIC(timing.decodeTimeStamp)) {
		int64_t lead = raw_ns - cmtime_ns(timing.decodeTimeStamp);

		if (domain == HAKIOS_PTS_APPLE_BASE) {
			lead = hakios_apple_base_to_host_ns(lead, timing_base.numer, timing_base.denom);
		}
		timing.decodeTimeStamp = CMTimeMake(host_ns - lead, 1000000000);
	}
	timing.presentationTimeStamp = CMTimeMake(host_ns, 1000000000);
	return copy_with_timing(sample, &timing);
}

typedef void (*set_clock_fn)(id, SEL, CMClockRef);
static set_clock_fn original_staging_clock, original_orientation_clock, original_synchronizer_clock;

static void
master_clock_is_host(id self, SEL selector, CMClockRef clock, set_clock_fn original)
{
	static unsigned said;
	CMClockRef host = CMClockGetHostTimeClock();

	if (clock != NULL && clock != host && __atomic_fetch_add(&said, 1, __ATOMIC_RELAXED) < 6) {
		int64_t theirs = cmtime_ns(CMClockGetTime(clock)), ours = host_clock_ns();

		say("hakios: cameracaptured: %s master clock at %.3f s, host clock at %.3f s (%.4fx): the host clock is used\n",
		    object_getClassName(self), (double)theirs / 1e9, (double)ours / 1e9, ours != 0 ? (double)theirs / (double)ours : 0.0);
	}
	original(self, selector, clock != NULL ? host : NULL);
}

static void
staging_master_clock(id self, SEL selector, CMClockRef clock)
{
	master_clock_is_host(self, selector, clock, original_staging_clock);
}

static void
orientation_master_clock(id self, SEL selector, CMClockRef clock)
{
	master_clock_is_host(self, selector, clock, original_orientation_clock);
}

static void
synchronizer_master_clock(id self, SEL selector, CMClockRef clock)
{
	master_clock_is_host(self, selector, clock, original_synchronizer_clock);
}

static void
emit_sample_buffer(id self, SEL selector, void *sample_buffer)
{
	static bool audio_seen, movie_seen;
	static uint64_t audio_samples, video_frames, video_syncs, video_bytes;
	static uint64_t next_audio_log = 240000;
	static int audio_win_peak, audio_win_rms;
	static int64_t last_video_pts_ns, last_video_raw_ns;

	if (sample_buffer != NULL) {
		CMSampleBufferRef sample = sample_buffer, retimed = NULL;
		CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);

		if (format != NULL && CMSampleBufferGetNumSamples(sample) > 0) {
			FourCharCode media = CMFormatDescriptionGetMediaType(format);
			FourCharCode codec = CMFormatDescriptionGetMediaSubType(format);
			CMTime raw = CMSampleBufferGetPresentationTimeStamp(sample);

			if (media == kCMMediaType_Audio && output_of(self, audio_source_class)) {
				long n = (long)CMSampleBufferGetNumSamples(sample);
				int peak = -1, rms = -1;
				double rate = 0.0;
				uint32_t ch = 0;
				int64_t pts_ns = cmtime_ns(raw);

				retimed = audio_on_host_clock(sample, format, raw, &pts_ns);
				if (retimed != NULL) {
					sample = retimed;
				}
				sample_audio_level(sample, format, &peak, &rms, &rate, &ch);
				if (peak >= 0) {
					int prev = __atomic_load_n(&audio_win_peak, __ATOMIC_RELAXED);
					while (peak > prev &&
					    !__atomic_compare_exchange_n(&audio_win_peak, &prev, peak, false,
					        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
					}
					__atomic_store_n(&audio_win_rms, rms, __ATOMIC_RELAXED);
				}
				uint64_t total = __atomic_add_fetch(&audio_samples, (uint64_t)n, __ATOMIC_RELAXED);
				if (!__atomic_exchange_n(&audio_seen, true, __ATOMIC_RELAXED)) {
					say("hakios: cameracaptured: first capture audio buffer, %ld samples at %.3f s (source %.3f s, host %.3f s, %c%c%c%c %.0f Hz %u ch, peak %d)\n",
					    n, (double)pts_ns / 1e9, CMTimeGetSeconds(raw), (double)host_clock_ns() / 1e9,
					    (int)((codec >> 24) & 255), (int)((codec >> 16) & 255), (int)((codec >> 8) & 255),
					    (int)(codec & 255), rate, ch, peak);
				} else if (total >= __atomic_load_n(&next_audio_log, __ATOMIC_RELAXED)) {
					uint64_t expected = __atomic_load_n(&next_audio_log, __ATOMIC_RELAXED);
					if (total >= expected &&
					    __atomic_compare_exchange_n(&next_audio_log, &expected, expected + 240000,
					        false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
						int win_peak = __atomic_exchange_n(&audio_win_peak, 0, __ATOMIC_RELAXED);
						int win_rms = __atomic_load_n(&audio_win_rms, __ATOMIC_RELAXED);
						uint64_t vf = __atomic_load_n(&video_frames, __ATOMIC_RELAXED);
						uint64_t vs = __atomic_load_n(&video_syncs, __ATOMIC_RELAXED);
						uint64_t vb = __atomic_exchange_n(&video_bytes, 0, __ATOMIC_RELAXED);
						int64_t vpts = __atomic_load_n(&last_video_pts_ns, __ATOMIC_RELAXED);
						int64_t vraw = __atomic_load_n(&last_video_raw_ns, __ATOMIC_RELAXED);
						int64_t host = host_clock_ns();
						int64_t aend = pts_ns + hakios_frames_to_ns((uint64_t)n, (uint32_t)llround(rate));

						say("hakios: cameracaptured: capture stream progress: %llu audio samples (peak %d rms %d, pts %.3f s, source %.3f s), %llu video frames (%llu sync, %llu B, pts %.3f s, source %.3f s), host %.3f s, audio-video %+lld ms, audio lag %lld ms\n",
						    (unsigned long long)total, win_peak, win_rms, (double)pts_ns / 1e9, CMTimeGetSeconds(raw),
						    (unsigned long long)vf, (unsigned long long)vs, (unsigned long long)vb,
						    (double)vpts / 1e9, (double)vraw / 1e9, (double)host / 1e9,
						    vf > 0 ? (long long)((aend - vpts) / 1000000) : 0LL, (long long)((host - aend) / 1000000));
					}
				}
			} else if ((codec == kCMVideoCodecType_H264 || codec == kCMVideoCodecType_HEVC) &&
			    output_of(self, video_compressor_class)) {
				size_t bytes = CMSampleBufferGetTotalSampleSize(sample);
				bool sync = sample_is_sync(sample);
				int64_t pts_ns = cmtime_ns(raw);

				retimed = video_on_host_clock(sample, raw, &pts_ns);
				if (retimed != NULL) {
					sample = retimed;
				}
				__atomic_add_fetch(&video_frames, 1, __ATOMIC_RELAXED);
				if (sync) {
					__atomic_add_fetch(&video_syncs, 1, __ATOMIC_RELAXED);
				}
				__atomic_add_fetch(&video_bytes, (uint64_t)bytes, __ATOMIC_RELAXED);
				__atomic_store_n(&last_video_pts_ns, pts_ns, __ATOMIC_RELAXED);
				__atomic_store_n(&last_video_raw_ns, cmtime_ns(raw), __ATOMIC_RELAXED);
				if (!__atomic_exchange_n(&movie_seen, true, __ATOMIC_RELAXED)) {
					CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(format);

					say("hakios: cameracaptured: first encoded video buffer (%dx%d %.4s %zu B %s) at %.3f s (source %.3f s, host %.3f s)\n",
					    size.width, size.height, codec == kCMVideoCodecType_H264 ? "avc1" : "hvc1",
					    bytes, sync ? "sync" : "delta", (double)pts_ns / 1e9, CMTimeGetSeconds(raw),
					    (double)host_clock_ns() / 1e9);
				}
			}
		}
		original_emit(self, selector, sample);
		if (retimed != NULL) {
			CFRelease(retimed);
		}
	}
}

static BOOL
no_feature(__unused id self, __unused SEL selector)
{
	return NO;
}

static unsigned
features_off(void)
{
	static const char *const classes[] = {
		"FigCaptureSourceVideoFormat", "FigCaptureSourceFormat", "FigCaptureSourceAttributes", "FigCaptureSourceConfiguration",
	};
	static const char *const selectors[] = {
		"isSmartStyleRenderingSupported", "isApplyStandardSmartStyleForStillsWhenNoStyleRequestedSupported",
		"isBackgroundBlurSupported", "isBackgroundBlurApertureSupported", "isBackgroundReplacementSupported",
		"isStudioLightingSupported", "isStudioLightSupported", "isStudioLightingIntensitySupported",
		"isCenterStageSupported", "isCenterStageRectOfInterestSupported", "isCenterStageMetadataDeliverySupported",
		"isCenterStageForceEnableSupported", "isSmartFramingSupported", "isAutoSmartFramingSupported",
		"isSmartFramingMonitoringSupported", "isSmartFramingAutoZoomSupported", "isSmartFramingAutoRotationSupported",
		"isReactionSupported", "isRaiseGestureSupported", "isPanGestureProxySupported",
		"isDepthDataDeliverySupported", "isVisionDataDeliverySupported", "isEyeDetectionSupported",
		"isAttentionDetectionSupported", "isFaceTrackingSupported", "isSceneClassificationMetadataSupported",
		"isSemanticDevelopmentSupported", "isVideoPreviewHistogramMetadataSupported", "isDeepFusionSupported",
		"isDeepZoomSupported", "isLowLightVideoNoiseReductionSupported",
		"videoStabilizationSupported", "stillImageStabilizationSupported", "hevcPreferred",
		"isCinematicVideoSupported", "isCinematicMetadataCaptureSupported", "isIrisVideoStabilizationSupported",
		"isPortraitAutoSuggestSupported", "isSemanticStyleRenderingSupported", "isStillImageStabilizationSupported",
		"isStreamingDepthSupported", "isStreamingDepthOnlyPrivatelySupported", "isStillImageDepthSupported",
		"isVideoHDRFusionSupported", "backgroundBlurEnabled", "depthDataDeliveryEnabled",
		"isCinematicVideoCaptureEnabled", "isCinematicVideoMetadataCaptureEnabled", "isSmartFramingEnabled",
		"reactionEffectsEnabled", "reactionEffectsSupported",
	};
	unsigned replaced = 0;

	for (size_t c = 0; c < sizeof(classes) / sizeof(classes[0]); c++) {
		Class cls = objc_getClass(classes[c]);
		unsigned count = 0;
		Method *methods = cls != NULL ? class_copyMethodList(cls, &count) : NULL;

		for (unsigned i = 0; i < count; i++) {
			const char *name = sel_getName(method_getName(methods[i]));

			for (size_t k = 0; k < sizeof(selectors) / sizeof(selectors[0]); k++) {
				if (strcmp(name, selectors[k]) == 0 && types_are(methods[i], "B@:")) {
					method_setImplementation(methods[i], (IMP)no_feature);
					replaced++;
					break;
				}
			}
		}
		free(methods);
	}
	return replaced;
}

static bool
source_is_rear(id self)
{
	Class cls = object_getClass(self);
	SEL pos_sel = sel_registerName("position");
	Method pos_m = cls != NULL ? class_getInstanceMethod(cls, pos_sel) : NULL;

	if (types_are(pos_m, "i@:")) {
		return ((int (*)(id, SEL))objc_msgSend)(self, pos_sel) == 1;
	}
	if (types_are(pos_m, "q@:")) {
		return ((long (*)(id, SEL))objc_msgSend)(self, pos_sel) == 1;
	}
	SEL port_sel = sel_registerName("portType");
	Method port_m = cls != NULL ? class_getInstanceMethod(cls, port_sel) : NULL;

	if (types_are(port_m, "@@:")) {
		id port = ((id (*)(id, SEL))objc_msgSend)(self, port_sel);
		if (port != nil && CFGetTypeID((CFTypeRef)port) == CFStringGetTypeID()) {
			return CFStringFind((CFStringRef)port, CFSTR("Back"), 0).location != kCFNotFound;
		}
	}
	return false;
}

static BOOL
rear_flash_available(id self, __unused SEL selector)
{
	return source_is_rear(self) ? YES : NO;
}

typedef id (*attrs_init_fn)(id, SEL, id);
static attrs_init_fn original_ext_attrs_init;

static bool
dict_is_rear_camera(CFDictionaryRef dict)
{
	CFTypeRef pos = CFDictionaryGetValue(dict, CFSTR("Position"));
	int value = 0;

	if (pos != NULL && CFGetTypeID(pos) == CFNumberGetTypeID() &&
	    CFNumberGetValue((CFNumberRef)pos, kCFNumberIntType, &value)) {
		return value == 1;
	}
	return false;
}

static id
ext_attrs_init(id self, SEL selector, id dict)
{
	if (torch >= 0 && dict != nil && CFGetTypeID((CFTypeRef)dict) == CFDictionaryGetTypeID() &&
	    dict_is_rear_camera((CFDictionaryRef)dict)) {
		CFMutableDictionaryRef fixed = CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)dict);

		if (fixed != NULL) {
			CFDictionarySetValue(fixed, CFSTR("Flash"), kCFBooleanTrue);
			CFDictionarySetValue(fixed, CFSTR("Torch"), kCFBooleanTrue);
			id result = original_ext_attrs_init(self, selector, (id)fixed);
			CFRelease(fixed);
			return result;
		}
	}
	return original_ext_attrs_init(self, selector, dict);
}

static unsigned
rear_flash_on(void)
{
	static const char *const selectors[] = {
		"hasFlash", "hasTorch", "flashSupported", "torchSupported",
		"isFlashSupported", "isTorchSupported", "isFlashAvailable", "isTorchAvailable",
	};
	Class cls = objc_getClass("FigCaptureSourceAttributes");
	unsigned count = 0, replaced = 0;
	Method *methods = cls != NULL ? class_copyMethodList(cls, &count) : NULL;
	IMP was;

	for (unsigned i = 0; i < count; i++) {
		const char *name = sel_getName(method_getName(methods[i]));

		for (size_t k = 0; k < sizeof(selectors) / sizeof(selectors[0]); k++) {
			if (strcmp(name, selectors[k]) == 0 && types_are(methods[i], "B@:")) {
				method_setImplementation(methods[i], (IMP)rear_flash_available);
				replaced++;
				break;
			}
		}
	}
	free(methods);
	if (replace("FigCaptureSourceExtendedAttributes", "initWithAttributesDictionary:", "@@:@",
	    (IMP)ext_attrs_init, &was)) {
		original_ext_attrs_init = (attrs_init_fn)was;
		replaced++;
	}
	if (replace("FigCaptureThermalMonitor", "maxTorchLevel", "f@:", (IMP)max_torch_level, NULL)) {
		replaced++;
	}
	if (replace("FigCapturePowerMonitor", "maxTorchLevel", "f@:", (IMP)max_torch_level, NULL)) {
		replaced++;
	}
	return replaced;
}

/* The portrait filters' prewarming: nobody takes a portrait here */
static void
no_prewarm(__unused id self, __unused SEL selector, __unused unsigned version, __unused BOOL styles)
{
}

static void
no_prewarm_void(__unused id self, __unused SEL selector)
{
}

typedef id (*id_getter)(id, SEL);
static id_getter original_movie_video_settings;

typedef void (*bool_setter)(id, SEL, BOOL);
static bool_setter original_set_speed;

static id
movie_video_settings(id self, SEL selector)
{
	id raw = original_movie_video_settings(self, selector);

	if (raw == nil || CFGetTypeID((CFTypeRef)raw) != CFDictionaryGetTypeID()) {
		return raw;
	}
	CFDictionaryRef dict = (CFDictionaryRef)raw;
	CFTypeRef codec = CFDictionaryGetValue(dict, CFSTR("AVVideoCodecKey"));
	CFTypeRef props_val = CFDictionaryGetValue(dict, CFSTR("AVVideoCompressionPropertiesKey"));
	CFDictionaryRef props = (props_val != NULL && CFGetTypeID(props_val) == CFDictionaryGetTypeID()) ?
	    (CFDictionaryRef)props_val : NULL;
	int64_t width = 0, height = 0, cur_bitrate = 0, cur_keyint = 0;
	CFTypeRef w_val = CFDictionaryGetValue(dict, CFSTR("AVVideoWidthKey"));
	CFTypeRef h_val = CFDictionaryGetValue(dict, CFSTR("AVVideoHeightKey"));
	if (w_val != NULL && CFGetTypeID(w_val) == CFNumberGetTypeID()) {
		CFNumberGetValue((CFNumberRef)w_val, kCFNumberSInt64Type, &width);
	}
	if (h_val != NULL && CFGetTypeID(h_val) == CFNumberGetTypeID()) {
		CFNumberGetValue((CFNumberRef)h_val, kCFNumberSInt64Type, &height);
	}
	int64_t min_bitrate = (width * height >= 1920 * 1080) ? 12000000 :
	    (width * height >= 1280 * 720) ? 8000000 : 4000000;
	if (props != NULL) {
		CFTypeRef br_val = CFDictionaryGetValue(props, CFSTR("AverageBitRate"));
		CFTypeRef ki_val = CFDictionaryGetValue(props, CFSTR("MaxKeyFrameInterval"));
		if (br_val != NULL && CFGetTypeID(br_val) == CFNumberGetTypeID()) {
			CFNumberGetValue((CFNumberRef)br_val, kCFNumberSInt64Type, &cur_bitrate);
		}
		if (ki_val != NULL && CFGetTypeID(ki_val) == CFNumberGetTypeID()) {
			CFNumberGetValue((CFNumberRef)ki_val, kCFNumberSInt64Type, &cur_keyint);
		}
	}
	bool codec_ok = codec != NULL && CFGetTypeID(codec) == CFStringGetTypeID() &&
	    CFEqual(codec, CFSTR("avc1"));
	bool reorder_ok = props != NULL &&
	    CFDictionaryGetValue(props, CFSTR("AllowFrameReordering")) == kCFBooleanFalse;
	CFTypeRef profile = props != NULL ? CFDictionaryGetValue(props, CFSTR("ProfileLevel")) : NULL;
	bool profile_ok = profile != NULL && CFGetTypeID(profile) == CFStringGetTypeID() &&
	    CFEqual(profile, CFSTR("H264_Main_AutoLevel"));
	bool speed_ok = props != NULL &&
	    CFDictionaryGetValue(props, CFSTR("PrioritizeEncodingSpeedOverQuality")) == kCFBooleanFalse;
	bool bitrate_ok = cur_bitrate >= min_bitrate &&
	    (props == NULL || CFDictionaryGetValue(props, CFSTR("DataRateLimits")) == NULL);
	bool keyint_ok = cur_keyint > 0 && cur_keyint <= 10;

	if (codec_ok && reorder_ok && profile_ok && speed_ok && bitrate_ok && keyint_ok) {
		return raw;
	}
	CFMutableDictionaryRef fixed = CFDictionaryCreateMutableCopy(NULL, 0, dict);
	if (fixed == NULL) {
		return raw;
	}
	CFDictionarySetValue(fixed, CFSTR("AVVideoCodecKey"), CFSTR("avc1"));
	CFMutableDictionaryRef new_props = props != NULL ? CFDictionaryCreateMutableCopy(NULL, 0, props) :
	    CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	int64_t final_bitrate = cur_bitrate >= min_bitrate ? cur_bitrate : min_bitrate;
	if (new_props != NULL) {
		CFDictionarySetValue(new_props, CFSTR("ProfileLevel"), CFSTR("H264_Main_AutoLevel"));
		CFDictionarySetValue(new_props, CFSTR("AllowFrameReordering"), kCFBooleanFalse);
		CFDictionarySetValue(new_props, CFSTR("PrioritizeEncodingSpeedOverQuality"), kCFBooleanFalse);
		CFNumberRef br_num = CFNumberCreate(NULL, kCFNumberSInt64Type, &final_bitrate);
		int32_t keyint = 10;
		CFNumberRef ki_num = CFNumberCreate(NULL, kCFNumberSInt32Type, &keyint);
		double keydur = 1.0;
		CFNumberRef kd_num = CFNumberCreate(NULL, kCFNumberFloat64Type, &keydur);
		if (br_num != NULL) {
			CFDictionarySetValue(new_props, CFSTR("AverageBitRate"), br_num);
			CFRelease(br_num);
		}
		if (ki_num != NULL) {
			CFDictionarySetValue(new_props, CFSTR("MaxKeyFrameInterval"), ki_num);
			CFRelease(ki_num);
		}
		if (kd_num != NULL) {
			CFDictionarySetValue(new_props, CFSTR("MaxKeyFrameIntervalDuration"), kd_num);
			CFRelease(kd_num);
		}
		CFDictionaryRemoveValue(new_props, CFSTR("DataRateLimits"));
		CFDictionaryRemoveValue(new_props, CFSTR("H264EntropyMode"));
		CFDictionaryRemoveValue(new_props, CFSTR("BaseLayerFrameRate"));
		CFDictionaryRemoveValue(new_props, CFSTR("BaseLayerBitRateFraction"));
		CFDictionarySetValue(fixed, CFSTR("AVVideoCompressionPropertiesKey"), new_props);
		CFRelease(new_props);
	}
	((void (*)(id, SEL, id))objc_msgSend)(self, sel_registerName("setVideoSettings:"), (id)fixed);
	CFRelease(fixed);
	static bool said;
	if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED)) {
		say("hakios: cameracaptured: movie videoSettings rewritten to avc1 (main, no B-frames, quality, %lld bps, keyint 10)\n",
		    (long long)final_bitrate);
	}
	return original_movie_video_settings(self, selector);
}

static void
force_quality_over_speed(id self, SEL selector, __unused BOOL value)
{
	original_set_speed(self, selector, NO);
}

/*
 * The photograph's encoder: HEIC is HEVC, and VideoToolbox here has only the iPhone's hardware HEVC encoders.
 * Apple's software codec (VCPHEVC.videocodec) has an encoder its own registration leaves out; it is
 * registered here, as the codec registers its decoder.
 */
static void
register_hevc_encoder(void)
{
	void *codec = dlopen("/System/Library/VideoCodecs/VCPHEVC.videocodec", RTLD_NOW | RTLD_LOCAL);
	void *vt = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW | RTLD_GLOBAL);
	void *create = codec != NULL ? dlsym(codec, "HEVCVideoEncoder_CreateInstance") : NULL;
	int (*register_encoder)(uint32_t, CFDictionaryRef, void *) = vt != NULL ? dlsym(vt, "VTRegisterVideoEncoderWithInfo") : NULL;
	CFStringRef *id_key = vt != NULL ? dlsym(vt, "kVTVideoEncoderList_EncoderID") : NULL;
	CFStringRef *name_key = vt != NULL ? dlsym(vt, "kVTVideoEncoderList_EncoderName") : NULL;
	CFStringRef *hardware_key = vt != NULL ? dlsym(vt, "kVTVideoEncoderList_IsHardwareAccelerated") : NULL;

	if (create == NULL || register_encoder == NULL || id_key == NULL || name_key == NULL || hardware_key == NULL) {
		say("hakios: cameracaptured: no software HEVC encoder to register\n");
		return;
	}
	const void *keys[] = { *id_key, *name_key, *hardware_key };
	const void *values[] = { CFSTR("com.apple.videotoolbox.videoencoder.hevc.vcp"), CFSTR("HEVC (VCPHEVC, software)"),
		kCFBooleanFalse };
	CFDictionaryRef info = CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
	int status = register_encoder('hvc1', info, create);

	CFRelease(info);
	say("hakios: cameracaptured: the software HEVC encoder registered for 'hvc1' (%d)\n", status);
}

static void
register_h264_encoder(void)
{
	void *codec = dlopen("/System/Library/VideoCodecs/H264SW.videocodec", RTLD_NOW | RTLD_LOCAL);
	void (*register_encoder)(void) = codec != NULL ? dlsym(codec, "VCPAVCRegisterEncoder") : NULL;

	if (register_encoder == NULL) {
		say("hakios: cameracaptured: no software H.264 encoder to register\n");
		return;
	}
	register_encoder();
	say("hakios: cameracaptured: requested software H.264 registration for 'avc1'\n");
}

static bool
replace_class_method(const char *class_name, const char *selector, const char *types, IMP with, IMP *original)
{
	Class cls = objc_getClass(class_name);
	Method m = cls ? class_getClassMethod(cls, sel_registerName(selector)) : NULL;

	if (!types_are(m, types)) {
		say("hakios: cameracaptured: no +[%s %s] of type %s: left alone\n", class_name, selector, types);
		return false;
	}
	if (original != NULL) {
		*original = method_getImplementation(m);
	}
	method_setImplementation(m, with);
	return true;
}

static void
camera_init(void)
{
	IMP was;

	if (!replace_class_method("BWFigCaptureDeviceVendor", "sharedCaptureDeviceVendorWithDefaultDeviceCreateFunction:",
	    "@@:^?", (IMP)vendor_factory, &was)) {
		say("hakios: cameracaptured: the camera is left alone\n");
		return;
	}
	original_factory = (factory_fn)was;
	replace("FigVideoCaptureConnectionConfiguration", "videoStabilizationMethod", "i@:", (IMP)no_stabilization, NULL);
	replace("FigVideoCaptureConnectionConfiguration", "videoStabilizationType", "i@:", (IMP)no_stabilization, NULL);
	replace("FigCaptureSourceVideoFormat", "isStabilizationModeSupported:", "B@:i", (IMP)no_stabilization_arg, NULL);
	replace("FigCaptureSourceVideoFormat", "isVideoStabilizationStrengthSupported:", "B@:i", (IMP)no_stabilization_arg, NULL);
	replace("FigCaptureSourceConfiguration", "videoStabilizationStrength", "i@:", (IMP)no_stabilization, NULL);
	if (replace("BWAudioSourceNode", "start:", "B@:^@", (IMP)audio_source_start, &was)) {
		original_audio_start = (start_fn)was;
	}
	if (replace("FigCaptureStillImageSettings", "qualityPrioritization", "i@:", (IMP)quality_prioritization, &was)) {
		original_quality = (int_getter)was;
	}
	if (replace("FigCaptureSourceAttributes", "stillImageNoiseReductionAndFusionScheme", "i@:", (IMP)fusion_scheme, &was)) {
		original_scheme = (int_getter)was;
	}
	replace("FigCaptureSourceVideoFormat", "usesPacked10BitFirmwareStillImageOutputPixelFormat", "B@:",
	    (IMP)no_packed_stills, NULL);
	replace("FigCaptureSourceVideoFormat", "isHDRSupported", "B@:", (IMP)no_hdr, NULL);
#if defined(HAKIOS_CAMERA_IPAD9)
	replace("FigCaptureSourceAttributes", "geometricDistortionCorrectionSupported", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceConfiguration", "geometricDistortionCorrectionEnabled", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceConfiguration", "isCinematicFramingSupported", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceConfiguration", "cinematicFramingEnabled", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceConfiguration", "manualCinematicFramingEnabled", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceVideoFormat", "isCinematicFramingSupported", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceVideoFormat", "intelligentDistortionCorrectionSupported", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceVideoFormat", "distortionCompensationSupported", "B@:", (IMP)no_hdr, NULL);
	replace("FigCaptureSourceVideoFormat", "stillImageGDCSourceMode", "i@:", (IMP)no_stabilization, NULL);
#endif
	replace("BWGNRNode", "renderSampleBuffer:forInput:", "v@:^{}@", (IMP)gnr_render, NULL);
	say("hakios: cameracaptured: %u preview effects turned off\n", features_off());
	if (torch >= 0) {
		say("hakios: cameracaptured: %u rear flash attributes enabled\n", rear_flash_on());
	}
	passed_by("BWVideoDefringingNode");
	/*
	 * The preview stitcher joins the wide camera's preview with the ultra wide's (the frame's outside); there is
	 * one camera here, and its Core Image kernels (BWPreviewStitcherNodeCoreImageArchive's, compiled anew by
	 * our Metal compiler) gave pictures of zeros: the preview's frames were displayed (BWImageQueueSinkNode, about
	 * 8 a second) and every one of them was black, green where the zoom button's glass took its colour. The wide
	 * camera's buffer is passed on as it is; the Preview Scaler after it makes it the preview's size.
	 */
	replace("BWPreviewStitcherNode", "renderSampleBuffer:forInput:", "v@:^{}@", (IMP)gnr_render, NULL);
	mach_timebase_info(&timing_base);
	audio_source_class = objc_getClass("BWAudioSourceNode");
	video_compressor_class = objc_getClass("BWVideoCompressorNode");
	if (replace("BWIrisStagingNode", "setMasterClock:", "v@:^{OpaqueCMClock=}", (IMP)staging_master_clock, &was)) {
		original_staging_clock = (set_clock_fn)was;
	}
	if (replace("BWVideoOrientationMetadataNode", "setMasterClock:", "v@:^{OpaqueCMClock=}", (IMP)orientation_master_clock, &was)) {
		original_orientation_clock = (set_clock_fn)was;
	}
	if (replace("BWSynchronizerNode", "setMasterClock:", "v@:^{OpaqueCMClock=}", (IMP)synchronizer_master_clock, &was)) {
		original_synchronizer_clock = (set_clock_fn)was;
	}
	if (replace("BWNodeOutput", "emitSampleBuffer:", "v@:^{}", (IMP)emit_sample_buffer, &was)) {
		original_emit = (emit_fn)was;
	}
	replace_class_method("BWCoreImageFilterRenderer", "prewarmPortraitFilterVersion:semanticStyleFilters:", "v@:IB",
	    (IMP)no_prewarm, NULL);
	replace_class_method("BWCoreImageFilterRenderer", "prewarmCoreImageSDOFRenderingFilter", "v@:",
	    (IMP)no_prewarm_void, NULL);
	replace_class_method("BWCoreImageFilterRenderer", "_prewarmCoreImagePortraitFilterV1", "v@:",
	    (IMP)no_prewarm_void, NULL);
	if (replace("FigCaptureMovieFileRecordingSettings", "videoSettings", "@@:", (IMP)movie_video_settings, &was)) {
		original_movie_video_settings = (id_getter)was;
	}
	replace("BWVideoCompressorNode", "prioritizeEncodingSpeedOverQuality", "B@:", (IMP)no_feature, NULL);
	if (replace("BWVideoCompressorNode", "setPrioritizeEncodingSpeedOverQuality:", "v@:B",
	    (IMP)force_quality_over_speed, &was)) {
		original_set_speed = (bool_setter)was;
	}
	preview_path();
	register_hevc_encoder();
	register_h264_encoder();
	say("hakios: cameracaptured: the camera is the kernel's (/dev/hakios-camera)\n");
}

/*
 * The Preview Scaler (a BWPixelTransferNode of the preview sink, crop mode 1) crops each buffer to the rect in its
 * metadata ("FinalCropRect"), which the preview stitcher wrote NaN (its camera information has no base zoom factor
 * here): the transfer from a NaN rect is -21774 and the preview stays dark. In crop mode 0 the node takes the whole
 * buffer: the preview is the camera's picture as it is, its overscan included, but a picture.
 */
typedef void (*crop_mode_fn)(id, SEL, int);
static crop_mode_fn original_set_crop_mode;

static IMP original_pixel_transfer_render;
static IMP original_pixel_transfer_prepare;
static IMP original_pixel_transfer_end;

typedef OSStatus (*session_set_fn)(CFTypeRef, CFStringRef, CFTypeRef);

static pthread_mutex_t transfer_lock = PTHREAD_MUTEX_INITIALIZER;
static CFTypeRef transfer_done[16];
static unsigned transfer_done_count, transfer_done_next;

void
hakios_camera_transfer_reset(void)
{
	pthread_mutex_lock(&transfer_lock);
	transfer_done_count = 0;
	transfer_done_next = 0;
	pthread_mutex_unlock(&transfer_lock);
}

static void
transfer_on_cpu(id self)
{
	static session_set_fn set;
	static CFStringRef keys[2];
	static bool looked, said;

	pthread_mutex_lock(&transfer_lock);
	if (!looked) {
		looked = true;
		set = (session_set_fn)dlsym(RTLD_DEFAULT, "VTSessionSetProperty");
		CFStringRef *gpu = dlsym(RTLD_DEFAULT, "kVTPixelTransferPropertyKey_EnableGPUAcceleratedTransfer");
		CFStringRef *hw = dlsym(RTLD_DEFAULT, "kVTPixelTransferPropertyKey_EnableHardwareAcceleratedTransfer");
		keys[0] = gpu != NULL ? *gpu : CFSTR("EnableGPUAcceleratedTransfer");
		keys[1] = hw != NULL ? *hw : CFSTR("EnableHardwareAcceleratedTransfer");
	}
	if (set == NULL) {
		pthread_mutex_unlock(&transfer_lock);
		return;
	}
	for (Class cls = object_getClass(self); cls != Nil && cls != objc_getClass("BWNode"); cls = class_getSuperclass(cls)) {
		unsigned count = 0;
		Ivar *ivars = class_copyIvarList(cls, &count);

		for (unsigned i = 0; i < count; i++) {
			const char *type = ivar_getTypeEncoding(ivars[i]), *name = ivar_getName(ivars[i]);

			if (!said) {
				say("hakios: cameracaptured: %s ivar %s %s\n", class_getName(cls), name ? name : "?", type ? type : "?");
			}
			if (type == NULL || type[0] != '^' || (strstr(type, "VT") == NULL && strstr(type, "Transfer") == NULL &&
			    strstr(type, "Rotation") == NULL)) {
				continue;
			}
			CFTypeRef session = *(CFTypeRef *)((char *)self + ivar_getOffset(ivars[i]));
			bool seen = session == NULL;

			for (unsigned k = 0; k < transfer_done_count && !seen; k++) {
				seen = transfer_done[k] == session;
			}
			if (seen) {
				continue;
			}
			OSStatus gpu = set(session, keys[0], kCFBooleanFalse);
			OSStatus hw = set(session, keys[1], kCFBooleanFalse);

			transfer_done[transfer_done_next] = session;
			transfer_done_next = (transfer_done_next + 1) % (sizeof(transfer_done) / sizeof(transfer_done[0]));
			if (transfer_done_count < sizeof(transfer_done) / sizeof(transfer_done[0])) {
				transfer_done_count++;
			}
			say("hakios: cameracaptured: %s %s (%s): GPU transfer off %d, hardware transfer off %d\n", class_getName(cls),
			    name ? name : "?", type, (int)gpu, (int)hw);
		}
		free(ivars);
	}
	said = true;
	pthread_mutex_unlock(&transfer_lock);
}

static void
pixel_transfer_prepare(id self, SEL sel)
{
	((void (*)(id, SEL))original_pixel_transfer_prepare)(self, sel);
	transfer_on_cpu(self);
}

static void
pixel_transfer_end(id self, SEL sel, id input)
{
	((void (*)(id, SEL, id))original_pixel_transfer_end)(self, sel, input);
	hakios_camera_transfer_reset();
}

static void
pixel_transfer_render(id self, SEL sel, CMSampleBufferRef sample, id input)
{
	void *pool = objc_autoreleasePoolPush();

	transfer_on_cpu(self);

	((void (*)(id, SEL, CMSampleBufferRef, id))original_pixel_transfer_render)(self, sel, sample, input);
	transfer_on_cpu(self);
	objc_autoreleasePoolPop(pool);
}

/*
 * The stitcher, passed by (below), also turned the camera's landscape buffer (4032x3024) into the preview's
 * portrait (828x1792), by the rotation the graph gives it (setRotationDegrees:). Passed by, the Preview Scaler
 * scaled the landscape buffer into the portrait one and wrote only bands of it: the rest of each frame stayed the
 * YCbCr black of an unwritten buffer (logs/054046-run.log, fb_yuv's profile). The rotation is handed to the
 * Preview Scaler instead.
 */
typedef void (*rotation_fn)(id, SEL, int);
static rotation_fn original_stitcher_rotation;
static int stitcher_rotation = -1;

static void
stitcher_set_rotation(id self, SEL sel, int degrees)
{
	__atomic_store_n(&stitcher_rotation, degrees, __ATOMIC_RELAXED);
	original_stitcher_rotation(self, sel, degrees);
}

static void
set_crop_mode(id self, SEL sel, int mode)
{
	static int told;

	if (mode == 1 && !told) {
		told = 1;
		say("hakios: cameracaptured: a pixel transfer's crop mode 1 (the buffer's FinalCropRect) taken as 0\n");
	}
	original_set_crop_mode(self, sel, mode == 1 ? 0 : mode);
	if (mode == 1) {
		SEL rotate = sel_registerName("setRotationDegrees:");
		int rot = __atomic_load_n(&stitcher_rotation, __ATOMIC_RELAXED);
		int degrees = rot >= 0 ? rot : 90;

		if (class_respondsToSelector(object_getClass(self), rotate)) {
			((void (*)(id, SEL, int))objc_msgSend)(self, rotate, degrees);
			say("hakios: cameracaptured: the Preview Scaler turns the camera's buffer by %d degrees (the stitcher's, which is "
			    "passed by%s)\n", degrees, rot >= 0 ? "" : "; none given yet: 90");
		} else {
			say("hakios: cameracaptured: the Preview Scaler has no setRotationDegrees: the preview stays unturned\n");
		}
	}
}

static void
preview_path(void)
{
	IMP crop, rotation;

	if (replace("BWPreviewStitcherNode", "setRotationDegrees:", "v@:i", (IMP)stitcher_set_rotation, &rotation)) {
		original_stitcher_rotation = (rotation_fn)rotation;
	}

	if (replace("BWPixelTransferNode", "setCropMode:", "v@:i", (IMP)set_crop_mode, &crop)) {
		original_set_crop_mode = (crop_mode_fn)crop;
	}
	if (replace("BWPixelTransferNode", "prepareForCurrentConfigurationToBecomeLive", "v@:",
	    (IMP)pixel_transfer_prepare, &original_pixel_transfer_prepare)) {
		say("hakios: cameracaptured: pixel transfer sessions configured for CPU before live\n");
	}
	replace("BWPixelTransferNode", "didReachEndOfDataForInput:", "v@:@", (IMP)pixel_transfer_end,
	    &original_pixel_transfer_end);
	if (replace("BWPixelTransferNode", "renderSampleBuffer:forInput:", "v@:^{}@", (IMP)pixel_transfer_render,
	    &original_pixel_transfer_render)) {
		say("hakios: cameracaptured: pixel transfer temporaries drained after each render\n");
	}
}

/* CMCapture may come after this library: the methods are replaced once its classes are there */
static void
image_added(__unused const struct mach_header *header, __unused intptr_t slide)
{
	static bool torch_done, camera_done;

	if (torch >= 0 && !torch_done && objc_getClass("FigFlashlightLocal") != NULL) {
		torch_done = true;
		flashlight_init();
	}
	if (camera && !camera_done && objc_getClass("BWFigCaptureDeviceVendor") != NULL) {
		camera_done = true;
		camera_init();
	}
}

__attribute__((constructor)) static void
capture_init(void)
{
	torch = open("/dev/hakios-torch", O_WRONLY);
	camera = access("/dev/hakios-camera", F_OK) == 0;
	if (torch < 0 && !camera) {
		return;                 /* neither a flashlight (torch=3) nor a camera (cam=5) in the kernel: Apple's code */
	}
	_dyld_register_func_for_add_image(image_added);
}
