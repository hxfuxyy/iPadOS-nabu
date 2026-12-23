#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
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
#include <sys/mount.h>
#include <sys/stat.h>

#include "capture_timing.h"
#include "recording_rate.h"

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
	 * Retained as Apple's would be: object_setIvar() does not retain when the runtime does not know
	 * the ivar is strong, and the release below then freed our stream under FigFlashlightLocal
	 * (cameracaptured crashed in objc_msgSend).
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

static int
zero_thermal_level(__unused id self, __unused SEL selector)
{
	return 0;
}

static unsigned int
zero_unsigned_level(__unused id self, __unused SEL selector)
{
	return 0;
}

typedef void (*float_setter)(id, SEL, float);
static float_setter original_set_max_torch_level;

static void
force_max_torch_level(id self, SEL selector, __unused float level)
{
	original_set_max_torch_level(self, selector, 1.0f);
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
	replace("FigCaptureThermalMonitor", "thermalLevel", "i@:", (IMP)zero_thermal_level, NULL);
	replace("FigCaptureThermalMonitor", "systemThermalLevel", "i@:", (IMP)zero_thermal_level, NULL);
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
 * Still noise reduction and fusion scheme 2 at most. N104's plist says 4 (unified bracketing),
 * whose NRF DenoiseFusePipeline needs imageblock kernels (adjustEvmPyramidColor) that a GPU without
 * tile shaders cannot run, so every photo failed (-16808, "Processor coordinator setup previously
 * failed"). Scheme 2 is what iOS 16.5 had for this phone (D22): FigCaptureStillImageSinkPipeline
 * with BWGNRNode, passed by below.
 */
static int_getter original_scheme;
static int_getter original_pipeline_scheme;
typedef void (*int_setter)(id, SEL, int);
static int_setter original_set_pipeline_scheme;

static int
clamp_fusion_scheme(int asked)
{
	static bool said;

	if (asked > 2 && !said) {
		said = true;
		say("hakios: cameracaptured: a photograph's noise reduction and fusion scheme %d taken as 2 (GNR, as on 16.5)\n",
		    asked);
	}
	return asked > 2 ? 2 : asked;
}

static int
fusion_scheme(id self, SEL selector)
{
	return clamp_fusion_scheme(original_scheme(self, selector));
}

static int
pipeline_fusion_scheme(id self, SEL selector)
{
	return clamp_fusion_scheme(original_pipeline_scheme(self, selector));
}

static void
set_pipeline_fusion_scheme(id self, SEL selector, int scheme)
{
	original_set_pipeline_scheme(self, selector, clamp_fusion_scheme(scheme));
}

/*
 * N104's formats deliver stills as packed 10-bit 'pf20'
 * ("UsesPacked10BitFirmwareStillImageOutputPixelFormat"), which this ISP does not write
 * (camera_device.c: 420f, 420v, BGRA); the still buffer stayed empty. Use 8-bit stills.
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
 * No HDR stills: with scheme 2 the pipeline puts a BWHDRNode before noise reduction wherever the
 * format says HDR (N104's do), and its sample buffer processor is the iPhone's, missing here:
 * -[BWHDRNode _setupSampleBufferProcessor] read through NULL and cameracaptured crashed at every
 * camera start. The pipeline takes it through a direct setter (-setHdrSupported:) the runtime does
 * not see, so the format's answer is changed instead.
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
	if (block == NULL || CMBlockBufferGetDataPointer(block, 0, &len, NULL, &data) != kCMBlockBufferNoErr ||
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
static char audio_timing_key;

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

static id
output_node(id output, Class cls)
{
	if (cls == Nil || output == nil) {
		return nil;
	}
	id node = ((id (*)(id, SEL))objc_msgSend)(output, sel_registerName("node"));

	return ((BOOL (*)(id, SEL, Class))objc_msgSend)(node, sel_registerName("isKindOfClass:"), cls) ? node : nil;
}

static CMSampleBufferRef
audio_on_source_clock(id output, id node, CMSampleBufferRef sample, CMFormatDescriptionRef format, int64_t *placed_ns)
{
	const AudioStreamBasicDescription *asbd = CMAudioFormatDescriptionGetStreamBasicDescription(format);
	CMItemCount frames = CMSampleBufferGetNumSamples(sample), entries = 0;
	CMSampleTimingInfo timing;
	CMSampleBufferRef copy = NULL;
	SEL get_clock = sel_registerName("clock");

	if (asbd == NULL || asbd->mFormatID != kAudioFormatLinearPCM || !(asbd->mSampleRate >= 1 &&
	    asbd->mSampleRate <= INT32_MAX) || frames <= 0 || frames > UINT32_MAX ||
	    !class_respondsToSelector(object_getClass(node), get_clock) ||
	    CMSampleBufferGetSampleTimingInfoArray(sample, 1, &timing, &entries) != noErr || entries != 1 ||
	    CMTIME_IS_VALID(timing.decodeTimeStamp) || !CMTIME_IS_NUMERIC(timing.duration) ||
	    !CMTIME_IS_NUMERIC(timing.presentationTimeStamp)) {
		return NULL;
	}
	CMClockRef clock = ((CMClockRef (*)(id, SEL))objc_msgSend)(node, get_clock);
	if (clock == NULL) {
		return NULL;
	}
	CMTime now = CMClockGetTime(clock);
	if (!CMTIME_IS_NUMERIC(now)) {
		return NULL;
	}
	int32_t rate = (int32_t)llround(asbd->mSampleRate);
	pthread_mutex_lock(&timing_lock);
	CFMutableDataRef data = (CFMutableDataRef)objc_getAssociatedObject(output, &audio_timing_key);
	if (data == NULL) {
		data = CFDataCreateMutable(NULL, sizeof(struct hakios_audio_timeline));
		if (data == NULL) {
			pthread_mutex_unlock(&timing_lock);
			return NULL;
		}
		CFDataSetLength(data, sizeof(struct hakios_audio_timeline));
		objc_setAssociatedObject(output, &audio_timing_key, (id)data, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		CFRelease(data);
	}
	struct hakios_audio_timeline *state = (void *)CFDataGetMutableBytePtr(data);
	struct hakios_audio_timeline next = *state;
	hakios_audio_timeline_clock(&next, (uintptr_t)clock, now.epoch);
	int64_t pts = hakios_audio_timeline_place(&next, (uint32_t)frames, rate, cmtime_ns(now), NULL);
	CMTime start = CMTimeConvertScale(CMTimeMakeWithEpoch(pts, 1000000000, now.epoch), rate,
	    kCMTimeRoundingMethod_RoundHalfAwayFromZero);
	timing.presentationTimeStamp = start;
	if (CMSampleBufferCreateCopyWithNewTiming(NULL, sample, 1, &timing, &copy) == noErr) {
		*state = next;
		*placed_ns = cmtime_ns(start);
	}
	pthread_mutex_unlock(&timing_lock);
	return copy;
}

static void
emit_sample_buffer(id self, SEL selector, void *sample_buffer)
{
	static bool audio_seen, movie_seen;
	static uint64_t audio_samples, video_frames, video_syncs, video_bytes;
	static uint64_t next_audio_log = 240000;
	static int audio_win_peak, audio_win_rms;
	static int64_t last_video_pts_ns;

	if (sample_buffer != NULL) {
		CMSampleBufferRef sample = sample_buffer, retimed = NULL;
		CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);

		if (format != NULL && CMSampleBufferGetNumSamples(sample) > 0) {
			FourCharCode media = CMFormatDescriptionGetMediaType(format);
			FourCharCode codec = CMFormatDescriptionGetMediaSubType(format);
			CMTime raw = CMSampleBufferGetPresentationTimeStamp(sample);

			id source = media == kCMMediaType_Audio ? output_node(self, audio_source_class) : nil;
			if (source != nil) {
				long n = (long)CMSampleBufferGetNumSamples(sample);
				int peak = -1, rms = -1;
				double rate = 0.0;
				uint32_t ch = 0;
				int64_t pts_ns = cmtime_ns(raw);

				retimed = audio_on_source_clock(self, source, sample, format, &pts_ns);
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
						int64_t aend = pts_ns + hakios_frames_to_ns((uint64_t)n, (uint32_t)llround(rate));

						say("hakios: cameracaptured: capture stream progress: %llu audio samples (peak %d rms %d, pts %.3f s, source %.3f s), %llu video frames (%llu sync, %llu B, pts %.3f s), audio-video %+lld ms\n",
						    (unsigned long long)total, win_peak, win_rms, (double)pts_ns / 1e9, CMTimeGetSeconds(raw),
						    (unsigned long long)vf, (unsigned long long)vs, (unsigned long long)vb,
						    (double)vpts / 1e9,
						    vf > 0 ? (long long)((aend - vpts) / 1000000) : 0LL);
					}
				}
			} else if ((codec == kCMVideoCodecType_H264 || codec == kCMVideoCodecType_HEVC) &&
			    output_node(self, video_compressor_class) != nil) {
				size_t bytes = CMSampleBufferGetTotalSampleSize(sample);
				bool sync = sample_is_sync(sample);
				int64_t pts_ns = cmtime_ns(raw);

				__atomic_add_fetch(&video_frames, 1, __ATOMIC_RELAXED);
				if (sync) {
					__atomic_add_fetch(&video_syncs, 1, __ATOMIC_RELAXED);
				}
				__atomic_add_fetch(&video_bytes, (uint64_t)bytes, __ATOMIC_RELAXED);
				__atomic_store_n(&last_video_pts_ns, pts_ns, __ATOMIC_RELAXED);
				if (!__atomic_exchange_n(&movie_seen, true, __ATOMIC_RELAXED)) {
					CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(format);

					say("hakios: cameracaptured: first encoded video buffer (%dx%d %.4s %zu B %s) at %.3f s (host %.3f s)\n",
					    size.width, size.height, codec == kCMVideoCodecType_H264 ? "avc1" : "hvc1",
					    bytes, sync ? "sync" : "delta", (double)pts_ns / 1e9,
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

static bool
fix_source_attributes(CFMutableDictionaryRef attrs)
{
	CFStringRef key = CFSTR("StillImageNoiseReductionAndFusionScheme");
	CFTypeRef asked = CFDictionaryGetValue(attrs, key);
	int scheme = 0;
	bool fixed = false;

	if (asked != NULL && CFGetTypeID(asked) == CFNumberGetTypeID() &&
	    CFNumberGetValue((CFNumberRef)asked, kCFNumberIntType, &scheme) && clamp_fusion_scheme(scheme) != scheme) {
		scheme = clamp_fusion_scheme(scheme);
		CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &scheme);
		if (number != NULL) {
			CFDictionarySetValue(attrs, key, number);
			CFRelease(number);
			fixed = true;
		}
	}
	if (torch >= 0 && dict_is_rear_camera(attrs)) {
		CFDictionarySetValue(attrs, CFSTR("Flash"), kCFBooleanTrue);
		CFDictionarySetValue(attrs, CFSTR("Torch"), kCFBooleanTrue);
		fixed = true;
	}
	return fixed;
}

typedef void (*add_source_info_fn)(id, SEL, id);
static add_source_info_fn original_add_source_info;

static void
add_source_info_dicts(id self, SEL selector, id dicts)
{
	if (dicts == nil || CFGetTypeID((CFTypeRef)dicts) != CFArrayGetTypeID()) {
		original_add_source_info(self, selector, dicts);
		return;
	}
	CFArrayRef arr = (CFArrayRef)dicts;
	CFIndex n = CFArrayGetCount(arr);
	CFMutableArrayRef out = CFArrayCreateMutable(NULL, n, &kCFTypeArrayCallBacks);
	bool patched = false;

	if (out == NULL) {
		original_add_source_info(self, selector, dicts);
		return;
	}
	for (CFIndex i = 0; i < n; i++) {
		CFTypeRef item = CFArrayGetValueAtIndex(arr, i);
		CFTypeRef attrs = NULL;

		if (item != NULL && CFGetTypeID(item) == CFDictionaryGetTypeID()) {
			attrs = CFDictionaryGetValue((CFDictionaryRef)item, CFSTR("Attributes"));
		}
		if (attrs != NULL && CFGetTypeID(attrs) == CFDictionaryGetTypeID()) {
			CFMutableDictionaryRef fixed_attrs = CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)attrs);
			CFMutableDictionaryRef fixed_item = fixed_attrs != NULL ?
			    CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)item) : NULL;

			if (fixed_attrs != NULL && fixed_item != NULL && fix_source_attributes(fixed_attrs)) {
				CFDictionarySetValue(fixed_item, CFSTR("Attributes"), fixed_attrs);
				CFArrayAppendValue(out, fixed_item);
				CFRelease(fixed_item);
				CFRelease(fixed_attrs);
				patched = true;
				continue;
			}
			if (fixed_item != NULL) {
				CFRelease(fixed_item);
			}
			if (fixed_attrs != NULL) {
				CFRelease(fixed_attrs);
			}
		}
		CFArrayAppendValue(out, item);
	}
	if (patched) {
		static bool logged;
		if (!logged) {
			logged = true;
			say("hakios: cameracaptured: camera attributes fixed in FigCaptureSourceBackings\n");
		}
	}
	original_add_source_info(self, selector, patched ? (id)out : dicts);
	CFRelease(out);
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
	if (replace("FigCaptureSourceBackings", "addSourceInfoDictionaries:", "v@:@",
	    (IMP)add_source_info_dicts, &was)) {
		original_add_source_info = (add_source_info_fn)was;
		replaced++;
	}
	if (replace("FigCaptureThermalMonitor", "maxTorchLevel", "f@:", (IMP)max_torch_level, NULL)) {
		replaced++;
	}
	if (replace("FigCaptureThermalMonitor", "thermalLevel", "i@:", (IMP)zero_thermal_level, NULL)) {
		replaced++;
	}
	if (replace("FigCaptureThermalMonitor", "systemThermalLevel", "i@:", (IMP)zero_thermal_level, NULL)) {
		replaced++;
	}
	if (replace("FigCapturePowerMonitor", "maxTorchLevel", "f@:", (IMP)max_torch_level, NULL)) {
		replaced++;
	}
	if (replace("FigCapturePowerMonitor", "powerPressureLevel", "I@:", (IMP)zero_unsigned_level, NULL)) {
		replaced++;
	}
	if (replace("BWDeviceThermalMonitor", "thermalLevel", "i@:", (IMP)zero_thermal_level, NULL)) {
		replaced++;
	}
	if (replace("BWFigVideoCaptureDevice", "hasFlash", "B@:", (IMP)is_available, NULL)) {
		replaced++;
	}
	if (replace("BWFigVideoCaptureDevice", "setMaxTorchLevel:", "v@:f", (IMP)force_max_torch_level, &was)) {
		original_set_max_torch_level = (float_setter)was;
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

static double
video_setting_number(CFDictionaryRef settings, CFStringRef key)
{
	CFTypeRef entry = settings != NULL ? CFDictionaryGetValue(settings, key) : NULL;
	double value = 0;

	if (entry != NULL && CFGetTypeID(entry) == CFNumberGetTypeID()) {
		CFNumberGetValue((CFNumberRef)entry, kCFNumberDoubleType, &value);
	}
	return value;
}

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
	double area = video_setting_number(dict, CFSTR("AVVideoWidthKey")) * video_setting_number(dict, CFSTR("AVVideoHeightKey"));
	double min_bitrate = area >= 1920 * 1080 ? 12000000 : area >= 1280 * 720 ? 8000000 : 4000000;
	double cur_bitrate = video_setting_number(props, CFSTR("AverageBitRate"));
	double keyint = video_setting_number(props, CFSTR("MaxKeyFrameInterval"));
	double keydur = video_setting_number(props, CFSTR("MaxKeyFrameIntervalDuration"));
	double fps = video_setting_number(props, CFSTR("ExpectedFrameRate"));
	bool codec_ok = codec != NULL && CFGetTypeID(codec) == CFStringGetTypeID() &&
	    CFEqual(codec, CFSTR("avc1"));
	bool reorder_ok = props != NULL &&
	    CFDictionaryGetValue(props, CFSTR("AllowFrameReordering")) == kCFBooleanFalse;
	CFTypeRef profile = props != NULL ? CFDictionaryGetValue(props, CFSTR("ProfileLevel")) : NULL;
	bool profile_ok = profile != NULL && CFGetTypeID(profile) == CFStringGetTypeID() &&
	    CFEqual(profile, CFSTR("H264_Baseline_AutoLevel"));
	bool bitrate_ok = cur_bitrate >= min_bitrate && cur_bitrate < 0x1p63;
	bool caps_ok = props != NULL && CFDictionaryGetValue(props, CFSTR("DataRateLimits")) == NULL &&
	    CFDictionaryGetValue(props, CFSTR("H264EntropyMode")) == NULL &&
	    CFDictionaryGetValue(props, CFSTR("BaseLayerFrameRate")) == NULL &&
	    CFDictionaryGetValue(props, CFSTR("BaseLayerBitRateFraction")) == NULL;
	bool cadence_ok = fps == CAMERA_RECORDING_FPS && keyint >= 1 && keyint <= CAMERA_RECORDING_FPS && keydur > 0 && keydur <= 1;

	if (codec_ok && reorder_ok && profile_ok && bitrate_ok && caps_ok && cadence_ok) {
		return raw;
	}
	CFMutableDictionaryRef fixed = CFDictionaryCreateMutableCopy(NULL, 0, dict);
	if (fixed == NULL) {
		return raw;
	}
	CFMutableDictionaryRef new_props = props != NULL ? CFDictionaryCreateMutableCopy(NULL, 0, props) :
	    CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (new_props == NULL) {
		CFRelease(fixed);
		return raw;
	}
	int64_t final_bitrate = (int64_t)(bitrate_ok ? cur_bitrate : min_bitrate);
	int32_t rate = CAMERA_RECORDING_FPS;
	double duration = 1.0;
	CFNumberRef br_num = CFNumberCreate(NULL, kCFNumberSInt64Type, &final_bitrate);
	CFNumberRef rate_num = CFNumberCreate(NULL, kCFNumberSInt32Type, &rate);
	CFNumberRef kd_num = CFNumberCreate(NULL, kCFNumberFloat64Type, &duration);
	bool ready = br_num != NULL && rate_num != NULL && kd_num != NULL;

	if (ready) {
		CFDictionarySetValue(new_props, CFSTR("ProfileLevel"), CFSTR("H264_Baseline_AutoLevel"));
		CFDictionarySetValue(new_props, CFSTR("AllowFrameReordering"), kCFBooleanFalse);
		CFDictionarySetValue(new_props, CFSTR("AverageBitRate"), br_num);
		CFDictionarySetValue(new_props, CFSTR("ExpectedFrameRate"), rate_num);
		CFDictionarySetValue(new_props, CFSTR("MaxKeyFrameInterval"), rate_num);
		CFDictionarySetValue(new_props, CFSTR("MaxKeyFrameIntervalDuration"), kd_num);
		CFDictionaryRemoveValue(new_props, CFSTR("DataRateLimits"));
		CFDictionaryRemoveValue(new_props, CFSTR("H264EntropyMode"));
		CFDictionaryRemoveValue(new_props, CFSTR("BaseLayerFrameRate"));
		CFDictionaryRemoveValue(new_props, CFSTR("BaseLayerBitRateFraction"));
		CFDictionarySetValue(fixed, CFSTR("AVVideoCodecKey"), CFSTR("avc1"));
		CFDictionarySetValue(fixed, CFSTR("AVVideoCompressionPropertiesKey"), new_props);
		((void (*)(id, SEL, id))objc_msgSend)(self, sel_registerName("setVideoSettings:"), (id)fixed);
	}
	if (br_num != NULL) {
		CFRelease(br_num);
	}
	if (rate_num != NULL) {
		CFRelease(rate_num);
	}
	if (kd_num != NULL) {
		CFRelease(kd_num);
	}
	CFRelease(new_props);
	CFRelease(fixed);
	if (!ready) {
		return raw;
	}
	static bool said;
	if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED)) {
		say("hakios: cameracaptured: movie videoSettings rewritten to avc1 (baseline, no B-frames, %lld bps, %d fps, keyint %d/1 s)\n",
		    (long long)final_bitrate, CAMERA_RECORDING_FPS, CAMERA_RECORDING_FPS);
	}
	return original_movie_video_settings(self, selector);
}

static void
prefer_encoding_quality(id self, SEL selector, __unused BOOL value)
{
	static bool said;

	original_set_speed(self, selector, NO);
	if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED)) {
		say("hakios: cameracaptured: video compressor prefers quality\n");
	}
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
	if (replace("FigCaptureBaseStillImageSinkPipelineConfiguration", "noiseReductionAndFusionScheme", "i@:",
	    (IMP)pipeline_fusion_scheme, &was)) {
		original_pipeline_scheme = (int_getter)was;
	}
	if (replace("FigCaptureBaseStillImageSinkPipelineConfiguration", "setNoiseReductionAndFusionScheme:", "v@:i",
	    (IMP)set_pipeline_fusion_scheme, &was)) {
		original_set_pipeline_scheme = (int_setter)was;
	}
	replace("FigCaptureSourceVideoFormat", "usesPacked10BitFirmwareStillImageOutputPixelFormat", "B@:",
	    (IMP)no_packed_stills, NULL);
	replace("FigCaptureSourceVideoFormat", "isHDRSupported", "B@:", (IMP)no_hdr, NULL);
#if defined(HAKIOS_CAMERA_IPAD9)
	replace("FigCaptureSourceAttributes", "geometricDistortionCorrectionSupported", "B@:", (IMP)no_hdr, NULL);
	replace("BWMultiStreamCameraSourceNodeConfiguration", "geometricDistortionCorrectionSupported", "B@:", (IMP)no_hdr, NULL);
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
	 * The preview stitcher joins the wide preview with the ultra wide one. There is one camera here,
	 * and its Core Image kernels (compiled by our Metal compiler) output zeros: every preview frame
	 * was black. The wide camera's buffer is passed on as it is; the Preview Scaler after it scales it
	 * to the preview size.
	 */
	replace("BWPreviewStitcherNode", "renderSampleBuffer:forInput:", "v@:^{}@", (IMP)gnr_render, NULL);
	audio_source_class = objc_getClass("BWAudioSourceNode");
	video_compressor_class = objc_getClass("BWVideoCompressorNode");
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
	    (IMP)prefer_encoding_quality, &was)) {
		original_set_speed = (bool_setter)was;
	}
	preview_path();
	register_hevc_encoder();
	register_h264_encoder();
	say("hakios: cameracaptured: the camera is the kernel's (/dev/hakios-camera)\n");
}

/*
 * The Preview Scaler (BWPixelTransferNode, crop mode 1) crops to the "FinalCropRect" metadata,
 * which the stitcher wrote as NaN (no base zoom factor here); the transfer then fails with -21774
 * and the preview stays dark. Crop mode 0 takes the whole buffer, overscan included.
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
 * The stitcher also rotated the landscape camera buffer (4032x3024) into the portrait preview
 * (828x1792) by setRotationDegrees:. Without it the Preview Scaler wrote only bands of the portrait
 * buffer and the rest stayed black. The rotation is handed to the Preview Scaler instead.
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
#if defined(HAKIOS_CAMERA_IPAD9)
		if (rot < 0) {
			SEL get_rot = sel_registerName("rotationDegrees");
			Method m = class_getInstanceMethod(object_getClass(self), get_rot);
			int current = types_are(m, "i@:") ? ((int (*)(id, SEL))objc_msgSend)(self, get_rot) : -1;

			say("hakios: cameracaptured: the Preview Scaler keeps its rotation (%d degrees)\n", current);
			return;
		}
#endif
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
