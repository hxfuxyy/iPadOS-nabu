#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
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
	char line[256];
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
 * A photograph's noise reduction and fusion scheme, 2 at the most: N104's plist says 4 (unified bracketing), and
 * the graph had FigCaptureStillImageUnifiedBracketingSinkPipeline make its BWUBNode, whose processor coordinator
 * is NRF's: NRF's DenoiseFusePipeline needs kernels with imageblock inputs (adjustEvmPyramidColor), which a GPU
 * without tile shaders has no way to run, so the coordinator failed when the graph went live, and every
 * photograph with it (-16808, "Processor coordinator setup previously failed"; logs/235342-run.log in
 * hakios-sm7325). Scheme 2 is what iOS 16.5 had for this phone (D22's plist): FigCaptureStillImageSinkPipeline,
 * whose noise reduction is BWGNRNode -- passed by below, as it was there.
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
emit_sample_buffer(id self, SEL selector, void *sample_buffer)
{
	static bool audio_seen, movie_seen;

	if (sample_buffer != NULL) {
		if (!__atomic_load_n(&audio_seen, __ATOMIC_RELAXED) || !__atomic_load_n(&movie_seen, __ATOMIC_RELAXED)) {
			CMSampleBufferRef sample = sample_buffer;
			CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);

			if (format != NULL && CMSampleBufferGetNumSamples(sample) > 0) {
				FourCharCode codec = CMFormatDescriptionGetMediaSubType(format);
				CMTime pts = CMSampleBufferGetPresentationTimeStamp(sample);

				if (CMFormatDescriptionGetMediaType(format) == kCMMediaType_Audio &&
				    !__atomic_exchange_n(&audio_seen, true, __ATOMIC_RELAXED)) {
					say("hakios: cameracaptured: first capture audio buffer, %ld samples at %.3f s\n",
					    (long)CMSampleBufferGetNumSamples(sample), CMTimeGetSeconds(pts));
				} else if ((codec == kCMVideoCodecType_H264 || codec == kCMVideoCodecType_HEVC) &&
				    !__atomic_exchange_n(&movie_seen, true, __ATOMIC_RELAXED)) {
					CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(format);

					say("hakios: cameracaptured: first encoded video buffer (%dx%d %.4s) at %.3f s\n",
					    size.width, size.height, codec == kCMVideoCodecType_H264 ? "avc1" : "hvc1",
					    CMTimeGetSeconds(pts));
				}
			}
		}
		original_emit(self, selector, sample_buffer);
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

typedef void (*add_source_info_fn)(id, SEL, id);
static add_source_info_fn original_add_source_info;

static void
add_source_info_dicts(id self, SEL selector, id dicts)
{
	if (torch < 0 || dicts == nil || CFGetTypeID((CFTypeRef)dicts) != CFArrayGetTypeID()) {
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
		if (attrs != NULL && CFGetTypeID(attrs) == CFDictionaryGetTypeID() &&
		    dict_is_rear_camera((CFDictionaryRef)attrs)) {
			CFMutableDictionaryRef fixed_attrs = CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)attrs);
			CFMutableDictionaryRef fixed_item = fixed_attrs != NULL ?
			    CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)item) : NULL;

			if (fixed_attrs != NULL && fixed_item != NULL) {
				CFDictionarySetValue(fixed_attrs, CFSTR("Flash"), kCFBooleanTrue);
				CFDictionarySetValue(fixed_attrs, CFSTR("Torch"), kCFBooleanTrue);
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
			say("hakios: cameracaptured: rear camera Flash/Torch enabled in FigCaptureSourceBackings\n");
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

#define FLASH_WATCHED 4

enum { W_WILL_BEGIN, W_REFERENCE, W_WILL_CAPTURE, W_DID_CAPTURE, W_RESOLVED, W_NEW_REFERENCE, W_EVENTS };

static struct {
	Class cls;
	IMP imp;
} watched_was[W_EVENTS][FLASH_WATCHED];

static IMP
watched_original(id self, int event)
{
	for (Class c = object_getClass(self); c != Nil; c = class_getSuperclass(c)) {
		for (int i = 0; i < FLASH_WATCHED; i++) {
			if (watched_was[event][i].cls == c) {
				return watched_was[event][i].imp;
			}
		}
	}
	return NULL;
}

static long long
settings_id(id settings)
{
	SEL sel = sel_registerName("settingsID");

	if (settings == nil || !class_respondsToSelector(object_getClass(settings), sel)) {
		return -1;
	}
	return ((long long (*)(id, SEL))objc_msgSend)(settings, sel);
}

static void
describe(id object, char *text, size_t size)
{
	CFStringRef d;

	snprintf(text, size, "nil");
	if (object == nil || (d = CFCopyDescription((CFTypeRef)object)) == NULL) {
		return;
	}
	CFStringGetCString(d, text, (CFIndex)size, kCFStringEncodingUTF8);
	CFRelease(d);
}

static void
will_begin_still(id self, SEL selector, id stream)
{
	void (*was)(id, SEL, id) = (void (*)(id, SEL, id))watched_original(self, W_WILL_BEGIN);

	say("hakios: cameracaptured: -[%s captureStreamWillBeginStillImageCapture:]\n", object_getClassName(self));
	if (was != NULL) {
		was(self, selector, stream);
	}
}

static void
reference_frame(id self, SEL selector, id stream, CMTime pts, id sequence)
{
	void (*was)(id, SEL, id, CMTime, id) = (void (*)(id, SEL, id, CMTime, id))watched_original(self, W_REFERENCE);
	char text[64];

	describe(sequence, text, sizeof(text));
	say("hakios: cameracaptured: -[%s captureStream:didCaptureReferenceFrameWithPTS: %.3f sequence %s]\n",
	    object_getClassName(self), CMTimeGetSeconds(pts), text);
	if (was != NULL) {
		was(self, selector, stream, pts, sequence);
	}
}

static void
will_capture_photo(id self, SEL selector, id coordinator, id settings, int error)
{
	void (*was)(id, SEL, id, id, int) = (void (*)(id, SEL, id, id, int))watched_original(self, W_WILL_CAPTURE);

	say("hakios: cameracaptured: -[%s stillImageCoordinator:willCapturePhotoForSettings: %lld error: %d]\n",
	    object_getClassName(self), settings_id(settings), error);
	if (was != NULL) {
		was(self, selector, coordinator, settings, error);
	}
}

static void
did_capture_photo(id self, SEL selector, id coordinator, id settings)
{
	void (*was)(id, SEL, id, id) = (void (*)(id, SEL, id, id))watched_original(self, W_DID_CAPTURE);

	say("hakios: cameracaptured: -[%s stillImageCoordinator:didCapturePhotoForSettings: %lld]\n", object_getClassName(self),
	    settings_id(settings));
	if (was != NULL) {
		was(self, selector, coordinator, settings);
	}
}

static void
resolved_still(id self, SEL selector, id coordinator, CMTime pts, id settings, BOOL ev0)
{
	void (*was)(id, SEL, id, CMTime, id, BOOL) = (void (*)(id, SEL, id, CMTime, id, BOOL))watched_original(self, W_RESOLVED);

	say("hakios: cameracaptured: -[%s stillImageCoordinator:didResolveStillImagePTS: %.3f forSettings: %lld]\n",
	    object_getClassName(self), CMTimeGetSeconds(pts), settings_id(settings));
	if (was != NULL) {
		was(self, selector, coordinator, pts, settings, ev0);
	}
}

static void
new_reference(id self, SEL selector, id coordinator, CMTime pts, id transform, id settings)
{
	void (*was)(id, SEL, id, CMTime, id, id) = (void (*)(id, SEL, id, CMTime, id, id))watched_original(self, W_NEW_REFERENCE);

	say("hakios: cameracaptured: -[%s stillImageCoordinator:didSelectNewReferenceFrameWithPTS: %.3f forSettings: %lld]\n",
	    object_getClassName(self), CMTimeGetSeconds(pts), settings_id(settings));
	if (was != NULL) {
		was(self, selector, coordinator, pts, transform, settings);
	}
}

static unsigned
watch_one(const char *selector, const char *types, IMP with, int event)
{
	SEL sel = sel_registerName(selector);
	unsigned classes = 0, watched = 0;
	Class *all = objc_copyClassList(&classes);

	for (unsigned i = 0; i < classes && watched < FLASH_WATCHED; i++) {
		const char *name = class_getName(all[i]), *image = class_getImageName(all[i]);
		unsigned count = 0;
		Method *methods;
		bool related = false;

		if (image == NULL || strstr(image, "/CMCapture") == NULL) {
			continue;
		}
		for (unsigned w = 0; w < watched && !related; w++) {
			for (Class c = all[i]; c != Nil && !related; c = class_getSuperclass(c)) {
				related = c == watched_was[event][w].cls;
			}
			for (Class c = watched_was[event][w].cls; c != Nil && !related; c = class_getSuperclass(c)) {
				related = c == all[i];
			}
		}
		if (related) {
			continue;
		}
		methods = class_copyMethodList(all[i], &count);
		for (unsigned k = 0; k < count; k++) {
			if (method_getName(methods[k]) != sel) {
				continue;
			}
			if (!types_are(methods[k], types)) {
				say("hakios: cameracaptured: -[%s %s] is %s: not watched\n", name, selector,
				    method_getTypeEncoding(methods[k]));
				break;
			}
			watched_was[event][watched].cls = all[i];
			watched_was[event][watched].imp = method_setImplementation(methods[k], with);
			say("hakios: cameracaptured: -[%s %s] watched\n", name, selector);
			watched++;
			break;
		}
		free(methods);
	}
	free(all);
	return watched;
}

static void
watch_flash_capture(void)
{
	unsigned n = watch_one("captureStreamWillBeginStillImageCapture:", "v@:@", (IMP)will_begin_still, W_WILL_BEGIN);

	n += watch_one("captureStream:didCaptureReferenceFrameWithPTS:referenceFrameBracketedCaptureSequenceNumber:", "v@:@{}@",
	    (IMP)reference_frame, W_REFERENCE);
	n += watch_one("stillImageCoordinator:willCapturePhotoForSettings:error:", "v@:@@i", (IMP)will_capture_photo,
	    W_WILL_CAPTURE);
	n += watch_one("stillImageCoordinator:didCapturePhotoForSettings:", "v@:@@", (IMP)did_capture_photo, W_DID_CAPTURE);
	n += watch_one("stillImageCoordinator:didResolveStillImagePTS:forSettings:isPreBracketedEV0:", "v@:@{}@B",
	    (IMP)resolved_still, W_RESOLVED);
	n += watch_one("stillImageCoordinator:didSelectNewReferenceFrameWithPTS:transform:forSettings:", "v@:@{}@@",
	    (IMP)new_reference, W_NEW_REFERENCE);
	say("hakios: cameracaptured: %u still capture events watched\n", n);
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
	bool codec_ok = codec != NULL && CFGetTypeID(codec) == CFStringGetTypeID() &&
	    CFEqual(codec, CFSTR("avc1"));
	bool reorder_ok = props != NULL &&
	    CFDictionaryGetValue(props, CFSTR("AllowFrameReordering")) == kCFBooleanFalse;
	CFTypeRef profile = props != NULL ? CFDictionaryGetValue(props, CFSTR("ProfileLevel")) : NULL;
	bool profile_ok = profile != NULL && CFGetTypeID(profile) == CFStringGetTypeID() &&
	    CFEqual(profile, CFSTR("H264_Baseline_AutoLevel"));

	if (codec_ok && reorder_ok && profile_ok) {
		return raw;
	}
	CFMutableDictionaryRef fixed = CFDictionaryCreateMutableCopy(NULL, 0, dict);
	if (fixed == NULL) {
		return raw;
	}
	CFDictionarySetValue(fixed, CFSTR("AVVideoCodecKey"), CFSTR("avc1"));
	CFMutableDictionaryRef new_props = props != NULL ? CFDictionaryCreateMutableCopy(NULL, 0, props) :
	    CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (new_props != NULL) {
		CFDictionarySetValue(new_props, CFSTR("ProfileLevel"), CFSTR("H264_Baseline_AutoLevel"));
		CFDictionarySetValue(new_props, CFSTR("AllowFrameReordering"), kCFBooleanFalse);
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
		say("hakios: cameracaptured: movie videoSettings rewritten to avc1 (baseline, no B-frames)\n");
	}
	return original_movie_video_settings(self, selector);
}

static void
force_speed_over_quality(id self, SEL selector, __unused BOOL value)
{
	original_set_speed(self, selector, YES);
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
		watch_flash_capture();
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
	replace("BWVideoCompressorNode", "prioritizeEncodingSpeedOverQuality", "B@:", (IMP)is_available, NULL);
	if (replace("BWVideoCompressorNode", "setPrioritizeEncodingSpeedOverQuality:", "v@:B",
	    (IMP)force_speed_over_quality, &was)) {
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

static void
log_footprint(void *context __unused)
{
	task_vm_info_data_t vm;
	mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
	kern_return_t kr = task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &count);

	if (kr == KERN_SUCCESS && count >= TASK_VM_INFO_REV1_COUNT) {
		say("hakios: cameracaptured[%d]: phys_footprint=%llu bytes\n", getpid(), (unsigned long long)vm.phys_footprint);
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
	const char *process = getprogname();
	if (camera && process != NULL && strcmp(process, "cameracaptured") == 0) {
		dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
		    dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));

		if (timer != NULL) {
			dispatch_source_set_event_handler_f(timer, log_footprint);
			dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC, NSEC_PER_SEC / 2);
			dispatch_resume(timer);
		}
	}
	_dyld_register_func_for_add_image(image_added);
}
