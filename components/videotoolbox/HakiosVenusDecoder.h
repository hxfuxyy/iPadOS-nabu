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

#endif
