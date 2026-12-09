#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <IOSurface/IOSurfaceRef.h>
#include <ctype.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "camera_isp.h"

void hakios_camera_say(const char *format, ...) __attribute__((format(printf, 1, 2)));
extern void hakios_camera_transfer_reset(void);
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *pool);

void
hakios_camera_say(const char *format, ...)
{
	char line[400];
	va_list ap;
	int n = snprintf(line, sizeof(line), "hakios: camera: ");

	va_start(ap, format);
	n += vsnprintf(line + n, sizeof(line) - (size_t)n, format, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 2) {
		n = sizeof(line) - 2;
	}
	line[n++] = '\n';
	write(2, line, (size_t)n);
}
#define say hakios_camera_say

/* ---- CoreMedia's derived objects, as Darwin 16.5 lays them out ---------------------------------------- */

typedef struct OpaqueCMBaseObject *CMBaseObjectRef;
typedef const void *CMBaseClassID;

struct base_class {
	uint64_t        version;
	uint64_t        storage_size;
	Boolean         (*equal)(CMBaseObjectRef, CMBaseObjectRef);
	OSStatus        (*invalidate)(CMBaseObjectRef);
	void            (*finalize)(CMBaseObjectRef);
	CFStringRef     (*copy_debug_description)(CMBaseObjectRef);
	OSStatus        (*copy_property)(CMBaseObjectRef, CFStringRef, CFAllocatorRef, void *);
	OSStatus        (*set_property)(CMBaseObjectRef, CFStringRef, CFTypeRef);
	OSStatus        (*notification_barrier)(CMBaseObjectRef);
	const void *    protocols;
	const void *    reserved;
};
struct device_class {
	uint64_t        version;                /* 3 */
	void *          processing_session_create;
	OSStatus        (*request_streams)(CMBaseObjectRef, CFArrayRef, CFDictionaryRef);
	OSStatus        (*relinquish_streams)(CMBaseObjectRef, CFArrayRef, CFDictionaryRef);
	void *          pearl_calibration;
};
struct stream_class {
	uint64_t        version;                /* 2 */
	OSStatus        (*start)(CMBaseObjectRef);
	OSStatus        (*stop)(CMBaseObjectRef);
	OSStatus        (*add_attachments)(CMBaseObjectRef, CMSampleBufferRef, CFDictionaryRef);
};
struct vtable {
	const void *    reserved;
	const struct base_class *base;
	const void *    derived;
};

#define ERR_PARAM               (-12780)
#define ERR_NOT_AVAILABLE       (-12783)
#define ERR_UNSUPPORTED         (-12782)

static OSStatus (*derived_create)(CFAllocatorRef, const struct vtable *, CMBaseClassID, CMBaseObjectRef *);
static void *(*derived_storage)(CMBaseObjectRef);
static CMBaseClassID (*device_class_id)(void);
static CMBaseClassID (*stream_class_id)(void);
static CFTypeRef (*notification_center)(void);
static OSStatus (*notification_post)(CFTypeRef, CFStringRef, CFTypeRef, CFTypeRef, uint32_t);
static CFStringRef note_preflash_complete;      /* kFigCaptureStreamNotification_PreFlashComplete */
static CFStringRef note_flash_fired;            /* kFigCaptureStreamNotification_FlashFired */
static CFStringRef port_back;           /* kFigCapturePortType_BackFacingCamera */
static CFStringRef port_front;          /* kFigCapturePortType_FrontFacingCamera */

/*
 * The frames' metadata: what H10ISP's stream attaches to every frame (a dictionary under
 * kFigCaptureSampleBufferAttachmentKey_MetadataDictionary, through the stream's
 * AddAttachmentsToSampleBuffer when the graph defers it), and what the capture device keeps its frame
 * statistics of. -[BWFrameStatisticsByPortType updateWithFrameMetadata:updateFocusDistance:] counts
 * a frame only for a buffer that has it, and -[BWFigVideoCaptureDevice
 * _stillImageCaptureInProgressSubstateForFrameStatisticsByPortType:...] puts a standard photograph
 * off until more than four frames have been counted (then only while AFStatus is 2, a coarse focus
 * scan): without it the shutter's capture was put off on every frame (the retry in
 * _updateStateUsingVideoSampleBuffer:fromCaptureStream:), for ever, and StillImageCaptureNow never
 * came. The dictionary goes on the pixel buffer too, and mutable, as the ISP's does: FigImageControl_Focus
 * (the device's camera controls, on every frame once the sample buffer has metadata) reads it from
 * the pixel buffer with no check that it is there -- CFDictionaryGetValue(NULL, ...): mediaserverd
 * died of SIGSEGV -- and adds its own keys to it. The keys are CoreMedia's; the values come from the
 * frame's header and our ISP's levels, in Apple's units where they are known (the exposure in seconds,
 * gains with 256 for 1x); lux and SNR are rough.
 */
enum {
	MD_PORT, MD_PTS, MD_EXPOSURE, MD_AGC, MD_ISP_DGAIN, MD_SENSOR_DGAIN, MD_ISO_BASE, MD_FRAME_RATE, MD_LUX, MD_SNR,
	MD_AF_STATUS, MD_FOCUSING, MD_AE_STABLE, MD_AE_LOCKED, MD_AWB_STABLE, MD_AWB_LOCKED, MD_AF_LOCKED, MD_ZOOM,
	MD_FLASH_FIRED, MD_KEYS
};
static const char *const md_names[MD_KEYS] = {
	"kFigCaptureStreamMetadata_PortType", "kFigCaptureSampleBufferAttachmentKey_OriginalPresentationTimeStamp",
	"kFigCaptureStreamMetadata_ExposureTime", "kFigCaptureStreamMetadata_AGC", "kFigCaptureStreamMetadata_ispDGain",
	"kFigCaptureStreamMetadata_sensorDGain", "kFigCaptureStreamMetadata_ISOBase", "kFigCaptureStreamMetadata_CurrentFrameRate",
	"kFigCaptureStreamMetadata_LuxLevel", "kFigCaptureStreamMetadata_NormalizedSNR", "kFigCaptureStreamMetadata_AFStatus",
	"kFigCaptureStreamMetadata_FocusingMethod", "kFigCaptureStreamMetadata_AEStable", "kFigCaptureStreamMetadata_AELocked",
	"kFigCaptureStreamMetadata_AWBStable", "kFigCaptureStreamMetadata_AWBLocked", "kFigCaptureStreamMetadata_AFLocked",
	"kFigCaptureStreamMetadata_ZoomFactor", "kFigCaptureStreamMetadata_FlashFired",
};
static CFStringRef md_key[MD_KEYS];
static CFStringRef md_attachment;       /* kFigCaptureSampleBufferAttachmentKey_MetadataDictionary */

static bool
find_functions(void)
{
	CFStringRef *port;

	derived_create = dlsym(RTLD_DEFAULT, "CMDerivedObjectCreate");
	derived_storage = dlsym(RTLD_DEFAULT, "CMBaseObjectGetDerivedStorage");
	device_class_id = dlsym(RTLD_DEFAULT, "FigCaptureDeviceGetClassID");
	stream_class_id = dlsym(RTLD_DEFAULT, "FigCaptureStreamGetClassID");
	notification_center = dlsym(RTLD_DEFAULT, "CMNotificationCenterGetDefaultLocalCenter");
	notification_post = dlsym(RTLD_DEFAULT, "CMNotificationCenterPostNotification");
	port = dlsym(RTLD_DEFAULT, "kFigCaptureStreamNotification_PreFlashComplete");
	note_preflash_complete = port != NULL ? *port : CFSTR("PreFlashComplete");
	port = dlsym(RTLD_DEFAULT, "kFigCaptureStreamNotification_FlashFired");
	note_flash_fired = port != NULL ? *port : CFSTR("FlashFired");
	port = dlsym(RTLD_DEFAULT, "kFigCapturePortType_BackFacingCamera");
	port_back = port != NULL ? *port : NULL;
#ifdef HAKIOS_CAMERA_IPAD9
	port = dlsym(RTLD_DEFAULT, "kFigCapturePortType_FrontFacingSuperWideCamera");
	port_front = port != NULL ? *port : CFSTR("PortTypeFrontSuperWide");
#else
	port = dlsym(RTLD_DEFAULT, "kFigCapturePortType_FrontFacingCamera");
	port_front = port != NULL ? *port : NULL;
#endif
	port = dlsym(RTLD_DEFAULT, "kFigCaptureSampleBufferAttachmentKey_MetadataDictionary");
	md_attachment = port != NULL ? *port : NULL;
	for (int i = 0; i < MD_KEYS; i++) {
		port = dlsym(RTLD_DEFAULT, md_names[i]);
		md_key[i] = port != NULL ? *port : NULL;
		if (md_key[i] == NULL) {
			say("%s is not there: the frames' metadata go without it", md_names[i]);
		}
	}
	if (md_attachment == NULL || md_key[MD_PORT] == NULL) {
		say("kFigCaptureSampleBufferAttachmentKey_MetadataDictionary or the port's key is not there: frames without "
		    "metadata, and the shutter will wait for ever");
		md_attachment = NULL;
	}
	if (derived_create == NULL || derived_storage == NULL || device_class_id == NULL || stream_class_id == NULL || port_back == NULL ||
	    port_front == NULL) {
		say("CoreMedia's or CMCapture's functions are not there: no camera");
		return false;
	}
	return true;
}

/* ---- what is asked and not answered: said once per name ------------------------------------------- */

static CFMutableSetRef said_names;
static pthread_mutex_t said_lock = PTHREAD_MUTEX_INITIALIZER;

static void
say_value(const char *what, CFStringRef key, CFTypeRef value)
{
	char name[160] = "?", text[300] = "";

	CFStringGetCString(key, name, sizeof(name), kCFStringEncodingUTF8);
	if (value != NULL) {
		CFStringRef d = CFCopyDescription(value);

		CFStringGetCString(d, text, sizeof(text), kCFStringEncodingUTF8);
		CFRelease(d);
		for (char *c = text; *c; c++) {
			*c = *c == '\n' ? ' ' : *c;
		}
	}
	say("%s %s%s%s", what, name, value ? " = " : "", text);
}

static void
say_once(const char *what, CFStringRef key, CFTypeRef value)
{
	CFStringRef tag = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s %@"), what, key);

	pthread_mutex_lock(&said_lock);
	if (said_names == NULL) {
		said_names = CFSetCreateMutable(NULL, 0, &kCFTypeSetCallBacks);
	}
	bool first = !CFSetContainsValue(said_names, tag);

	CFSetAddValue(said_names, tag);
	pthread_mutex_unlock(&said_lock);
	CFRelease(tag);
	if (first) {
		say_value(what, key, value);
	}
}

/* ---- numbers and dictionaries ---------------------------------------------------------------------- */

static CFNumberRef
number_i(int64_t v)
{
	return CFNumberCreate(NULL, kCFNumberSInt64Type, &v);
}

static CFNumberRef
number_f(double v)
{
	return CFNumberCreate(NULL, kCFNumberDoubleType, &v);
}

static void
put(CFMutableDictionaryRef d, const char *key, CFTypeRef value)
{
	CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);

	CFDictionarySetValue(d, k, value);
	CFRelease(k);
	CFRelease(value);
}

