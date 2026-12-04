#include "HakiosVenusDecoder.h"

#include <VideoToolbox/VideoToolbox.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "../../drivers/board/venus_device.h"

#define VENUS_MAX_FRAME_BYTES (64u * 1024u * 1024u)

static const uint8_t start_code[] = { 0, 0, 0, 1 };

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
copy_nv12_to_pixel_buffer(const uint8_t *nv12, size_t nv12_bytes, uint32_t width, uint32_t height,
    uint32_t stride, uint32_t scanlines, CVPixelBufferRef *pixel_buffer)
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
	if (stride < width || scanlines < height) {
		return kVTVideoDecoderBadDataErr;
	}
	size_t y_plane_bytes = (size_t)stride * (size_t)scanlines;
	if (y_plane_bytes / stride != scanlines || y_plane_bytes > nv12_bytes) {
		return kVTVideoDecoderBadDataErr;
	}
	CVPixelBufferRef image = NULL;
	CVReturn cv_status = CVPixelBufferCreate(kCFAllocatorDefault, width, height,
	    kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, NULL, &image);
	if (cv_status != kCVReturnSuccess) {
		return cv_status;
	}
	cv_status = CVPixelBufferLockBaseAddress(image, 0);
	if (cv_status != kCVReturnSuccess) {
		CVPixelBufferRelease(image);
		return cv_status;
	}
	const size_t plane_off[2] = { 0, y_plane_bytes };
	for (size_t plane = 0; plane < 2; plane++) {
		uint8_t *row = CVPixelBufferGetBaseAddressOfPlane(image, plane);
		size_t dst_stride = CVPixelBufferGetBytesPerRowOfPlane(image, plane);
		size_t dst_height = CVPixelBufferGetHeightOfPlane(image, plane);
		size_t copy_bytes = width < dst_stride ? width : dst_stride;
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
	return copy_nv12_to_pixel_buffer(frame, sizeof(frame), HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT,
	    HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT, pixel_buffer);
}

typedef OSStatus (*HakiosVTEmitFrameFn)(void *sessionRefCon, void *sourceFrameRefCon,
    OSStatus status, VTDecodeInfoFlags infoFlags, CVImageBufferRef imageBuffer,
    CMTime presentationTimeStamp, CMTime presentationDuration);

struct HakiosVenusDecoder;

struct HakiosVTVideoDecoderVTable {
	OSStatus (*beginSession)(struct HakiosVenusDecoder *dec, CMVideoFormatDescriptionRef format,
	    CFDictionaryRef decoderSpec, CFDictionaryRef bufferAttrs,
	    HakiosVTEmitFrameFn emitFrame, void *sessionRefCon);
	OSStatus (*decodeFrame)(struct HakiosVenusDecoder *dec, CMSampleBufferRef sample,
	    VTDecodeFrameFlags decodeFlags, void *sourceFrameRefCon, VTDecodeInfoFlags *infoFlagsOut);
	OSStatus (*completeFrames)(struct HakiosVenusDecoder *dec);
	OSStatus (*reset)(struct HakiosVenusDecoder *dec);
	void (*invalidate)(struct HakiosVenusDecoder *dec);
};

struct HakiosVenusDecoder {
	const struct HakiosVTVideoDecoderVTable *vtable;
	int fd;
	uint32_t codec;
	uint32_t width;
	uint32_t height;
	bool sent_config;
	uint8_t *in_buf;
	size_t in_cap;
	uint8_t *out_buf;
	size_t out_cap;
	CMVideoFormatDescriptionRef format;
	HakiosVTEmitFrameFn emit_frame;
	void *session_refcon;
};

static void
venus_vt_close_session(struct HakiosVenusDecoder *dec)
{
	if (!dec) {
		return;
	}
	if (dec->fd >= 0) {
		close(dec->fd);
		dec->fd = -1;
	}
	free(dec->in_buf);
	free(dec->out_buf);
	dec->in_buf = NULL;
	dec->out_buf = NULL;
	dec->in_cap = 0;
	dec->out_cap = 0;
	dec->sent_config = false;
	if (dec->format) {
		CFRelease(dec->format);
		dec->format = NULL;
	}
}

