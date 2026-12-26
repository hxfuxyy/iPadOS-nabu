#include "HakiosVenusDecoder.h"

#include <VideoToolbox/VideoToolbox.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "../../drivers/board/venus_device.h"
#include "venus_enc_util.h"

#define VENUS_MAX_FRAME_BYTES (64u * 1024u * 1024u)
#define VENUS_MAX_PENDING_FRAMES 64u

static const uint8_t start_code[] = { 0, 0, 0, 1 };

__attribute__((format(printf, 1, 2)))
static void
venus_vt_say(const char *format, ...)
{
	char line[256];
	int n = snprintf(line, sizeof(line), "venus-vt[%s %d]: ", getprogname(), getpid());
	if (n < 0 || n >= (int)sizeof(line)) {
		return;
	}
	va_list args;
	va_start(args, format);
	int m = vsnprintf(line + n, sizeof(line) - (size_t)n, format, args);
	va_end(args);
	if (m <= 0) {
		return;
	}
	size_t length = (size_t)n + (size_t)m;
	if (length >= sizeof(line)) {
		length = sizeof(line) - 1;
	}
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_CLOEXEC);
	(void)write(fd >= 0 ? fd : STDERR_FILENO, line, length);
	if (fd >= 0) {
		close(fd);
	}
}

static int
venus_slot_path(unsigned slot, char *path, size_t path_size)
{
	if (slot == 0) {
		return snprintf(path, path_size, "%s", HAKIOS_VENUS_DEVICE);
	}
	return snprintf(path, path_size, HAKIOS_VENUS_DEVICE_FMT, slot);
}

static int
venus_ioctl(int fd, unsigned long req, void *arg)
{
	int r;
	do {
		r = ioctl(fd, req, arg);
	} while (r < 0 && errno == EINTR);
	return r;
}

static OSStatus
copy_length_prefixed_nals(CMBlockBufferRef source, int length_bytes,
    uint8_t *destination, size_t capacity, size_t output, size_t *written)
{
	size_t source_bytes = CMBlockBufferGetDataLength(source);
	if (!source_bytes) {
		return kVTVideoDecoderBadDataErr;
	}
	for (size_t offset = 0; offset < source_bytes;) {
		uint8_t length[4];
		if ((size_t)length_bytes > source_bytes - offset ||
		    CMBlockBufferCopyDataBytes(source, offset, (size_t)length_bytes, length)) {
			return kVTVideoDecoderBadDataErr;
		}
		offset += (size_t)length_bytes;
		uint32_t size = 0;
		for (int i = 0; i < length_bytes; i++) {
			size = (size << 8) | length[i];
		}
		if (!size || size > source_bytes - offset) {
			return kVTVideoDecoderBadDataErr;
		}
		if (capacity - output < sizeof(start_code) || size > capacity - output - sizeof(start_code)) {
			return kVTAllocationFailedErr;
		}
		memcpy(destination + output, start_code, sizeof(start_code));
		if (CMBlockBufferCopyDataBytes(source, offset, size, destination + output + sizeof(start_code))) {
			return kVTVideoDecoderBadDataErr;
		}
		output += sizeof(start_code) + size;
		offset += size;
	}
	*written = output;
	return noErr;
}

OSStatus
HakiosVTCopyH264AnnexB(CMSampleBufferRef sample, bool include_parameter_sets,
    uint8_t *destination, size_t capacity, size_t *written)
{
	if (!written) {
		return kVTParameterErr;
	}
	*written = 0;
	if (!sample || !destination || !CMSampleBufferDataIsReady(sample) ||
	    CMSampleBufferGetNumSamples(sample) != 1) {
		return kVTParameterErr;
	}
	CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
	CMBlockBufferRef source = CMSampleBufferGetDataBuffer(sample);
	if (!format || !source || CMFormatDescriptionGetMediaSubType(format) != kCMVideoCodecType_H264) {
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	int length_bytes = 0;
	size_t parameter_sets = 0;
	OSStatus status = CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, 0,
	    NULL, NULL, &parameter_sets, &length_bytes);
	if (status || (length_bytes != 1 && length_bytes != 2 && length_bytes != 4)) {
		return kVTVideoDecoderBadDataErr;
	}

	size_t output = 0;
	for (size_t i = 0; include_parameter_sets && i < parameter_sets; i++) {
		const uint8_t *data = NULL;
		size_t size = 0;
		status = CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, i, &data, &size, NULL, NULL);
		if (status || !data || !size) {
			return kVTVideoDecoderBadDataErr;
		}
		if (capacity - output < sizeof(start_code) || size > capacity - output - sizeof(start_code)) {
			return kVTAllocationFailedErr;
		}
		memcpy(destination + output, start_code, sizeof(start_code));
		memcpy(destination + output + sizeof(start_code), data, size);
		output += sizeof(start_code) + size;
	}
	return copy_length_prefixed_nals(source, length_bytes, destination, capacity, output, written);
}

OSStatus
HakiosVTCopyHEVCAnnexB(CMSampleBufferRef sample, bool include_parameter_sets,
    uint8_t *destination, size_t capacity, size_t *written)
{
	if (!written) {
		return kVTParameterErr;
	}
	*written = 0;
	if (!sample || !destination || !CMSampleBufferDataIsReady(sample) ||
	    CMSampleBufferGetNumSamples(sample) != 1) {
		return kVTParameterErr;
	}
	CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
	CMBlockBufferRef source = CMSampleBufferGetDataBuffer(sample);
	if (!format || !source) {
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	FourCharCode subtype = CMFormatDescriptionGetMediaSubType(format);
	if (subtype != kCMVideoCodecType_HEVC && subtype != 'hev1') {
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	int length_bytes = 0;
	size_t parameter_sets = 0;
	OSStatus status = CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, 0,
	    NULL, NULL, &parameter_sets, &length_bytes);
	if (status || (length_bytes != 1 && length_bytes != 2 && length_bytes != 4)) {
		return kVTVideoDecoderBadDataErr;
	}

	size_t output = 0;
	for (size_t i = 0; include_parameter_sets && i < parameter_sets; i++) {
		const uint8_t *data = NULL;
		size_t size = 0;
		status = CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, i, &data, &size, NULL, NULL);
		if (status || !data || !size) {
			return kVTVideoDecoderBadDataErr;
		}
		if (capacity - output < sizeof(start_code) || size > capacity - output - sizeof(start_code)) {
			return kVTAllocationFailedErr;
		}
		memcpy(destination + output, start_code, sizeof(start_code));
		memcpy(destination + output + sizeof(start_code), data, size);
		output += sizeof(start_code) + size;
	}
	return copy_length_prefixed_nals(source, length_bytes, destination, capacity, output, written);
}

static OSStatus
read_probe_frame(uint8_t *frame)
{
	int fd = open(HAKIOS_VENUS_DEVICE, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return kVTVideoDecoderNotAvailableNowErr;
	}
	OSStatus status = noErr;
	size_t offset = 0;
	while (offset < HAKIOS_VENUS_PROBE_BYTES) {
		ssize_t n = read(fd, frame + offset, HAKIOS_VENUS_PROBE_BYTES - offset);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n <= 0) {
			status = kVTVideoDecoderBadDataErr;
			break;
		}
		offset += (size_t)n;
	}
	close(fd);
	return status;
}

static OSStatus
copy_nv12_to_pixel_buffer(CVPixelBufferPoolRef pool, const uint8_t *nv12, size_t nv12_bytes,
    uint32_t width, uint32_t height, uint32_t stride, uint32_t scanlines,
    uint32_t crop_x, uint32_t crop_y, CVPixelBufferRef *pixel_buffer)
{
	if (!nv12 || !nv12_bytes || !width || !height || !pixel_buffer) {
		return kVTParameterErr;
	}
	if (!stride) {
		stride = width;
	}
	if (!scanlines) {
		scanlines = height;
	}
	if (stride < width || scanlines < height ||
	    crop_x > stride - width || crop_y > scanlines - height) {
		return kVTVideoDecoderBadDataErr;
	}
	size_t y_plane_bytes = (size_t)stride * (size_t)scanlines;
	if (y_plane_bytes / stride != scanlines || y_plane_bytes > nv12_bytes) {
		return kVTVideoDecoderBadDataErr;
	}
	CVPixelBufferRef image = NULL;
	CVReturn cv_status = kCVReturnError;
	if (pool) {
		cv_status = CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &image);
	}
	if (cv_status != kCVReturnSuccess || !image) {
		CFDictionaryRef empty = CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		CFDictionaryRef attrs = NULL;
		if (empty) {
			const void *attr_keys[] = { kCVPixelBufferIOSurfacePropertiesKey };
			const void *attr_vals[] = { empty };
			attrs = CFDictionaryCreate(kCFAllocatorDefault, attr_keys, attr_vals, 1,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
			CFRelease(empty);
		}
		cv_status = CVPixelBufferCreate(kCFAllocatorDefault, width, height,
		    kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attrs, &image);
		if (attrs) {
			CFRelease(attrs);
		}
		if (cv_status != kCVReturnSuccess) {
			return cv_status;
		}
	}
	cv_status = CVPixelBufferLockBaseAddress(image, 0);
	if (cv_status != kCVReturnSuccess) {
		CVPixelBufferRelease(image);
		return cv_status;
	}
	const size_t plane_off[2] = {
		(size_t)crop_y * (size_t)stride + (size_t)crop_x,
		y_plane_bytes + (size_t)(crop_y / 2u) * (size_t)stride + (size_t)(crop_x & ~1u),
	};
	for (size_t plane = 0; plane < 2; plane++) {
		uint8_t *row = CVPixelBufferGetBaseAddressOfPlane(image, plane);
		size_t dst_stride = CVPixelBufferGetBytesPerRowOfPlane(image, plane);
		size_t dst_height = CVPixelBufferGetHeightOfPlane(image, plane);
		size_t row_bytes = plane == 0 ? (size_t)width : (((size_t)width + 1u) & ~(size_t)1u);
		size_t copy_bytes = row_bytes < dst_stride ? row_bytes : dst_stride;
		if (copy_bytes > stride) {
			copy_bytes = stride;
		}
		if (!row) {
			CVPixelBufferUnlockBaseAddress(image, 0);
			CVPixelBufferRelease(image);
			return kVTAllocationFailedErr;
		}
		if (dst_height > 0) {
			size_t need = (dst_height - 1) * (size_t)stride + copy_bytes;
			if (plane_off[plane] > nv12_bytes || need > nv12_bytes - plane_off[plane]) {
				CVPixelBufferUnlockBaseAddress(image, 0);
				CVPixelBufferRelease(image);
				return kVTVideoDecoderBadDataErr;
			}
		}
		const uint8_t *src = nv12 + plane_off[plane];
		for (size_t y = 0; y < dst_height; y++) {
			memcpy(row, src, copy_bytes);
			src += stride;
			row += dst_stride;
		}
	}
	cv_status = CVPixelBufferUnlockBaseAddress(image, 0);
	if (cv_status != kCVReturnSuccess) {
		CVPixelBufferRelease(image);
		return cv_status;
	}
	CFStringRef matrix = height >= 720 ? kCVImageBufferYCbCrMatrix_ITU_R_709_2 : kCVImageBufferYCbCrMatrix_ITU_R_601_4;
	CVBufferSetAttachment(image, kCVImageBufferYCbCrMatrixKey, matrix, kCVAttachmentMode_ShouldPropagate);
	*pixel_buffer = image;
	return noErr;
}

OSStatus
HakiosVTCopyProbeFrame(CVPixelBufferRef *pixel_buffer)
{
	if (!pixel_buffer) {
		return kVTParameterErr;
	}
	*pixel_buffer = NULL;
	uint8_t frame[HAKIOS_VENUS_PROBE_BYTES];
	OSStatus status = read_probe_frame(frame);
	if (status) {
		return status;
	}
	return copy_nv12_to_pixel_buffer(NULL, frame, sizeof(frame), HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT,
	    HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT, 0, 0, pixel_buffer);
}

struct HakiosVenusPendingFrame {
	void *frame_ref;
	uint64_t cookie;
	bool drop;
};

struct HakiosVenusDecoder {
	void *session;
	CMVideoFormatDescriptionRef format;
	pthread_mutex_t lock;
	pthread_cond_t dq_cond;
	pthread_cond_t dq_idle_cond;
	pthread_t dq_thread;
	bool lock_init;
	bool dq_started;
	bool dq_stop;
	bool dq_pause;
	bool dq_busy;
	bool invalidated;
	bool evicted;
	bool reg_has_hw;
	bool reg_invalidated;
	unsigned pin_count;
	uint64_t reg_pixels;
	uint64_t reg_last_input_ns;
	uint32_t reg_submitted;
	VTDecompressionSessionRef sw_session;
	int fd;
	uint32_t codec;
	CMVideoCodecType codec_type;
	uint32_t width;
	uint32_t height;
	bool sent_config;
	uint64_t next_cookie;
	uint8_t *in_buf;
	size_t in_cap;
	uint8_t *out_buf;
	size_t out_cap;
	CVPixelBufferPoolRef pool;
	uint32_t pool_width;
	uint32_t pool_height;
	struct HakiosVenusPendingFrame pending[VENUS_MAX_PENDING_FRAMES];
	size_t pending_count;
	uint32_t submitted, decoded, emit_errors, reported_errors, handover_drops;
};

struct HakiosCMBaseClass {
	size_t version;
	size_t derivedStorageSize;
	Boolean (*equal)(void *obj1, void *obj2);
	void (*invalidate)(void *obj);
	void (*finalize)(void *obj);
	CFStringRef (*copyDebugDescription)(void *obj);
	OSStatus (*copyProperty)(void *obj, CFStringRef key, CFAllocatorRef allocator, void *valueOut);
	OSStatus (*setProperty)(void *obj, CFStringRef key, CFTypeRef value);
	void *reserved[4];
};

struct HakiosVTVideoDecoderClass {
	size_t version;
	OSStatus (*beginSession)(void *decoder, void *session, CMVideoFormatDescriptionRef format);
	OSStatus (*decodeFrame)(void *decoder, void *frameRef, CMSampleBufferRef sample,
	    VTDecodeFrameFlags decodeFlags, VTDecodeInfoFlags *infoFlagsOut);
	OSStatus (*copySupportedPropertyDictionary)(void *decoder, CFDictionaryRef *dictOut);
	OSStatus (*setProperties)(void *decoder, CFDictionaryRef props);
	OSStatus (*copySerializableProperties)(void *decoder, CFDictionaryRef *propsOut);
	Boolean (*canAcceptFormatDescription)(void *decoder, CMVideoFormatDescriptionRef newFormat);
	OSStatus (*finishDelayedFrames)(void *decoder);
};

struct HakiosCMBaseVTable {
	size_t version;
	const struct HakiosCMBaseClass *baseClass;
	const void *derivedClass;
};

static OSStatus (*cm_derived_object_create)(CFAllocatorRef, const struct HakiosCMBaseVTable *,
    const void *, void **);
static void *(*cm_base_object_get_derived_storage)(void *);
static const void *(*vt_video_decoder_get_class_id)(void);
static void *(*vt_video_decoder_get_cm_base_object)(void *);
static OSStatus (*vt_decoder_session_emit_decoded_frame)(void *, void *, OSStatus,
    VTDecodeInfoFlags, CVImageBufferRef);
static OSStatus (*vt_decoder_session_set_pixel_buffer_attrs)(void *, CFDictionaryRef);
static OSStatus (*vt_decomp_session_create)(CFAllocatorRef, CMVideoFormatDescriptionRef,
    CFDictionaryRef, CFDictionaryRef, const VTDecompressionOutputCallbackRecord *,
    VTDecompressionSessionRef *);
static OSStatus (*vt_decomp_session_decode_frame)(VTDecompressionSessionRef, CMSampleBufferRef,
    VTDecodeFrameFlags, void *, VTDecodeInfoFlags *);
static OSStatus (*vt_decomp_session_wait_async)(VTDecompressionSessionRef);
static void (*vt_decomp_session_invalidate)(VTDecompressionSessionRef);

#define VENUS_VT_MAX_DECODERS 64u

struct venus_vt_warm_cache {
	int fd;
	uint32_t codec;
	uint32_t width;
	uint32_t height;
	size_t in_cap;
	size_t out_cap;
	uint64_t parked_ns;
	uint64_t gen;
	bool reaper_started;
};

static pthread_mutex_t venus_vt_coord_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t venus_vt_pin_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t venus_vt_warm_cond = PTHREAD_COND_INITIALIZER;
static struct HakiosVenusDecoder *venus_vt_registry[VENUS_VT_MAX_DECODERS];
static size_t venus_vt_registry_count;
static struct venus_vt_warm_cache venus_vt_warm = { .fd = -1 };
static __thread int venus_vt_in_sw_create;

static uint64_t
venus_vt_now_ns(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		return 0;
	}
	return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void
venus_vt_destroy_raw_fd(int fd)
{
	if (fd < 0) {
		return;
	}
	(void)venus_ioctl(fd, VENUS_IOC_DESTROY_SESSION, NULL);
	close(fd);
}