static CFDictionaryRef
new_dict(void)
{
	return CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static bool
key_is(CFStringRef key, const char *name)
{
	char buffer[128];

	return CFStringGetCString(key, buffer, sizeof(buffer), kCFStringEncodingUTF8) && strcmp(buffer, name) == 0;
}

/* ---- what the device and the stream say they have ---------------------------------------------------- */

/*
 * The capture stack asks only for the properties an object lists in its "SupportedPropertiesDictionary"
 * ({ name: { PropertyType, ReadWriteStatus } }). Listed here: what is answered, and what is taken
 * (and, for now, mostly not acted on) without failing the graph that sets it.
 */
struct prop {
	const char *name, *type, *access;
};

static const struct prop stream_props[] = {
	{ "PortType", "String", "ReadOnly" }, { "UniqueID", "String", "ReadOnly" }, { "NonLocalizedName", "String", "ReadOnly" },
#ifdef HAKIOS_IOS27
	{ "ModuleInfo", "Collection", "ReadOnly" },             /* (cameras[].module_sensor_id) */
#endif
	{ "SupportedFormatsArray", "Collection", "ReadOnly" }, { "FocalLength", "Number", "ReadOnly" },
	{ "LensFNumber", "Number", "ReadOnly" }, { "PixelSize", "Number", "ReadOnly" },
	{ "MaxZoomFactor", "Number", "ReadOnly" }, { "SupportedColorSpaces", "Collection", "ReadOnly" },
	{ "HasAutoFocusPositionSensor", "Boolean", "ReadOnly" }, { "Clock", "Clock", "ReadOnly" },
	{ "FormatIndex", "Number", "ReadWrite" }, { "MinimumFrameRate", "Number", "ReadWrite" }, { "MaximumFrameRate", "Number", "ReadWrite" },
	{ "MaximumAllowedFrameRate", "Number", "ReadWrite" }, { "VideoOutputConfigurations", "Collection", "ReadWrite" },
	{ "VideoOutputsEnabled", "Collection", "ReadWrite" }, { "VideoOutputHandlers", "Collection", "WriteOnly" },
	{ "DeferAdditionOfAttachments", "Boolean", "ReadWrite" }, { "TorchLevel", "Number", "ReadWrite" },
	{ "HighCurrentTorchEnabled", "Boolean", "ReadWrite" }, { "ColorSpace", "Number", "ReadWrite" }, { "ZoomFactor", "Number", "ReadWrite" },
	{ "ExposureBias", "Number", "ReadWrite" }, { "DeviceOrientation", "Number", "ReadWrite" }, { "FlashMode", "Number", "ReadWrite" },
	{ "StillImageCaptureNow", "Collection", "WriteOnly" }, { "LockAENow", "Boolean", "WriteOnly" }, { "UnlockAENow", "Boolean", "WriteOnly" },
	{ "LockAWBNow", "Boolean", "WriteOnly" }, { "UnlockAWBNow", "Boolean", "WriteOnly" }, { "MaxIntegrationTime", "Number", "ReadWrite" },
	{ "AEMaxGain", "Number", "ReadWrite" }, { "AEMinGain", "Number", "ReadWrite" }, { "FaceDetectionEnabled", "Boolean", "ReadWrite" },
	{ "VideoRecordingInProgress", "Boolean", "ReadWrite" }, { "MemoryPoolID", "Number", "ReadWrite" },
	{ "ChromaNoiseReductionEnabled", "Boolean", "ReadWrite" }, { "TemporalNoiseReductionEnabled", "Boolean", "ReadWrite" },
	{ "MultipleOutputSupportEnabled", "Boolean", "ReadWrite" }, { "VideoOutputsColorInfo", "Collection", "ReadWrite" },
	{ "RegionOfInterestForCameraControls", "Collection", "ReadWrite" }, { "AEMeteringMode", "Number", "ReadWrite" },
	{ "MaxFrameCoalescingDuration", "Number", "ReadWrite" }, { "LimitAERange", "Boolean", "ReadWrite" },
	{ "TimeMachineSuspendNow", "Boolean", "WriteOnly" }, { "TimeMachineResumeNow", "Boolean", "WriteOnly" },
	/* focus (the wide camera's lens motor; see af_frame()) */
	{ "AutoFocusNow", "Collection", "WriteOnly" }, { "ContinuousAutoFocusNow", "Collection", "WriteOnly" },
	{ "FocusNow", "Collection", "WriteOnly" }, { "PeakTrackingFocusNow", "Collection", "WriteOnly" },
	{ "LockAFNow", "Boolean", "WriteOnly" }, { "ManualFocusNow", "Collection", "WriteOnly" },
	{ "AFWindowParams", "Collection", "ReadWrite" }, { "AutoFocusMode", "Number", "ReadWrite" },
}, device_props[] = {
	{ "StreamArray", "Collection", "ReadOnly" }, { "Clock", "Clock", "ReadOnly" }, { "ClientIsActive", "Boolean", "ReadWrite" },
	{ "SupportedSynchronizedStreamsGroups", "Collection", "ReadOnly" }, { "MemoryPoolID", "Number", "ReadWrite" },
};

static CFDictionaryRef
supported(const struct prop *p, size_t n)
{
	CFMutableDictionaryRef all = (CFMutableDictionaryRef)new_dict();

	for (size_t i = 0; i < n; i++) {
		CFMutableDictionaryRef one = (CFMutableDictionaryRef)new_dict();

		put(one, "PropertyType", CFStringCreateWithCString(NULL, p[i].type, kCFStringEncodingUTF8));
		put(one, "ReadWriteStatus", CFStringCreateWithCString(NULL, p[i].access, kCFStringEncodingUTF8));
		put(all, p[i].name, one);
	}
	return all;
}

/*
 * A stream format as the plist's matches it (csu_resolveFormatIndexForNamedStreamFormat): the sensor's
 * size, the frame rate ("MaxFrameRate", compared exactly), SIFR ("SIFREnabled", iOS 26/27), the front-end
 * scaler's output where the plist's format is an FES one; and the crop the picture is taken from (0: all
 * of the sensor), which the scalers' and the still image's native sizes are as well.
 */
struct fmt {
	int             width, height, fps;
	bool            sifr;
	int             fes_width, fes_height, crop_width, crop_height;
	int             pre_gdc_width, pre_gdc_height;
	int             post_gdc_width, post_gdc_height;
	int             high_quality_width, high_quality_height;
};
#define FORMATS 4

#if defined(HAKIOS_CAMERA_IPAD9)
enum { IPAD_VIDEO_FORMAT = 2 };
#endif

/* ---- the formats ----------------------------------------------------------------------------------- */

#define PF_420F         0x34323066      /* '420f' */
#define PF_420V         0x34323076      /* '420v' */
#define NABU_PREVIEW_WIDTH 2132
#define NABU_PREVIEW_HEIGHT 1600
#define NABU_VIDEO_WIDTH 1920
#define NABU_VIDEO_HEIGHT 1080
#define NABU_FRONT_SCALER_WIDTH 1920
#define NABU_FRONT_SCALER_HEIGHT 1232
#define NABU_FULL_PREVIEW_PIXELS (1648 * 1236)
#define NABU_STILL_WIDTH 4208
#define NABU_STILL_HEIGHT 3120
#define NABU_VCM_MAX    608
#define PF_BGRA         0x42475241      /* 'BGRA' */

static CFDictionaryRef
output_info(int width, int height, int width_alignment)
{
	CFMutableDictionaryRef o = (CFMutableDictionaryRef)new_dict();
	CFNumberRef pf[3] = { number_i(PF_420F), number_i(PF_420V), number_i(PF_BGRA) };
	CFArrayRef pfs = CFArrayCreate(NULL, (const void **)pf, 3, &kCFTypeArrayCallBacks);

	for (int i = 0; i < 3; i++) {
		CFRelease(pf[i]);
	}
	put(o, "SupportedPixelFormats", pfs);
	put(o, "NativeWidth", number_i(width));
	put(o, "NativeHeight", number_i(height));
	put(o, "MaxDownscaleFactor", number_f(32));
	put(o, "MaxScaleFactor", number_f(1));
	put(o, "MinScaleFactor", number_f(1.0 / 32));
	put(o, "OutputWidthAlignmentRequirement", number_i(width_alignment));
	return o;
}

static CFDictionaryRef
format(const struct fmt *spec, bool binned, double fov, bool nabu_still, bool ipad_video, bool nabu_front)
{
	CFMutableDictionaryRef f = (CFMutableDictionaryRef)new_dict(), outputs = (CFMutableDictionaryRef)new_dict();
	CMVideoFormatDescriptionRef fd = NULL;
	int sensor_width = spec->width, sensor_height = spec->height, max_fps = spec->fps;
	int crop_width = spec->crop_width ? spec->crop_width : sensor_width;
	int crop_height = spec->crop_height ? spec->crop_height : sensor_height;
	int scaler_width = spec->fes_width ? spec->fes_width : crop_width;
	int scaler_height = spec->fes_height ? spec->fes_height : crop_height;
	int scaler_alignment = 16;
	int corrected_width = spec->post_gdc_width ? spec->post_gdc_width : crop_width;
	int corrected_height = spec->post_gdc_height ? spec->post_gdc_height : crop_height;
	int still_width = crop_width;
	int still_height = crop_height;
	if (nabu_still) {
		still_width = NABU_STILL_WIDTH;
		still_height = NABU_STILL_HEIGHT;
#if defined(HAKIOS_CAMERA_IPAD9)
		scaler_width = corrected_width = NABU_PREVIEW_WIDTH;
		scaler_height = corrected_height = NABU_PREVIEW_HEIGHT;
		scaler_alignment = 4;
#endif
	} else if (spec->high_quality_width) {
		still_width = spec->high_quality_width;
		still_height = spec->high_quality_height;
	}
#if defined(HAKIOS_CAMERA_IPAD9)
	if (ipad_video) {
		if (scaler_width > NABU_VIDEO_WIDTH) {
			scaler_width = NABU_VIDEO_WIDTH;
		}
		if (scaler_height > NABU_VIDEO_HEIGHT) {
			scaler_height = NABU_VIDEO_HEIGHT;
		}
	} else if (nabu_front) {
		if (scaler_width > NABU_FRONT_SCALER_WIDTH) {
			scaler_width = NABU_FRONT_SCALER_WIDTH;
		}
		if (scaler_height > NABU_FRONT_SCALER_HEIGHT) {
			scaler_height = NABU_FRONT_SCALER_HEIGHT;
		}
	}
#else
	(void)ipad_video;
	(void)nabu_front;
#endif

	CMVideoFormatDescriptionCreate(NULL, PF_420F, sensor_width, sensor_height, NULL, &fd);
	if (fd != NULL) {
		put(f, "FormatDescription", fd);
	}
	put(f, "VideoMinFrameRate", number_f(2));
	put(f, "VideoMaxFrameRate", number_f(max_fps));
	put(f, "VideoIsBinned", CFRetain(binned ? kCFBooleanTrue : kCFBooleanFalse));
	put(f, "VideoBinningFactorHorizontal", number_i(binned ? 2 : 1));
	put(f, "VideoBinningFactorVertical", number_i(binned ? 2 : 1));
	put(f, "VideoFieldOfView", number_f(fov));
	put(f, "VideoMinIntegrationTime", number_i(100));
	put(f, "VideoMaxIntegrationTime", number_i(1000000 / 15));
	put(f, "VideoRawBitDepth", number_i(10));
	put(f, "VideoMaxWidth", number_i(sensor_width));
	put(f, "VideoMaxHeight", number_i(sensor_height));
	put(f, "Experimental", CFRetain(kCFBooleanFalse));
	put(f, "SensorWidth", number_i(sensor_width));
	put(f, "SensorHeight", number_i(sensor_height));
	put(f, "ISOBase", number_f(32));
	put(f, "DefaultAEMaxGain", number_f(64));

	/*
	 * The sensor crop geometry the capture-graph builder reads off this format to resolve non-zero
	 * output dimensions (confirmed by a hook: -[FigCaptureSourceVideoFormat sensorCropDimensions] /
	 * postGDCCropDimensions] return these). Only formats with a distinct pre-GDC crop specify it.
	 */
	put(f, "SensorCropWidth", number_i(crop_width));
	put(f, "SensorCropHeight", number_i(crop_height));
	put(f, "HighQualitySensorWidth", number_i(still_width));
	put(f, "HighQualitySensorHeight", number_i(still_height));
	put(f, "PreGDCSensorCropWidth", number_i(spec->pre_gdc_width ? spec->pre_gdc_width : crop_width));
	put(f, "PreGDCSensorCropHeight", number_i(spec->pre_gdc_height ? spec->pre_gdc_height : crop_height));
	put(f, "PostGDCCropWidth", number_i(corrected_width));
	put(f, "PostGDCCropHeight", number_i(corrected_height));
	put(f, "GeometricDistortionCorrectedNativeWidth", number_i(corrected_width));
	put(f, "GeometricDistortionCorrectedNativeHeight", number_i(corrected_height));
	/* (iOS 26/27: what the plist's format is matched on besides the sizes and the frame rate) */
	if (spec->sifr) {
		put(f, "SIFREnabled", CFRetain(kCFBooleanTrue));
	}
	if (spec->fes_width) {
		put(f, "FrontEndScalerOutputWidth", number_i(spec->fes_width));
		put(f, "FrontEndScalerOutputHeight", number_i(spec->fes_height));
	}

	put(outputs, "PrimaryScaler", output_info(scaler_width, scaler_height, scaler_alignment));
	put(outputs, "SecondaryScaler", output_info(scaler_width, scaler_height, scaler_alignment));
	put(outputs, "StillImage", output_info(still_width, still_height, 16));
	put(f, "SupportedOutputs", outputs);
	return f;
}

/* ---- the stream ------------------------------------------------------------------------------------- */

#define MOVING_POOL_LIMIT 10
#define STILL_POOL_LIMIT 2
#define HELD    3               /* the moving pictures kept from the pool after they are given (see deliver) */

struct output {
	const char *    name;
	CFDictionaryRef config;                 /* from VideoOutputConfigurations */
	bool            enabled;
	void *          handler;                /* a block: ^(CVPixelBufferRef, CMTime) */
	bool            said_shape;
	uint64_t        delivered, refused;
	uint64_t        rate_began;
	unsigned        rate_frames;
	CVPixelBufferRef held[HELD];            /* the pictures given last, kept from the pool (see deliver) */
	unsigned        trace_updates;
	unsigned        held_next;
	CVPixelBufferPoolRef pool;
	CFDictionaryRef pool_aux;
	IOSurfaceID     surfaces[MOVING_POOL_LIMIT];
	unsigned        surface_count;
	uint64_t        surface_reuses;
	bool            pool_said;
};

static void release_pool(struct output *out);

#define OUTPUTS 3
static const char *const output_names[OUTPUTS] = { "PrimaryScaler", "SecondaryScaler", "StillImage" };

#define MAX_ZOOM        16              /* (the most the iPhone X's wide camera zooms digitally) */

/*
 * The device's cameras, a stream each, as the iPhone X's are in CMCapture's D22/AVCaptureSession.plist
 * (its devices' uniqueIDs, and the stream formats its formats and presets are matched to by sensor size
 * and frame rate). Which of the phone's sensors is the back camera and which the front one is the
 * board's (camera { } darwin-sensor and darwin-front), and so is whether a sensor's pictures are upside down:
 * the kernel says it in every frame's header. It gives one sensor's frames at a time; a stream's frames
 * start with its own sensor's (see worker()).
 */

static const struct camera {
	bool            front;          /* the front camera (else the back one) */
	const char      *name, *unique_id;
	double          focal_length, f_number, pixel_size, fov;
	struct fmt      formats[FORMATS];       /* those there are (width 0 after the last) */
	/*
	 * The camera module's sensor, as ModuleInfo's "sensorID" (0: not answered). cameracaptured looks it up
	 * in CMCapture.framework/<the identity's model>/CameraSetup.plist (TuningParameters, "0x0503") for the
	 * camera's tuning and its camera information. Without it the camera had no information at all: no
	 * BaseZoomFactor, read as 0, which the preview stitcher divides by, so the preview's crop was NaN, the
	 * Preview Scaler's picture 16x16 and every transfer -21774 (a dark preview).
	 */
	uint32_t        module_sensor_id;
} cameras[2] = {
#if defined(HAKIOS_CAMERA_IPAD9)
	/* J181 camera names, DefaultSensorIDs and stream descriptors. */
	{ false, "Back Camera", "com.apple.avfoundation.avcapturedevice.built-in_video:0", 4.25, 1.8, 1.4, 68.0,
	  { { 3264, 2456, 30, false, 0, 0, 3264, 2448 }, { 3264, 2456, 30, false, 2048, 1536, 3264, 2448 },
	    [IPAD_VIDEO_FORMAT] = { 3264, 1844, 30, false, 0, 0, 3264, 1836 } }, 0x0229 },
	{ true, "Front Ultra Wide Camera", "com.apple.avfoundation.avcapturedevice.built-in_video:1", 2.71, 2.2, 1.0, 78.0,
	  { { 3744, 3024, 30, true, 0, 0, 2936, 2202 }, { 3744, 3024, 30, true, 2304, 2052, 3008, 1692 },
	    [IPAD_VIDEO_FORMAT] = { .width = 3744, .height = 3024, .fps = 30, .sifr = true,
	      .high_quality_width = 3200, .high_quality_height = 1800 } }, 0x0614 },
#elif defined(HAKIOS_IOS27)
	/*
	 * Darwin 26/27: the identity is an iPhone 11 (iPhone12,1), so the formats are N104's, from
	 * CMCapture.framework/N104/AVCaptureSession.plist: "Photo", "Video-FullSensor-FES-30" (1080p and 720p at
	 * 30 and the High preset), "Video-60" (back) or "Video-30" (front: UHD). None of D22's would match.
	 */
	{ false, "Back Camera", "com.apple.avfoundation.avcapturedevice.built-in_video:0", 4.25, 1.8, 1.4, 68.0,
	  { { 4224, 3168, 60, true, 0, 0, 4032, 3024 }, { 4224, 3168, 30, true, 2304, 1728, 4224, 2376 },
	    { 4224, 2384, 60, true, 0, 0, 4224, 2376 } }, 0x0503 },       /* N104's DefaultSensorIDs */
	{ true, "Front Camera", "com.apple.avfoundation.avcapturedevice.built-in_video:1", 2.71, 2.2, 1.0, 70.0,
	  { { 4032, 3024, 30, true, 0, 0, 4032, 3024 }, { 4032, 3024, 30, true, 2112, 1584, 4032, 2268 },
	    { 4032, 2272, 30, true, 0, 0, 4032, 2268 } }, 0x0514 },
#else
	{ false, "Back Camera", "com.apple.avfoundation.avcapturedevice.built-in_video:0", 4.0, 1.8, 1.22, 65.0,
	  { { 4032, 3024, 30 }, { 4224, 2376, 60 } } },        /* "Photo", "Video-60" */
	{ true, "Front Camera", "com.apple.avfoundation.avcapturedevice.built-in_video:1", 2.87, 2.2, 1.0, 70.0,
	  { { 3088, 2320, 30 }, { 3840, 2160, 30 } } },        /* "Photo", "Video-30" */
#endif
};

/* the kernel's sensor whose frames a camera shows: the board's; a phone with no front camera gives the back one's */
static uint32_t
sensor_of(const struct camera *camera, const struct hakios_camera_frame *head)
{
	return camera->front && head->darwin_front != HAKIOS_CAMERA_NONE ? head->darwin_front : head->darwin_back;
}

struct stream {
	CMBaseObjectRef object;
	CFArrayRef      formats;
	CFDictionaryRef supported;
	CFDictionaryRef colour_info;    /* from VideoOutputsColorInfo */
	CFDictionaryRef metadata;       /* the last frame's (frame_metadata()), for a buffer that has none of its own */
	pthread_mutex_t metadata_lock;  /* (not `lock': AddAttachmentsToSampleBuffer may come while a frame is given out) */
	unsigned        stills_wanted;  /* photographs asked for by StillImageCaptureNow, not yet given */
	int             format_index;
	double          min_fps, max_fps;
	float           zoom;           /* ZoomFactor: the picture is the middle 1/zoom of the sensor each way */
	const struct camera *camera;
	bool            nabu_rear;
	CFStringRef     port;
	bool            af_now;         /* a focus asked for (AutoFocusNow and the like): a search at the next frame */
	bool            af_locked;      /* LockAFNow: no search but one asked for */
	bool            recording;
	float           af_window[4];   /* AFWindowParams: where to focus, as fractions of the frame (x0, y0, x1, y1) */
	struct output   out[OUTPUTS];
	pthread_mutex_t lock;
	pthread_t       worker;
	volatile bool   running;
	volatile bool   graph_running;  /* the capture graph has started this stream: frames may be given out */
	bool            worker_started;
	int             torch;
	float           torch_level;
	int             flash_mode;
	bool            flash_mode_set;
	bool            flash_mode_named;
	int             still_flash_mode;
	bool            still_preflash_af;
	uint64_t        frames, stills_given;
};

static struct stream *
stream_of(CMBaseObjectRef o)
{
	return derived_storage(o);
}

static int
output_index(CFStringRef name)
{
	for (int i = 0; i < OUTPUTS; i++) {
		if (key_is(name, output_names[i])) {
			return i;
		}
	}
	return -1;
}

static OSStatus
stream_copy_property(CMBaseObjectRef o, CFStringRef key, CFAllocatorRef allocator, void *out)
{
	struct stream *s = stream_of(o);
	CFTypeRef value = NULL;

	(void)allocator;
	if (key_is(key, "PortType")) {
		value = CFRetain(s->port);
	} else if (key_is(key, "ModuleInfo") && s->camera->module_sensor_id != 0) {
		CFMutableDictionaryRef info = (CFMutableDictionaryRef)new_dict();

		put(info, "sensorID", number_i(s->camera->module_sensor_id));
		/*
		 * With a sensor known, the motion processing (FigMotionProcessingUtilities) asks the module's lens,
		 * focus actuator and stabilisation integrator as well, and fails the stream's start without them
		 * ("lensIDcf && actuatorIDcf && integratorIDcf", -12783: the session never ran). The tuning's
		 * FocalLengthCharacterization knows lens 1 with actuator 1 on the back camera, and lens 1 with none
		 * (a fixed focus) on the front one.
		 */
		put(info, "ModuleLensID", number_i(1));
		put(info, "ModuleActuatorID", number_i(port_front != NULL && CFEqual(s->port, port_front) ? 0 : 1));
		put(info, "ModuleIntegratorID", number_i(1));
		value = info;
	} else if (key_is(key, "UniqueID") || key_is(key, "ModelID")) {
		value = CFStringCreateWithCString(NULL, s->camera->unique_id, kCFStringEncodingUTF8);
	} else if (key_is(key, "NonLocalizedName") || key_is(key, "LocalizedName")) {
		value = CFStringCreateWithCString(NULL, s->camera->name, kCFStringEncodingUTF8);
	} else if (key_is(key, "Manufacturer")) {
		value = CFRetain(CFSTR("Apple Inc."));
	} else if (key_is(key, "SupportedFormatsArray")) {
		value = CFRetain(s->formats);
	} else if (key_is(key, "FormatIndex")) {
		value = number_i(__atomic_load_n(&s->format_index, __ATOMIC_RELAXED));
	} else if (key_is(key, "MinimumFrameRate")) {
		value = number_f(s->min_fps);
	} else if (key_is(key, "MaximumFrameRate")) {
		value = number_f(s->max_fps);
	} else if (key_is(key, "Clock")) {
		value = CFRetain(CMClockGetHostTimeClock());
	} else if (key_is(key, "TorchLevel")) {
		value = number_f(s->torch_level);
	} else if (key_is(key, "ExposureBias")) {
		value = number_f(0);
	} else if (key_is(key, "VideoOutputConfigurations") || key_is(key, "VideoOutputsEnabled")) {
		/*
		 * ReadWrite, but the capture-graph builder READS these back while it builds the graph
		 * (BWMultiStreamCameraSourceNode's _updateOutputsStorage does a getProperty: for
		 * VideoOutputConfigurations, not IfSupported:), and a failed read tears the graph down. Return
		 * what each output holds now.
		 */
		bool configs = key_is(key, "VideoOutputConfigurations");
		CFMutableDictionaryRef d = (CFMutableDictionaryRef)new_dict();

		pthread_mutex_lock(&s->lock);
		for (int i = 0; i < OUTPUTS; i++) {
			CFStringRef name = CFStringCreateWithCString(NULL, output_names[i], kCFStringEncodingUTF8);

			if (configs) {
				if (s->out[i].config != NULL) {
					CFDictionarySetValue(d, name, s->out[i].config);
				}
			} else {
				CFDictionarySetValue(d, name, s->out[i].enabled ? kCFBooleanTrue : kCFBooleanFalse);
			}
			CFRelease(name);
		}
		pthread_mutex_unlock(&s->lock);
		value = d;
	} else if (key_is(key, "VideoOutputsColorInfo")) {
		/*
		 * ReadWrite, and the capture graph READS it before it starts the session:
		 * -[BWMultiStreamCameraSourceNode _verifyColorSpacePropertiesForAllOutputs] does a
		 * getProperty:error: for it, and an error there fails the session's transition to running
		 * and tears the whole graph down again. For each output whose colour space the node has set
		 * (0 is "unset"; 1 is sRGB, Rec. 709 primaries and transfer with the 601 matrix), the
		 * pixel buffer attachments of that colour space must equal this property's entry for the
		 * output, key for key. On iOS 26/27 the still image output always has one (sRGB, the iPhone
		 * 11's 12 MP format uses packed 10-bit stills), and with no entry for it every start of the
		 * session failed there (BWMultiStreamCameraSourceNode.m:15630, err -12780: some 160 tries a
		 * run, the preview black, no photograph): H10ISP gives an entry for every output, as here --
		 * the attachments this stream's buffers carry (see deliver()), its only colour space.
		 */
		CFMutableDictionaryRef all = (CFMutableDictionaryRef)new_dict();
		const void *keys[] = { kCVImageBufferColorPrimariesKey, kCVImageBufferYCbCrMatrixKey, kCVImageBufferTransferFunctionKey };
		const void *values[] = { kCVImageBufferColorPrimaries_ITU_R_709_2, kCVImageBufferYCbCrMatrix_ITU_R_601_4,
					 kCVImageBufferTransferFunction_ITU_R_709_2 };
		CFDictionaryRef one = CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks,
		    &kCFTypeDictionaryValueCallBacks);

		for (int i = 0; i < OUTPUTS; i++) {
			put(all, output_names[i], CFRetain(one));
		}
		put(all, "IntermediateTap", CFRetain(one));
		CFRelease(one);
		value = all;
	} else if (key_is(key, "SupportedPropertiesDictionary")) {
		value = CFRetain(s->supported);
	} else if (key_is(key, "FocalLength")) {
		value = number_f(s->camera->focal_length);     /* (the iPhone X's cameras', in millimetres) */
	} else if (key_is(key, "LensFNumber")) {
		value = number_f(s->camera->f_number);
	} else if (key_is(key, "PixelSize")) {
		/*
		 * The capture-graph builder REQUIRES this of the stream: -[BWFigVideoCaptureStream
		 * initWithCaptureStream:...] does a getProperty: (not IfSupported:) for it, and without it the
		 * init fails, so FigVideoCaptureSourcesActivateAndCreateDevices errors and the graph is never
		 * built. The sensor's pixel pitch in micrometres (the iPhone X cameras'); any value in
		 * (0, 100) is accepted.
		 */
		value = number_f(s->camera->pixel_size);
	} else if (key_is(key, "MaxZoomFactor")) {
		value = number_f(MAX_ZOOM);
	} else if (key_is(key, "ZoomFactor")) {
		value = number_f(s->zoom);
	} else if (key_is(key, "VideoRecordingInProgress")) {
		value = CFRetain(__atomic_load_n(&s->recording, __ATOMIC_RELAXED) ? kCFBooleanTrue : kCFBooleanFalse);
	} else if (key_is(key, "SupportedColorSpaces")) {
		CFNumberRef srgb = number_i(0);

		value = CFArrayCreate(NULL, (const void **)&srgb, 1, &kCFTypeArrayCallBacks);
		CFRelease(srgb);
	} else if (key_is(key, "FlashMode")) {
		int mode = __atomic_load_n(&s->flash_mode, __ATOMIC_RELAXED);

		if (__atomic_load_n(&s->flash_mode_named, __ATOMIC_RELAXED)) {
			value = CFRetain(mode == 1 ? CFSTR("ForceFlashOn") : mode == 2 ? CFSTR("Auto") : CFSTR("ForceFlashOff"));
		} else {
			value = number_i(mode);
		}
	} else if (key_is(key, "ColorSpace") || key_is(key, "DeviceOrientation")) {
		value = number_i(0);
	} else if (key_is(key, "HasAutoFocusPositionSensor") || key_is(key, "HighCurrentTorchEnabled") ||
	    key_is(key, "DeferAdditionOfAttachments")) {
		value = CFRetain(kCFBooleanFalse);
	} else if (key_is(key, "AEMaxGain")) {
		/*
		 * Listed in the supported properties, so asked for with IfSupported: at the stream's start, where an
		 * error is a failure (iOS 26/27). The format's own limits: 64x the most gain, 1x the least, the
		 * longest exposure a fifteenth of a second, and the frame rate the format's.
		 */
		value = number_f(64);
	} else if (key_is(key, "AEMinGain")) {
		value = number_f(1);
	} else if (key_is(key, "MaxIntegrationTime")) {
		value = number_i(1000000 / 15);
	} else if (key_is(key, "MaximumAllowedFrameRate")) {
		value = number_f(s->max_fps);
	} else {
		say_once("stream: no answer for", key, NULL);
		return ERR_NOT_AVAILABLE;
	}
	*(CFTypeRef *)out = value;
	return 0;
}

