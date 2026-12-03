#include "HakiosVenusDecoder.h"

#include <VideoToolbox/VideoToolbox.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "../../drivers/board/venus_device.h"

static const uint8_t start_code[] = { 0, 0, 0, 1 };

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
	size_t source_bytes = CMBlockBufferGetDataLength(source);
	if (!source_bytes) {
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
	for (size_t offset = 0; offset < source_bytes;) {
		uint8_t length[4];
		if ((size_t)length_bytes > source_bytes - offset ||
		    CMBlockBufferCopyDataBytes(source, offset, length_bytes, length)) {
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
	CVPixelBufferRef image = NULL;
	CVReturn cv_status = CVPixelBufferCreate(kCFAllocatorDefault, HAKIOS_VENUS_PROBE_WIDTH,
	    HAKIOS_VENUS_PROBE_HEIGHT, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, NULL, &image);
	if (cv_status != kCVReturnSuccess) {
		return cv_status;
	}
	cv_status = CVPixelBufferLockBaseAddress(image, 0);
	if (cv_status != kCVReturnSuccess) {
		CVPixelBufferRelease(image);
		return cv_status;
	}
	const uint8_t *source = frame;
	for (size_t plane = 0; plane < 2; plane++) {
		uint8_t *row = CVPixelBufferGetBaseAddressOfPlane(image, plane);
		size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, plane);
		size_t height = CVPixelBufferGetHeightOfPlane(image, plane);
		for (size_t y = 0; y < height; y++) {
			memcpy(row, source, HAKIOS_VENUS_PROBE_WIDTH);
			source += HAKIOS_VENUS_PROBE_WIDTH;
			row += stride;
		}
	}
	cv_status = CVPixelBufferUnlockBaseAddress(image, 0);
	if (cv_status != kCVReturnSuccess) {
		CVPixelBufferRelease(image);
		return cv_status;
	}
	CVBufferSetAttachment(image, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_601_4,
	    kCVAttachmentMode_ShouldPropagate);
	*pixel_buffer = image;
	return noErr;
}