static void *
venus_vt_warm_reaper_main(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&venus_vt_coord_lock);
	for (;;) {
		while (venus_vt_warm.fd < 0) {
			pthread_cond_wait(&venus_vt_warm_cond, &venus_vt_coord_lock);
		}
		uint64_t gen = venus_vt_warm.gen;
		struct timespec ts;
		clock_gettime(CLOCK_REALTIME, &ts);
		ts.tv_sec += (time_t)(VENUS_WARM_CACHE_TTL_NS / 1000000000ULL);
		ts.tv_nsec += (long)(VENUS_WARM_CACHE_TTL_NS % 1000000000ULL);
		if (ts.tv_nsec >= 1000000000L) {
			ts.tv_sec += 1;
			ts.tv_nsec -= 1000000000L;
		}
		pthread_cond_timedwait(&venus_vt_warm_cond, &venus_vt_coord_lock, &ts);
		if (venus_vt_warm.fd >= 0 && venus_vt_warm.gen == gen) {
			uint64_t now = venus_vt_now_ns();
			if (now >= venus_vt_warm.parked_ns &&
			    now - venus_vt_warm.parked_ns >= VENUS_WARM_CACHE_TTL_NS) {
				int stale = venus_vt_warm.fd;
				venus_vt_warm.fd = -1;
				pthread_mutex_unlock(&venus_vt_coord_lock);
				venus_vt_destroy_raw_fd(stale);
				pthread_mutex_lock(&venus_vt_coord_lock);
			}
		}
	}
	pthread_mutex_unlock(&venus_vt_coord_lock);
	return NULL;
}

static void
venus_vt_warm_park(int fd, uint32_t codec, uint32_t width, uint32_t height,
    size_t in_cap, size_t out_cap)
{
	int old_fd = -1;
	pthread_mutex_lock(&venus_vt_coord_lock);
	old_fd = venus_vt_warm.fd;
	venus_vt_warm.fd = fd;
	venus_vt_warm.codec = codec;
	venus_vt_warm.width = width;
	venus_vt_warm.height = height;
	venus_vt_warm.in_cap = in_cap;
	venus_vt_warm.out_cap = out_cap;
	venus_vt_warm.parked_ns = venus_vt_now_ns();
	venus_vt_warm.gen++;
	if (!venus_vt_warm.reaper_started) {
		pthread_t th;
		pthread_attr_t attr;
		if (pthread_attr_init(&attr) == 0) {
			pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
			if (pthread_create(&th, &attr, venus_vt_warm_reaper_main, NULL) == 0) {
				venus_vt_warm.reaper_started = true;
			}
			pthread_attr_destroy(&attr);
		}
	}
	pthread_cond_signal(&venus_vt_warm_cond);
	pthread_mutex_unlock(&venus_vt_coord_lock);
	venus_vt_destroy_raw_fd(old_fd);
}

static int
venus_vt_warm_take_matching(uint32_t codec, uint32_t width, uint32_t height,
    size_t *in_cap_out, size_t *out_cap_out)
{
	int fd = -1;
	int expired_fd = -1;
	uint64_t now = venus_vt_now_ns();
	pthread_mutex_lock(&venus_vt_coord_lock);
	if (venus_vt_warm.fd >= 0) {
		if (now >= venus_vt_warm.parked_ns &&
		    now - venus_vt_warm.parked_ns >= VENUS_WARM_CACHE_TTL_NS) {
			expired_fd = venus_vt_warm.fd;
			venus_vt_warm.fd = -1;
		} else if (venus_vt_warm.codec == codec &&
		    venus_vt_warm.width == width && venus_vt_warm.height == height) {
			fd = venus_vt_warm.fd;
			if (in_cap_out) {
				*in_cap_out = venus_vt_warm.in_cap;
			}
			if (out_cap_out) {
				*out_cap_out = venus_vt_warm.out_cap;
			}
			venus_vt_warm.fd = -1;
		}
	}
	pthread_mutex_unlock(&venus_vt_coord_lock);
	venus_vt_destroy_raw_fd(expired_fd);
	return fd;
}

static bool
venus_vt_warm_drop(void)
{
	int fd = -1;
	pthread_mutex_lock(&venus_vt_coord_lock);
	if (venus_vt_warm.fd >= 0) {
		fd = venus_vt_warm.fd;
		venus_vt_warm.fd = -1;
	}
	pthread_mutex_unlock(&venus_vt_coord_lock);
	if (fd >= 0) {
		venus_vt_destroy_raw_fd(fd);
		return true;
	}
	return false;
}

static void
venus_vt_registry_add(struct HakiosVenusDecoder *dec)
{
	pthread_mutex_lock(&venus_vt_coord_lock);
	if (venus_vt_registry_count < VENUS_VT_MAX_DECODERS) {
		venus_vt_registry[venus_vt_registry_count++] = dec;
	}
	pthread_mutex_unlock(&venus_vt_coord_lock);
}

static void
venus_vt_registry_remove(struct HakiosVenusDecoder *dec, bool wait_unpin)
{
	pthread_mutex_lock(&venus_vt_coord_lock);
	dec->reg_invalidated = true;
	dec->reg_has_hw = false;
	for (size_t i = 0; i < venus_vt_registry_count; i++) {
		if (venus_vt_registry[i] == dec) {
			venus_vt_registry[i] = venus_vt_registry[--venus_vt_registry_count];
			break;
		}
	}
	while (wait_unpin && dec->pin_count > 0) {
		pthread_cond_wait(&venus_vt_pin_cond, &venus_vt_coord_lock);
	}
	pthread_mutex_unlock(&venus_vt_coord_lock);
}

static void
venus_vt_registry_update(struct HakiosVenusDecoder *dec, bool has_hw, uint64_t pixels,
    uint64_t last_input_ns, uint32_t submitted)
{
	pthread_mutex_lock(&venus_vt_coord_lock);
	dec->reg_has_hw = has_hw;
	dec->reg_pixels = pixels;
	dec->reg_last_input_ns = last_input_ns;
	dec->reg_submitted = submitted;
	pthread_mutex_unlock(&venus_vt_coord_lock);
}

static void
venus_vt_release_sw_session(struct HakiosVenusDecoder *dec, bool wait_frames)
{
	VTDecompressionSessionRef sw = dec->sw_session;
	dec->sw_session = NULL;
	if (!sw) {
		return;
	}
	pthread_mutex_unlock(&dec->lock);
	if (wait_frames && vt_decomp_session_wait_async) {
		(void)vt_decomp_session_wait_async(sw);
	}
	if (vt_decomp_session_invalidate) {
		vt_decomp_session_invalidate(sw);
	}
	CFRelease(sw);
	pthread_mutex_lock(&dec->lock);
}

static void
venus_vt_sw_output_cb(void *decompressionOutputRefCon, void *sourceFrameRefCon,
    OSStatus status, VTDecodeInfoFlags infoFlags, CVImageBufferRef imageBuffer,
    CMTime presentationTimeStamp, CMTime presentationDuration)
{
	(void)presentationTimeStamp;
	(void)presentationDuration;
	void *session = decompressionOutputRefCon;
	if (session && vt_decoder_session_emit_decoded_frame && sourceFrameRefCon) {
		vt_decoder_session_emit_decoded_frame(session, sourceFrameRefCon, status, infoFlags, imageBuffer);
	}
}

static struct HakiosVenusDecoder *
venus_vt_storage_from_cm(void *cm_obj)
{
	if (!cm_obj || !cm_base_object_get_derived_storage) {
		return NULL;
	}
	return (struct HakiosVenusDecoder *)cm_base_object_get_derived_storage(cm_obj);
}

static struct HakiosVenusDecoder *
venus_vt_storage_from_decoder(void *decoder)
{
	if (!decoder || !vt_video_decoder_get_cm_base_object) {
		return NULL;
	}
	return venus_vt_storage_from_cm(vt_video_decoder_get_cm_base_object(decoder));
}

static void *
venus_vt_pending_push(struct HakiosVenusDecoder *dec, void *frame_ref, uint64_t cookie, bool drop)
{
	if (!dec || !frame_ref) {
		return NULL;
	}
	void *evicted = NULL;
	if (dec->pending_count >= VENUS_MAX_PENDING_FRAMES) {
		evicted = dec->pending[0].frame_ref;
		memmove(&dec->pending[0], &dec->pending[1],
		    (dec->pending_count - 1) * sizeof(dec->pending[0]));
		dec->pending_count--;
	}
	dec->pending[dec->pending_count].frame_ref = frame_ref;
	dec->pending[dec->pending_count].cookie = cookie;
	dec->pending[dec->pending_count].drop = drop;
	dec->pending_count++;
	return evicted;
}

static bool
venus_vt_pending_pop(struct HakiosVenusDecoder *dec, uint64_t cookie, bool exact_only,
    struct HakiosVenusPendingFrame *out)
{
	if (!dec || !dec->pending_count || !out) {
		return false;
	}
	size_t idx = dec->pending_count;
	for (size_t i = 0; i < dec->pending_count; i++) {
		if (dec->pending[i].cookie == cookie) {
			idx = i;
			break;
		}
	}
	if (idx == dec->pending_count) {
		if (exact_only) {
			return false;
		}
		idx = 0;
	}
	*out = dec->pending[idx];
	if (idx + 1 < dec->pending_count) {
		memmove(&dec->pending[idx], &dec->pending[idx + 1],
		    (dec->pending_count - idx - 1) * sizeof(dec->pending[0]));
	}
	dec->pending_count--;
	return true;
}

static void
venus_vt_pending_drain(struct HakiosVenusDecoder *dec, OSStatus status, VTDecodeInfoFlags flags)
{
	if (!dec || !dec->pending_count) {
		return;
	}
	void *refs[VENUS_MAX_PENDING_FRAMES];
	size_t count = dec->pending_count;
	if (count > VENUS_MAX_PENDING_FRAMES) {
		count = VENUS_MAX_PENDING_FRAMES;
	}
	for (size_t i = 0; i < count; i++) {
		refs[i] = dec->pending[i].frame_ref;
	}
	dec->pending_count = 0;
	void *session = dec->session;
	if (!session || !vt_decoder_session_emit_decoded_frame) {
		return;
	}
	pthread_mutex_unlock(&dec->lock);
	for (size_t i = 0; i < count; i++) {
		if (refs[i]) {
			vt_decoder_session_emit_decoded_frame(session, refs[i], status, flags, NULL);
		}
	}
	pthread_mutex_lock(&dec->lock);
}

static CVPixelBufferPoolRef
venus_vt_get_pixel_buffer_pool(struct HakiosVenusDecoder *dec, uint32_t width, uint32_t height)
{
	if (!dec || !width || !height) {
		return NULL;
	}
	if (dec->pool && dec->pool_width == width && dec->pool_height == height) {
		return dec->pool;
	}
	if (dec->pool) {
		CVPixelBufferPoolRelease(dec->pool);
		dec->pool = NULL;
		dec->pool_width = 0;
		dec->pool_height = 0;
	}
	int32_t fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
	int32_t w = (int32_t)width;
	int32_t h = (int32_t)height;
	CFNumberRef cf_fmt = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &fmt);
	CFNumberRef cf_w = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &w);
	CFNumberRef cf_h = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &h);
	CFDictionaryRef empty = CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (cf_fmt && cf_w && cf_h && empty) {
		const void *keys[] = {
			kCVPixelBufferPixelFormatTypeKey,
			kCVPixelBufferWidthKey,
			kCVPixelBufferHeightKey,
			kCVPixelBufferIOSurfacePropertiesKey,
		};
		const void *vals[] = { cf_fmt, cf_w, cf_h, empty };
		CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 4,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		if (attrs) {
			CVPixelBufferPoolRef pool = NULL;
			if (CVPixelBufferPoolCreate(kCFAllocatorDefault, NULL, attrs, &pool) == kCVReturnSuccess && pool) {
				dec->pool = pool;
				dec->pool_width = width;
				dec->pool_height = height;
			}
			CFRelease(attrs);
		}
	}
	if (cf_fmt) {
		CFRelease(cf_fmt);
	}
	if (cf_w) {
		CFRelease(cf_w);
	}
	if (cf_h) {
		CFRelease(cf_h);
	}
	if (empty) {
		CFRelease(empty);
	}
	return dec->pool;
}

static void
venus_vt_stop_thread(struct HakiosVenusDecoder *dec)
{
	if (!dec || !dec->dq_started) {
		return;
	}
	dec->dq_stop = true;
	pthread_cond_broadcast(&dec->dq_cond);
	if (pthread_equal(pthread_self(), dec->dq_thread)) {
		return;
	}
	pthread_t th = dec->dq_thread;
	dec->dq_started = false;
	pthread_mutex_unlock(&dec->lock);
	pthread_join(th, NULL);
	pthread_mutex_lock(&dec->lock);
	dec->dq_stop = false;
}

static void
venus_vt_close_hw_only(struct HakiosVenusDecoder *dec, bool allow_warm, bool send_destroy)
{
	if (!dec) {
		return;
	}
	if (dec->fd >= 0) {
		venus_vt_say("%ux%u: session closed after %u frames in, %u out, %u errors\n", dec->width, dec->height,
		    dec->submitted, dec->decoded, dec->emit_errors);
		bool parked = false;
		if (allow_warm && send_destroy && dec->decoded > 0 &&
		    dec->emit_errors == 0 && dec->reported_errors == 0 &&
		    venus_ioctl(dec->fd, VENUS_IOC_FLUSH, NULL) == 0) {
			venus_vt_warm_park(dec->fd, dec->codec, dec->width, dec->height, dec->in_cap, dec->out_cap);
			parked = true;
		}
		dec->submitted = dec->decoded = dec->emit_errors = dec->reported_errors = 0;
		if (!parked) {
			if (send_destroy) {
				(void)venus_ioctl(dec->fd, VENUS_IOC_DESTROY_SESSION, NULL);
			}
			close(dec->fd);
		}
		dec->fd = -1;
	}
	venus_vt_registry_update(dec, false, dec->reg_pixels, dec->reg_last_input_ns, 0);
	free(dec->in_buf);
	free(dec->out_buf);
	dec->in_buf = NULL;
	dec->out_buf = NULL;
	dec->in_cap = 0;
	dec->out_cap = 0;
	dec->sent_config = false;
}

static void
venus_vt_close_fd_ex(struct HakiosVenusDecoder *dec, bool allow_warm, bool send_destroy)
{
	if (!dec) {
		return;
	}
	venus_vt_close_hw_only(dec, allow_warm, send_destroy);
	if (dec->pool) {
		CVPixelBufferPoolRelease(dec->pool);
		dec->pool = NULL;
	}
	dec->pool_width = 0;
	dec->pool_height = 0;
	if (dec->format) {
		CFRelease(dec->format);
		dec->format = NULL;
	}
}

static void
venus_vt_close_fd(struct HakiosVenusDecoder *dec)
{
	venus_vt_close_fd_ex(dec, false, true);
}

static OSStatus
venus_vt_dequeue_one(struct HakiosVenusDecoder *dec, uint32_t timeout_ms,
    bool *got_eos, bool *timed_out)
{
	if (got_eos) {
		*got_eos = false;
	}
	if (timed_out) {
		*timed_out = false;
	}
	if (!dec || dec->fd < 0 || !dec->out_buf || !dec->out_cap) {
		return kVTVideoDecoderMalfunctionErr;
	}
	struct venus_dequeue_req dq;
	memset(&dq, 0, sizeof(dq));
	dq.output_addr = (uint64_t)(uintptr_t)dec->out_buf;
	dq.output_capacity = (uint32_t)dec->out_cap;
	dq.timeout_ms = timeout_ms;
	for (unsigned attempt = 0;; attempt++) {
		if (venus_ioctl(dec->fd, VENUS_IOC_DEQUEUE, &dq) < 0) {
			if (errno == EAGAIN) {
				if (timed_out) {
					*timed_out = true;
				}
				return noErr;
			}
			if (errno == ESTALE) {
				venus_vt_say("%ux%u: hw slot preempted externally\n", dec->width, dec->height);
				venus_vt_close_hw_only(dec, false, false);
				dec->evicted = true;
				venus_vt_pending_drain(dec, noErr, kVTDecodeInfo_FrameDropped);
				return noErr;
			}
			venus_vt_say("dequeue failed (errno %d)\n", errno);
			venus_vt_close_fd(dec);
			venus_vt_pending_drain(dec, kVTVideoDecoderMalfunctionErr, 0);
			return kVTVideoDecoderMalfunctionErr;
		}
		if (!(dq.flags & VENUS_FRAME_FLAG_RESIZE)) {
			break;
		}
		if (attempt || dq.output_bytes <= dec->out_cap || dq.output_bytes > VENUS_MAX_FRAME_BYTES) {
			venus_vt_close_fd(dec);
			venus_vt_pending_drain(dec, kVTVideoDecoderMalfunctionErr, 0);
			return kVTVideoDecoderMalfunctionErr;
		}
		uint8_t *grown = realloc(dec->out_buf, dq.output_bytes);
		if (!grown) {
			venus_vt_close_fd(dec);
			venus_vt_pending_drain(dec, kVTAllocationFailedErr, 0);
			return kVTAllocationFailedErr;
		}
		dec->out_buf = grown;
		dec->out_cap = dq.output_bytes;
		dq.output_addr = (uint64_t)(uintptr_t)dec->out_buf;
		dq.output_capacity = (uint32_t)dec->out_cap;
		dq.timeout_ms = 0;
	}
	if ((dq.flags & VENUS_FRAME_FLAG_EOS) && got_eos) {
		*got_eos = true;
	}
	if (dq.flags & VENUS_FRAME_FLAG_DROP) {
		struct HakiosVenusPendingFrame pf;
		if (dq.pts && venus_vt_pending_pop(dec, (uint64_t)dq.pts, true, &pf)) {
			void *session = dec->session;
			if (session && vt_decoder_session_emit_decoded_frame && pf.frame_ref) {
				pthread_mutex_unlock(&dec->lock);
				vt_decoder_session_emit_decoded_frame(session, pf.frame_ref, noErr,
				    kVTDecodeInfo_FrameDropped, NULL);
				pthread_mutex_lock(&dec->lock);
			}
		}
		return noErr;
	}
	if (!dq.output_bytes) {
		return noErr;
	}
	if (dq.output_bytes > dec->out_cap) {
		venus_vt_close_fd(dec);
		venus_vt_pending_drain(dec, kVTVideoDecoderMalfunctionErr, 0);
		return kVTVideoDecoderMalfunctionErr;
	}
	struct HakiosVenusPendingFrame pf;
	if (!venus_vt_pending_pop(dec, (uint64_t)dq.pts, false, &pf)) {
		return noErr;
	}
	void *session = dec->session;
	if (pf.drop) {
		if (session && vt_decoder_session_emit_decoded_frame && pf.frame_ref) {
			pthread_mutex_unlock(&dec->lock);
			vt_decoder_session_emit_decoded_frame(session, pf.frame_ref, noErr,
			    kVTDecodeInfo_FrameDropped, NULL);
			pthread_mutex_lock(&dec->lock);
		}
		return noErr;
	}
	uint32_t out_w = dq.crop_w ? dq.crop_w : dq.width;
	uint32_t out_h = dq.crop_h ? dq.crop_h : dq.height;
	CVPixelBufferPoolRef pool = venus_vt_get_pixel_buffer_pool(dec, out_w, out_h);
	CVPixelBufferRef image = NULL;
	OSStatus status = copy_nv12_to_pixel_buffer(pool, dec->out_buf, dq.output_bytes,
	    out_w, out_h, dq.stride, dq.scanlines, dq.crop_x, dq.crop_y, &image);
	if (status == noErr) {
		if (dec->decoded++ == 0) {
			venus_vt_say("first frame out: %ux%u stride %u scanlines %u crop %u,%u %ux%u, %u bytes\n",
			    dq.width, dq.height, dq.stride, dq.scanlines, dq.crop_x, dq.crop_y, out_w, out_h, dq.output_bytes);
		}
	} else if (dec->emit_errors++ < 4) {
		venus_vt_say("frame %ux%u stride %u not copied to a pixel buffer (%d)\n", out_w, out_h, dq.stride,
		    (int)status);
	}
	if (session && vt_decoder_session_emit_decoded_frame && pf.frame_ref) {
		pthread_mutex_unlock(&dec->lock);
		vt_decoder_session_emit_decoded_frame(session, pf.frame_ref, status, 0,
		    status == noErr ? image : NULL);
		if (image) {
			CVPixelBufferRelease(image);
		}
		pthread_mutex_lock(&dec->lock);
	} else if (image) {
		CVPixelBufferRelease(image);
	}
	return noErr;
}