static void torch_set(struct stream *s, CFTypeRef value);
static bool torch_write_raw(struct stream *s, uint32_t thousandths);

static int
flash_mode_of(CFTypeRef v, int otherwise)
{
	int64_t mode = otherwise;

	if (v == NULL) {
		return otherwise;
	}
	if (CFGetTypeID(v) == CFNumberGetTypeID()) {
		return CFNumberGetValue(v, kCFNumberSInt64Type, &mode) && mode >= 0 && mode <= 2 ? (int)mode : otherwise;
	}
	if (CFGetTypeID(v) == CFBooleanGetTypeID()) {
		return CFBooleanGetValue(v) ? 1 : 0;
	}
	if (CFGetTypeID(v) == CFStringGetTypeID()) {
		if (key_is((CFStringRef)v, "ForceFlashOn") || key_is((CFStringRef)v, "On")) {
			return 1;
		}
		if (key_is((CFStringRef)v, "ForceFlashOff") || key_is((CFStringRef)v, "Off")) {
			return 0;
		}
		if (key_is((CFStringRef)v, "Auto")) {
			return 2;
		}
	}
	return otherwise;
}

static bool
dict_true(CFDictionaryRef d, CFStringRef key)
{
	CFTypeRef v = CFDictionaryGetValue(d, key);
	int64_t n = 0;

	if (v == NULL) {
		return false;
	}
	if (CFGetTypeID(v) == CFBooleanGetTypeID()) {
		return CFBooleanGetValue(v);
	}
	return CFGetTypeID(v) == CFNumberGetTypeID() && CFNumberGetValue(v, kCFNumberSInt64Type, &n) && n != 0;
}

static int
still_flash_from_dict(CFTypeRef value, int fallback, const char **from)
{
	*from = "the stream's FlashMode";
	if (value == NULL || CFGetTypeID(value) != CFDictionaryGetTypeID()) {
		return fallback;
	}
	CFDictionaryRef d = (CFDictionaryRef)value;
	static const char *const mode_keys[] = {
		"FlashMode",
		"StillImageFlashMode",
		"CaptureRequestFlashMode",
		"CMIOFlashMode",
		"UseFlash",
	};
	for (unsigned i = 0; i < sizeof(mode_keys) / sizeof(mode_keys[0]); i++) {
		CFStringRef k = CFStringCreateWithCString(NULL, mode_keys[i], kCFStringEncodingUTF8);
		int mode = flash_mode_of(CFDictionaryGetValue(d, k), -1);

		CFRelease(k);
		if (mode >= 0) {
			*from = mode_keys[i];
			return mode;
		}
	}
	return fallback;
}

static double
dict_number(CFDictionaryRef d, const char *name, double otherwise)
{
	CFStringRef k = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	CFTypeRef v = CFDictionaryGetValue(d, k);
	double n = otherwise;

	CFRelease(k);
	if (v != NULL && CFGetTypeID(v) == CFNumberGetTypeID()) {
		CFNumberGetValue(v, kCFNumberDoubleType, &n);
	}
	return n;
}

/* AFWindowParams: the first window, as fractions of the frame; none (or not one) is the middle */
static void
af_window(struct stream *s, CFTypeRef value)
{
	CFDictionaryRef w = NULL;
	double x0, y0, width, height;

	if (value != NULL && CFGetTypeID(value) == CFArrayGetTypeID() && CFArrayGetCount(value) > 0) {
		w = CFArrayGetValueAtIndex(value, 0);
	}
	if (w == NULL || CFGetTypeID(w) != CFDictionaryGetTypeID() || (width = dict_number(w, "width", 0)) <= 0 ||
	    (height = dict_number(w, "height", 0)) <= 0) {
		s->af_window[0] = s->af_window[1] = 0.3f;
		s->af_window[2] = s->af_window[3] = 0.7f;
		return;
	}
	x0 = fmax(0, dict_number(w, "hStart", 0) / 1000);
	y0 = fmax(0, dict_number(w, "vStart", 0) / 1000);
	width = fmin(width / 1000, 1);
	height = fmin(height / 1000, 1);
	/* (at least a tenth of the frame each way, about the middle of what was asked) */
	if (width < 0.1) {
		x0 -= (0.1 - width) / 2;
		width = 0.1;
	}
	if (height < 0.1) {
		y0 -= (0.1 - height) / 2;
		height = 0.1;
	}
	x0 = x0 < 0 ? 0 : x0 + width > 1 ? 1 - width : x0;
	y0 = y0 < 0 ? 0 : y0 + height > 1 ? 1 - height : y0;
	s->af_window[0] = (float)x0;
	s->af_window[1] = (float)y0;
	s->af_window[2] = (float)(x0 + width);
	s->af_window[3] = (float)(y0 + height);
}

