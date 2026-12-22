#ifndef HAKIOS_VENUS_DECODER_H
#define HAKIOS_VENUS_DECODER_H

#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>

OSStatus HakiosVTCopyH264AnnexB(CMSampleBufferRef sample, bool include_parameter_sets,
    uint8_t *destination, size_t capacity, size_t *written);
OSStatus HakiosVTCopyHEVCAnnexB(CMSampleBufferRef sample, bool include_parameter_sets,
    uint8_t *destination, size_t capacity, size_t *written);
OSStatus HakiosVTCopyProbeFrame(CVPixelBufferRef *pixel_buffer);
void HakiosVTRegisterVenusDecoder(void);
void HakiosVTRegisterVenusEncoder(void);

struct HakiosVenusEncoder;

OSStatus HakiosVenusEncoderCreate(uint32_t width, uint32_t height, uint32_t fps,
    uint32_t bitrate, uint32_t profile, uint32_t keyframe_interval,
    struct HakiosVenusEncoder **encoder_out);
OSStatus HakiosVenusEncoderEncodePixelBuffer(struct HakiosVenusEncoder *encoder,
    CVPixelBufferRef pixel_buffer, CMTime pts, CMTime duration, bool force_keyframe,
    CMSampleBufferRef *sample_out);
OSStatus HakiosVenusEncoderDrain(struct HakiosVenusEncoder *encoder, CMSampleBufferRef *sample_out);
OSStatus HakiosVenusEncoderFlush(struct HakiosVenusEncoder *encoder);
void HakiosVenusEncoderDestroy(struct HakiosVenusEncoder *encoder);

#endif