static void *
venus_vt_dq_thread_main(void *arg)
{
	struct HakiosVenusDecoder *dec = (struct HakiosVenusDecoder *)arg;
	pthread_mutex_lock(&dec->lock);
	for (;;) {
		while (!dec->dq_stop && (dec->dq_pause || dec->fd < 0 || dec->pending_count == 0)) {
			pthread_cond_wait(&dec->dq_cond, &dec->lock);
		}
		if (dec->dq_stop) {
			break;
		}
		dec->dq_busy = true;
		bool timed_out = false;
		OSStatus status = venus_vt_dequeue_one(dec, 2, NULL, &timed_out);
		dec->dq_busy = false;
		if (dec->dq_pause || dec->dq_stop) {
			pthread_cond_broadcast(&dec->dq_idle_cond);
		}
		if (status != noErr) {
			continue;
		}
		if (timed_out && !dec->dq_stop && !dec->dq_pause && dec->fd >= 0 && dec->pending_count > 0) {
			struct timespec ts;
			clock_gettime(CLOCK_REALTIME, &ts);
			ts.tv_nsec += 2000000L;
			if (ts.tv_nsec >= 1000000000L) {
				ts.tv_sec += 1;
				ts.tv_nsec -= 1000000000L;
			}
			pthread_cond_timedwait(&dec->dq_cond, &dec->lock, &ts);
		}
	}
	pthread_mutex_unlock(&dec->lock);
	return NULL;
}

static void
venus_vt_set_session_pixel_buffer_attrs(void *session, uint32_t width, uint32_t height)
{
	if (!session || !vt_decoder_session_set_pixel_buffer_attrs) {
		return;
	}
	int32_t fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
	int32_t w = (int32_t)width;
	int32_t h = (int32_t)height;
	CFNumberRef cf_fmt = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &fmt);
	CFNumberRef cf_w = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &w);
	CFNumberRef cf_h = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &h);
	CFDictionaryRef empty = CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (cf_fmt && cf_w && cf_h && empty) {
		const void *keys[] = {
			kCVPixelBufferPixelFormatTypeKey,
			kCVPixelBufferWidthKey,
			kCVPixelBufferHeightKey,
			kCVPixelBufferIOSurfacePropertiesKey,
		};
		const void *vals[] = { cf_fmt, cf_w, cf_h, empty };
		CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 4,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		if (attrs) {
			(void)vt_decoder_session_set_pixel_buffer_attrs(session, attrs);
			CFRelease(attrs);
		}
	}
	if (cf_fmt) {
		CFRelease(cf_fmt);
	}
	if (cf_w) {
		CFRelease(cf_w);
	}
	if (cf_h) {
		CFRelease(cf_h);
	}
	if (empty) {
		CFRelease(empty);
	}
}

static bool
venus_vt_format_is_supported(CMVideoFormatDescriptionRef format, uint32_t codec)
{
	CFTypeRef bpc_val = CMFormatDescriptionGetExtension(format,
	    kCMFormatDescriptionExtension_BitsPerComponent);
	if (bpc_val && CFGetTypeID(bpc_val) == CFNumberGetTypeID()) {
		int32_t bpc = 0;
		if (CFNumberGetValue((CFNumberRef)bpc_val, kCFNumberSInt32Type, &bpc) && bpc > 8) {
			return false;
		}
	}
	if (codec == VENUS_CODEC_HEVC) {
		size_t count = 0;
		if (CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, 0,
		    NULL, NULL, &count, NULL) == noErr) {
			for (size_t i = 0; i < count; i++) {
				const uint8_t *data = NULL;
				size_t size = 0;
				if (CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, i,
				    &data, &size, NULL, NULL) != noErr || !data || size < 5) {
					continue;
				}
				if (((data[0] >> 1) & 0x3fu) == 33) {
					uint8_t profile = data[3] & 0x1fu;
					if (profile == 1 || profile == 3) {
						return true;
					}
					if (profile == 0 && (data[4] & 0x40u) && !(data[4] & 0x20u)) {
						return true;
					}
					return false;
				}
			}
		}
	} else if (codec == VENUS_CODEC_H264) {
		size_t count = 0;
		if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, 0,
		    NULL, NULL, &count, NULL) == noErr) {
			for (size_t i = 0; i < count; i++) {
				const uint8_t *data = NULL;
				size_t size = 0;
				if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, i,
				    &data, &size, NULL, NULL) != noErr || !data || size < 2) {
					continue;
				}
				if ((data[0] & 0x1fu) == 7) {
					uint8_t profile = data[1];
					if (profile == 110 || profile == 122 || profile == 244 || profile == 44) {
						return false;
					}
					return true;
				}
			}
		}
	}
	return true;
}

static void
venus_vt_evict_decoder(struct HakiosVenusDecoder *v)
{
	pthread_mutex_lock(&v->lock);
	if (!v->invalidated && v->fd >= 0) {
		venus_vt_stop_thread(v);
		for (unsigned i = 0; i < 8 && v->pending_count > 0 && v->fd >= 0 && !v->invalidated; i++) {
			bool timed_out = false;
			if (venus_vt_dequeue_one(v, 0, NULL, &timed_out) != noErr || timed_out) {
				break;
			}
		}
		venus_vt_pending_drain(v, noErr, kVTDecodeInfo_FrameDropped);
		if (v->fd >= 0) {
			venus_vt_say("%ux%u: evicted hw slot for active session\n", v->width, v->height);
			venus_vt_close_hw_only(v, false, true);
			v->evicted = true;
		}
	}
	pthread_mutex_unlock(&v->lock);
}

static bool
venus_vt_evict_one_victim(uint64_t req_pixels)
{
	struct HakiosVenusDecoder *victim = NULL;
	uint64_t now = venus_vt_now_ns();
	struct venus_evict_candidate cands[VENUS_VT_MAX_DECODERS];
	struct HakiosVenusDecoder *ptrs[VENUS_VT_MAX_DECODERS];
	unsigned n = 0;

	pthread_mutex_lock(&venus_vt_coord_lock);
	for (size_t i = 0; i < venus_vt_registry_count && n < VENUS_VT_MAX_DECODERS; i++) {
		struct HakiosVenusDecoder *d = venus_vt_registry[i];
		if (!d) {
			continue;
		}
		ptrs[n] = d;
		cands[n] = (struct venus_evict_candidate){
			.eligible = d->reg_has_hw && !d->reg_invalidated,
			.is_encoder = false,
			.pixels = d->reg_pixels,
			.idle_ns = now > d->reg_last_input_ns ? now - d->reg_last_input_ns : 0,
			.submitted = d->reg_submitted,
		};
		n++;
	}
	int pick = venus_pick_eviction_victim(cands, n, req_pixels, false, VENUS_IDLE_EVICT_NS);
	if (pick >= 0) {
		victim = ptrs[pick];
		victim->pin_count++;
	}
	pthread_mutex_unlock(&venus_vt_coord_lock);

	if (!victim) {
		return false;
	}
	venus_vt_evict_decoder(victim);
	pthread_mutex_lock(&venus_vt_coord_lock);
	victim->pin_count--;
	pthread_cond_broadcast(&venus_vt_pin_cond);
	pthread_mutex_unlock(&venus_vt_coord_lock);
	return true;
}

static int
venus_vt_try_open_slot(uint32_t codec, uint32_t width, uint32_t height,
    struct venus_session_params *params, bool *saw_busy, int *last_err)
{
	*saw_busy = false;
	for (unsigned slot = 0; slot < HAKIOS_VENUS_MAX_SESSIONS; slot++) {
		char path[64];
		venus_slot_path(slot, path, sizeof(path));
		int cand = open(path, O_RDWR | O_CLOEXEC);
		if (cand < 0) {
			if (slot == 0) {
				*last_err = errno;
			}
			continue;
		}
		memset(params, 0, sizeof(*params));
		params->codec = codec;
		params->width = width;
		params->height = height;
		if (venus_ioctl(cand, VENUS_IOC_CREATE_SESSION, params) == 0) {
			return cand;
		}
		int err = errno;
		close(cand);
		*last_err = err;
		if (err == EBUSY) {
			*saw_busy = true;
			continue;
		}
		break;
	}
	return -1;
}

static int
venus_vt_acquire_hw_fd(uint32_t codec, uint32_t width, uint32_t height, bool allow_evict,
    struct venus_session_params *params, size_t *in_cap_out, size_t *out_cap_out,
    bool *reused_out, int *last_err_out)
{
	*reused_out = false;
	*last_err_out = ENODEV;
	memset(params, 0, sizeof(*params));

	size_t warm_in = 0, warm_out = 0;
	int fd = venus_vt_warm_take_matching(codec, width, height, &warm_in, &warm_out);
	if (fd >= 0) {
		*in_cap_out = warm_in;
		*out_cap_out = warm_out;
		*reused_out = true;
		return fd;
	}

	bool saw_busy = false;
	fd = venus_vt_try_open_slot(codec, width, height, params, &saw_busy, last_err_out);
	if (fd < 0 && saw_busy && venus_vt_warm_drop()) {
		fd = venus_vt_try_open_slot(codec, width, height, params, &saw_busy, last_err_out);
	}
	if (fd < 0 && saw_busy && allow_evict &&
	    venus_vt_evict_one_victim((uint64_t)width * (uint64_t)height)) {
		fd = venus_vt_try_open_slot(codec, width, height, params, &saw_busy, last_err_out);
	}
	if (fd < 0 && saw_busy) {
		usleep(15000);
		fd = venus_vt_try_open_slot(codec, width, height, params, &saw_busy, last_err_out);
	}
	if (fd >= 0) {
		*in_cap_out = params->min_input_bytes ? params->min_input_bytes : (1024 * 1024);
		*out_cap_out = params->min_output_bytes ? params->min_output_bytes : ((size_t)width * (size_t)height * 2);
	}
	return fd;
}