static OSStatus
stream_set_property(CMBaseObjectRef o, CFStringRef key, CFTypeRef value)
{
	struct stream *s = stream_of(o);

	if (key_is(key, "FormatIndex")) {
		int64_t i = 0;

		if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
			CFNumberGetValue(value, kCFNumberSInt64Type, &i);
		}
		if (i < 0 || i >= CFArrayGetCount(s->formats)) {
			return ERR_PARAM;
		}
		if (__atomic_exchange_n(&s->format_index, (int)i, __ATOMIC_RELAXED) != (int)i) {
			say("stream: %s format %lld", s->camera->name, (long long)i);
		}
		return 0;
	}
	if (key_is(key, "ZoomFactor")) {
		/*
		 * The zoom: the camera's pictures -- moving and still alike -- made of the middle of the sensor
		 * (src/camera_isp.c, isp_crop()), as the iPhone's ISP crops for it. Digital: no more detail than
		 * that part of the sensor has.
		 */
		double zoom = 1;

		if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
			CFNumberGetValue(value, kCFNumberDoubleType, &zoom);
		}
		zoom = zoom < 1 ? 1 : zoom > MAX_ZOOM ? MAX_ZOOM : zoom;
		if (fabs(zoom - s->zoom) >= 0.25 || (zoom == 1) != (s->zoom == 1)) {
			say("stream: %s zoom %.2fx", s->camera->name, zoom);
		}
		s->zoom = (float)zoom;
		return 0;
	}
	if (key_is(key, "MinimumFrameRate") || key_is(key, "MaximumFrameRate")) {
		double fps = 0;

		if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
			CFNumberGetValue(value, kCFNumberDoubleType, &fps);
		}
		*(key_is(key, "MinimumFrameRate") ? &s->min_fps : &s->max_fps) = fps;
		say_once("stream: set", key, value);
		return 0;
	}
	if (key_is(key, "VideoOutputConfigurations") || key_is(key, "VideoOutputsEnabled") || key_is(key, "VideoOutputHandlers")) {
		bool configs = key_is(key, "VideoOutputConfigurations"), enabled = key_is(key, "VideoOutputsEnabled");

		say_once("stream: set", key, value);
		if (value == NULL || CFGetTypeID(value) != CFDictionaryGetTypeID()) {
			return 0;
		}
		pthread_mutex_lock(&s->lock);
		CFIndex n = CFDictionaryGetCount(value);
		const void **keys = calloc((size_t)n + 1, sizeof(void *)), **values = calloc((size_t)n + 1, sizeof(void *));

		if (keys == NULL || values == NULL) {
			free(keys);
			free(values);
			pthread_mutex_unlock(&s->lock);
			return ERR_NOT_AVAILABLE;
		}
		CFDictionaryGetKeysAndValues(value, keys, values);
		for (CFIndex i = 0; i < n; i++) {
			int k = CFGetTypeID(keys[i]) == CFStringGetTypeID() ? output_index(keys[i]) : -1;
			struct output *out;

			if (k < 0) {
				say_once("stream: an output not here:", keys[i], NULL);
				continue;
			}
			out = &s->out[k];
			if (configs) {
				CFDictionaryRef config = CFGetTypeID(values[i]) == CFDictionaryGetTypeID() ? CFRetain(values[i]) : NULL;
				CFTypeRef pool = config != NULL ? CFDictionaryGetValue(config, CFSTR("BufferPool")) : NULL;

				if (out->pool != pool) {
					release_pool(out);
				}
				if (out->config != NULL) {
					CFRelease(out->config);
				}
				out->config = config;
			} else if (enabled) {
				int64_t on = 1;

				if (CFGetTypeID(values[i]) == CFBooleanGetTypeID()) {
					on = CFBooleanGetValue(values[i]);
				} else if (CFGetTypeID(values[i]) == CFNumberGetTypeID()) {
					CFNumberGetValue(values[i], kCFNumberSInt64Type, &on);
				}
				out->enabled = on != 0;
				if (!out->enabled && k != 0) {
					release_pool(out);
				}
			} else {
				CFTypeRef h = CFGetTypeID(values[i]) == CFDictionaryGetTypeID() ?
				    CFDictionaryGetValue(values[i], CFSTR("PixelBufferHandler")) : NULL;

				if (out->handler != NULL) {
					CFRelease(out->handler);
				}
				out->handler = h != NULL ? (void *)CFRetain(h) : NULL;
			}
			if (out->trace_updates++ < 12) {
				say("%s %s: %s updated (configuration=%d, handler=%d, enabled=%d, graph=%d)",
				    s->camera->name, out->name, configs ? "configuration" : enabled ? "enable" : "handler",
				    out->config != NULL, out->handler != NULL, out->enabled, s->graph_running);
			}
		}
		free(keys);
		free(values);
		pthread_mutex_unlock(&s->lock);
		return 0;
	}
	if (key_is(key, "FlashMode")) {
		int mode = flash_mode_of(value, 0);
		bool named = value != NULL && CFGetTypeID(value) == CFStringGetTypeID();
		bool first = !__atomic_exchange_n(&s->flash_mode_set, true, __ATOMIC_RELAXED);

		__atomic_store_n(&s->flash_mode_named, named, __ATOMIC_RELAXED);
		if (__atomic_exchange_n(&s->flash_mode, mode, __ATOMIC_RELAXED) != mode || first) {
			say("stream: %s flash mode %d (%s)", s->camera->name, mode, mode == 1 ? "on" : mode == 2 ? "auto" : "off");
			say_value("stream: flash:", key, value);
		}
		return 0;
	}
	if (key_is(key, "StillImageCaptureNow")) {
		/*
		 * The shutter: the capture graph's still image coordinator asks for a photograph by writing
		 * this, with what it wants of it (how many pictures, the flash, the settings' number by which
		 * it will know the frames again). One frame of the sensor goes to the StillImage output for
		 * each ask.
		 */
		const char *from;
		bool preflash_af = value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID() &&
		    dict_true(value, CFSTR("AutoFocusDuringPreFlash"));
		int mode = still_flash_from_dict(value, __atomic_load_n(&s->flash_mode, __ATOMIC_RELAXED), &from);

		if (strcmp(from, "the stream's FlashMode") == 0 && !__atomic_load_n(&s->flash_mode_set, __ATOMIC_RELAXED) &&
		    preflash_af) {
			mode = 2;
			from = "AutoFocusDuringPreFlash, no FlashMode set";
		}
		pthread_mutex_lock(&s->lock);
		s->still_flash_mode = mode;
		s->still_preflash_af = preflash_af;
		s->stills_wanted++;
		pthread_mutex_unlock(&s->lock);
		say_value("stream: a photograph asked for", key, value);
		say("stream: %s photograph: flash mode %d (%s, from %s), AutoFocusDuringPreFlash %d, torch %.2f",
		    s->camera->name, mode, mode == 1 ? "on" : mode == 2 ? "auto" : "off", from, preflash_af, s->torch_level);
		return 0;
	}
	if (key_is(key, "VideoRecordingInProgress")) {
		bool recording = value == kCFBooleanTrue;
		int64_t enabled = 0;

		if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
			recording = CFNumberGetValue(value, kCFNumberSInt64Type, &enabled) && enabled != 0;
		}
		if (__atomic_exchange_n(&s->recording, recording, __ATOMIC_RELAXED) != recording) {
			say("stream: %s recording %s", s->camera->name, recording ? "started" : "stopped");
		}
		return 0;
	}
	if (key_is(key, "VideoOutputsColorInfo")) {
		pthread_mutex_lock(&s->lock);
		if (s->colour_info != NULL) {
			CFRelease(s->colour_info);
		}
		s->colour_info = value != NULL && CFGetTypeID(value) == CFDictionaryGetTypeID() ? CFRetain(value) : NULL;
		pthread_mutex_unlock(&s->lock);
		return 0;
	}
	if (key_is(key, "TorchLevel")) {
		torch_set(s, value);
		return 0;
	}
	if (key_is(key, "AutoFocusNow") || key_is(key, "ContinuousAutoFocusNow") || key_is(key, "FocusNow") ||
	    key_is(key, "PeakTrackingFocusNow") || key_is(key, "LockAFNow") || key_is(key, "ManualFocusNow") ||
	    key_is(key, "AFWindowParams") || key_is(key, "AutoFocusMode")) {
		/*
		 * Camera.app's tap: AutoFocusMode "AutoFocusModeWeightedSum", AFWindowParams an array of
		 * { hStart, vStart, width, height, weight } in thousandths of the frame (the first window is
		 * the one taken here; an empty value is the middle), then AutoFocusNow (true). LockAFNow
		 * keeps the lens where it is until focus is asked for again.
		 */
		if (!key_is(key, "AFWindowParams") || (value != NULL && CFGetTypeID(value) == CFArrayGetTypeID() &&
		    CFArrayGetCount(value) > 0)) {
			say_value("stream: focus:", key, value);        /* (an empty window, the middle: often, unsaid) */
		}
		pthread_mutex_lock(&s->lock);
		if (key_is(key, "AFWindowParams")) {
			af_window(s, value);
		} else if (key_is(key, "LockAFNow")) {
			s->af_locked = true;
			s->af_now = false;
		} else if (key_is(key, "AutoFocusNow") || key_is(key, "ContinuousAutoFocusNow") || key_is(key, "FocusNow") ||
		    key_is(key, "PeakTrackingFocusNow")) {
			s->af_locked = false;
			s->af_now = true;
		}
		pthread_mutex_unlock(&s->lock);
		return 0;
	}
	say_once("stream: set (not used)", key, value);
	return 0;
}

struct stream_note {
	CMBaseObjectRef object;
	CFStringRef     name;
	const char     *camera, *what;
};

static void
stream_note_post(void *context)
{
	struct stream_note *n = context;
	OSStatus err = notification_post(notification_center(), n->name, n->object, NULL, 0);

	say("%s: %s posted (%d)", n->camera, n->what, (int)err);
	CFRelease(n->object);
	free(n);
}

static dispatch_queue_t note_queue;

static void
note_queue_make(void *context)
{
	(void)context;
	note_queue = dispatch_queue_create("hakios-camera-notes", DISPATCH_QUEUE_SERIAL);
}

static void
stream_notify(struct stream *s, CFStringRef name, const char *what)
{
	static dispatch_once_t once;
	struct stream_note *n;

	if (notification_center == NULL || notification_post == NULL || s->object == NULL ||
	    (n = malloc(sizeof(*n))) == NULL) {
		say("%s: %s NOT posted (no CMNotificationCenter)", s->camera->name, what);
		return;
	}
	*n = (struct stream_note){ .object = CFRetain(s->object), .name = name, .camera = s->camera->name, .what = what };
	dispatch_once_f(&once, NULL, note_queue_make);
	dispatch_async_f(note_queue, n, stream_note_post);
}

static bool
torch_write_raw(struct stream *s, uint32_t thousandths)
{
	if (thousandths > 1000u) {
		thousandths = 1000u;
	}
	if (s->torch < 0) {
		s->torch = open("/dev/hakios-torch", O_WRONLY);
	}
	return s->torch >= 0 && write(s->torch, &thousandths, sizeof(thousandths)) == (ssize_t)sizeof(thousandths);
}

/* the flashlight: TorchLevel (0 to 1) as thousandths to the kernel's /dev/hakios-torch (torch=3) */
static void
torch_set(struct stream *s, CFTypeRef value)
{
	float level = 0;
	uint32_t thousandths;
	bool ok;

	if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
		CFNumberGetValue(value, kCFNumberFloatType, &level);
	}
	level = level < 0 ? 0 : level > 1 ? 1 : level;
	thousandths = (uint32_t)(level * 1000 + 0.5f);
	pthread_mutex_lock(&s->lock);
	ok = torch_write_raw(s, thousandths);
	s->torch_level = ok ? level : 0;
	pthread_mutex_unlock(&s->lock);
	if (!ok) {
		say("the flashlight at %u of 1000 NOT TAKEN (no /dev/hakios-torch)", thousandths);
	} else {
		say("the flashlight at %u of 1000", thousandths);
	}
}

/* ---- the frames ------------------------------------------------------------------------------------- */

struct render_job {
	const struct isp *isp;
	const struct hakios_camera_frame *f;
	const uint8_t *raw;
	CVPixelBufferRef pb;
	uint32_t format, width, height, pieces;
	bool still;
	bool full_bayer;
	bool preview;
	volatile uint32_t done;         /* pieces finished (see the wait after dispatch_apply_f) */
};

struct finish_scratch {
	uint8_t *copy;
	size_t capacity;
};

static void
render_piece(void *context, size_t i)
{
	struct render_job *j = context;
	/* Each worker owns whole chroma rows and the corresponding pair of luma rows. */
	uint32_t rows = j->preview ? 4 : 2;
	uint32_t groups = (j->height + rows - 1) / rows;
	uint32_t first = rows * (groups * i / j->pieces);
	uint32_t end = rows * (groups * (i + 1) / j->pieces);
	if (end > j->height) {
		end = j->height;
	}
	if (j->format == PF_BGRA) {
		isp_render_bgra(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddress(j->pb), CVPixelBufferGetBytesPerRow(j->pb), j->width,
		    j->height, first, end);
	} else if (j->preview) {
		isp_render_preview_nv12(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddressOfPlane(j->pb, 0),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0), CVPixelBufferGetBaseAddressOfPlane(j->pb, 1),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1), j->width, j->height, first, end, j->format == PF_420V);
	} else if (j->full_bayer) {
		isp_render_still_nv12(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddressOfPlane(j->pb, 0),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0), CVPixelBufferGetBaseAddressOfPlane(j->pb, 1),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1), j->width, j->height, first, end, j->format == PF_420V);
	} else {
		isp_render_nv12(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddressOfPlane(j->pb, 0), CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0),
		    CVPixelBufferGetBaseAddressOfPlane(j->pb, 1), CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1), j->width, j->height, first, end,
		    j->format == PF_420V);
	}
	__atomic_fetch_add(&j->done, 1, __ATOMIC_RELEASE);
}

struct finish_job {
	const struct render_job *render;
	uint8_t *y, *uv, *scratch;
	size_t y_stride, uv_stride, row_bytes;
	uint32_t done;
};

static void
finish_rows(const struct render_job *j, size_t i, uint32_t *first, uint32_t *end)
{
	uint32_t pairs = (j->height + 1) / 2;

	*first = 2 * (pairs * i / j->pieces);
	*end = 2 * (pairs * (i + 1) / j->pieces);
	if (*end > j->height) {
		*end = j->height;
	}
}

