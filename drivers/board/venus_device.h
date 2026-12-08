#ifndef HAKIOS_VENUS_DEVICE_H
#define HAKIOS_VENUS_DEVICE_H

#include <stdint.h>
#include <sys/ioctl.h>

#define HAKIOS_VENUS_DEVICE "/dev/hakios-venus"

enum {
	HAKIOS_VENUS_PROBE_WIDTH = 128,
	HAKIOS_VENUS_PROBE_HEIGHT = 128,
	HAKIOS_VENUS_PROBE_Y_BYTES = HAKIOS_VENUS_PROBE_WIDTH * HAKIOS_VENUS_PROBE_HEIGHT,
	HAKIOS_VENUS_PROBE_BYTES = HAKIOS_VENUS_PROBE_Y_BYTES * 3 / 2,
};

enum {
	VENUS_CODEC_H264 = 1,
	VENUS_CODEC_HEVC = 2,
};

enum {
	VENUS_FRAME_FLAG_EOS = 1u << 0,
	VENUS_FRAME_FLAG_CONFIG = 1u << 1,
	VENUS_FRAME_FLAG_KEYFRAME = 1u << 2,
	VENUS_FRAME_FLAG_CORRUPT = 1u << 3,
	VENUS_FRAME_FLAG_DROP = 1u << 4,
	VENUS_FRAME_FLAG_RESIZE = 1u << 5,
};

struct venus_session_params {
	uint32_t codec;
	uint32_t width;
	uint32_t height;
	uint32_t flags;
	uint32_t min_input_bytes;
	uint32_t min_output_bytes;
};

struct venus_decode_req {
	uint64_t input_addr;
	uint32_t input_bytes;
	uint32_t flags;
	int64_t pts;
};

struct venus_dequeue_req {
	uint64_t output_addr;
	uint32_t output_capacity;
	uint32_t output_bytes;
	int64_t pts;
	uint32_t width;
	uint32_t height;
	uint32_t stride;
	uint32_t scanlines;
	uint32_t crop_x;
	uint32_t crop_y;
	uint32_t crop_w;
	uint32_t crop_h;
	uint32_t flags;
	uint32_t timeout_ms;
};

#define VENUS_IOC_CREATE_SESSION _IOWR('V', 1, struct venus_session_params)
#define VENUS_IOC_DECODE         _IOW('V', 2, struct venus_decode_req)
#define VENUS_IOC_DEQUEUE        _IOWR('V', 3, struct venus_dequeue_req)
#define VENUS_IOC_FLUSH          _IO('V', 4)
#define VENUS_IOC_DRAIN           _IO('V', 5)
#define VENUS_IOC_DESTROY_SESSION _IO('V', 6)

#endif