static OSStatus
venus_vt_decode_sw(struct HakiosVenusDecoder *dec, void *frameRef, CMSampleBufferRef sample,
    VTDecodeFrameFlags decodeFlags, VTDecodeInfoFlags *infoFlagsOut)
{
	if (!dec->sw_session) {
		if (!dec->format || !dec->session || !vt_decomp_session_create || !vt_decomp_session_decode_frame) {
			return kVTVideoDecoderMalfunctionErr;
		}
		CMVideoFormatDescriptionRef fmt = (CMVideoFormatDescriptionRef)CFRetain(dec->format);
		void *session = dec->session;
		pthread_mutex_unlock(&dec->lock);

		const void *spec_keys[] = { CFSTR("EnableHardwareAcceleratedVideoDecoder") };
		const void *spec_vals[] = { kCFBooleanFalse };
		CFDictionaryRef spec = CFDictionaryCreate(kCFAllocatorDefault, spec_keys, spec_vals, 1,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		int32_t pixfmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
		CFNumberRef cf_fmt = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &pixfmt);
		CFDictionaryRef empty = CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		CFDictionaryRef dst_attrs = NULL;
		if (cf_fmt && empty) {
			const void *dkeys[] = { kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferIOSurfacePropertiesKey };
			const void *dvals[] = { cf_fmt, empty };
			dst_attrs = CFDictionaryCreate(kCFAllocatorDefault, dkeys, dvals, 2,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		}
		VTDecompressionOutputCallbackRecord cb = {
			.decompressionOutputCallback = venus_vt_sw_output_cb,
			.decompressionOutputRefCon = session,
		};
		VTDecompressionSessionRef sw = NULL;
		venus_vt_in_sw_create++;
		OSStatus st = vt_decomp_session_create(kCFAllocatorDefault, fmt, spec, dst_attrs, &cb, &sw);
		venus_vt_in_sw_create--;
		if (dst_attrs) {
			CFRelease(dst_attrs);
		}
		if (empty) {
			CFRelease(empty);
		}
		if (cf_fmt) {
			CFRelease(cf_fmt);
		}
		if (spec) {
			CFRelease(spec);
		}
		CFRelease(fmt);

		pthread_mutex_lock(&dec->lock);
		if (dec->invalidated || st != noErr || !sw) {
			if (sw) {
				pthread_mutex_unlock(&dec->lock);
				if (vt_decomp_session_invalidate) {
					vt_decomp_session_invalidate(sw);
				}
				CFRelease(sw);
				pthread_mutex_lock(&dec->lock);
			}
			return dec->invalidated ? kVTInvalidSessionErr : (st != noErr ? st : kVTVideoDecoderMalfunctionErr);
		}
		if (dec->sw_session) {
			pthread_mutex_unlock(&dec->lock);
			if (vt_decomp_session_invalidate) {
				vt_decomp_session_invalidate(sw);
			}
			CFRelease(sw);
			pthread_mutex_lock(&dec->lock);
		} else {
			dec->sw_session = sw;
		}
	}
	VTDecompressionSessionRef sw = dec->sw_session;
	CFRetain(sw);
	pthread_mutex_unlock(&dec->lock);
	OSStatus status = vt_decomp_session_decode_frame(sw, sample, decodeFlags, frameRef, infoFlagsOut);
	CFRelease(sw);
	pthread_mutex_lock(&dec->lock);
	return status;
}

static OSStatus
venus_vt_decode_evicted(struct HakiosVenusDecoder *dec, void *frameRef, CMSampleBufferRef sample, bool sync,
    VTDecodeFrameFlags decodeFlags, VTDecodeInfoFlags *infoFlagsOut)
{
	if (sync || dec->sw_session) {
		dec->handover_drops = 0;
		return venus_vt_decode_sw(dec, frameRef, sample, decodeFlags, infoFlagsOut);
	}
	if (dec->handover_drops++ == 0) {
		venus_vt_say("%ux%u: dropping frames until the next sync frame after losing the hw slot\n",
		    dec->width, dec->height);
	}
	void *session = dec->session;
	if (infoFlagsOut) {
		*infoFlagsOut |= kVTDecodeInfo_FrameDropped;
	}
	if (session && vt_decoder_session_emit_decoded_frame && frameRef) {
		pthread_mutex_unlock(&dec->lock);
		vt_decoder_session_emit_decoded_frame(session, frameRef, noErr, kVTDecodeInfo_FrameDropped, NULL);
		pthread_mutex_lock(&dec->lock);
	}
	return noErr;
}

static OSStatus
venus_vt_begin_session(void *decoder, void *session, CMVideoFormatDescriptionRef format)
{
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_decoder(decoder);
	if (!dec || !session || !format) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&dec->lock);
	if (dec->invalidated) {
		pthread_mutex_unlock(&dec->lock);
		return kVTInvalidSessionErr;
	}
	venus_vt_stop_thread(dec);
	venus_vt_pending_drain(dec, noErr, kVTDecodeInfo_FrameDropped);
	venus_vt_release_sw_session(dec, false);
	venus_vt_close_fd(dec);
	dec->evicted = false;
	dec->handover_drops = 0;

	FourCharCode subtype = CMFormatDescriptionGetMediaSubType(format);
	uint32_t codec = 0;
	if (subtype == kCMVideoCodecType_H264) {
		codec = VENUS_CODEC_H264;
	} else if (subtype == kCMVideoCodecType_HEVC || subtype == 'hev1') {
		codec = VENUS_CODEC_HEVC;
	} else {
		pthread_mutex_unlock(&dec->lock);
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	CMVideoDimensions dims = CMVideoFormatDescriptionGetDimensions(format);
	if (!venus_vt_format_is_supported(format, codec)) {
		venus_vt_say("%s %dx%d: format not supported\n", codec == VENUS_CODEC_H264 ? "H.264" : "HEVC",
		    dims.width, dims.height);
		pthread_mutex_unlock(&dec->lock);
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	if (dims.width <= 0 || dims.height <= 0) {
		pthread_mutex_unlock(&dec->lock);
		return kVTParameterErr;
	}
	if (!venus_dims_supported((uint32_t)dims.width, (uint32_t)dims.height)) {
		venus_vt_say("%s %dx%d: size not supported\n",
		    codec == VENUS_CODEC_H264 ? "H.264" : "HEVC", dims.width, dims.height);
		pthread_mutex_unlock(&dec->lock);
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	if (venus_is_tiny_thumbnail((uint32_t)dims.width, (uint32_t)dims.height)) {
		venus_vt_say("%s %dx%d: tiny thumbnail routed to software\n",
		    codec == VENUS_CODEC_H264 ? "H.264" : "HEVC", dims.width, dims.height);
		pthread_mutex_unlock(&dec->lock);
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}

	uint32_t width = (uint32_t)dims.width;
	uint32_t height = (uint32_t)dims.height;
	pthread_mutex_unlock(&dec->lock);

	struct venus_session_params params;
	size_t in_cap = 0, out_cap = 0;
	bool reused = false;
	int last_err = ENODEV;
	int fd = venus_vt_acquire_hw_fd(codec, width, height, true, &params, &in_cap, &out_cap, &reused, &last_err);
	if (fd < 0) {
		venus_vt_say("%s %ux%u: session not created (errno %d)\n",
		    codec == VENUS_CODEC_H264 ? "H.264" : "HEVC", width, height, last_err);
		if (last_err == ENOTSUP || last_err == ERANGE) {
			return kVTVideoDecoderUnsupportedDataFormatErr;
		}
		if (last_err == EBUSY || last_err == ENOENT || last_err == ENODEV) {
			return kVTVideoDecoderNotAvailableNowErr;
		}
		return kVTVideoDecoderMalfunctionErr;
	}

	uint8_t *in_buf = malloc(in_cap);
	uint8_t *out_buf = malloc(out_cap);
	if (!in_buf || !out_buf) {
		free(in_buf);
		free(out_buf);
		venus_vt_destroy_raw_fd(fd);
		return kVTAllocationFailedErr;
	}

	pthread_mutex_lock(&dec->lock);
	if (dec->invalidated) {
		pthread_mutex_unlock(&dec->lock);
		free(in_buf);
		free(out_buf);
		venus_vt_destroy_raw_fd(fd);
		return kVTInvalidSessionErr;
	}
	dec->session = session;
	dec->fd = fd;
	dec->codec = codec;
	dec->width = width;
	dec->height = height;
	dec->sent_config = false;
	dec->evicted = false;
	dec->in_buf = in_buf;
	dec->in_cap = in_cap;
	dec->out_buf = out_buf;
	dec->out_cap = out_cap;
	dec->format = (CMVideoFormatDescriptionRef)CFRetain(format);
	dec->dq_stop = false;
	dec->dq_pause = false;
	dec->dq_busy = false;
	if (pthread_create(&dec->dq_thread, NULL, venus_vt_dq_thread_main, dec) == 0) {
		dec->dq_started = true;
	}
	venus_vt_registry_update(dec, true, (uint64_t)width * (uint64_t)height, venus_vt_now_ns(), 0);
	venus_vt_set_session_pixel_buffer_attrs(session, dec->width, dec->height);
	venus_vt_say("%s %ux%u: session started%s\n", codec == VENUS_CODEC_H264 ? "H.264" : "HEVC",
	    dec->width, dec->height, reused ? " (reused warm slot)" : "");
	pthread_mutex_unlock(&dec->lock);
	return noErr;
}

static bool
sample_is_sync(CMSampleBufferRef sample)
{
	CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
	if (!attachments || CFArrayGetCount(attachments) == 0) {
		return true;
	}
	CFDictionaryRef dict = (CFDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
	if (!dict) {
		return true;
	}
	CFBooleanRef not_sync = (CFBooleanRef)CFDictionaryGetValue(dict, kCMSampleAttachmentKey_NotSync);
	return not_sync != kCFBooleanTrue;
}

static OSStatus
venus_vt_decode_frame(void *decoder, void *frameRef, CMSampleBufferRef sample,
    VTDecodeFrameFlags decodeFlags, VTDecodeInfoFlags *infoFlagsOut)
{
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_decoder(decoder);
	if (infoFlagsOut) {
		*infoFlagsOut = 0;
	}
	if (!dec || !sample) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&dec->lock);
	if (dec->invalidated) {
		pthread_mutex_unlock(&dec->lock);
		return kVTInvalidSessionErr;
	}
	bool sync = sample_is_sync(sample);
	if (dec->evicted && dec->fd < 0) {
		if (sync && dec->width && dec->height) {
			uint32_t codec = dec->codec;
			uint32_t width = dec->width;
			uint32_t height = dec->height;
			pthread_mutex_unlock(&dec->lock);
			struct venus_session_params params;
			size_t in_cap = 0, out_cap = 0;
			bool reused = false;
			int last_err = 0;
			int fd = venus_vt_acquire_hw_fd(codec, width, height, false, &params,
			    &in_cap, &out_cap, &reused, &last_err);
			uint8_t *in_buf = fd >= 0 ? malloc(in_cap) : NULL;
			uint8_t *out_buf = fd >= 0 ? malloc(out_cap) : NULL;
			if (fd >= 0 && (!in_buf || !out_buf)) {
				free(in_buf);
				free(out_buf);
				venus_vt_destroy_raw_fd(fd);
				fd = -1;
				in_buf = NULL;
				out_buf = NULL;
			}
			pthread_mutex_lock(&dec->lock);
			if (fd >= 0 && !dec->invalidated && dec->fd < 0) {
				venus_vt_release_sw_session(dec, true);
			}
			if (dec->invalidated) {
				pthread_mutex_unlock(&dec->lock);
				free(in_buf);
				free(out_buf);
				venus_vt_destroy_raw_fd(fd);
				return kVTInvalidSessionErr;
			}
			if (fd >= 0 && dec->fd < 0) {
				dec->fd = fd;
				dec->in_buf = in_buf;
				dec->in_cap = in_cap;
				dec->out_buf = out_buf;
				dec->out_cap = out_cap;
				dec->sent_config = false;
				dec->evicted = false;
				dec->dq_stop = false;
				dec->dq_pause = false;
				dec->dq_busy = false;
				if (!dec->dq_started && pthread_create(&dec->dq_thread, NULL, venus_vt_dq_thread_main, dec) == 0) {
					dec->dq_started = true;
				}
				venus_vt_registry_update(dec, true, (uint64_t)width * (uint64_t)height, venus_vt_now_ns(), dec->submitted);
				venus_vt_say("%ux%u: re-acquired hw slot after %u dropped frames\n", width, height,
				    dec->handover_drops);
				dec->handover_drops = 0;
			} else if (fd >= 0) {
				free(in_buf);
				free(out_buf);
				venus_vt_destroy_raw_fd(fd);
			}
		}
		if (dec->fd < 0) {
			OSStatus sw_status = venus_vt_decode_evicted(dec, frameRef, sample, sync, decodeFlags, infoFlagsOut);
			pthread_mutex_unlock(&dec->lock);
			return sw_status;
		}
	}
	if (dec->fd < 0 || !dec->in_buf || !dec->in_cap) {
		void *session = dec->session;
		pthread_mutex_unlock(&dec->lock);
		if (session && vt_decoder_session_emit_decoded_frame && frameRef) {
			vt_decoder_session_emit_decoded_frame(session, frameRef,
			    kVTVideoDecoderMalfunctionErr, 0, NULL);
			return noErr;
		}
		return kVTVideoDecoderMalfunctionErr;
	}
	bool include_ps = !dec->sent_config || sync;
	size_t written = 0;
	OSStatus status = noErr;
	for (;;) {
		status = dec->codec == VENUS_CODEC_HEVC ?
		    HakiosVTCopyHEVCAnnexB(sample, include_ps, dec->in_buf, dec->in_cap, &written) :
		    HakiosVTCopyH264AnnexB(sample, include_ps, dec->in_buf, dec->in_cap, &written);
		if (status != kVTAllocationFailedErr || dec->in_cap >= VENUS_MAX_FRAME_BYTES) {
			break;
		}
		size_t next_cap = dec->in_cap <= VENUS_MAX_FRAME_BYTES / 2 ? dec->in_cap * 2 : VENUS_MAX_FRAME_BYTES;
		uint8_t *grown = realloc(dec->in_buf, next_cap);
		if (!grown) {
			break;
		}
		dec->in_buf = grown;
		dec->in_cap = next_cap;
	}
	if (status != noErr || !written) {
		OSStatus err = status != noErr ? status : kVTVideoDecoderBadDataErr;
		if (dec->reported_errors++ < 4) {
			venus_vt_say("sample not converted to Annex B (%d, %zu bytes)\n", (int)status, written);
		}
		void *session = dec->session;
		pthread_mutex_unlock(&dec->lock);
		if (session && vt_decoder_session_emit_decoded_frame && frameRef) {
			vt_decoder_session_emit_decoded_frame(session, frameRef, err, 0, NULL);
			return noErr;
		}
		return err;
	}
	uint64_t cookie = ++dec->next_cookie;
	if (!cookie) {
		cookie = ++dec->next_cookie;
	}
	struct venus_decode_req req;
	memset(&req, 0, sizeof(req));
	req.input_addr = (uint64_t)(uintptr_t)dec->in_buf;
	req.input_bytes = (uint32_t)written;
	req.pts = (int64_t)cookie;
	if (sync) {
		req.flags |= VENUS_FRAME_FLAG_KEYFRAME;
	}
	bool drop = (decodeFlags & kVTDecodeFrame_DoNotOutputFrame) != 0;
	void *evicted = venus_vt_pending_push(dec, frameRef, cookie, drop);
	if (evicted && dec->session && vt_decoder_session_emit_decoded_frame) {
		void *session = dec->session;
		pthread_mutex_unlock(&dec->lock);
		vt_decoder_session_emit_decoded_frame(session, evicted, noErr,
		    kVTDecodeInfo_FrameDropped, NULL);
		pthread_mutex_lock(&dec->lock);
		if (dec->invalidated || dec->fd < 0) {
			pthread_mutex_unlock(&dec->lock);
			return noErr;
		}
	}

	bool submitted = false;
	OSStatus submit_err = kVTVideoDecoderMalfunctionErr;
	for (unsigned tries = 0; tries < 16; tries++) {
		if (venus_ioctl(dec->fd, VENUS_IOC_DECODE, &req) == 0) {
			dec->sent_config = true;
			submitted = true;
			venus_vt_registry_update(dec, true, (uint64_t)dec->width * (uint64_t)dec->height,
			    venus_vt_now_ns(), dec->submitted + 1);
			if (dec->submitted++ == 0) {
				char nals[96];
				size_t used = 0;
				unsigned profile = 0, level = 0;
				nals[0] = 0;
				for (size_t i = 0; i + 4 < written && used + 8 < sizeof(nals); i++) {
					if (dec->in_buf[i] || dec->in_buf[i + 1] || dec->in_buf[i + 2] != 1) {
						continue;
					}
					unsigned type = dec->codec == VENUS_CODEC_HEVC ? (dec->in_buf[i + 3] >> 1) & 0x3f :
					    dec->in_buf[i + 3] & 0x1f;
					if (dec->codec != VENUS_CODEC_HEVC && type == 7 && i + 6 < written && !profile) {
						profile = dec->in_buf[i + 4];
						level = dec->in_buf[i + 6];
					}
					int n = snprintf(nals + used, sizeof(nals) - used, "%s%u", used ? "," : "", type);
					if (n < 0) {
						break;
					}
					used += (size_t)n;
					i += 3;
				}
				venus_vt_say("first frame in: %zu bytes, %s, NAL types %s, profile %u level %u, head %02x%02x%02x%02x%02x%02x%02x%02x\n",
				    written, sync ? "sync" : "not sync", nals, profile, level, dec->in_buf[0], dec->in_buf[1],
				    dec->in_buf[2], dec->in_buf[3], dec->in_buf[4], dec->in_buf[5], dec->in_buf[6], dec->in_buf[7]);
			}
			break;
		}
		if (errno == ESTALE) {
			venus_vt_say("%ux%u: hw slot preempted externally on decode\n", dec->width, dec->height);
			venus_vt_close_hw_only(dec, false, false);
			dec->evicted = true;
			struct HakiosVenusPendingFrame pf;
			(void)venus_vt_pending_pop(dec, cookie, true, &pf);
			venus_vt_pending_drain(dec, noErr, kVTDecodeInfo_FrameDropped);
			OSStatus sw_status = venus_vt_decode_evicted(dec, frameRef, sample, sync, decodeFlags, infoFlagsOut);
			pthread_mutex_unlock(&dec->lock);
			return sw_status;
		}
		if (errno != EAGAIN && dec->reported_errors++ < 4) {
			venus_vt_say("decode submit failed (errno %d, %zu bytes)\n", errno, written);
		}
		if (errno == EMSGSIZE) {
			submit_err = kVTVideoDecoderBadDataErr;
			break;
		}
		if (errno != EAGAIN) {
			venus_vt_close_fd(dec);
			submit_err = kVTVideoDecoderMalfunctionErr;
			break;
		}
		bool drain_failed = false;
		for (unsigned j = 0; j < 32; j++) {
			bool timed_out = false;
			status = venus_vt_dequeue_one(dec, j == 0 ? 15 : 0, NULL, &timed_out);
			if (status != noErr) {
				submit_err = status;
				drain_failed = true;
				break;
			}
			if (timed_out) {
				break;
			}
		}
		if (drain_failed || dec->invalidated || dec->fd < 0) {
			break;
		}
	}
	if (!submitted) {
		struct HakiosVenusPendingFrame pf;
		void *emit_ref = NULL;
		void *session = dec->session;
		if (venus_vt_pending_pop(dec, cookie, true, &pf)) {
			emit_ref = pf.frame_ref;
		}
		if (dec->fd < 0) {
			venus_vt_pending_drain(dec, submit_err, 0);
		}
		pthread_mutex_unlock(&dec->lock);
		if (emit_ref && session && vt_decoder_session_emit_decoded_frame) {
			vt_decoder_session_emit_decoded_frame(session, emit_ref, submit_err, 0, NULL);
		}
		return noErr;
	}
	if (dec->dq_started) {
		pthread_cond_signal(&dec->dq_cond);
	}
	uint32_t poll_ms = dec->dq_started ? 0 : (dec->pending_count >= 4 ? 5 : 2);
	for (unsigned i = 0; i < 16 && dec->pending_count > 0 && dec->fd >= 0 && !dec->invalidated; i++) {
		bool timed_out = false;
		OSStatus dq_status = venus_vt_dequeue_one(dec, i == 0 ? poll_ms : 0, NULL, &timed_out);
		if (dq_status != noErr || timed_out) {
			break;
		}
	}
	pthread_mutex_unlock(&dec->lock);
	return noErr;
}

static Boolean
venus_vt_can_accept_format(void *decoder, CMVideoFormatDescriptionRef newFormat)
{
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_decoder(decoder);
	if (!dec || !newFormat) {
		return false;
	}
	pthread_mutex_lock(&dec->lock);
	Boolean ok = !dec->invalidated && dec->format && CFEqual(dec->format, newFormat);
	pthread_mutex_unlock(&dec->lock);
	return ok;
}

static void
venus_vt_wait_pending(struct HakiosVenusDecoder *dec)
{
	unsigned timeouts = 0;

	for (unsigned i = 0; i < 64 && dec->pending_count > 0 && dec->fd >= 0 && !dec->invalidated; i++) {
		bool eos = false, timed_out = false;

		if (venus_vt_dequeue_one(dec, 200, &eos, &timed_out) != noErr || eos) {
			return;
		}
		if (!timed_out) {
			timeouts = 0;
		} else if (++timeouts >= 2) {
			return;
		}
	}
}

static OSStatus
venus_vt_finish_delayed_frames(void *decoder)
{
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_decoder(decoder);
	if (!dec) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&dec->lock);
	if (dec->invalidated) {
		pthread_mutex_unlock(&dec->lock);
		return kVTInvalidSessionErr;
	}
	if (dec->sw_session && vt_decomp_session_wait_async) {
		VTDecompressionSessionRef sw = dec->sw_session;
		CFRetain(sw);
		pthread_mutex_unlock(&dec->lock);
		(void)vt_decomp_session_wait_async(sw);
		CFRelease(sw);
		pthread_mutex_lock(&dec->lock);
	}
	if (dec->dq_started) {
		dec->dq_pause = true;
		pthread_cond_broadcast(&dec->dq_cond);
		while (dec->dq_busy) {
			pthread_cond_wait(&dec->dq_idle_cond, &dec->lock);
		}
	}
	/*
	 * Frames come out in decoding order, so nothing is held back and waiting is enough. The next frame need not be
	 * a key frame (Photos asks for this after the first one): draining and flushing would forget what it refers to.
	 */
	venus_vt_wait_pending(dec);
	if (dec->pending_count > 0 && dec->fd >= 0 && !dec->invalidated) {
		if (venus_ioctl(dec->fd, VENUS_IOC_DRAIN, NULL) < 0) {
			venus_vt_close_fd(dec);
		} else {
			venus_vt_wait_pending(dec);
		}
		if (dec->fd >= 0 && !dec->invalidated) {
			if (venus_ioctl(dec->fd, VENUS_IOC_FLUSH, NULL) < 0) {
				venus_vt_close_fd(dec);
			} else {
				dec->sent_config = false;
			}
		}
	}
	venus_vt_pending_drain(dec, noErr, kVTDecodeInfo_FrameDropped);
	if (dec->dq_started) {
		dec->dq_pause = false;
		pthread_cond_broadcast(&dec->dq_cond);
	}
	pthread_mutex_unlock(&dec->lock);
	return noErr;
}

static void
venus_vt_invalidate(void *cm_obj)
{
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_cm(cm_obj);
	if (!dec || !dec->lock_init) {
		return;
	}
	pthread_mutex_lock(&dec->lock);
	if (!dec->invalidated) {
		dec->invalidated = true;
		venus_vt_registry_remove(dec, false);
		venus_vt_stop_thread(dec);
		venus_vt_pending_drain(dec, kVTInvalidSessionErr, 0);
		venus_vt_release_sw_session(dec, false);
		venus_vt_close_fd_ex(dec, true, true);
		dec->session = NULL;
	}
	pthread_mutex_unlock(&dec->lock);
}

static void
venus_vt_finalize(void *cm_obj)
{
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_cm(cm_obj);
	if (!dec) {
		return;
	}
	venus_vt_invalidate(cm_obj);
	venus_vt_registry_remove(dec, true);
	if (dec->lock_init) {
		pthread_mutex_lock(&dec->lock);
		venus_vt_stop_thread(dec);
		pthread_mutex_unlock(&dec->lock);
		pthread_cond_destroy(&dec->dq_idle_cond);
		pthread_cond_destroy(&dec->dq_cond);
		pthread_mutex_destroy(&dec->lock);
		dec->lock_init = false;
	}
}

static CFStringRef
venus_vt_copy_debug_description(void *cm_obj)
{
	(void)cm_obj;
	return (CFStringRef)CFRetain(CFSTR("HakiosVenusDecoder"));
}

static const struct HakiosCMBaseClass venus_vt_base_class = {
	.version = 1,
	.derivedStorageSize = sizeof(struct HakiosVenusDecoder),
	.equal = NULL,
	.invalidate = venus_vt_invalidate,
	.finalize = venus_vt_finalize,
	.copyDebugDescription = venus_vt_copy_debug_description,
	.copyProperty = NULL,
	.setProperty = NULL,
};

static const struct HakiosVTVideoDecoderClass venus_vt_decoder_class = {
	.version = 2,
	.beginSession = venus_vt_begin_session,
	.decodeFrame = venus_vt_decode_frame,
	.copySupportedPropertyDictionary = NULL,
	.setProperties = NULL,
	.copySerializableProperties = NULL,
	.canAcceptFormatDescription = venus_vt_can_accept_format,
	.finishDelayedFrames = venus_vt_finish_delayed_frames,
};

static const struct HakiosCMBaseVTable venus_vt_vtable = {
	.version = 0,
	.baseClass = &venus_vt_base_class,
	.derivedClass = &venus_vt_decoder_class,
};

static OSStatus
HakiosVenusDecoder_CreateInstance(CMVideoCodecType codecType, CFAllocatorRef allocator,
    void **videoDecoderOut)
{
	if (!videoDecoderOut) {
		return kVTParameterErr;
	}
	*videoDecoderOut = NULL;
	venus_vt_say("asked for a %c%c%c%c decoder%s\n", codecType >> 24, codecType >> 16 & 0xff, codecType >> 8 & 0xff,
	    codecType & 0xff, venus_vt_in_sw_create > 0 ? " (software wanted)" : "");
	if (venus_vt_in_sw_create > 0) {
		return kVTVideoDecoderNotAvailableNowErr;
	}
	if (!cm_derived_object_create || !cm_base_object_get_derived_storage ||
	    !vt_video_decoder_get_class_id || !vt_video_decoder_get_cm_base_object ||
	    !vt_decoder_session_emit_decoded_frame) {
		return kVTVideoDecoderNotAvailableNowErr;
	}
	void *obj = NULL;
	OSStatus status = cm_derived_object_create(allocator, &venus_vt_vtable,
	    vt_video_decoder_get_class_id(), &obj);
	if (status != noErr || !obj) {
		return status != noErr ? status : kVTAllocationFailedErr;
	}
	struct HakiosVenusDecoder *dec = venus_vt_storage_from_cm(obj);
	if (!dec) {
		CFRelease(obj);
		return kVTAllocationFailedErr;
	}
	memset(dec, 0, sizeof(*dec));
	dec->fd = -1;
	dec->codec_type = codecType;
	if (pthread_mutex_init(&dec->lock, NULL) != 0) {
		CFRelease(obj);
		return kVTAllocationFailedErr;
	}
	if (pthread_cond_init(&dec->dq_cond, NULL) != 0) {
		pthread_mutex_destroy(&dec->lock);
		CFRelease(obj);
		return kVTAllocationFailedErr;
	}
	if (pthread_cond_init(&dec->dq_idle_cond, NULL) != 0) {
		pthread_cond_destroy(&dec->dq_cond);
		pthread_mutex_destroy(&dec->lock);
		CFRelease(obj);
		return kVTAllocationFailedErr;
	}
	dec->lock_init = true;
	venus_vt_registry_add(dec);
	*videoDecoderOut = obj;
	return noErr;
}

void
HakiosVTRegisterVenusDecoder(void)
{
	if (access(HAKIOS_VENUS_DEVICE, R_OK | W_OK) != 0) {
		venus_vt_say("%s not accessible (errno %d); decoder not registered\n", HAKIOS_VENUS_DEVICE, errno);
		return;
	}
	void *vt = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW | RTLD_GLOBAL);
	void *cm = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_NOW | RTLD_GLOBAL);
	if (!vt || !cm) {
		return;
	}
	OSStatus (*register_decoder)(uint32_t, CFDictionaryRef, void *) =
	    dlsym(vt, "VTRegisterVideoDecoderWithInfo");
	cm_derived_object_create = dlsym(cm, "CMDerivedObjectCreate");
	cm_base_object_get_derived_storage = dlsym(cm, "CMBaseObjectGetDerivedStorage");
	vt_video_decoder_get_class_id = dlsym(vt, "VTVideoDecoderGetClassID");
	vt_video_decoder_get_cm_base_object = dlsym(vt, "VTVideoDecoderGetCMBaseObject");
	vt_decoder_session_emit_decoded_frame = dlsym(vt, "VTDecoderSessionEmitDecodedFrame");
	vt_decoder_session_set_pixel_buffer_attrs = dlsym(vt, "VTDecoderSessionSetPixelBufferAttributes");
	vt_decomp_session_create = dlsym(vt, "VTDecompressionSessionCreate");
	vt_decomp_session_decode_frame = dlsym(vt, "VTDecompressionSessionDecodeFrame");
	vt_decomp_session_wait_async = dlsym(vt, "VTDecompressionSessionWaitForAsynchronousFrames");
	vt_decomp_session_invalidate = dlsym(vt, "VTDecompressionSessionInvalidate");
	if (!register_decoder || !cm_derived_object_create || !cm_base_object_get_derived_storage ||
	    !vt_video_decoder_get_class_id || !vt_video_decoder_get_cm_base_object ||
	    !vt_decoder_session_emit_decoded_frame) {
		venus_vt_say("VideoToolbox or CoreMedia symbols missing; decoder not registered\n");
		return;
	}
	const CFStringRef *rating_key = dlsym(vt, "kVTVideoDecoderInfo_Rating");
	const CFStringRef *hardware_key = dlsym(vt, "kVTVideoDecoder_IsHardwareAccelerated");
	const int32_t first = 1000;
	CFNumberRef rating = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &first);
	const void *keys[] = {
		CFSTR("DecoderID"),
		CFSTR("DecoderName"),
		hardware_key != NULL ? *hardware_key : CFSTR("VTIsHardwareAccelerated"),
		rating_key != NULL ? *rating_key : NULL,
	};
	const void *values[] = {
		CFSTR("com.hakios.videotoolbox.videodecoder.venus"),
		CFSTR("Qualcomm Venus HW Video Decoder"),
		kCFBooleanTrue,
		rating,
	};
	CFDictionaryRef info = CFDictionaryCreate(kCFAllocatorDefault, keys, values, keys[3] != NULL && rating != NULL ? 4 : 3,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (rating != NULL) {
		CFRelease(rating);
	}
	if (!info) {
		return;
	}
	const uint32_t codecs[] = { 'avc1', 'hvc1', 'hev1' };
	OSStatus results[sizeof(codecs) / sizeof(codecs[0])];
	for (size_t i = 0; i < sizeof(codecs) / sizeof(codecs[0]); i++) {
		results[i] = register_decoder(codecs[i], info, (void *)(uintptr_t)HakiosVenusDecoder_CreateInstance);
	}
	venus_vt_say("registered for avc1 (%d), hvc1 (%d), hev1 (%d)\n", (int)results[0], (int)results[1],
	    (int)results[2]);
	CFRelease(info);
}