static void
finish_piece(void *context, size_t i)
{
	struct finish_job *f = context;
	const struct render_job *j = f->render;
	uint32_t first, end;

	finish_rows(j, i, &first, &end);
	isp_finish_nv12(j->isp, f->y, f->y_stride, f->uv, f->uv_stride, j->width, j->height, first, end,
	    f->scratch + i * ISP_FINISH_ROWS * f->row_bytes, j->format == PF_420V);
	__atomic_fetch_add(&f->done, 1, __ATOMIC_RELEASE);
}

static void
finish(const struct render_job *j, struct finish_scratch *scratch)
{
	if (j->format == PF_BGRA || j->width < 3 || j->height < 3 ||
	    (j->isp->sharpen <= 0 && j->isp->denoise <= 0 && j->isp->chroma_smooth <= 0)) {
		return;
	}
	struct finish_job f = {
		.render = j,
		.y = CVPixelBufferGetBaseAddressOfPlane(j->pb, 0),
		.uv = CVPixelBufferGetBaseAddressOfPlane(j->pb, 1),
		.y_stride = CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0),
		.uv_stride = CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1),
		.row_bytes = 2 * (((size_t)j->width + 1) / 2),
	};
	size_t piece_bytes = ISP_FINISH_ROWS * f.row_bytes, needed = j->pieces * piece_bytes;

	if (f.y == NULL || f.uv == NULL) {
		return;
	}
	if (needed > scratch->capacity) {
		uint8_t *copy = realloc(scratch->copy, needed);

		if (copy == NULL) {
			return;
		}
		scratch->copy = copy;
		scratch->capacity = needed;
		say("ISP finish scratch: %zu bytes", needed);
	}
	f.scratch = scratch->copy;
	for (size_t i = 0; i < j->pieces; i++) {
		uint32_t first, end;
		uint8_t *rows = f.scratch + i * piece_bytes;

		finish_rows(j, i, &first, &end);
		if (first > 0) {
			memcpy(rows, f.y + (first - 1) * f.y_stride, j->width);
			memcpy(rows + 2 * f.row_bytes, f.uv + (first / 2 - 1) * f.uv_stride, f.row_bytes);
		}
		if (end < j->height) {
			memcpy(rows + f.row_bytes, f.y + end * f.y_stride, j->width);
			memcpy(rows + 3 * f.row_bytes, f.uv + (end / 2) * f.uv_stride, f.row_bytes);
		}
	}
	dispatch_apply_f(j->pieces, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), &f, finish_piece);
	for (unsigned waited = 0; __atomic_load_n(&f.done, __ATOMIC_ACQUIRE) < j->pieces && waited < 1000; waited++) {
		usleep(200);
	}
}

static CVPixelBufferRef
output_buffer(struct stream *s, struct output *out, bool still)
{
	const int limit = still ? STILL_POOL_LIMIT : MOVING_POOL_LIMIT;
	CVPixelBufferRef pb = NULL;
	CFTypeRef value = out->config != NULL ? CFDictionaryGetValue(out->config, CFSTR("BufferPool")) : NULL;

	if (value == NULL || CFGetTypeID(value) != CVPixelBufferPoolGetTypeID()) {
		if (!out->said_shape) {
			out->said_shape = true;
			say("%s: no pool of the graph's in the configuration: no pictures", out->name);
		}
		return NULL;
	}
	if (out->pool_aux == NULL) {
		CFNumberRef count = CFNumberCreate(NULL, kCFNumberIntType, &limit);
		const void *key = kCVPixelBufferPoolAllocationThresholdKey;
		const void *entry = count;

		if (count == NULL) {
			return NULL;
		}
		out->pool_aux = CFDictionaryCreate(NULL, &key, &entry, 1, &kCFTypeDictionaryKeyCallBacks,
		    &kCFTypeDictionaryValueCallBacks);
		CFRelease(count);
		if (out->pool_aux == NULL) {
			return NULL;
		}
		out->pool = (CVPixelBufferPoolRef)value;
	}
	CVReturn status = CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL, out->pool, out->pool_aux, &pb);
	if (status == kCVReturnWouldExceedAllocationThreshold && !still && out->held[out->held_next] != NULL) {
		CVPixelBufferRelease(out->held[out->held_next]);
		out->held[out->held_next] = NULL;
		out->held_next = (out->held_next + 1) % HELD;
		status = CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL, out->pool, out->pool_aux, &pb);
	}
	if (status != kCVReturnSuccess) {
		uint64_t n = out->refused++;
		if (n % 120 == 0 || (status != -6689 && n % 15 == 0)) {
			say("%s %s: pool acquisition %d (limit=%d, refused=%llu)", s->camera->name, out->name,
			    status, limit, (unsigned long long)(n + 1));
		}
		return NULL;
	}

	IOSurfaceRef surface = CVPixelBufferGetIOSurface(pb);
	IOSurfaceID id = surface != NULL ? IOSurfaceGetID(surface) : 0;
	unsigned i = 0;

	while (i < out->surface_count && out->surfaces[i] != id) {
		i++;
	}
	bool new_surface = surface != NULL && i == out->surface_count && i < (unsigned)limit;

	if (new_surface) {
		out->surfaces[out->surface_count++] = id;
	} else if (surface != NULL && i < out->surface_count) {
		out->surface_reuses++;
	}
	if (!out->pool_said || new_surface) {
		OSType pf = CVPixelBufferGetPixelFormatType(pb);
		int min = 0;
		CFDictionaryRef attrs = CVPixelBufferPoolGetAttributes(out->pool);
		CFNumberRef minimum = attrs != NULL ? CFDictionaryGetValue(attrs, kCVPixelBufferPoolMinimumBufferCountKey) : NULL;

		if (minimum != NULL) {
			CFNumberGetValue(minimum, kCFNumberIntType, &min);
		}
		say("%s %s: pool=%p format=%d %zux%zu %c%c%c%c bytes/buffer=%zu surfaces_seen=%u min=%d limit=%d",
		    s->camera->name, out->name, (void *)out->pool, __atomic_load_n(&s->format_index, __ATOMIC_RELAXED),
		    CVPixelBufferGetWidth(pb), CVPixelBufferGetHeight(pb), pf >> 24, pf >> 16 & 255, pf >> 8 & 255, pf & 255,
		    surface != NULL ? IOSurfaceGetAllocSize(surface) : CVPixelBufferGetDataSize(pb), out->surface_count, min, limit);
		out->pool_said = true;
	}
	return pb;
}

typedef void (^pixel_buffer_handler)(CVPixelBufferRef, CMTime);

static void
release_pool(struct output *out)
{
	out->rate_began = 0;
	out->rate_frames = 0;
	out->said_shape = false;
	for (unsigned i = 0; i < HELD; i++) {
		if (out->held[i] != NULL) {
			CVPixelBufferRelease(out->held[i]);
			out->held[i] = NULL;
		}
	}
	out->held_next = 0;
	if (out->pool != NULL) {
		CVPixelBufferPoolFlush(out->pool, 0);
		out->pool = NULL;
	}
	if (out->pool_aux != NULL) {
		CFRelease(out->pool_aux);
		out->pool_aux = NULL;
	}
	out->pool_said = false;
	out->surface_count = 0;
	out->surface_reuses = 0;
	out->refused = 0;
}

static void
md_put(CFMutableDictionaryRef m, int key, CFTypeRef value)
{
	if (md_key[key] != NULL && value != NULL) {
		CFDictionarySetValue(m, md_key[key], value);
	}
	if (value != NULL) {
		CFRelease(value);
	}
}

/* the frame's metadata, as H10ISP's stream gives them (see md_names) */
static CFDictionaryRef
frame_metadata(const struct isp *isp, const struct hakios_camera_frame *f, const struct isp_stats *st, CFStringRef port, bool focusing,
    bool flash_fired)
{
	CFMutableDictionaryRef m;
	double exposure = f->exposure_lines * (double)f->line_ns / 1e9, analog = f->gain_unity ? (double)f->gain / f->gain_unity : 1;
	double total = analog * isp->digital, fps = f->frame_lines && f->line_ns ? 1e9 / ((double)f->frame_lines * f->line_ns) : 30;
	/* (green's level for a second at 1x, a quarter of it: a room's 70 or so, daylight's tens of thousands) */
	double lux = exposure > 0 && total > 0 ? st->mean[1] / (exposure * total) / 4 : 0;

	if (md_attachment == NULL) {
		return NULL;
	}
	m = (CFMutableDictionaryRef)new_dict();
	if (m == NULL) {
		return NULL;
	}
	md_put(m, MD_PORT, CFRetain(port));
	md_put(m, MD_PTS, CMTimeCopyAsDictionary(CMClockMakeHostTimeFromSystemUnits(f->time), NULL));
	md_put(m, MD_EXPOSURE, number_f(exposure));
	md_put(m, MD_AGC, number_i((int64_t)(analog * 256 + 0.5)));
	md_put(m, MD_ISP_DGAIN, number_i((int64_t)(isp->digital * 256 + 0.5)));
	md_put(m, MD_SENSOR_DGAIN, number_i(256));
	md_put(m, MD_ISO_BASE, number_f(32));
	md_put(m, MD_FRAME_RATE, number_f(fps));
	md_put(m, MD_LUX, number_i((int64_t)(lux + 0.5)));
	md_put(m, MD_SNR, number_f(40 - 10 * log10(total < 1 ? 1 : total)));
	md_put(m, MD_AF_STATUS, number_i(focusing ? 2 : 0));
	md_put(m, MD_FOCUSING, number_i(0));
	md_put(m, MD_AE_STABLE, CFRetain(kCFBooleanTrue));
	md_put(m, MD_AE_LOCKED, CFRetain(kCFBooleanFalse));
	md_put(m, MD_AWB_STABLE, CFRetain(kCFBooleanTrue));
	md_put(m, MD_AWB_LOCKED, CFRetain(kCFBooleanFalse));
	md_put(m, MD_AF_LOCKED, CFRetain(kCFBooleanFalse));
	/*
	 * The zoom the picture was made with: the source node takes it for what the ISP applied
	 * (-[BWMultiStreamCameraSourceNode _ispAppliedZoomFactorFromSampleBufferMetadataDictionary:outputIndex:])
	 * and would make up the rest of what was asked for itself; without it, a zoomed preview stood still.
	 */
	md_put(m, MD_ZOOM, number_f(isp->zoom));
	if (flash_fired) {
		CFStringRef flash_key = md_key[MD_FLASH_FIRED] != NULL ? md_key[MD_FLASH_FIRED] : CFSTR("FlashFired");
		CFDictionarySetValue(m, flash_key, kCFBooleanTrue);
	}
	return m;
}

static bool
deliver(struct stream *s, struct output *out, const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw,
    CFDictionaryRef metadata, CMTime pts, bool video_mode, struct finish_scratch *scratch)
{
	bool still = strcmp(out->name, "StillImage") == 0;
	CVPixelBufferRef pb = output_buffer(s, out, still);
	uint32_t pf, width, height;

	if (pb == NULL) {
		return false;
	}
	pf = CVPixelBufferGetPixelFormatType(pb);
	width = (uint32_t)CVPixelBufferGetWidth(pb);
	height = (uint32_t)CVPixelBufferGetHeight(pb);
	if (width == 0 || height == 0 || (pf != PF_420F && pf != PF_420V && pf != PF_BGRA)) {
		if (!out->said_shape) {
			out->said_shape = true;
			say("%s: %ux%u %c%c%c%c buffers are not for this ISP", out->name, width, height, pf >> 24, pf >> 16 & 255,
			    pf >> 8 & 255, pf & 255);
		}
		CVPixelBufferRelease(pb);
		return false;
	}
	if (CVPixelBufferLockBaseAddress(pb, 0) != kCVReturnSuccess) {
		CVPixelBufferRelease(pb);
		return false;
	}

	struct render_job job = {
		.isp = isp, .f = f, .raw = raw, .pb = pb, .format = pf,
		.width = width, .height = height, .pieces = height < 16 ? (height + 1) / 2 : 8,
		.still = still && pf != PF_BGRA, .full_bayer = still && pf != PF_BGRA,
	};
#if defined(HAKIOS_CAMERA_IPAD9)
	bool photo_preview = out == &s->out[0] && s->out[2].enabled;

	job.preview = !still && (video_mode || photo_preview) && pf != PF_BGRA &&
	    (uint64_t)width * height > (uint64_t)NABU_FULL_PREVIEW_PIXELS &&
	    isp_preview_nv12_supported(width, height);
#else
	(void)video_mode;
#endif
	uint64_t began = mach_absolute_time();

	dispatch_apply_f(job.pieces, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), &job, render_piece);
	/*
	 * Under iOS 27 here the preview showed the picture in bands, the rest of each frame black, at 6.5 frames a second;
	 * with one piece the whole picture, at 0.9. The pieces now count themselves, each with a release as it ends and
	 * this thread with an acquire, and wait here if any is not done: with that the whole picture shows, at 8 a second
	 * (logs/085827-run.log in hakios-sm7325) -- and the wait was never needed, dispatch_apply_f came back with every
	 * piece done. What the bands were is then the order of the pieces' writes as the frame's next readers see them,
	 * the window server and the kernel's display reading the same pages; the release and acquire put them in order.
	 */
	for (unsigned waited = 0; __atomic_load_n(&job.done, __ATOMIC_ACQUIRE) < job.pieces && waited < 1000; waited++) {
		static int told;

		if (waited == 0 && !told) {
			told = 1;
			say("%s: dispatch_apply came back with %u of %u pieces done: the rest waited for", out->name,
			    __atomic_load_n(&job.done, __ATOMIC_ACQUIRE), job.pieces);
		}
		usleep(200);
	}
	uint64_t rendered = mach_absolute_time();
	if (!job.preview) {
		finish(&job, scratch);
	}
	if (job.still || !out->said_shape || (!still && out->rate_frames == 30)) {
		mach_timebase_info_data_t tb;
		uint32_t x, y, cw, ch;

		mach_timebase_info(&tb);
		uint64_t finished = job.preview ? rendered : mach_absolute_time();
		double tick_ms = (double)tb.numer / tb.denom / 1e6;
		isp_crop(isp, f, width, height, &x, &y, &cw, &ch);
		say("%s %s: %ux%u rendered in %.1f ms (ISP %.1f, finish %.1f, %s), RAW %ux%u crop %ux%u at %u,%u, zoom %.2fx, "
		    "format FOV %.1f", s->camera->name, out->name, width, height, (finished - began) * tick_ms,
		    (rendered - began) * tick_ms, (finished - rendered) * tick_ms,
		    job.preview ? "half-resolution ISP" : "standard ISP", f->width, f->height, cw * 2, ch * 2, x * 2, y * 2,
		    isp->zoom, s->camera->fov);
	}
	if (CVPixelBufferUnlockBaseAddress(pb, 0) != kCVReturnSuccess) {
		CVPixelBufferRelease(pb);
		return false;
	}
	CVBufferSetAttachment(pb, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_601_4, kCVAttachmentMode_ShouldPropagate);
	CVBufferSetAttachment(pb, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
	CVBufferSetAttachment(pb, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2,
	    kCVAttachmentMode_ShouldPropagate);

	if (md_attachment != NULL) {
		CFMutableDictionaryRef m = metadata != NULL ? CFDictionaryCreateMutableCopy(NULL, 0, metadata) : NULL;

		if (m != NULL) {
			CVBufferSetAttachment(pb, md_attachment, m, kCVAttachmentMode_ShouldPropagate);
			CFRelease(m);
		} else {
			CVBufferRemoveAttachment(pb, md_attachment);
		}
	}

	void *pool = objc_autoreleasePoolPush();
	((pixel_buffer_handler)out->handler)(pb, pts);
	objc_autoreleasePoolPop(pool);
	if (!still) {
		if (out->rate_frames == 0) {
			out->rate_began = f->time;
		} else if (out->rate_frames == 30) {
			double elapsed = CMTimeGetSeconds(CMClockMakeHostTimeFromSystemUnits(f->time - out->rate_began));
			say("%s %s: %.1f fps delivered over %.2f s (surfaces_seen=%u reuses=%llu refused=%llu)",
			    s->camera->name, out->name, 30 / elapsed, elapsed, out->surface_count,
			    (unsigned long long)out->surface_reuses, (unsigned long long)out->refused);
			out->rate_began = f->time;
		}
		out->rate_frames = out->rate_frames >= 30 ? 1 : out->rate_frames + 1;
	}
	/*
	 * The moving picture's buffers are kept for HELD frames after they are given. The preview's pool
	 * would otherwise hand a buffer straight back -- the graph lets go of it as soon as it has passed
	 * it on -- while it is still on its way to the screen (the preview sink, Camera.app's image queue,
	 * the window server copying it), and the next frame drawn into it showed as bands of two frames,
	 * torn across. Kept, they make the pool take others. (One kept was not enough.)
	 */
	if (!still) {
		if (out->held[out->held_next] != NULL) {
			CVPixelBufferRelease(out->held[out->held_next]);
		}
		out->held[out->held_next] = pb;
		out->held_next = (out->held_next + 1) % HELD;
	} else {
		CVPixelBufferRelease(pb);
	}
	out->delivered++;
	if (!out->said_shape) {
		out->said_shape = true;
		say("%s: the first picture given (%ux%u %c%c%c%c)", out->name, width, height, pf >> 24, pf >> 16 & 255,
		    pf >> 8 & 255, pf & 255);
	}
	return true;
}