static OSStatus
venus_vt_dequeue_one(struct HakiosVenusDecoder *dec, uint32_t timeout_ms, void *frame_refcon,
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
	if (venus_ioctl(dec->fd, VENUS_IOC_DEQUEUE, &dq) < 0) {
		if (errno == ENOSPC && dq.output_bytes > dec->out_cap && dq.output_bytes <= VENUS_MAX_FRAME_BYTES) {
			uint8_t *grown = realloc(dec->out_buf, dq.output_bytes);
			if (!grown) {
				venus_vt_close_session(dec);
				return kVTAllocationFailedErr;
			}
			dec->out_buf = grown;
			dec->out_cap = dq.output_bytes;
			dq.output_addr = (uint64_t)(uintptr_t)dec->out_buf;
			dq.output_capacity = (uint32_t)dec->out_cap;
			if (venus_ioctl(dec->fd, VENUS_IOC_DEQUEUE, &dq) < 0) {
				if (errno == EAGAIN) {
					if (timed_out) {
						*timed_out = true;
					}
					return noErr;
				}
				venus_vt_close_session(dec);
				return kVTVideoDecoderMalfunctionErr;
			}
		} else if (errno == EAGAIN) {
			if (timed_out) {
				*timed_out = true;
			}
			return noErr;
		} else {
			venus_vt_close_session(dec);
			return kVTVideoDecoderMalfunctionErr;
		}
	}
	if ((dq.flags & VENUS_FRAME_FLAG_EOS) && got_eos) {
		*got_eos = true;
	}
	if (!dq.output_bytes) {
		return noErr;
	}
	if (dq.output_bytes > dec->out_cap) {
		venus_vt_close_session(dec);
		return kVTVideoDecoderMalfunctionErr;
	}
	CVPixelBufferRef image = NULL;
	OSStatus status = copy_nv12_to_pixel_buffer(dec->out_buf, dq.output_bytes,
	    dq.crop_w ? dq.crop_w : dq.width, dq.crop_h ? dq.crop_h : dq.height,
	    dq.stride, dq.scanlines, &image);
	if (status != noErr) {
		return status;
	}
	if (dec->emit_frame) {
		CMTime pts = CMTimeMake(dq.pts, 1000000);
		dec->emit_frame(dec->session_refcon, frame_refcon, noErr, 0, image, pts, kCMTimeInvalid);
	}
	CVPixelBufferRelease(image);
	return noErr;
}