/* mediaplaybackd writes the screen recordings, replayd only looks whether there is an encoder */
static bool
venus_vt_encodes(const char *prog)
{
	return prog != NULL && (strcmp(prog, "cameracaptured") == 0 || strcmp(prog, "mediaplaybackd") == 0 ||
	    strcmp(prog, "replayd") == 0);
}

__attribute__((constructor))
static void
hakios_venus_vt_constructor(void)
{
	const char *prog = getprogname();
	if (venus_vt_encodes(prog)) {
		HakiosVTRegisterVenusEncoder();
		return;
	}
	HakiosVTRegisterVenusDecoder();
}

struct HakiosVenusEncPending {
	uint64_t cookie;
	CMTime pts;
	CMTime duration;
	void *frame_ref;
};

struct HakiosVenusEncoder {
	pthread_mutex_t lock;
	int fd;
	uint32_t width;
	uint32_t height;
	uint32_t stride;
	uint32_t scanlines;
	uint32_t input_bytes;
	uint64_t next_cookie;
	bool draining;
	bool eos_seen;
	bool emitted_idr;
	bool has_last_pts;
	CMTime last_pts;
	uint8_t *in_buf;
	size_t in_cap;
	uint8_t *out_buf;
	size_t out_cap;
	uint8_t *avcc_buf;
	size_t avcc_cap;
	uint8_t *sps;
	size_t sps_len;
	uint8_t *pps;
	size_t pps_len;
	CMVideoFormatDescriptionRef format;
	struct HakiosVenusEncPending pending[VENUS_MAX_PENDING_FRAMES];
	size_t pending_count;
};

static void *
venus_enc_pending_push(struct HakiosVenusEncoder *enc, uint64_t cookie, CMTime pts,
    CMTime duration, void *frame_ref)
{
	void *evicted = NULL;
	if (enc->pending_count >= VENUS_MAX_PENDING_FRAMES) {
		evicted = enc->pending[0].frame_ref;
		memmove(&enc->pending[0], &enc->pending[1],
		    (enc->pending_count - 1) * sizeof(enc->pending[0]));
		enc->pending_count--;
	}
	enc->pending[enc->pending_count++] = (struct HakiosVenusEncPending) {
		.cookie = cookie,
		.pts = pts,
		.duration = duration,
		.frame_ref = frame_ref,
	};
	return evicted;
}

static size_t
venus_enc_take_pending(struct HakiosVenusEncoder *enc, void **refs_out, size_t refs_cap)
{
	if (!enc) {
		return 0;
	}
	pthread_mutex_lock(&enc->lock);
	size_t n = 0;
	for (size_t i = 0; i < enc->pending_count; i++) {
		if (enc->pending[i].frame_ref && refs_out && n < refs_cap) {
			refs_out[n++] = enc->pending[i].frame_ref;
		}
	}
	enc->pending_count = 0;
	pthread_mutex_unlock(&enc->lock);
	return n;
}

static bool
venus_enc_pending_pop(struct HakiosVenusEncoder *enc, uint64_t cookie, bool exact_only,
    struct HakiosVenusEncPending *out)
{
	if (!enc->pending_count) {
		return false;
	}
	size_t idx = enc->pending_count;
	for (size_t i = 0; i < enc->pending_count; i++) {
		if (enc->pending[i].cookie == cookie) {
			idx = i;
			break;
		}
	}
	if (idx == enc->pending_count) {
		if (exact_only) {
			return false;
		}
		idx = 0;
	}
	if (out) {
		*out = enc->pending[idx];
	}
	if (idx + 1 < enc->pending_count) {
		memmove(&enc->pending[idx], &enc->pending[idx + 1],
		    (enc->pending_count - idx - 1) * sizeof(enc->pending[0]));
	}
	enc->pending_count--;
	return true;
}

static OSStatus
venus_enc_update_ps(struct HakiosVenusEncoder *enc, const uint8_t *sps, size_t sps_len,
    const uint8_t *pps, size_t pps_len)
{
	bool changed = false;
	if (sps && sps_len) {
		if (!enc->sps || enc->sps_len != sps_len || memcmp(enc->sps, sps, sps_len) != 0) {
			uint8_t *copy = malloc(sps_len);
			if (!copy) {
				return kVTAllocationFailedErr;
			}
			memcpy(copy, sps, sps_len);
			free(enc->sps);
			enc->sps = copy;
			enc->sps_len = sps_len;
			changed = true;
		}
	}
	if (pps && pps_len) {
		if (!enc->pps || enc->pps_len != pps_len || memcmp(enc->pps, pps, pps_len) != 0) {
			uint8_t *copy = malloc(pps_len);
			if (!copy) {
				return kVTAllocationFailedErr;
			}
			memcpy(copy, pps, pps_len);
			free(enc->pps);
			enc->pps = copy;
			enc->pps_len = pps_len;
			changed = true;
		}
	}
	if (enc->sps && enc->pps && (changed || !enc->format)) {
		const uint8_t *ps_ptrs[2] = { enc->sps, enc->pps };
		const size_t ps_sizes[2] = { enc->sps_len, enc->pps_len };
		CMVideoFormatDescriptionRef fmt = NULL;
		OSStatus st = CMVideoFormatDescriptionCreateFromH264ParameterSets(
		    kCFAllocatorDefault, 2, ps_ptrs, ps_sizes, 4, &fmt);
		if (st != noErr || !fmt) {
			return st != noErr ? st : kVTAllocationFailedErr;
		}
		if (enc->format) {
			CFRelease(enc->format);
		}
		enc->format = fmt;
	}
	return noErr;
}

static OSStatus
copy_pixel_buffer_to_nv12(CVPixelBufferRef pixel_buffer, uint32_t width, uint32_t height,
    uint32_t stride, uint32_t scanlines, uint8_t *dst, size_t dst_cap)
{
	OSType fmt = CVPixelBufferGetPixelFormatType(pixel_buffer);
	if (fmt != kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange &&
	    fmt != kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) {
		return kVTPixelTransferNotSupportedErr;
	}
	if (!CVPixelBufferIsPlanar(pixel_buffer) || CVPixelBufferGetPlaneCount(pixel_buffer) < 2 ||
	    CVPixelBufferGetWidth(pixel_buffer) != width ||
	    CVPixelBufferGetHeight(pixel_buffer) != height ||
	    CVPixelBufferGetHeightOfPlane(pixel_buffer, 1) < ((size_t)height + 1u) / 2u) {
		return kVTParameterErr;
	}
	CVReturn cv_status = CVPixelBufferLockBaseAddress(pixel_buffer, kCVPixelBufferLock_ReadOnly);
	if (cv_status != kCVReturnSuccess) {
		return cv_status;
	}
	const uint8_t *src_y = CVPixelBufferGetBaseAddressOfPlane(pixel_buffer, 0);
	const uint8_t *src_uv = CVPixelBufferGetBaseAddressOfPlane(pixel_buffer, 1);
	size_t src_y_stride = CVPixelBufferGetBytesPerRowOfPlane(pixel_buffer, 0);
	size_t src_uv_stride = CVPixelBufferGetBytesPerRowOfPlane(pixel_buffer, 1);
	bool ok = venus_pack_nv12(src_y, src_y_stride, src_uv, src_uv_stride,
	    width, height, stride, scanlines, dst, dst_cap);
	CVPixelBufferUnlockBaseAddress(pixel_buffer, kCVPixelBufferLock_ReadOnly);
	return ok ? noErr : kVTParameterErr;
}

static OSStatus
venus_enc_annexb_to_sample(struct HakiosVenusEncoder *enc, const uint8_t *annexb, size_t len,
    const struct venus_annexb_scan *scan, CMTime pts, CMTime duration,
    CMSampleBufferRef *sample_out)
{
	if (!enc->format || !scan->avcc_bytes) {
		return noErr;
	}
	if (scan->avcc_bytes > enc->avcc_cap) {
		uint8_t *grown = realloc(enc->avcc_buf, scan->avcc_bytes);
		if (!grown) {
			return kVTAllocationFailedErr;
		}
		enc->avcc_buf = grown;
		enc->avcc_cap = scan->avcc_bytes;
	}
	size_t out_off = 0;
	if (!venus_annexb_to_avcc(annexb, len, enc->avcc_buf, enc->avcc_cap, &out_off) || !out_off) {
		return kVTVideoEncoderMalfunctionErr;
	}
	CMBlockBufferRef block = NULL;
	OSStatus status = CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, NULL,
	    out_off, kCFAllocatorDefault, NULL, 0, out_off, 0, &block);
	if (status != noErr || !block) {
		return status != noErr ? status : kVTAllocationFailedErr;
	}
	status = CMBlockBufferReplaceDataBytes(enc->avcc_buf, block, 0, out_off);
	if (status != noErr) {
		CFRelease(block);
		return status;
	}
	CMSampleTimingInfo timing = {
		.duration = duration,
		.presentationTimeStamp = pts,
		.decodeTimeStamp = kCMTimeInvalid,
	};
	size_t sample_size = out_off;
	CMSampleBufferRef sample = NULL;
	status = CMSampleBufferCreateReady(kCFAllocatorDefault, block, enc->format,
	    1, 1, &timing, 1, &sample_size, &sample);
	CFRelease(block);
	if (status != noErr || !sample) {
		return status != noErr ? status : kVTAllocationFailedErr;
	}
	bool is_sync = scan->has_idr;
	CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, true);
	if (attachments && CFArrayGetCount(attachments) > 0) {
		CFMutableDictionaryRef dict = (CFMutableDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
		if (dict) {
			CFDictionarySetValue(dict, kCMSampleAttachmentKey_DependsOnOthers,
			    is_sync ? kCFBooleanFalse : kCFBooleanTrue);
			if (!is_sync) {
				CFDictionarySetValue(dict, kCMSampleAttachmentKey_NotSync, kCFBooleanTrue);
			}
		}
	}
	*sample_out = sample;
	return noErr;
}