/*
 * The scene's light as the cameras' tuning measures it (Qualcomm's lux index, higher is darker): about
 * 46 a doubling of exposure times gain, 197 at a 33 ms exposure and 1x -- the black level's ranges in
 * the tuning of the wide camera pair lux indexes with gains, 195-200 with 1-1.1x and 380-385 with
 * 15.9-16x, at the longest exposure a frame at 30 a second allows.
 */
static float
lux_index(const struct isp *isp, const struct hakios_camera_frame *f)
{
	double exposure = f->exposure_lines * (double)f->line_ns / 1e9 * f->gain / f->gain_unity * isp->digital;

	return (float)(197 + 46 * log2(exposure > 1e-6 ? exposure / 0.0333 : 1e-6 / 0.0333));
}

/*
 * The light's colour temperature: where the white balance is on the line of the tuning's reference
 * lights; without them, guessed from how much more the blue is raised than the red, by what is typical of a phone's sensor --
 * blue's gain over red's about 0.8 in daylight (6500 K), 1.3 under a fluorescent tube (4000 K), 2 under
 * a filament lamp (2850 K) -- between those on the logarithm of the ratio, and no further.
 */
static float
colour_temperature(const struct isp *isp)
{
	static const float ratio[3] = { 0.8f, 1.3f, 2.0f }, kelvin[3] = { 6500, 4000, 2850 };
	float r = isp->wb[0] > 0 ? isp->wb[2] / isp->wb[0] : 1, cct = isp_cct(isp);

	if (cct > 0) {
		return cct;     /* (by the tuning's reference lights) */
	}

	if (r <= ratio[0]) {
		return kelvin[0];
	}
	for (int i = 1; i < 3; i++) {
		if (r <= ratio[i]) {
			float t = logf(r / ratio[i - 1]) / logf(ratio[i] / ratio[i - 1]);

			return kelvin[i - 1] + t * (kelvin[i] - kelvin[i - 1]);
		}
	}
	return kelvin[2];
}

/*
 * Focus, where the camera has a lens motor (the frames' focus is a position, not HAKIOS_CAMERA_NO_FOCUS:
 * the wide camera's): by contrast, as there is nothing else to go by -- the sensor's phase-detection
 * pixels are not read. A place is measured on the second frame that says the lens is there (the first was
 * exposed while it moved). A sweep walks the lens to the nearer end of its travel, measures towards the
 * other in steps of AF_COARSE until the picture is clearly past its sharpest, then half a step either side
 * of the sharpest, and puts the lens at the top of the parabola through the three. The lens is only ever
 * moved AF_STEP at a time: thrown across its travel it knocked, audibly, against its stop at 0. In focus,
 * it stays until the middle has been a good deal less sharp or quite differently lit for a while, and
 * then until the picture has kept still: no searching while the tablet is being moved.
 */
enum { AF_WATCH, AF_STEADY, AF_CLIMB, AF_SWEEP, AF_FINE_SEARCH, AF_SETTLE };
#define AF_NEAR         16              /* (off the stop at 0) */
#define AF_FAR          768             /* (its module file's actuator region goes to 700; near 1023 the PM8008i's LDO5 said over-current) */
#define AF_STEP         96
#define AF_COARSE       96
#define AF_FINE         48

struct af {
	int             state;
	uint32_t        at, target;     /* where the lens was told to go; where it is going a step at a time */
	unsigned        here;           /* frames in a row that say the lens is at `at' */
	int             way;            /* +1 nearer, -1 further */
	bool            turned;
	unsigned        worse;          /* steps in a row less sharp than the sharpest */
	uint32_t        start, best, limit;
	float           best_sharpness, least_sharpness;
	float           sharpness, level;       /* in focus: the middle's, to watch */
	float           last_sharpness, last_level;
	unsigned        unlike, steady, steps, unconfirmed;
	bool            now;            /* asked for: no waiting for the picture to keep still */
	bool            sweep;          /* ... and the whole travel measured */
	float           sum_sharpness, sum_level;
	unsigned        measured;
	uint32_t        fine_at[3];
	float           fine[3];
	unsigned        fine_next;
};

static bool
af_searching(const struct af *af)
{
	return af->state == AF_CLIMB || af->state == AF_SWEEP || af->state == AF_FINE_SEARCH || af->state == AF_SETTLE;
}

static void
af_go(int device, struct af *af, uint32_t target)
{
	struct hakios_camera_command c = { .command = HAKIOS_CAMERA_FOCUS };

	af->target = target < AF_NEAR ? AF_NEAR : target > af->limit ? af->limit : target;
	c.a = af->at < af->target ? (af->target - af->at > AF_STEP ? af->at + AF_STEP : af->target) :
	    (af->at - af->target > AF_STEP ? af->at - AF_STEP : af->target);
	if (c.a == af->at) {
		return;
	}
	if (write(device, &c, sizeof(c)) != sizeof(c)) {
		af->target = af->at;
		af->state = AF_WATCH;
		return;
	}
	af->at = c.a;
	af->here = 0;
	af->steps++;
	af->sum_sharpness = af->sum_level = 0;
	af->measured = 0;
}

static void
af_fine_start(int device, struct af *af)
{
	af->state = AF_FINE_SEARCH;
	af->fine_at[0] = af->best >= AF_NEAR + AF_FINE ? af->best - AF_FINE : AF_NEAR;
	af->fine_at[1] = af->best;
	af->fine_at[2] = af->best + AF_FINE <= af->limit ? af->best + AF_FINE : af->limit;
	af->fine[0] = af->fine[2] = -1;
	af->fine[1] = af->best_sharpness;
	af->fine_next = af->at >= af->best ? 2 : 0;
	af_go(device, af, af->fine_at[af->fine_next]);
}

static uint32_t
af_peak(const struct af *af)
{
	float a = af->fine[0], m = af->fine[1], c = af->fine[2];
	unsigned top = 1;

	if (a > m && a >= c) {
		top = 0;
	} else if (c > m && c > a) {
		top = 2;
	}
	if (top != 1 || a < 0 || c < 0) {
		return af->fine_at[top];
	}
	float curve = a - 2 * m + c;

	if (curve >= 0) {
		return af->fine_at[1];
	}
	float offset = 0.5f * (a - c) / curve;

	offset = offset < -1 ? -1 : offset > 1 ? 1 : offset;
	float width = offset < 0 ? (float)(af->fine_at[1] - af->fine_at[0]) : (float)(af->fine_at[2] - af->fine_at[1]);

	return (uint32_t)((float)af->fine_at[1] + offset * width + 0.5f);
}

static void
af_frame(int device, struct af *af, const struct hakios_camera_frame *f, const uint8_t *raw, const float window[4], bool locked, bool nabu_rear)
{
	float level, sharpness;
	unsigned needed = f->gain >= 16 * f->gain_unity ? 2 : 1;      /* (in the dark, two frames to a measurement) */

	if (f->focus == HAKIOS_CAMERA_NO_FOCUS) {
		return;
	}
	if (nabu_rear && locked) {
		*af = (struct af){ .limit = NABU_VCM_MAX, .at = f->focus, .target = f->focus };
		return;
	}
	if (af->at == 0 && af->target == 0) {
		af->at = af->target = f->focus;         /* (where the kernel put it) */
	}
	if (f->focus != af->at) {
		af->here = 0;
		if (nabu_rear && af->steps && ++af->unconfirmed >= 8) {
			*af = (struct af){ .limit = NABU_VCM_MAX, .at = f->focus, .target = f->focus,
			    .state = AF_STEADY, .now = true, .sweep = true };
		}
		return;
	}
	af->unconfirmed = 0;
	af->here++;
	if (af->at != af->target) {
		af_go(device, af, af->target);          /* (the next step of a longer way) */
		return;
	}
	if (af->here < 2 && af_searching(af)) {
		return;
	}
	sharpness = isp_sharpness(f, raw, window[0], window[1], window[2], window[3], &level);
	af->sum_sharpness += sharpness;
	af->sum_level += level;
	if (++af->measured < needed) {
		return;
	}
	sharpness = af->sum_sharpness / af->measured;
	level = af->sum_level / af->measured;
	af->sum_sharpness = af->sum_level = 0;
	af->measured = 0;
	switch (af->state) {
	case AF_WATCH:
		if (locked || (nabu_rear && sharpness == 0) ||
		    (af->sharpness > 0 && sharpness > af->sharpness * 0.5f && level > af->level * 0.6f && level < af->level * 1.6f)) {
			af->unlike = 0;
			return;
		}
		if (af->sharpness > 0 && ++af->unlike < 30) {
			return;
		}
		af->state = AF_STEADY;
		af->steady = 0;
		af->sweep = nabu_rear;
		af->last_sharpness = sharpness;
		af->last_level = level;
		return;
	case AF_STEADY:
		if (fabsf(sharpness - af->last_sharpness) < 0.15f * af->last_sharpness && fabsf(level - af->last_level) < 0.1f * af->last_level) {
			af->steady++;
		} else {
			af->steady = 0;
		}
		af->last_sharpness = sharpness;
		af->last_level = level;
		if (af->steady < 10 && !af->now) {
			return;
		}
		af->now = false;
		if (af->sweep) {
			af->sweep = false;
			af->state = AF_SWEEP;
			af->best_sharpness = -1;
			af->least_sharpness = -1;
			af->best = af->at;
			af->worse = 0;
			af->steps = 0;
			af->way = af->at < (AF_NEAR + af->limit) / 2 ? 1 : -1;
			af_go(device, af, af->way > 0 ? AF_NEAR : af->limit);
			return;
		}
		af->state = AF_CLIMB;
		af->best = af->start = af->at;
		af->best_sharpness = sharpness;
		af->way = af->at + AF_STEP > af->limit ? -1 : 1;
		af->turned = false;
		af->worse = 0;
		af->steps = 0;
		af_go(device, af, (uint32_t)((int)af->at + af->way * AF_STEP));
		return;
	case AF_CLIMB: {
		int next = (int)af->at + af->way * AF_STEP;
		bool end = next < AF_NEAR || next > (int)af->limit;

		if (sharpness > af->best_sharpness * 1.02f) {
			af->best = af->at;
			af->best_sharpness = sharpness;
			af->worse = 0;
		} else {
			af->worse++;
		}
		if (af->worse < 2 && !end) {
			af_go(device, af, (uint32_t)next);
			return;
		}
		next = (int)af->best - af->way * AF_STEP;
		if (!af->turned && af->best == af->start && next >= AF_NEAR && next <= (int)af->limit) {
			af->turned = true;
			af->way = -af->way;
			af->worse = 0;
			af_go(device, af, (uint32_t)next);
			return;
		}
		af_fine_start(device, af);
		return;
	}
	case AF_SWEEP: {
		say("focus: sweep: %u %.4f", af->at, sharpness);
		if (sharpness > af->best_sharpness) {
			af->best = af->at;
			af->best_sharpness = sharpness;
			af->worse = 0;
		} else if (sharpness < af->best_sharpness * 0.85f) {
			af->worse++;
		}
		if (af->least_sharpness < 0 || sharpness < af->least_sharpness) {
			af->least_sharpness = sharpness;
		}
		bool past = af->worse >= 2 && af->best_sharpness > af->least_sharpness * 1.25f;
		int next = (int)af->at + af->way * AF_COARSE;

		next = next < AF_NEAR ? AF_NEAR : next > (int)af->limit ? (int)af->limit : next;
		if (!past && (uint32_t)next != af->at) {
			af_go(device, af, (uint32_t)next);
			return;
		}
		af_fine_start(device, af);
		return;
	}
	case AF_FINE_SEARCH:
		if (af->fine_next < 3 && af->at == af->fine_at[af->fine_next]) {
			af->fine[af->fine_next] = sharpness;
			af->fine_next = af->fine[0] < 0 ? 0 : af->fine[2] < 0 ? 2 : 3;
		}
		if (sharpness > af->best_sharpness) {
			af->best = af->at;
			af->best_sharpness = sharpness;
		}
		if (af->fine_next < 3) {
			af_go(device, af, af->fine_at[af->fine_next]);
			return;
		}
		af->state = AF_SETTLE;
		af_go(device, af, af_peak(af));
		return;
	case AF_SETTLE:
		af->state = AF_WATCH;
		af->sharpness = sharpness;
		af->level = level;
		af->unlike = 0;
		say("focus: the lens at %u after %u moves (sharpness %.3f)", af->at, af->steps, sharpness);
		return;
	}
}