static OSStatus
venus_vt_begin_session(struct HakiosVenusDecoder *dec, CMVideoFormatDescriptionRef format,
    CFDictionaryRef decoderSpec, CFDictionaryRef bufferAttrs,
    HakiosVTEmitFrameFn emitFrame, void *sessionRefCon)
{
	(void)decoderSpec;
	(void)bufferAttrs;
	if (!dec || !format) {
		return kVTParameterErr;
	}
	venus_vt_close_session(dec);
	FourCharCode subtype = CMFormatDescriptionGetMediaSubType(format);
	uint32_t codec = 0;
	if (subtype == kCMVideoCodecType_H264) {
		codec = VENUS_CODEC_H264;
	} else if (subtype == kCMVideoCodecType_HEVC || subtype == 'hev1') {
		codec = VENUS_CODEC_HEVC;
	} else {
		return kVTVideoDecoderUnsupportedDataFormatErr;
	}
	CMVideoDimensions dims = CMVideoFormatDescriptionGetDimensions(format);
	if (dims.width <= 0 || dims.height <= 0) {
		return kVTParameterErr;
	}

	int fd = open(HAKIOS_VENUS_DEVICE, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		return kVTVideoDecoderNotAvailableNowErr;
	}
	struct venus_session_params params;
	memset(&params, 0, sizeof(params));
	params.codec = codec;
	params.width = (uint32_t)dims.width;
	params.height = (uint32_t)dims.height;
	if (venus_ioctl(fd, VENUS_IOC_CREATE_SESSION, &params) < 0) {
		int err = errno;
		close(fd);
		return err == EBUSY ? kVTVideoDecoderNotAvailableNowErr : kVTVideoDecoderMalfunctionErr;
	}

	size_t in_cap = params.min_input_bytes ? params.min_input_bytes : (1024 * 1024);
	size_t out_cap = params.min_output_bytes ? params.min_output_bytes : ((size_t)dims.width * (size_t)dims.height * 2);
	uint8_t *in_buf = malloc(in_cap);
	uint8_t *out_buf = malloc(out_cap);
	if (!in_buf || !out_buf) {
		free(in_buf);
		free(out_buf);
		close(fd);
		return kVTAllocationFailedErr;
	}
	dec->fd = fd;
	dec->codec = codec;
	dec->width = (uint32_t)dims.width;
	dec->height = (uint32_t)dims.height;
	dec->sent_config = false;
	dec->in_buf = in_buf;
	dec->in_cap = in_cap;
	dec->out_buf = out_buf;
	dec->out_cap = out_cap;
	dec->format = (CMVideoFormatDescriptionRef)CFRetain(format);
	dec->emit_frame = emitFrame;
	dec->session_refcon = sessionRefCon;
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
venus_vt_decode_frame(struct HakiosVenusDecoder *dec, CMSampleBufferRef sample,
    VTDecodeFrameFlags decodeFlags, void *sourceFrameRefCon, VTDecodeInfoFlags *infoFlagsOut)
{
	(void)decodeFlags;
	if (infoFlagsOut) {
		*infoFlagsOut = 0;
	}
	if (!dec || !sample) {
		return kVTParameterErr;
	}
	if (dec->fd < 0 || !dec->in_buf || !dec->in_cap) {
		return kVTVideoDecoderMalfunctionErr;
	}
	bool sync = sample_is_sync(sample);
	bool include_ps = !dec->sent_config || sync;
	size_t written = 0;
	OSStatus status = dec->codec == VENUS_CODEC_HEVC ?
	    HakiosVTCopyHEVCAnnexB(sample, include_ps, dec->in_buf, dec->in_cap, &written) :
	    HakiosVTCopyH264AnnexB(sample, include_ps, dec->in_buf, dec->in_cap, &written);
	if (status != noErr) {
		return status;
	}
	if (!written) {
		return kVTVideoDecoderBadDataErr;
	}
	CMTime pts_time = CMSampleBufferGetPresentationTimeStamp(sample);
	int64_t pts_us = 0;
	if (CMTIME_IS_VALID(pts_time) && pts_time.timescale > 0) {
		pts_us = (int64_t)(((__int128)pts_time.value * 1000000) / pts_time.timescale);
	}
	struct venus_decode_req req;
	memset(&req, 0, sizeof(req));
	req.input_addr = (uint64_t)(uintptr_t)dec->in_buf;
	req.input_bytes = (uint32_t)written;
	req.pts = pts_us;
	if (sync) {
		req.flags |= VENUS_FRAME_FLAG_KEYFRAME;
	}
	for (unsigned tries = 0; tries < 4; tries++) {
		if (venus_ioctl(dec->fd, VENUS_IOC_DECODE, &req) == 0) {
			dec->sent_config = true;
			return venus_vt_dequeue_one(dec, 50, sourceFrameRefCon, NULL, NULL);
		}
		if (errno == EMSGSIZE) {
			return kVTVideoDecoderBadDataErr;
		}
		if (errno != EAGAIN) {
			venus_vt_close_session(dec);
			return kVTVideoDecoderMalfunctionErr;
		}
		status = venus_vt_dequeue_one(dec, 100, sourceFrameRefCon, NULL, NULL);
		if (status != noErr) {
			return status;
		}
	}
	venus_vt_close_session(dec);
	return kVTVideoDecoderMalfunctionErr;
}

static OSStatus
venus_vt_complete_frames(struct HakiosVenusDecoder *dec)
{
	if (!dec) {
		return kVTParameterErr;
	}
	if (dec->fd < 0) {
		return kVTVideoDecoderMalfunctionErr;
	}
	if (venus_ioctl(dec->fd, VENUS_IOC_DRAIN, NULL) < 0) {
		venus_vt_close_session(dec);
		return kVTVideoDecoderMalfunctionErr;
	}
	unsigned timeouts = 0;
	for (unsigned i = 0; i < 64; i++) {
		bool eos = false;
		bool timed_out = false;
		OSStatus status = venus_vt_dequeue_one(dec, 200, NULL, &eos, &timed_out);
		if (status != noErr) {
			return status;
		}
		if (eos) {
			break;
		}
		if (timed_out) {
			if (++timeouts >= 2) {
				venus_vt_close_session(dec);
				return kVTVideoDecoderMalfunctionErr;
			}
		} else {
			timeouts = 0;
		}
	}
	return noErr;
}

static OSStatus
venus_vt_reset(struct HakiosVenusDecoder *dec)
{
	if (!dec) {
		return kVTParameterErr;
	}
	if (dec->fd < 0) {
		return kVTVideoDecoderMalfunctionErr;
	}
	if (venus_ioctl(dec->fd, VENUS_IOC_FLUSH, NULL) < 0) {
		venus_vt_close_session(dec);
		return kVTVideoDecoderMalfunctionErr;
	}
	dec->sent_config = false;
	return noErr;
}

static void
venus_vt_invalidate(struct HakiosVenusDecoder *dec)
{
	if (!dec) {
		return;
	}
	venus_vt_close_session(dec);
	free(dec);
}

static const struct HakiosVTVideoDecoderVTable venus_vt_vtable = {
	.beginSession = venus_vt_begin_session,
	.decodeFrame = venus_vt_decode_frame,
	.completeFrames = venus_vt_complete_frames,
	.reset = venus_vt_reset,
	.invalidate = venus_vt_invalidate,
};

static OSStatus
HakiosVenusDecoder_CreateInstance(void **instanceOut)
{
	if (!instanceOut) {
		return kVTParameterErr;
	}
	struct HakiosVenusDecoder *dec = calloc(1, sizeof(*dec));
	if (!dec) {
		return kVTAllocationFailedErr;
	}
	dec->vtable = &venus_vt_vtable;
	dec->fd = -1;
	*instanceOut = dec;
	return noErr;
}

void
HakiosVTRegisterVenusDecoder(void)
{
	if (access(HAKIOS_VENUS_DEVICE, R_OK | W_OK) != 0) {
		return;
	}
	void *vt = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW | RTLD_GLOBAL);
	if (!vt) {
		return;
	}
	OSStatus (*register_decoder)(uint32_t, CFDictionaryRef, void *) =
	    dlsym(vt, "VTRegisterVideoDecoderWithInfo");
	if (!register_decoder) {
		return;
	}
	const void *keys[] = {
		CFSTR("DecoderID"),
		CFSTR("DecoderName"),
		CFSTR("IsHardwareAccelerated"),
	};
	const void *values[] = {
		CFSTR("com.hakios.videotoolbox.videodecoder.venus"),
		CFSTR("Qualcomm Venus HW Video Decoder"),
		kCFBooleanTrue,
	};
	CFDictionaryRef info = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 3,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (!info) {
		return;
	}
	const uint32_t codecs[] = { 'avc1', 'hvc1', 'hev1' };
	for (size_t i = 0; i < sizeof(codecs) / sizeof(codecs[0]); i++) {
		(void)register_decoder(codecs[i], info, (void *)(uintptr_t)HakiosVenusDecoder_CreateInstance);
	}
	CFRelease(info);
}

__attribute__((constructor))
static void
hakios_venus_vt_constructor(void)
{
	HakiosVTRegisterVenusDecoder();
}