static void
venus_enc_record_drop(void *frame_ref, void **dropped_refs, size_t dropped_cap, size_t *dropped_count)
{
	if (frame_ref && dropped_refs && dropped_count && *dropped_count < dropped_cap) {
		dropped_refs[(*dropped_count)++] = frame_ref;
	}
}

static CMTime
venus_enc_next_monotonic_pts(CMTime last_pts)
{
	CMTimeScale scale = last_pts.timescale > 0 ? last_pts.timescale : 1000000;
	return CMTimeAdd(last_pts, CMTimeMake(1, scale));
}

static OSStatus
venus_enc_dequeue_sample(struct HakiosVenusEncoder *enc, uint32_t timeout_ms,
    CMTime fallback_pts, CMTime fallback_duration, bool *got_eos, CMSampleBufferRef *sample_out,
    void **frame_ref_out, void **dropped_refs, size_t dropped_cap, size_t *dropped_count)
{
	if (got_eos) {
		*got_eos = false;
	}
	if (frame_ref_out) {
		*frame_ref_out = NULL;
	}
	for (unsigned step = 0; step < 8; step++) {
		struct venus_enc_dequeue_req dq;
		memset(&dq, 0, sizeof(dq));
		dq.output_addr = (uint64_t)(uintptr_t)enc->out_buf;
		dq.output_capacity = (uint32_t)enc->out_cap;
		dq.timeout_ms = step == 0 ? timeout_ms : 200;
		for (unsigned attempt = 0;; attempt++) {
			if (venus_ioctl(enc->fd, VENUS_IOC_ENC_DEQUEUE, &dq) < 0) {
				return errno == EAGAIN ? noErr : kVTVideoEncoderMalfunctionErr;
			}
			if (!(dq.flags & VENUS_FRAME_FLAG_RESIZE)) {
				break;
			}
			if (attempt || dq.output_bytes <= enc->out_cap || dq.output_bytes > VENUS_MAX_FRAME_BYTES) {
				return kVTVideoEncoderMalfunctionErr;
			}
			uint8_t *grown = realloc(enc->out_buf, dq.output_bytes);
			if (!grown) {
				return kVTAllocationFailedErr;
			}
			enc->out_buf = grown;
			enc->out_cap = dq.output_bytes;
			dq.output_addr = (uint64_t)(uintptr_t)enc->out_buf;
			dq.output_capacity = (uint32_t)enc->out_cap;
			dq.timeout_ms = 0;
		}
		if (dq.flags & VENUS_FRAME_FLAG_EOS) {
			enc->eos_seen = true;
			if (got_eos) {
				*got_eos = true;
			}
		}
		if (dq.flags & VENUS_FRAME_FLAG_DROP) {
			struct HakiosVenusEncPending pf;
			if (dq.pts && venus_enc_pending_pop(enc, (uint64_t)dq.pts, true, &pf)) {
				venus_enc_record_drop(pf.frame_ref, dropped_refs, dropped_cap, dropped_count);
			}
			if (dq.flags & VENUS_FRAME_FLAG_EOS) {
				return noErr;
			}
			continue;
		}
		if (!dq.output_bytes) {
			return noErr;
		}
		struct venus_annexb_scan scan;
		venus_annexb_scan_nals(enc->out_buf, dq.output_bytes, &scan);
		OSStatus status = venus_enc_update_ps(enc, scan.sps, scan.sps_len, scan.pps, scan.pps_len);
		if (status != noErr) {
			return status;
		}
		if (!scan.avcc_bytes || !scan.has_vcl) {
			if (dq.flags & VENUS_FRAME_FLAG_EOS) {
				return noErr;
			}
			continue;
		}
		CMTime sample_pts = fallback_pts;
		CMTime sample_dur = fallback_duration;
		void *emit_ref = NULL;
		struct HakiosVenusEncPending pf;
		if (venus_enc_pending_pop(enc, (uint64_t)dq.pts, false, &pf)) {
			sample_pts = pf.pts;
			sample_dur = pf.duration;
			emit_ref = pf.frame_ref;
		}
		if (!enc->format || (!enc->emitted_idr && !scan.has_idr)) {
			venus_enc_record_drop(emit_ref, dropped_refs, dropped_cap, dropped_count);
			if (dq.flags & VENUS_FRAME_FLAG_EOS) {
				return noErr;
			}
			continue;
		}
		if (!CMTIME_IS_VALID(sample_pts)) {
			if (!enc->has_last_pts) {
				venus_enc_record_drop(emit_ref, dropped_refs, dropped_cap, dropped_count);
				if (dq.flags & VENUS_FRAME_FLAG_EOS) {
					return noErr;
				}
				continue;
			}
			sample_pts = venus_enc_next_monotonic_pts(enc->last_pts);
		} else if (enc->has_last_pts && CMTimeCompare(sample_pts, enc->last_pts) <= 0) {
			sample_pts = venus_enc_next_monotonic_pts(enc->last_pts);
		}
		status = venus_enc_annexb_to_sample(enc, enc->out_buf, dq.output_bytes, &scan,
		    sample_pts, sample_dur, sample_out);
		if (status != noErr) {
			venus_enc_record_drop(emit_ref, dropped_refs, dropped_cap, dropped_count);
			return status;
		}
		if (*sample_out) {
			if (scan.has_idr) {
				enc->emitted_idr = true;
			}
			enc->last_pts = sample_pts;
			enc->has_last_pts = true;
			if (frame_ref_out) {
				*frame_ref_out = emit_ref;
			}
		} else {
			venus_enc_record_drop(emit_ref, dropped_refs, dropped_cap, dropped_count);
		}
		return noErr;
	}
	return noErr;
}

OSStatus
HakiosVenusEncoderCreate(uint32_t width, uint32_t height, uint32_t fps,
    uint32_t bitrate, uint32_t profile, uint32_t keyframe_interval,
    struct HakiosVenusEncoder **encoder_out)
{
	if (!encoder_out || !width || !height) {
		return kVTParameterErr;
	}
	*encoder_out = NULL;
	if (!venus_dims_supported(width, height)) {
		return kVTVideoEncoderNotAvailableNowErr;
	}
	int fd = -1;
	int last_err = ENODEV;
	struct venus_enc_params params;
	memset(&params, 0, sizeof(params));
	for (unsigned retry = 0; retry < 4 && fd < 0; retry++) {
		if (retry > 0) {
			usleep(15000);
		}
		bool saw_busy = false;
		for (unsigned slot = 0; slot < HAKIOS_VENUS_MAX_SESSIONS; slot++) {
			char path[64];
			venus_slot_path(slot, path, sizeof(path));
			int cand = open(path, O_RDWR | O_CLOEXEC);
			if (cand < 0) {
				if (slot == 0) {
					last_err = errno;
				}
				continue;
			}
			memset(&params, 0, sizeof(params));
			params.codec = VENUS_CODEC_H264;
			params.width = width;
			params.height = height;
			params.fps = fps;
			params.bitrate = bitrate;
			params.profile = profile;
			params.keyframe_interval = keyframe_interval;
			if (venus_ioctl(cand, VENUS_IOC_ENC_CREATE, &params) == 0) {
				fd = cand;
				break;
			}
			int err = errno;
			close(cand);
			last_err = err;
			if (err == EBUSY) {
				saw_busy = true;
				continue;
			}
			break;
		}
		if (!saw_busy) {
			break;
		}
	}
	if (fd < 0) {
		if (last_err == EBUSY || last_err == ENOTSUP || last_err == ERANGE ||
		    last_err == ENOENT || last_err == ENODEV) {
			return kVTVideoEncoderNotAvailableNowErr;
		}
		return kVTVideoEncoderMalfunctionErr;
	}
	struct HakiosVenusEncoder *enc = calloc(1, sizeof(*enc));
	if (!enc) {
		(void)venus_ioctl(fd, VENUS_IOC_ENC_DESTROY, NULL);
		close(fd);
		return kVTAllocationFailedErr;
	}
	size_t in_cap = params.min_input_bytes ? params.min_input_bytes :
	    ((size_t)params.input_stride * (size_t)params.input_scanlines * 3 / 2);
	size_t out_cap = params.min_output_bytes ? params.min_output_bytes : (512u * 1024u);
	enc->in_buf = malloc(in_cap);
	enc->out_buf = malloc(out_cap);
	if (!enc->in_buf || !enc->out_buf || pthread_mutex_init(&enc->lock, NULL) != 0) {
		free(enc->in_buf);
		free(enc->out_buf);
		free(enc);
		(void)venus_ioctl(fd, VENUS_IOC_ENC_DESTROY, NULL);
		close(fd);
		return kVTAllocationFailedErr;
	}
	enc->fd = fd;
	enc->width = width;
	enc->height = height;
	enc->stride = params.input_stride ? params.input_stride : ((width + 127u) & ~127u);
	enc->scanlines = params.input_scanlines ? params.input_scanlines : ((height + 31u) & ~31u);
	enc->input_bytes = (uint32_t)((size_t)enc->stride *
	    ((size_t)enc->scanlines + ((((size_t)height + 1u) / 2u + 15u) & ~(size_t)15u)));
	if (enc->input_bytes > in_cap) {
		enc->input_bytes = (uint32_t)in_cap;
	}
	enc->in_cap = in_cap;
	enc->out_cap = out_cap;
	*encoder_out = enc;
	return noErr;
}

static OSStatus
venus_enc_encode_pixel_buffer(struct HakiosVenusEncoder *enc,
    CVPixelBufferRef pixel_buffer, CMTime pts, CMTime duration, bool force_keyframe,
    void *frame_ref, bool *submitted_out, CMSampleBufferRef *sample_out, void **frame_ref_out,
    void **dropped_refs, size_t dropped_cap, size_t *dropped_count)
{
	if (submitted_out) {
		*submitted_out = false;
	}
	if (!enc || !pixel_buffer || !sample_out) {
		return kVTParameterErr;
	}
	*sample_out = NULL;
	if (frame_ref_out) {
		*frame_ref_out = NULL;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->fd < 0) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	OSStatus status = copy_pixel_buffer_to_nv12(pixel_buffer, enc->width, enc->height,
	    enc->stride, enc->scanlines, enc->in_buf, enc->in_cap);
	if (status != noErr) {
		pthread_mutex_unlock(&enc->lock);
		return status;
	}
	/* the firmware spends the bitrate by these times: microseconds, and never the same twice */
	const CMTime us = CMTIME_IS_NUMERIC(pts) ? CMTimeConvertScale(pts, 1000000, kCMTimeRoundingMethod_Default) : kCMTimeInvalid;
	uint64_t cookie = enc->next_cookie + 1;
	if (CMTIME_IS_NUMERIC(us) && us.value > 0 && (uint64_t)us.value > enc->next_cookie) {
		cookie = (uint64_t)us.value;
	}
	enc->next_cookie = cookie;
	struct venus_enc_req req;
	memset(&req, 0, sizeof(req));
	req.input_addr = (uint64_t)(uintptr_t)enc->in_buf;
	req.input_bytes = enc->input_bytes;
	req.pts = (int64_t)cookie;
	if (force_keyframe || !enc->emitted_idr) {
		req.flags |= VENUS_FRAME_FLAG_KEYFRAME;
	}
	if (venus_ioctl(enc->fd, VENUS_IOC_ENC_ENCODE, &req) < 0) {
		pthread_mutex_unlock(&enc->lock);
		return errno == EAGAIN ? kVTVideoEncoderNotAvailableNowErr : kVTVideoEncoderMalfunctionErr;
	}
	if (submitted_out) {
		*submitted_out = true;
	}
	enc->draining = false;
	enc->eos_seen = false;
	void *evicted = venus_enc_pending_push(enc, cookie, pts, duration, frame_ref);
	venus_enc_record_drop(evicted, dropped_refs, dropped_cap, dropped_count);
	status = venus_enc_dequeue_sample(enc, 200, pts, duration, NULL, sample_out,
	    frame_ref_out, dropped_refs, dropped_cap, dropped_count);
	pthread_mutex_unlock(&enc->lock);
	return status;
}

static OSStatus
venus_enc_dequeue_ready(struct HakiosVenusEncoder *enc, CMSampleBufferRef *sample_out,
    void **frame_ref_out, void **dropped_refs, size_t dropped_cap, size_t *dropped_count)
{
	if (!enc || !sample_out) {
		return kVTParameterErr;
	}
	*sample_out = NULL;
	if (frame_ref_out) {
		*frame_ref_out = NULL;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->fd < 0) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	OSStatus status = venus_enc_dequeue_sample(enc, 0, kCMTimeInvalid, kCMTimeInvalid, NULL,
	    sample_out, frame_ref_out, dropped_refs, dropped_cap, dropped_count);
	pthread_mutex_unlock(&enc->lock);
	return status;
}

OSStatus
HakiosVenusEncoderEncodePixelBuffer(struct HakiosVenusEncoder *enc,
    CVPixelBufferRef pixel_buffer, CMTime pts, CMTime duration, bool force_keyframe,
    CMSampleBufferRef *sample_out)
{
	return venus_enc_encode_pixel_buffer(enc, pixel_buffer, pts, duration, force_keyframe,
	    NULL, NULL, sample_out, NULL, NULL, 0, NULL);
}

static OSStatus
venus_enc_drain(struct HakiosVenusEncoder *enc, CMSampleBufferRef *sample_out,
    void **frame_ref_out, void **dropped_refs, size_t dropped_cap, size_t *dropped_count)
{
	if (!enc || !sample_out) {
		return kVTParameterErr;
	}
	*sample_out = NULL;
	if (frame_ref_out) {
		*frame_ref_out = NULL;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->fd < 0) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	if (!enc->draining && !enc->eos_seen) {
		struct venus_enc_req eos;
		memset(&eos, 0, sizeof(eos));
		eos.flags = VENUS_FRAME_FLAG_EOS;
		if (venus_ioctl(enc->fd, VENUS_IOC_ENC_ENCODE, &eos) < 0) {
			pthread_mutex_unlock(&enc->lock);
			return errno == EAGAIN ? kVTVideoEncoderNotAvailableNowErr : kVTVideoEncoderMalfunctionErr;
		}
		enc->draining = true;
	}
	if (enc->eos_seen) {
		pthread_mutex_unlock(&enc->lock);
		return noErr;
	}
	OSStatus status = venus_enc_dequeue_sample(enc, 500, kCMTimeInvalid, kCMTimeInvalid,
	    NULL, sample_out, frame_ref_out, dropped_refs, dropped_cap, dropped_count);
	pthread_mutex_unlock(&enc->lock);
	return status;
}

OSStatus
HakiosVenusEncoderDrain(struct HakiosVenusEncoder *enc, CMSampleBufferRef *sample_out)
{
	return venus_enc_drain(enc, sample_out, NULL, NULL, 0, NULL);
}

OSStatus
HakiosVenusEncoderFlush(struct HakiosVenusEncoder *enc)
{
	if (!enc) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&enc->lock);
	OSStatus status = noErr;
	if (enc->fd >= 0 && venus_ioctl(enc->fd, VENUS_IOC_ENC_FLUSH, NULL) < 0) {
		status = kVTVideoEncoderMalfunctionErr;
	} else {
		enc->pending_count = 0;
		enc->draining = false;
		enc->eos_seen = false;
		enc->emitted_idr = false;
		enc->has_last_pts = false;
	}
	pthread_mutex_unlock(&enc->lock);
	return status;
}

void
HakiosVenusEncoderDestroy(struct HakiosVenusEncoder *enc)
{
	if (!enc) {
		return;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->fd >= 0) {
		(void)venus_ioctl(enc->fd, VENUS_IOC_ENC_DESTROY, NULL);
		close(enc->fd);
		enc->fd = -1;
	}
	free(enc->in_buf);
	free(enc->out_buf);
	free(enc->avcc_buf);
	free(enc->sps);
	free(enc->pps);
	if (enc->format) {
		CFRelease(enc->format);
	}
	pthread_mutex_unlock(&enc->lock);
	pthread_mutex_destroy(&enc->lock);
	free(enc);
}

struct HakiosVTVideoEncoderClass {
	size_t version;
	OSStatus (*startSession)(void *encoder, void *session, CMVideoDimensions dimensions,
	    CFDictionaryRef sourceImageBufferAttributes);
	OSStatus (*encodeFrame)(void *encoder, void *frameRef, CVPixelBufferRef imageBuffer,
	    CMTime presentationTimeStamp, CMTime duration, CFDictionaryRef frameProperties,
	    VTEncodeInfoFlags *infoFlagsOut);
	OSStatus (*completeFrames)(void *encoder, CMTime completeUntilPresentationTimeStamp);
	OSStatus (*copySupportedPropertyDictionary)(void *encoder, CFDictionaryRef *dictOut);
	OSStatus (*setProperties)(void *encoder, CFDictionaryRef props);
	OSStatus (*copySerializableProperties)(void *encoder, CFDictionaryRef *propsOut);
};