/* the sensor's colour tuning, when the image has one (fw/camera-<chip>.isp, components/camera/tools/camtuning.py: the chip in lower case) */
static void
load_tuning(struct isp *isp, const struct hakios_camera_frame *f)
{
	char chip[sizeof(f->chip) + 1] = "", path[96];

	for (size_t i = 0; i < sizeof(f->chip) && f->chip[i] != '\0'; i++) {
		chip[i] = (char)tolower((unsigned char)f->chip[i]);
	}
	snprintf(path, sizeof(path), "/hakios/fw/camera-%s.isp", chip);
	if (isp_load_tuning(isp, path)) {
		say("the %s's colour tuning from %s: %u colour matrices' lights, %u lens shadings'", f->chip, path,
		    isp->tuning->ccm.lights, isp->tuning->lsc.lights);
	} else {
		say("no colour tuning for the %s (%s): no colour matrix, no lens shading", chip, path);
		isp_set_ccm(isp, (const float[9]){ 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		isp->lsc.on = false;
	}
}

static void *
worker(void *context)
{
	CMBaseObjectRef o = context;
	struct stream *s = stream_of(o);
	struct hakios_camera_frame head;
	struct isp isp;
	struct isp_stats st;
	struct finish_scratch scratch = { 0 };
	uint8_t *buffer = NULL, *full_buffer = NULL;
	size_t bytes = 0, full_bytes = 0;
	uint32_t tuned_for = ~0u;
	uint64_t last_timestamp = 0;
	CMTime last_rec_pts = kCMTimeInvalid;
	bool switched = false, af_started = false;
	bool still_requested = false, still_fallback = false, full_available = s->nabu_rear;
	bool flash_active = false, flash_fired_said = false;
	unsigned ae_quiet = 0, af_frames = 0, shutter_wait = 0, flash_skip = 0, preflash_frames = 0;
	float lux = -1, cct = -1, flash_restore_level = 0;
	uint64_t flash_said_for = ~0ull;
	struct af af = { .limit = s->nabu_rear ? NABU_VCM_MAX : AF_FAR };
	int device = open(HAKIOS_CAMERA_DEVICE, O_RDWR), failures = 0;

	pthread_setname_np("hakios-camera");
	if (device < 0) {
		s->running = false;
		say("no %s (%s): no frames", HAKIOS_CAMERA_DEVICE, strerror(errno));
		return NULL;
	}
	isp_init(&isp);
	while (s->running && failures < 5) {
		ssize_t n;

		if (buffer == NULL) {
			n = read(device, &head, sizeof(head));
			if (n != (ssize_t)sizeof(head)) {
				failures += n < 0 && errno == EAGAIN ? 0 : 1;
				if (n < 0 && errno == EIO) {
					say("the kernel's camera has had a fault: no frames");
					break;
				}
				continue;
			}
			if (head.sensor != sensor_of(s->camera, &head)) {
				/* another camera's frames (the kernel's last sensor): changed, and the next ones are this one's */
				if (!switched) {
					struct hakios_camera_command c = { .command = HAKIOS_CAMERA_SENSOR, .a = sensor_of(s->camera, &head), .b = ~0u };

					switched = true;
					say("the kernel's frames are camera %u's: to %u, the %s", head.sensor, c.a, s->camera->name);
					(void)write(device, &c, sizeof(c));
				}
				continue;
			}
			bytes = sizeof(head) + (size_t)head.stride * head.height;
			if (s->nabu_rear) {
				full_bytes = sizeof(head) + (size_t)((NABU_STILL_WIDTH * 10 / 8 + 15) & ~15u) * NABU_STILL_HEIGHT;
			}
			buffer = malloc(bytes);
			if (buffer == NULL) {
				say("no memory for the %s RAW frame", s->camera->name);
				break;
			}
			say("%s: RAW10 %ux%u stride=%u buffers=1 bytes=%zu", s->camera->name, head.width, head.height, head.stride, bytes);
			continue;
		}
		uint8_t *read_buf = still_requested && full_buffer != NULL ? full_buffer : buffer;
		size_t read_bytes = still_requested && full_buffer != NULL ? full_bytes : bytes;
		n = read(device, read_buf, read_bytes);
		if (n < (ssize_t)sizeof(head)) {
			if (n < 0 && errno == EIO) {
				say("the kernel's camera has had a fault: no more frames");
				break;
			}
			failures += n < 0 && errno == EAGAIN ? 0 : 1;
			continue;
		}

		const struct hakios_camera_frame *f = (const void *)read_buf;
		if (f->header_bytes != sizeof(head) || (uint64_t)f->stride * f->height != (size_t)n - sizeof(head) ||
		    f->sensor != sensor_of(s->camera, f)) {
			failures++;
			continue;
		}
		failures = 0;
		if (f->time <= last_timestamp) {
			continue;
		}
		last_timestamp = f->time;
		CMTime pts = CMClockMakeHostTimeFromSystemUnits(f->time);
		const uint8_t *raw = read_buf + f->header_bytes;
		const bool full = s->nabu_rear && f->width == NABU_STILL_WIDTH && f->height == NABU_STILL_HEIGHT;
		struct hakios_camera_command c;

		if (f->sensor != tuned_for) {
			tuned_for = f->sensor;
			load_tuning(&isp, f);
		}
		isp_measure(&isp, f, raw, &st);
		isp_awb(&isp, &st);
		/*
		 * Slowly, a second or so: the colour temperature is guessed from the white balance, the tuning it
		 * picks changes what the white balance sees, and the colour matrix makes every swing of it plain.
		 */
		lux = lux < 0 ? lux_index(&isp, f) : lux * 0.9f + lux_index(&isp, f) * 0.1f;
		cct = cct < 0 ? colour_temperature(&isp) : cct * 0.97f + colour_temperature(&isp) * 0.03f;
		isp_tune(&isp, lux, cct);
		isp.zoom = s->zoom;
		isp.turned = f->upside_down;
		if (!full) {
			if (af_searching(&af)) {
				ae_quiet = 0;
			} else if (isp_ae(&isp, f, &st, &c)) {
				ae_quiet = 0;
				(void)write(device, &c, sizeof(c));
			} else if (isp.asked && (f->exposure_lines != isp.asked_lines || f->gain != isp.asked_gain)) {
				ae_quiet = 0;
			} else {
				ae_quiet++;
			}
			float window[4];

			pthread_mutex_lock(&s->lock);
			bool locked = s->af_locked;
			bool asked = s->af_now;
			if (f->focus != HAKIOS_CAMERA_NO_FOCUS) {
				s->af_now = false;
			}
			memcpy(window, s->af_window, sizeof(window));
			pthread_mutex_unlock(&s->lock);
			af_frames++;
			if (f->focus != HAKIOS_CAMERA_NO_FOCUS && !locked &&
			    (asked || (s->nabu_rear && !af_started && (ae_quiet >= 4 || af_frames >= 60)))) {
				af = (struct af){ .limit = af.limit, .at = f->focus, .target = f->focus,
				    .state = AF_STEADY, .now = true, .sweep = true };
				af_started = true;
			}
			af_frame(device, &af, f, raw, window, locked, s->nabu_rear);
		}
		s->frames++;

		bool focusing = s->nabu_rear && !full && f->focus != HAKIOS_CAMERA_NO_FOCUS && af.state != AF_WATCH;
		bool flash_fired = flash_active && flash_skip == 0 && (full || !still_requested);
		void *pool = objc_autoreleasePoolPush();
		CFDictionaryRef metadata = frame_metadata(&isp, f, &st, s->port, focusing, flash_fired);

		/*
		 * Only once the graph has started the stream. Its PixelBufferHandler blocks hand the buffer
		 * to multiStreamCameraSourceNode_sendBufferToBufferServicingThread, which reaches into the
		 * source node's innards: called before the graph is started (or after it has been torn down)
		 * it walks a pointer that is not there yet and mediaserverd dies of SIGSEGV. The frames
		 * before that are read and thrown away, which is also what settles the exposure.
		 */
		if (metadata != NULL) {
			pthread_mutex_lock(&s->metadata_lock);
			if (s->metadata != NULL) {
				CFRelease(s->metadata);
			}
			s->metadata = CFRetain(metadata);
			pthread_mutex_unlock(&s->metadata_lock);
		}
		pthread_mutex_lock(&s->lock);
		if (!s->graph_running || s->stills_wanted == 0) {
			if (flash_active) {
				(void)torch_write_raw(s, (uint32_t)(flash_restore_level * 1000 + 0.5f));
				flash_active = false;
				flash_skip = 0;
				isp.ae_fast = false;
			}
			shutter_wait = 0;
			still_requested = still_fallback = false;
		}
		bool recording = __atomic_load_n(&s->recording, __ATOMIC_RELAXED);
		bool video_mode = recording;
#if defined(HAKIOS_CAMERA_IPAD9)
		video_mode |= __atomic_load_n(&s->format_index, __ATOMIC_RELAXED) == IPAD_VIDEO_FORMAT;
#endif
		bool skip_moving = false;
		if (recording) {
			if (CMTIME_IS_VALID(last_rec_pts) && CMTimeGetSeconds(CMTimeSubtract(pts, last_rec_pts)) < 0.060) {
				skip_moving = true;
			}
		} else {
			last_rec_pts = kCMTimeInvalid;
		}
		bool delivered_moving = false;
		for (int i = 0; s->graph_running && i < OUTPUTS; i++) {
			struct output *out = &s->out[i];
			bool still = strcmp(out->name, "StillImage") == 0;

			if (out->handler == NULL || out->config == NULL || !(out->enabled || i == 0)) {
				continue;
			}
			if (!still) {
				if (!full && !skip_moving && deliver(s, out, &isp, f, raw, metadata, pts, video_mode, &scratch)) {
					delivered_moving = true;
				}
				continue;
			}
			if (s->stills_wanted == 0) {
				continue;
			}
			if (flash_active && flash_skip > 0) {
				preflash_frames++;
				if (preflash_frames % 8 == 0) {
					say("%s: pre-flash frame %u: exposure %.1f ms, gain %.2fx, digital %.2fx, green %.0f, AE quiet %u%s",
					    s->camera->name, preflash_frames, f->exposure_lines * (double)f->line_ns / 1e6,
					    (double)f->gain / f->gain_unity, isp.digital, st.mean[1], ae_quiet,
					    af_searching(&af) ? ", focusing" : "");
				}
				if (preflash_frames < 30 && (preflash_frames < 4 || ae_quiet < 2 || af_searching(&af))) {
					continue;
				}
				flash_skip = 0;
				say("%s: pre-flash done after %u frames (AE %s, focus %s, lux %.0f, exposure %.1f ms, gain %.2fx): the still "
				    "with the flash", s->camera->name, preflash_frames, ae_quiet >= 2 ? "settled" : "NOT settled",
				    af_searching(&af) ? "still searching" : "done", lux, f->exposure_lines * (double)f->line_ns / 1e6,
				    (double)f->gain / f->gain_unity);
				stream_notify(s, note_preflash_complete, "PreFlashComplete");
			}
			if (!flash_active && !still_requested && !still_fallback) {
				int fmode = s->still_flash_mode;
				bool want_flash = !s->camera->front && (fmode == 1 || (fmode == 2 && lux >= 290.0f));

				if (want_flash) {
					flash_restore_level = s->torch_level;
					if (torch_write_raw(s, 1000u)) {
						flash_active = true;
						flash_skip = 1;
						preflash_frames = 0;
						flash_fired_said = false;
						ae_quiet = 0;
						isp.ae_fast = true;
						if (s->still_preflash_af && !s->af_locked) {
							s->af_now = true;
						}
						say("%s: photo flash on: pre-flash at 1000 of 1000 (mode %d, lux %.0f, focus during pre-flash %d)",
						    s->camera->name, fmode, lux, s->still_preflash_af);
						continue;
					}
				}
				if (flash_said_for != s->stills_given) {
					flash_said_for = s->stills_given;
					say("%s: photo without the flash (mode %d, lux %.0f%s)", s->camera->name, fmode, lux,
					    s->camera->front ? ", front camera" : want_flash ? ", no /dev/hakios-torch" :
					    fmode == 2 ? ", bright enough" : "");
				}
			}
			if (still_requested) {
				still_requested = false;
				still_fallback = true;
				if (!full) {
					say("full-resolution still unavailable, using binned RAW");
				}
			} else if (!full && full_available && !still_fallback && !video_mode) {
				if (f->focus != HAKIOS_CAMERA_NO_FOCUS && af.state != AF_WATCH && ++shutter_wait < 90) {
					continue;
				}
				if (full_buffer == NULL && full_bytes > 0) {
					full_buffer = malloc(full_bytes);
				}
				if (full_buffer != NULL) {
					c = (struct hakios_camera_command){ .command = HAKIOS_CAMERA_SENSOR, .a = f->sensor, .b = 1 };
					if (write(device, &c, sizeof(c)) == sizeof(c)) {
						still_requested = true;
						if (flash_active && !flash_fired_said) {
							flash_fired_said = true;
							stream_notify(s, note_flash_fired, "FlashFired");
						}
						continue;
					}
					if (errno == EAGAIN || errno == EBUSY) {
						continue;
					}
					int err = errno;
					full_available = false;
					say("full-resolution still unavailable (%s), using binned RAW", strerror(err));
				} else {
					full_available = false;
					say("full-resolution still unavailable (no memory), using binned RAW");
				}
			}
			if (flash_active && !flash_fired_said) {
				flash_fired_said = true;
				stream_notify(s, note_flash_fired, "FlashFired");
			}
			if (deliver(s, out, &isp, f, raw, metadata, pts, false, &scratch)) {
				shutter_wait = 0;
				still_fallback = false;
				s->stills_wanted--;
				say("the photograph is given (%llu so far%s)", (unsigned long long)++s->stills_given,
				    flash_active ? ", flash fired" : "");
				if (flash_active) {
					(void)torch_write_raw(s, (uint32_t)(flash_restore_level * 1000 + 0.5f));
					flash_active = false;
					flash_skip = 0;
					isp.ae_fast = false;
					say("%s: photo flash off (back to %u of 1000)", s->camera->name,
					    (uint32_t)(flash_restore_level * 1000 + 0.5f));
				}
			}
		}
		if (recording && delivered_moving) {
			last_rec_pts = pts;
		}
		pthread_mutex_unlock(&s->lock);
		if (!still_requested && full_buffer != NULL) {
			free(full_buffer);
			full_buffer = NULL;
		}
		if (metadata != NULL) {
			CFRelease(metadata);
		}
		objc_autoreleasePoolPop(pool);
		if (s->frames == 1 || s->frames % 300 == 0) {
			say("frame %llu: exposure %.1f ms, gain %.1fx, digital %.2fx, green %.0f above black; white balance R %.2f "
			    "B %.2f, lux index %.0f, about %.0f K; sensor means R %.0f G %.0f B %.0f",
			    f->sequence, f->exposure_lines * (double)f->line_ns / 1e6, (double)f->gain / f->gain_unity,
			    isp.digital, st.mean[1], isp.wb[0], isp.wb[2], lux, cct, st.mean[0], st.mean[1], st.mean[2]);
		}
	}
	if (flash_active) {
		pthread_mutex_lock(&s->lock);
		(void)torch_write_raw(s, (uint32_t)(flash_restore_level * 1000 + 0.5f));
		pthread_mutex_unlock(&s->lock);
	}
	free(full_buffer);
	free(buffer);
	free(scratch.copy);
	isp_release_tuning(&isp);
	close(device);
	s->running = false;
	say("the frames stopped (%llu)", s->frames);
	return NULL;
}

/*
 * Reading frames from the kernel and giving them to the graph are two things: the first begins when
 * the capture graph reserves the stream (`graph` false, from the device's RequestStreams: the sensor
 * takes a moment to settle and the exposure longer), the second only when the graph starts the
 * stream itself (`graph` true, the FigCaptureStream start method).
 */
static CMBaseObjectRef all_streams[2];  /* the device's, back and front */
static OSStatus stream_stop(CMBaseObjectRef o);

static OSStatus
stream_begin(CMBaseObjectRef o, bool graph)
{
	struct stream *s = stream_of(o);

	if (graph) {
		pthread_mutex_lock(&s->lock);
		s->graph_running = true;
		pthread_mutex_unlock(&s->lock);
		say("stream: the graph starts the %s (format %d)", s->camera->name,
		    __atomic_load_n(&s->format_index, __ATOMIC_RELAXED));
	}
	if (s->running) {
		return 0;
	}
	if (s->worker_started) {
		pthread_join(s->worker, NULL);
		s->worker_started = false;
	}
	/* one camera at a time: the kernel gives one sensor's frames (the other stream's worker stopped first) */
	for (int i = 0; i < 2; i++) {
		if (all_streams[i] != NULL && all_streams[i] != o && stream_of(all_streams[i])->running) {
			struct stream *active = stream_of(all_streams[i]);
#ifdef HAKIOS_CAMERA_IPAD9
			pthread_mutex_lock(&active->lock);
			bool graph_active = active->graph_running;
			pthread_mutex_unlock(&active->lock);
			if (!graph && graph_active) {
				return 0;
			}
#endif
			say("stream: the %s's frames stop for the %s's", active->camera->name, s->camera->name);
			(void)stream_stop(all_streams[i]);
		}
	}
	s->running = true;
	s->frames = 0;
	say("stream: frames begin for the %s (format %d)", s->camera->name,
	    __atomic_load_n(&s->format_index, __ATOMIC_RELAXED));
	if (pthread_create(&s->worker, NULL, worker, o) != 0) {
		s->running = false;
		return ERR_UNSUPPORTED;
	}
	s->worker_started = true;
	return 0;
}

static OSStatus
stream_start(CMBaseObjectRef o)
{
	return stream_begin(o, true);
}

static OSStatus
stream_stop(CMBaseObjectRef o)
{
	struct stream *s = stream_of(o);

	say("stream: stop the %s (%llu frames, %llu pictures given)", s->camera->name, (unsigned long long)s->frames,
	    (unsigned long long)s->out[0].delivered);
	pthread_mutex_lock(&s->lock);
	s->graph_running = false;
	__atomic_store_n(&s->recording, false, __ATOMIC_RELAXED);
	s->stills_wanted = 0;
	if (s->nabu_rear) {
		s->af_locked = s->af_now = false;
		af_window(s, NULL);
	}
	for (int i = 0; i < OUTPUTS; i++) {
		release_pool(&s->out[i]);
	}
	pthread_mutex_unlock(&s->lock);
	hakios_camera_transfer_reset();
	s->running = false;
	if (s->worker_started) {
		pthread_join(s->worker, NULL);
		s->worker_started = false;
	}
	pthread_mutex_lock(&s->metadata_lock);
	if (s->metadata != NULL) {
		CFRelease(s->metadata);
		s->metadata = NULL;
	}
	pthread_mutex_unlock(&s->metadata_lock);
	return 0;
}

static void
add_absent(const void *key, const void *value, void *context)
{
	if (!CFDictionaryContainsKey(context, key)) {
		CFDictionarySetValue(context, key, value);
	}
}

/*
 * The frame's metadata into the sample buffer the graph made of our pixel buffer: the pixel buffer's
 * own dictionary (deliver()), the same object, else the last frame's; whatever the graph has put in a
 * dictionary of the sample buffer's already stays as it is.
 */
static OSStatus
stream_add_attachments(CMBaseObjectRef o, CMSampleBufferRef sbuf, CFDictionaryRef options)
{
	struct stream *s = stream_of(o);
	static bool said;
	CVImageBufferRef image = sbuf != NULL ? CMSampleBufferGetImageBuffer(sbuf) : NULL;
	CFTypeRef ours, theirs;
	CFMutableDictionaryRef m;

	if (!said) {
		said = true;
		say("stream: AddAttachmentsToSampleBuffer (options %s): the frames' metadata %s", options ? "given" : "none",
		    md_attachment != NULL ? "attached" : "NOT THERE");
	}
	if (md_attachment == NULL || sbuf == NULL) {
		return 0;
	}
	ours = image != NULL ? CVBufferCopyAttachment(image, md_attachment, NULL) : NULL;
	if (ours == NULL || CFGetTypeID(ours) != CFDictionaryGetTypeID()) {
		if (ours != NULL) {
			CFRelease(ours);
		}
		pthread_mutex_lock(&s->metadata_lock);
		ours = s->metadata != NULL ? CFDictionaryCreateMutableCopy(NULL, 0, s->metadata) : NULL;
		pthread_mutex_unlock(&s->metadata_lock);
	}
	if (ours == NULL) {
		return 0;
	}
	theirs = CMGetAttachment(sbuf, md_attachment, NULL);
	if (theirs == ours) {
		CFRelease(ours);
		return 0;
	}
	if (theirs != NULL && CFGetTypeID(theirs) == CFDictionaryGetTypeID()) {
		m = CFDictionaryCreateMutableCopy(NULL, 0, theirs);
		if (m != NULL) {
			CFDictionaryApplyFunction(ours, add_absent, m);
			CMSetAttachment(sbuf, md_attachment, m, kCMAttachmentMode_ShouldPropagate);
			CFRelease(m);
		}
	} else {
		CMSetAttachment(sbuf, md_attachment, ours, kCMAttachmentMode_ShouldPropagate);
	}
	CFRelease(ours);
	return 0;
}

static OSStatus
stream_invalidate(CMBaseObjectRef o)
{
	(void)stream_stop(o);
	return 0;
}

static void
stream_finalize(CMBaseObjectRef o)
{
	struct stream *s = stream_of(o);

	(void)stream_stop(o);
	for (int i = 0; i < OUTPUTS; i++) {
		if (s->out[i].config) {
			CFRelease(s->out[i].config);
		}
		if (s->out[i].handler) {
			CFRelease(s->out[i].handler);
		}
	}
	if (s->formats) {
		CFRelease(s->formats);
	}
	if (s->supported) {
		CFRelease(s->supported);
	}
	if (s->colour_info) {
		CFRelease(s->colour_info);
	}
	if (s->metadata) {
		CFRelease(s->metadata);
	}
	if (s->torch >= 0) {
		if (s->torch_level > 0) {
			uint32_t off = 0;
			(void)write(s->torch, &off, sizeof(off));
			s->torch_level = 0;
		}
		close(s->torch);
	}
}

static CFStringRef
stream_description(CMBaseObjectRef o)
{
	(void)o;
	return CFRetain(CFSTR("<HakiosCaptureStream: the wide camera>"));
}

static const struct base_class stream_base = {
	1, sizeof(struct stream), NULL, stream_invalidate, stream_finalize, stream_description, stream_copy_property, stream_set_property,
	NULL, NULL, NULL
};
static const struct stream_class stream_derived = { 2, stream_start, stream_stop, stream_add_attachments };
static const struct vtable stream_vtable = { NULL, &stream_base, &stream_derived };

static CMBaseObjectRef
stream_create(CFAllocatorRef allocator, const struct camera *camera, CFStringRef port, bool nabu_rear)
{
	CMBaseObjectRef o = NULL;
	struct stream *s;

	if (derived_create(allocator, &stream_vtable, stream_class_id(), &o) != 0 || o == NULL) {
		say("the stream cannot be made");
		return NULL;
	}
	s = stream_of(o);
	memset(s, 0, sizeof(*s));
	s->object = o;
	pthread_mutex_init(&s->lock, NULL);
	pthread_mutex_init(&s->metadata_lock, NULL);
	s->torch = -1;
	s->min_fps = 2;
	s->zoom = 1;
	s->af_window[0] = s->af_window[1] = 0.3f;
	s->af_window[2] = s->af_window[3] = 0.7f;
	s->max_fps = 30;
	s->camera = camera;
	s->nabu_rear = nabu_rear;
	s->port = port;
	for (int i = 0; i < OUTPUTS; i++) {
		s->out[i].name = output_names[i];
	}

	CFDictionaryRef f[FORMATS];
	int n = 0;

	for (; n < FORMATS && camera->formats[n].width != 0; n++) {
#if defined(HAKIOS_CAMERA_IPAD9)
		bool ipad_video = nabu_rear && n == IPAD_VIDEO_FORMAT;
#else
		bool ipad_video = false;
#endif
		f[n] = format(&camera->formats[n], false, camera->fov, nabu_rear && n == 0, ipad_video, camera->front);
	}
	s->formats = CFArrayCreate(NULL, (const void **)f, n, &kCFTypeArrayCallBacks);
	s->supported = supported(stream_props, sizeof(stream_props) / sizeof(stream_props[0]));
	for (int i = 0; i < n; i++) {
		CFRelease(f[i]);
	}
	return o;
}

/* ---- the device ------------------------------------------------------------------------------------- */

struct device {
	CFArrayRef      streams;
	CFDictionaryRef supported;
};

static OSStatus
device_copy_property(CMBaseObjectRef o, CFStringRef key, CFAllocatorRef allocator, void *out)
{
	struct device *d = derived_storage(o);
	CFTypeRef value = NULL;

	(void)allocator;
	if (key_is(key, "StreamArray")) {
		value = CFRetain(d->streams);
	} else if (key_is(key, "Clock")) {
		value = CFRetain(CMClockGetHostTimeClock());
	} else if (key_is(key, "SupportedPropertiesDictionary")) {
		value = CFRetain(d->supported);
	} else if (key_is(key, "SupportedSynchronizedStreamsGroups")) {
		value = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	} else if (key_is(key, "SupportedISPProcessionSessionTypes")) {
		/*
		 * (Apple's spelling.) iOS 26/27's -[BWFigCaptureDevice supportsISPProcessingSessionType:error:] asks,
		 * and an error but "not supported" fails the camera pipeline's configuration: there are none.
		 */
		value = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	} else {
		say_once("device: no answer for", key, NULL);
		return ERR_NOT_AVAILABLE;
	}
	*(CFTypeRef *)out = value;
	return 0;
}

static OSStatus
device_set_property(CMBaseObjectRef o, CFStringRef key, CFTypeRef value)
{
	(void)o;
	say_once("device: set (not used)", key, value);
	return 0;
}

static unsigned requests, relinquishes;

static OSStatus
device_request_streams(CMBaseObjectRef o, CFArrayRef streams, CFDictionaryRef options)
{
	(void)o;
	if (requests++ < 3) {
		say("device: streams asked for (%ld)%s", streams ? (long)CFArrayGetCount(streams) : 0L, options ? ", with options" : "");
		if (options != NULL) {
			say_once("device: the request's options", CFSTR("RequestStreams"), options);
		}
	}
#if defined(HAKIOS_CAMERA_IPAD9)
	/* J181 reserves inactive streams too. It shares one physical capture path, so
	 * select the sensor only when the graph starts its stream. */
#else
	/*
	 * Older capture profiles reserve a stream before starting it. Warm up the sensor
	 * during this interval, with delivery still gated by stream_start().
	 */
	if (streams != NULL) {
		for (CFIndex i = 0; i < CFArrayGetCount(streams); i++) {
			CMBaseObjectRef st = (CMBaseObjectRef)CFArrayGetValueAtIndex(streams, i);

			if (st != NULL) {
				(void)stream_begin(st, false);
			}
		}
	}
#endif
	return 0;
}

static OSStatus
device_relinquish_streams(CMBaseObjectRef o, CFArrayRef streams, CFDictionaryRef options)
{
	(void)o;
	(void)options;
	if (relinquishes++ < 3) {
		say("device: streams given back (%ld)", streams ? (long)CFArrayGetCount(streams) : 0L);
	} else if (relinquishes % 1000 == 0) {
		say("device: streams given back %u times", relinquishes);
	}
	return 0;
}

static OSStatus
device_invalidate(CMBaseObjectRef o)
{
	(void)o;
	return 0;
}

static void
device_finalize(CMBaseObjectRef o)
{
	struct device *d = derived_storage(o);

	if (d->streams) {
		CFRelease(d->streams);
	}
	if (d->supported) {
		CFRelease(d->supported);
	}
}

static CFStringRef
device_description(CMBaseObjectRef o)
{
	(void)o;
	return CFRetain(CFSTR("<HakiosCaptureDevice: the back camera>"));
}

static const struct base_class device_base = {
	1, sizeof(struct device), NULL, device_invalidate, device_finalize, device_description, device_copy_property, device_set_property,
	NULL, NULL, NULL
};
static const struct device_class device_derived = { 3, NULL, device_request_streams, device_relinquish_streams, NULL };
static const struct vtable device_vtable = { NULL, &device_base, &device_derived };

/* The vendor's device create function (as H10ISPCaptureDeviceCreate is called). */
OSStatus hakios_camera_device_create(CFAllocatorRef allocator, CFDictionaryRef options, CMBaseObjectRef *out);

OSStatus
hakios_camera_device_create(CFAllocatorRef allocator, CFDictionaryRef options, CMBaseObjectRef *out)
{
	static bool found, usable, nabu;
	static uint32_t ports = HAKIOS_CAMERA_PORT_BACK | HAKIOS_CAMERA_PORT_FRONT;
	CMBaseObjectRef device = NULL, stream[2], active[2];
	CFIndex count = 0;
	struct device *d;

	(void)options;
	if (!found) {
		found = true;
		usable = find_functions();
		if (usable) {
			int fd = open(HAKIOS_CAMERA_DEVICE, O_RDONLY);
			uint32_t available;

			if (fd >= 0) {
				if (ioctl(fd, HAKIOS_CAMERA_GET_PORTS, &available) == 0) {
					ports = available;
					nabu = true;
				}
				close(fd);
			}
		}
	}
	if (!usable || out == NULL) {
		return ERR_UNSUPPORTED;
	}
	CFStringRef names[] = { port_back, port_front };
	const uint32_t bits[] = { HAKIOS_CAMERA_PORT_BACK, HAKIOS_CAMERA_PORT_FRONT };
	for (int i = 0; i < 2; i++) {
		stream[i] = NULL;
		if ((ports & bits[i]) == 0) {
			continue;
		}
		stream[i] = stream_create(allocator, &cameras[i], names[i], nabu && i == 0);
		if (stream[i] == NULL) {
			goto failed;
		}
		active[count++] = stream[i];
	}
	if (count == 0 || derived_create(allocator, &device_vtable, device_class_id(), &device) != 0 || device == NULL) {
		say("the device cannot be made");
		goto failed;
	}
	d = derived_storage(device);
	memset(d, 0, sizeof(*d));
	d->streams = CFArrayCreate(NULL, (const void **)active, count, &kCFTypeArrayCallBacks);
	d->supported = supported(device_props, sizeof(device_props) / sizeof(device_props[0]));
	for (int i = 0; i < 2; i++) {
		all_streams[i] = stream[i];
	}
	*out = device;
	say("the device made: %ld stream(s), ports %#x", (long)count, ports);
	for (CFIndex i = 0; i < count; i++) {
		CFRelease(active[i]);
	}
	return 0;

failed:
	for (CFIndex i = 0; i < count; i++) {
		CFRelease(active[i]);
	}
	return ERR_UNSUPPORTED;
}