#define VENUS_VT_ENC_MAGIC 0x56454e45u

struct HakiosVenusVTEncoder {
	uint32_t magic;
	void *session;
	struct HakiosVenusEncoder *hw;
	pthread_mutex_t lock;
	bool lock_init;
	bool invalidated;
	CMVideoCodecType codec_type;
	uint32_t width;
	uint32_t height;
	uint32_t fps;
	uint32_t bitrate;
	uint32_t profile;
	uint32_t keyframe_interval;
	bool real_time;
	CFStringRef profile_level;
	uint32_t submitted;
	uint32_t encoded;
	uint32_t reported_errors;
};

static const void *(*vt_video_encoder_get_class_id)(void);
static void *(*vt_video_encoder_get_cm_base_object)(void *);
static OSStatus (*vt_encoder_session_emit_encoded_frame)(void *, void *, OSStatus,
    VTEncodeInfoFlags, CMSampleBufferRef);
static OSStatus (*vt_encoder_session_set_pixel_buffer_attrs)(void *, CFDictionaryRef);

static struct HakiosVenusVTEncoder *
venus_vt_enc_storage_from_cm(void *cm_obj)
{
	if (!cm_obj || !cm_base_object_get_derived_storage) {
		return NULL;
	}
	struct HakiosVenusVTEncoder *enc =
	    (struct HakiosVenusVTEncoder *)cm_base_object_get_derived_storage(cm_obj);
	if (!enc || enc->magic != VENUS_VT_ENC_MAGIC || !enc->lock_init) {
		return NULL;
	}
	return enc;
}

static struct HakiosVenusVTEncoder *
venus_vt_enc_storage_from_encoder(void *encoder)
{
	if (!encoder || !vt_video_encoder_get_cm_base_object) {
		return NULL;
	}
	return venus_vt_enc_storage_from_cm(vt_video_encoder_get_cm_base_object(encoder));
}

static void
venus_vt_enc_emit_refs(void *session, void *const *refs, size_t count,
    OSStatus status, VTEncodeInfoFlags flags)
{
	if (!session || !vt_encoder_session_emit_encoded_frame) {
		return;
	}
	for (size_t i = 0; i < count; i++) {
		if (refs[i]) {
			vt_encoder_session_emit_encoded_frame(session, refs[i], status, flags, NULL);
		}
	}
}

static void
venus_vt_enc_pending_drain(struct HakiosVenusVTEncoder *enc, OSStatus status, VTEncodeInfoFlags flags)
{
	if (!enc || !enc->hw) {
		return;
	}
	void *refs[VENUS_MAX_PENDING_FRAMES];
	size_t count = venus_enc_take_pending(enc->hw, refs, VENUS_MAX_PENDING_FRAMES);
	if (!count) {
		return;
	}
	void *session = enc->session;
	pthread_mutex_unlock(&enc->lock);
	venus_vt_enc_emit_refs(session, refs, count, status, flags);
	pthread_mutex_lock(&enc->lock);
}

static void
venus_vt_enc_set_session_pixel_buffer_attrs(void *session, uint32_t width, uint32_t height)
{
	if (!session || !vt_encoder_session_set_pixel_buffer_attrs) {
		return;
	}
	int32_t fmt = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
	int32_t w = (int32_t)width;
	int32_t h = (int32_t)height;
	CFNumberRef cf_fmt = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &fmt);
	CFNumberRef cf_w = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &w);
	CFNumberRef cf_h = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &h);
	CFDictionaryRef empty = CFDictionaryCreate(kCFAllocatorDefault, NULL, NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (cf_fmt && cf_w && cf_h && empty) {
		const void *keys[] = {
			kCVPixelBufferPixelFormatTypeKey,
			kCVPixelBufferWidthKey,
			kCVPixelBufferHeightKey,
			kCVPixelBufferIOSurfacePropertiesKey,
		};
		const void *vals[] = { cf_fmt, cf_w, cf_h, empty };
		CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 4,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		if (attrs) {
			(void)vt_encoder_session_set_pixel_buffer_attrs(session, attrs);
			CFRelease(attrs);
		}
	}
	if (cf_fmt) {
		CFRelease(cf_fmt);
	}
	if (cf_w) {
		CFRelease(cf_w);
	}
	if (cf_h) {
		CFRelease(cf_h);
	}
	if (empty) {
		CFRelease(empty);
	}
}

static CFStringRef
venus_vt_enc_default_profile_level(uint32_t profile)
{
	if (profile == VENUS_ENC_PROFILE_BASELINE) {
		return kVTProfileLevel_H264_Baseline_AutoLevel;
	}
	if (profile == VENUS_ENC_PROFILE_MAIN) {
		return kVTProfileLevel_H264_Main_AutoLevel;
	}
	return kVTProfileLevel_H264_High_AutoLevel;
}

static OSStatus
venus_vt_enc_copy_property(void *cm_obj, CFStringRef key, CFAllocatorRef allocator, void *valueOut)
{
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_cm(cm_obj);
	if (!enc || !key || !valueOut || CFGetTypeID(key) != CFStringGetTypeID()) {
		return kVTParameterErr;
	}
	CFAllocatorRef alloc = allocator ? allocator : kCFAllocatorDefault;
	pthread_mutex_lock(&enc->lock);
	if (enc->invalidated) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	CFTypeRef val = NULL;
	OSStatus status = noErr;
	if (CFEqual(key, kVTCompressionPropertyKey_AverageBitRate)) {
		int32_t br = (int32_t)enc->bitrate;
		val = CFNumberCreate(alloc, kCFNumberSInt32Type, &br);
	} else if (CFEqual(key, kVTCompressionPropertyKey_ExpectedFrameRate)) {
		double fps = (double)enc->fps;
		val = CFNumberCreate(alloc, kCFNumberFloat64Type, &fps);
	} else if (CFEqual(key, kVTCompressionPropertyKey_MaxKeyFrameInterval)) {
		int32_t ki = (int32_t)enc->keyframe_interval;
		val = CFNumberCreate(alloc, kCFNumberSInt32Type, &ki);
	} else if (CFEqual(key, kVTCompressionPropertyKey_ProfileLevel)) {
		CFStringRef pl = enc->profile_level ? enc->profile_level :
		    venus_vt_enc_default_profile_level(enc->profile);
		val = CFRetain(pl);
	} else if (CFEqual(key, kVTCompressionPropertyKey_RealTime)) {
		val = CFRetain(enc->real_time ? kCFBooleanTrue : kCFBooleanFalse);
	} else if (CFEqual(key, kVTCompressionPropertyKey_AllowFrameReordering)) {
		val = CFRetain(kCFBooleanFalse);
	} else if (CFEqual(key, CFSTR("UsingHardwareAcceleratedVideoEncoder"))) {
		val = CFRetain(kCFBooleanTrue);
	} else {
		status = kVTPropertyNotSupportedErr;
	}
	pthread_mutex_unlock(&enc->lock);
	if (status != noErr) {
		return status;
	}
	if (!val) {
		return kVTAllocationFailedErr;
	}
	*(CFTypeRef *)valueOut = val;
	return noErr;
}

/* what AVAssetWriter sets on an encoder and this one has no use for: it refuses an encoder that does not name them */
static const struct {
	const char *name, *type;
} venus_vt_enc_accepted[] = {
	{ "DataRateLimits", "CFType" }, { "MaxKeyFrameIntervalDuration", "Number" }, { "H264EntropyMode", "Enumeration" },
	{ "Quality", "Number" }, { "ExpectedDuration", "Number" }, { "ColorPrimaries", "Enumeration" },
	{ "TransferFunction", "Enumeration" }, { "YCbCrMatrix", "Enumeration" }, { "ICCProfile", "CFType" },
	{ "PixelAspectRatio", "CFType" }, { "FieldCount", "Number" }, { "CleanAperture", "CFType" },
	{ "AllowTemporalCompression", "Boolean" }, { "PrioritizeEncodingSpeedOverQuality", "Boolean" },
	{ "EncoderUsage", "Number" },
};

static bool
venus_vt_enc_accepts(CFStringRef key)
{
	char name[64];

	if (!CFStringGetCString(key, name, sizeof(name), kCFStringEncodingUTF8)) {
		return false;
	}
	for (size_t i = 0; i < sizeof(venus_vt_enc_accepted) / sizeof(venus_vt_enc_accepted[0]); i++) {
		if (strcmp(name, venus_vt_enc_accepted[i].name) == 0) {
			return true;
		}
	}
	return false;
}

static OSStatus
venus_vt_enc_set_property(void *cm_obj, CFStringRef key, CFTypeRef value)
{
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_cm(cm_obj);
	if (!enc || !key || !value || CFGetTypeID(key) != CFStringGetTypeID()) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->invalidated) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	OSStatus status = noErr;
	if (CFEqual(key, kVTCompressionPropertyKey_AverageBitRate)) {
		if (CFGetTypeID(value) != CFNumberGetTypeID()) {
			status = kVTParameterErr;
		} else {
			int64_t br = 0;
			if (!CFNumberGetValue((CFNumberRef)value, kCFNumberSInt64Type, &br) || br <= 0) {
				status = kVTParameterErr;
			} else {
				if (br > 100000000) {
					br = 100000000;
				}
				enc->bitrate = (uint32_t)br;
			}
		}
	} else if (CFEqual(key, kVTCompressionPropertyKey_ExpectedFrameRate)) {
		if (CFGetTypeID(value) != CFNumberGetTypeID()) {
			status = kVTParameterErr;
		} else {
			double fps = 0.0;
			if (!CFNumberGetValue((CFNumberRef)value, kCFNumberFloat64Type, &fps) || fps <= 0.0) {
				status = kVTParameterErr;
			} else {
				uint32_t rounded = (uint32_t)(fps + 0.5);
				if (rounded < 1u) {
					rounded = 1u;
				} else if (rounded > 120u) {
					rounded = 120u;
				}
				enc->fps = rounded;
			}
		}
	} else if (CFEqual(key, kVTCompressionPropertyKey_MaxKeyFrameInterval)) {
		if (CFGetTypeID(value) != CFNumberGetTypeID()) {
			status = kVTParameterErr;
		} else {
			int32_t ki = 0;
			if (!CFNumberGetValue((CFNumberRef)value, kCFNumberSInt32Type, &ki) || ki < 0) {
				status = kVTParameterErr;
			} else {
				enc->keyframe_interval = (uint32_t)ki;
			}
		}
	} else if (CFEqual(key, kVTCompressionPropertyKey_ProfileLevel)) {
		if (CFGetTypeID(value) != CFStringGetTypeID()) {
			status = kVTParameterErr;
		} else {
			char buf[96];
			if (!CFStringGetCString((CFStringRef)value, buf, sizeof(buf), kCFStringEncodingUTF8)) {
				status = kVTParameterErr;
			} else {
				uint32_t prof = venus_h264_profile_from_level_name(buf);
				if (!prof) {
					status = kVTPropertyNotSupportedErr;
				} else {
					enc->profile = prof;
					if (enc->profile_level) {
						CFRelease(enc->profile_level);
					}
					enc->profile_level = (CFStringRef)CFRetain(value);
				}
			}
		}
	} else if (CFEqual(key, kVTCompressionPropertyKey_RealTime)) {
		if (CFGetTypeID(value) != CFBooleanGetTypeID()) {
			status = kVTParameterErr;
		} else {
			enc->real_time = CFBooleanGetValue((CFBooleanRef)value) ? true : false;
		}
	} else if (CFEqual(key, kVTCompressionPropertyKey_AllowFrameReordering)) {
		if (CFGetTypeID(value) != CFBooleanGetTypeID()) {
			status = kVTParameterErr;
		}
	} else if (CFEqual(key, CFSTR("MaxKeyFrameIntervalDuration"))) {
		if (CFGetTypeID(value) != CFNumberGetTypeID()) {
			status = kVTParameterErr;
		} else {
			double dur = 0.0;
			if (!CFNumberGetValue((CFNumberRef)value, kCFNumberFloat64Type, &dur) || dur < 0.0) {
				status = kVTParameterErr;
			} else if (dur > 0.0) {
				uint32_t ki = (uint32_t)(dur * (double)(enc->fps ? enc->fps : 30u) + 0.5);
				if (ki < 1u) {
					ki = 1u;
				}
				enc->keyframe_interval = ki;
			}
		}
	} else if (CFEqual(key, CFSTR("PrioritizeEncodingSpeedOverQuality"))) {
		if (CFGetTypeID(value) != CFBooleanGetTypeID()) {
			status = kVTParameterErr;
		}
	} else {
		char name[64] = "?";

		status = venus_vt_enc_accepts(key) ? noErr : kVTPropertyNotSupportedErr;
		if (status != noErr && enc->reported_errors++ < 8 && CFStringGetCString(key, name, sizeof(name), kCFStringEncodingUTF8)) {
			venus_vt_say("H.264 encoder: property %s is not known\n", name);
		}
	}
	pthread_mutex_unlock(&enc->lock);
	return status;
}

static CFDictionaryRef
venus_vt_make_prop_desc(CFStringRef type)
{
	const void *keys[] = {
		kVTPropertyTypeKey,
		kVTPropertyReadWriteStatusKey,
	};
	const void *vals[] = {
		type,
		kVTPropertyReadWriteStatus_ReadWrite,
	};
	return CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static OSStatus
venus_vt_enc_copy_supported_property_dictionary(void *encoder, CFDictionaryRef *dictOut)
{
	(void)encoder;
	if (!dictOut) {
		return kVTParameterErr;
	}
	*dictOut = NULL;
	CFDictionaryRef num_desc = venus_vt_make_prop_desc(kVTPropertyType_Number);
	CFDictionaryRef enum_desc = venus_vt_make_prop_desc(kVTPropertyType_Enumeration);
	CFDictionaryRef bool_desc = venus_vt_make_prop_desc(kVTPropertyType_Boolean);
	if (!num_desc || !enum_desc || !bool_desc) {
		if (num_desc) {
			CFRelease(num_desc);
		}
		if (enum_desc) {
			CFRelease(enum_desc);
		}
		if (bool_desc) {
			CFRelease(bool_desc);
		}
		return kVTAllocationFailedErr;
	}
	const void *keys[] = {
		kVTCompressionPropertyKey_AverageBitRate,
		kVTCompressionPropertyKey_ExpectedFrameRate,
		kVTCompressionPropertyKey_MaxKeyFrameInterval,
		kVTCompressionPropertyKey_ProfileLevel,
		kVTCompressionPropertyKey_RealTime,
		kVTCompressionPropertyKey_AllowFrameReordering,
	};
	const void *vals[] = {
		num_desc,
		num_desc,
		num_desc,
		enum_desc,
		bool_desc,
		bool_desc,
	};
	CFMutableDictionaryRef dict = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	for (size_t i = 0; dict && i < sizeof(keys) / sizeof(keys[0]); i++) {
		CFDictionarySetValue(dict, keys[i], vals[i]);
	}
	for (size_t i = 0; dict && i < sizeof(venus_vt_enc_accepted) / sizeof(venus_vt_enc_accepted[0]); i++) {
		CFStringRef name = CFStringCreateWithCString(NULL, venus_vt_enc_accepted[i].name, kCFStringEncodingUTF8);
		CFStringRef type = CFStringCreateWithCString(NULL, venus_vt_enc_accepted[i].type, kCFStringEncodingUTF8);
		CFDictionaryRef desc = type ? venus_vt_make_prop_desc(type) : NULL;

		if (name && desc) {
			CFDictionarySetValue(dict, name, desc);
		}
		if (name) {
			CFRelease(name);
		}
		if (type) {
			CFRelease(type);
		}
		if (desc) {
			CFRelease(desc);
		}
	}
	CFRelease(num_desc);
	CFRelease(enum_desc);
	CFRelease(bool_desc);
	if (!dict) {
		return kVTAllocationFailedErr;
	}
	*dictOut = dict;
	return noErr;
}

static OSStatus
venus_vt_enc_set_properties(void *encoder, CFDictionaryRef props)
{
	if (!encoder || !props || CFGetTypeID(props) != CFDictionaryGetTypeID() ||
	    !vt_video_encoder_get_cm_base_object) {
		return kVTParameterErr;
	}
	void *cm_obj = vt_video_encoder_get_cm_base_object(encoder);
	if (!cm_obj || !venus_vt_enc_storage_from_cm(cm_obj)) {
		return kVTParameterErr;
	}
	CFIndex count = CFDictionaryGetCount(props);
	if (count <= 0) {
		return noErr;
	}
	const void **keys = malloc((size_t)count * sizeof(*keys));
	const void **vals = malloc((size_t)count * sizeof(*vals));
	if (!keys || !vals) {
		free(keys);
		free(vals);
		return kVTAllocationFailedErr;
	}
	CFDictionaryGetKeysAndValues(props, keys, vals);
	OSStatus first_err = noErr;
	for (CFIndex i = 0; i < count; i++) {
		if (!keys[i] || !vals[i] || CFGetTypeID(keys[i]) != CFStringGetTypeID()) {
			continue;
		}
		OSStatus st = venus_vt_enc_set_property(cm_obj, (CFStringRef)keys[i], vals[i]);
		if (st != noErr && first_err == noErr) {
			first_err = st;
		}
	}
	free(keys);
	free(vals);
	return first_err;
}

static OSStatus
venus_vt_enc_copy_serializable_properties(void *encoder, CFDictionaryRef *propsOut)
{
	if (!encoder || !propsOut || !vt_video_encoder_get_cm_base_object) {
		return kVTParameterErr;
	}
	*propsOut = NULL;
	void *cm_obj = vt_video_encoder_get_cm_base_object(encoder);
	if (!cm_obj || !venus_vt_enc_storage_from_cm(cm_obj)) {
		return kVTParameterErr;
	}
	CFMutableDictionaryRef dict = CFDictionaryCreateMutable(kCFAllocatorDefault, 6,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (!dict) {
		return kVTAllocationFailedErr;
	}
	const CFStringRef keys[] = {
		kVTCompressionPropertyKey_AverageBitRate,
		kVTCompressionPropertyKey_ExpectedFrameRate,
		kVTCompressionPropertyKey_MaxKeyFrameInterval,
		kVTCompressionPropertyKey_ProfileLevel,
		kVTCompressionPropertyKey_RealTime,
		kVTCompressionPropertyKey_AllowFrameReordering,
	};
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		CFTypeRef val = NULL;
		if (venus_vt_enc_copy_property(cm_obj, keys[i], kCFAllocatorDefault, &val) == noErr && val) {
			CFDictionarySetValue(dict, keys[i], val);
			CFRelease(val);
		}
	}
	*propsOut = dict;
	return noErr;
}

static OSStatus
venus_vt_enc_start_session(void *encoder, void *session, CMVideoDimensions dimensions,
    CFDictionaryRef sourceImageBufferAttributes)
{
	const int32_t width = dimensions.width, height = dimensions.height;
	(void)sourceImageBufferAttributes;
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_encoder(encoder);
	if (!enc || !session || width <= 0 || height <= 0) {
		return kVTParameterErr;
	}
	if (enc->codec_type != kCMVideoCodecType_H264) {
		return kVTParameterErr;
	}
	if (!venus_dims_supported((uint32_t)width, (uint32_t)height)) {
		venus_vt_say("H.264 encoder %dx%d: size not supported\n", width, height);
		return kVTVideoEncoderNotAvailableNowErr;
	}
	if (access(HAKIOS_VENUS_DEVICE, R_OK | W_OK) != 0) {
		return kVTVideoEncoderNotAvailableNowErr;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->invalidated) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	venus_vt_enc_pending_drain(enc, noErr, kVTEncodeInfo_FrameDropped);
	if (enc->hw) {
		HakiosVenusEncoderDestroy(enc->hw);
		enc->hw = NULL;
	}
	enc->session = session;
	enc->width = (uint32_t)width;
	enc->height = (uint32_t)height;
	if (enc->bitrate == 4000000u) {
		uint64_t pixels = (uint64_t)enc->width * (uint64_t)enc->height;
		if (pixels >= 1920ull * 1080ull) {
			enc->bitrate = 12000000u;
		} else if (pixels >= 1280ull * 720ull) {
			enc->bitrate = 8000000u;
		}
	}
	enc->submitted = 0;
	enc->encoded = 0;
	enc->reported_errors = 0;
	venus_vt_enc_set_session_pixel_buffer_attrs(session, enc->width, enc->height);
	venus_vt_say("H.264 encoder %ux%u: session started\n", enc->width, enc->height);
	pthread_mutex_unlock(&enc->lock);
	return noErr;
}

static OSStatus
venus_vt_enc_encode_frame(void *encoder, void *frameRef, CVPixelBufferRef imageBuffer,
    CMTime presentationTimeStamp, CMTime duration, CFDictionaryRef frameProperties,
    VTEncodeInfoFlags *infoFlagsOut)
{
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_encoder(encoder);
	if (infoFlagsOut) {
		*infoFlagsOut = 0;
	}
	if (!enc || !imageBuffer || CFGetTypeID(imageBuffer) != CVPixelBufferGetTypeID()) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->invalidated) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	if (!enc->session || !enc->width || !enc->height) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	if (!enc->hw) {
		OSStatus create_st = HakiosVenusEncoderCreate(enc->width, enc->height, enc->fps,
		    enc->bitrate, enc->profile, enc->keyframe_interval, &enc->hw);
		if (create_st != noErr) {
			if (enc->reported_errors++ < 4) {
				venus_vt_say("H.264 encoder %ux%u: create failed (%d)\n",
				    enc->width, enc->height, (int)create_st);
			}
			void *session = enc->session;
			pthread_mutex_unlock(&enc->lock);
			if (session && vt_encoder_session_emit_encoded_frame && frameRef) {
				vt_encoder_session_emit_encoded_frame(session, frameRef, create_st, 0, NULL);
				return noErr;
			}
			return create_st;
		}
	}
	bool force_keyframe = false;
	if (frameProperties && CFGetTypeID(frameProperties) == CFDictionaryGetTypeID()) {
		CFTypeRef fk = CFDictionaryGetValue(frameProperties, kVTEncodeFrameOptionKey_ForceKeyFrame);
		if (fk == kCFBooleanTrue) {
			force_keyframe = true;
		}
	}
	bool submitted = false;
	CMSampleBufferRef sample = NULL;
	void *emit_ref = NULL;
	void *dropped[VENUS_MAX_PENDING_FRAMES];
	size_t dropped_count = 0;
	OSStatus status = venus_enc_encode_pixel_buffer(enc->hw, imageBuffer,
	    presentationTimeStamp, duration, force_keyframe, frameRef, &submitted,
	    &sample, &emit_ref, dropped, VENUS_MAX_PENDING_FRAMES, &dropped_count);
	if (submitted) {
		enc->submitted++;
	}
	if (status != noErr) {
		if (enc->reported_errors++ < 4) {
			venus_vt_say("H.264 encoder %ux%u: encode failed (%d)\n",
			    enc->width, enc->height, (int)status);
		}
		void *session = enc->session;
		pthread_mutex_unlock(&enc->lock);
		venus_vt_enc_emit_refs(session, dropped, dropped_count, noErr, kVTEncodeInfo_FrameDropped);
		if (!submitted && session && vt_encoder_session_emit_encoded_frame && frameRef) {
			vt_encoder_session_emit_encoded_frame(session, frameRef, status, 0, NULL);
			return noErr;
		}
		return submitted ? noErr : status;
	}
	if (sample && enc->encoded++ == 0) {
		venus_vt_say("H.264 encoder %ux%u: first sample out\n", enc->width, enc->height);
	}
	void *session = enc->session;
	pthread_mutex_unlock(&enc->lock);
	venus_vt_enc_emit_refs(session, dropped, dropped_count, noErr, kVTEncodeInfo_FrameDropped);
	if (sample) {
		if (session && vt_encoder_session_emit_encoded_frame && emit_ref) {
			vt_encoder_session_emit_encoded_frame(session, emit_ref, noErr, 0, sample);
		}
		CFRelease(sample);
		for (unsigned i = 0; i < 8; i++) {
			pthread_mutex_lock(&enc->lock);
			if (enc->invalidated || !enc->hw) {
				pthread_mutex_unlock(&enc->lock);
				break;
			}
			CMSampleBufferRef extra = NULL;
			void *extra_ref = NULL;
			size_t extra_drops = 0;
			OSStatus dq_st = venus_enc_dequeue_ready(enc->hw, &extra, &extra_ref,
			    dropped, VENUS_MAX_PENDING_FRAMES, &extra_drops);
			if (extra) {
				enc->encoded++;
			}
			session = enc->session;
			pthread_mutex_unlock(&enc->lock);
			venus_vt_enc_emit_refs(session, dropped, extra_drops, noErr,
			    kVTEncodeInfo_FrameDropped);
			if (extra) {
				if (session && vt_encoder_session_emit_encoded_frame && extra_ref) {
					vt_encoder_session_emit_encoded_frame(session, extra_ref, noErr, 0, extra);
				}
				CFRelease(extra);
			}
			if (dq_st != noErr || !extra) {
				break;
			}
		}
	}
	return noErr;
}

static OSStatus
venus_vt_enc_complete_frames(void *encoder, CMTime completeUntilPresentationTimeStamp)
{
	(void)completeUntilPresentationTimeStamp;
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_encoder(encoder);
	if (!enc) {
		return kVTParameterErr;
	}
	pthread_mutex_lock(&enc->lock);
	if (enc->invalidated) {
		pthread_mutex_unlock(&enc->lock);
		return kVTInvalidSessionErr;
	}
	for (unsigned i = 0; i < 64 && enc->hw && !enc->invalidated; i++) {
		CMSampleBufferRef sample = NULL;
		void *emit_ref = NULL;
		void *dropped[VENUS_MAX_PENDING_FRAMES];
		size_t dropped_count = 0;
		OSStatus status = venus_enc_drain(enc->hw, &sample, &emit_ref,
		    dropped, VENUS_MAX_PENDING_FRAMES, &dropped_count);
		if (sample) {
			enc->encoded++;
		}
		void *session = enc->session;
		pthread_mutex_unlock(&enc->lock);
		venus_vt_enc_emit_refs(session, dropped, dropped_count, noErr, kVTEncodeInfo_FrameDropped);
		if (sample) {
			if (session && vt_encoder_session_emit_encoded_frame && emit_ref) {
				vt_encoder_session_emit_encoded_frame(session, emit_ref, noErr, 0, sample);
			}
			CFRelease(sample);
		}
		pthread_mutex_lock(&enc->lock);
		if (status != noErr || !sample) {
			break;
		}
	}
	venus_vt_enc_pending_drain(enc, noErr, kVTEncodeInfo_FrameDropped);
	if (enc->hw && !enc->invalidated) {
		(void)HakiosVenusEncoderFlush(enc->hw);
	}
	pthread_mutex_unlock(&enc->lock);
	return noErr;
}

static void
venus_vt_enc_invalidate(void *cm_obj)
{
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_cm(cm_obj);
	if (!enc || !enc->lock_init) {
		return;
	}
	pthread_mutex_lock(&enc->lock);
	if (!enc->invalidated) {
		enc->invalidated = true;
		venus_vt_enc_pending_drain(enc, kVTInvalidSessionErr, 0);
		if (enc->hw) {
			venus_vt_say("H.264 encoder %ux%u: session closed after %u frames in, %u out\n",
			    enc->width, enc->height, enc->submitted, enc->encoded);
			HakiosVenusEncoderDestroy(enc->hw);
			enc->hw = NULL;
		}
		enc->session = NULL;
	}
	pthread_mutex_unlock(&enc->lock);
}

static void
venus_vt_enc_finalize(void *cm_obj)
{
	struct HakiosVenusVTEncoder *enc = venus_vt_enc_storage_from_cm(cm_obj);
	if (!enc) {
		return;
	}
	venus_vt_enc_invalidate(cm_obj);
	if (enc->profile_level) {
		CFRelease(enc->profile_level);
		enc->profile_level = NULL;
	}
	if (enc->lock_init) {
		pthread_mutex_destroy(&enc->lock);
		enc->lock_init = false;
	}
	enc->magic = 0;
}

static CFStringRef
venus_vt_enc_copy_debug_description(void *cm_obj)
{
	(void)cm_obj;
	return (CFStringRef)CFRetain(CFSTR("HakiosVenusEncoder"));
}

static const struct HakiosCMBaseClass venus_vt_enc_base_class = {
	.version = 1,
	.derivedStorageSize = sizeof(struct HakiosVenusVTEncoder),
	.equal = NULL,
	.invalidate = venus_vt_enc_invalidate,
	.finalize = venus_vt_enc_finalize,
	.copyDebugDescription = venus_vt_enc_copy_debug_description,
	.copyProperty = venus_vt_enc_copy_property,
	.setProperty = venus_vt_enc_set_property,
};

static const struct HakiosVTVideoEncoderClass venus_vt_encoder_class = {
	.version = 1,
	.startSession = venus_vt_enc_start_session,
	.encodeFrame = venus_vt_enc_encode_frame,
	.completeFrames = venus_vt_enc_complete_frames,
	.copySupportedPropertyDictionary = venus_vt_enc_copy_supported_property_dictionary,
	.setProperties = venus_vt_enc_set_properties,
	.copySerializableProperties = venus_vt_enc_copy_serializable_properties,
};

static const struct HakiosCMBaseVTable venus_vt_enc_vtable = {
	.version = 0,
	.baseClass = &venus_vt_enc_base_class,
	.derivedClass = &venus_vt_encoder_class,
};

static OSStatus
HakiosVenusEncoder_CreateInstance(CMVideoCodecType codecType, CFAllocatorRef allocator,
    void **videoEncoderOut)
{
	if (!videoEncoderOut) {
		return kVTParameterErr;
	}
	*videoEncoderOut = NULL;
	if (codecType != kCMVideoCodecType_H264) {
		return kVTParameterErr;
	}
	if (!cm_derived_object_create || !cm_base_object_get_derived_storage ||
	    !vt_video_encoder_get_class_id || !vt_video_encoder_get_cm_base_object ||
	    !vt_encoder_session_emit_encoded_frame) {
		return kVTVideoEncoderNotAvailableNowErr;
	}
	void *obj = NULL;
	OSStatus status = cm_derived_object_create(allocator, &venus_vt_enc_vtable,
	    vt_video_encoder_get_class_id(), &obj);
	if (status != noErr || !obj) {
		return status != noErr ? status : kVTAllocationFailedErr;
	}
	struct HakiosVenusVTEncoder *enc =
	    (struct HakiosVenusVTEncoder *)cm_base_object_get_derived_storage(obj);
	if (!enc) {
		CFRelease(obj);
		return kVTAllocationFailedErr;
	}
	memset(enc, 0, sizeof(*enc));
	enc->codec_type = codecType;
	enc->fps = 30;
	enc->bitrate = 4000000;
	enc->profile = VENUS_ENC_PROFILE_HIGH;
	enc->keyframe_interval = 30;
	enc->profile_level = (CFStringRef)CFRetain(kVTProfileLevel_H264_High_AutoLevel);
	if (pthread_mutex_init(&enc->lock, NULL) != 0) {
		CFRelease(enc->profile_level);
		enc->profile_level = NULL;
		CFRelease(obj);
		return kVTAllocationFailedErr;
	}
	enc->lock_init = true;
	enc->magic = VENUS_VT_ENC_MAGIC;
	*videoEncoderOut = obj;
	return noErr;
}

void
HakiosVTRegisterVenusEncoder(void)
{
	const char *prog = getprogname();
	if (!venus_vt_encodes(prog)) {
		return;
	}
	if (access(HAKIOS_VENUS_DEVICE, R_OK | W_OK) != 0) {
		venus_vt_say("%s not accessible (errno %d); encoder not registered\n", HAKIOS_VENUS_DEVICE, errno);
		return;
	}
	void *vt = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW | RTLD_GLOBAL);
	void *cm = dlopen("/System/Library/Frameworks/CoreMedia.framework/CoreMedia", RTLD_NOW | RTLD_GLOBAL);
	if (!vt || !cm) {
		return;
	}
	OSStatus (*register_encoder)(uint32_t, CFDictionaryRef, void *) =
	    dlsym(vt, "VTRegisterVideoEncoderWithInfo");
	if (!cm_derived_object_create) {
		cm_derived_object_create = dlsym(cm, "CMDerivedObjectCreate");
	}
	if (!cm_base_object_get_derived_storage) {
		cm_base_object_get_derived_storage = dlsym(cm, "CMBaseObjectGetDerivedStorage");
	}
	vt_video_encoder_get_class_id = dlsym(vt, "VTVideoEncoderGetClassID");
	vt_video_encoder_get_cm_base_object = dlsym(vt, "VTVideoEncoderGetCMBaseObject");
	vt_encoder_session_emit_encoded_frame = dlsym(vt, "VTEncoderSessionEmitEncodedFrame");
	vt_encoder_session_set_pixel_buffer_attrs = dlsym(vt, "VTEncoderSessionSetPixelBufferAttributes");
	if (!register_encoder || !cm_derived_object_create || !cm_base_object_get_derived_storage ||
	    !vt_video_encoder_get_class_id || !vt_video_encoder_get_cm_base_object ||
	    !vt_encoder_session_emit_encoded_frame) {
		venus_vt_say("VideoToolbox or CoreMedia encoder symbols missing; encoder not registered\n");
		return;
	}
	CFStringRef *id_key = dlsym(vt, "kVTVideoEncoderList_EncoderID");
	CFStringRef *name_key = dlsym(vt, "kVTVideoEncoderList_EncoderName");
	CFStringRef *hardware_key = dlsym(vt, "kVTVideoEncoderList_IsHardwareAccelerated");
	const void *keys[] = {
		id_key && *id_key ? *id_key : CFSTR("EncoderID"),
		name_key && *name_key ? *name_key : CFSTR("EncoderName"),
		hardware_key && *hardware_key ? *hardware_key : CFSTR("IsHardwareAccelerated"),
		CFSTR("VTRating"),
	};
	/* above Apple's own on the processor: 27 takes the highest */
	const int32_t rating = 10000;
	CFNumberRef rating_number = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &rating);
	const void *values[] = {
		CFSTR("com.hakios.videotoolbox.videoencoder.venus"),
		CFSTR("Qualcomm Venus HW Video Encoder"),
		kCFBooleanTrue,
		rating_number,
	};
	CFDictionaryRef info = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 4,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (!info) {
		CFRelease(rating_number);
		return;
	}
	OSStatus result = register_encoder('avc1', info, (void *)(uintptr_t)HakiosVenusEncoder_CreateInstance);
	venus_vt_say("encoder registered for avc1 (%d)\n", (int)result);
	CFRelease(info);
	CFRelease(rating_number);
}
