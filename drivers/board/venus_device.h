#ifndef HAKIOS_VENUS_DEVICE_H
#define HAKIOS_VENUS_DEVICE_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/ioctl.h>

#define HAKIOS_VENUS_DEVICE "/dev/hakios-venus"
#define HAKIOS_VENUS_DEVICE_FMT "/dev/hakios-venus%u"
#define HAKIOS_VENUS_MAX_SESSIONS 2u

enum {
	VENUS_MIN_WIDTH = 96,
	VENUS_MIN_HEIGHT = 96,
	VENUS_MAX_WIDTH = 4096,
	VENUS_MAX_HEIGHT = 4096,
};

#define VENUS_MAX_PIXELS (4096ULL * 2304ULL)
#define VENUS_TINY_THUMB_MAX_PIXELS (320ULL * 240ULL)
#define VENUS_PREVIEW_MAX_PIXELS (854ULL * 480ULL)
#define VENUS_IDLE_EVICT_NS (500ULL * 1000000ULL)
#define VENUS_PREVIEW_EVICT_NS (150ULL * 1000000ULL)
#define VENUS_KERNEL_IDLE_EVICT_NS (2000ULL * 1000000ULL)
#define VENUS_WARM_CACHE_TTL_NS (2000ULL * 1000000ULL)

static inline bool
venus_dims_supported(uint32_t width, uint32_t height)
{
	return width >= VENUS_MIN_WIDTH && width <= VENUS_MAX_WIDTH &&
	    height >= VENUS_MIN_HEIGHT && height <= VENUS_MAX_HEIGHT &&
	    (uint64_t)width * height <= VENUS_MAX_PIXELS;
}

static inline bool
venus_is_tiny_thumbnail(uint32_t width, uint32_t height)
{
	return (uint64_t)width * height <= VENUS_TINY_THUMB_MAX_PIXELS;
}

struct venus_evict_candidate {
	bool eligible;
	bool is_encoder;
	uint64_t pixels;
	uint64_t idle_ns;
	uint32_t submitted;
};

static inline int
venus_pick_eviction_victim(const struct venus_evict_candidate *cands, unsigned count,
    uint64_t req_pixels, bool req_is_encoder, uint64_t min_idle_ns)
{
	int best = -1;
	uint64_t best_idle = 0;
	uint64_t best_pixels = UINT64_MAX;
	bool best_is_idle_tier = false;

	for (unsigned i = 0; i < count; i++) {
		const struct venus_evict_candidate *c = &cands[i];
		if (!c->eligible || c->is_encoder) {
			continue;
		}
		bool idle_tier = c->idle_ns >= min_idle_ns;
		bool preview_tier = !req_is_encoder &&
		    req_pixels > c->pixels &&
		    c->pixels <= VENUS_PREVIEW_MAX_PIXELS &&
		    (c->idle_ns >= VENUS_PREVIEW_EVICT_NS || c->submitted <= 1);
		if (!idle_tier && !preview_tier) {
			continue;
		}
		if (best < 0 ||
		    (idle_tier && !best_is_idle_tier) ||
		    (idle_tier == best_is_idle_tier &&
		    (c->idle_ns > best_idle || (c->idle_ns == best_idle && c->pixels < best_pixels)))) {
			best = (int)i;
			best_idle = c->idle_ns;
			best_pixels = c->pixels;
			best_is_idle_tier = idle_tier;
		}
	}
	return best;
}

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

enum {
	VENUS_ENC_PROFILE_BASELINE = 1,
	VENUS_ENC_PROFILE_MAIN = 2,
	VENUS_ENC_PROFILE_HIGH = 3,
};

enum {
	VENUS_ENC_RC_VBR = 0,
	VENUS_ENC_RC_CBR = 1,
};

struct venus_enc_params {
	uint32_t codec;
	uint32_t width;
	uint32_t height;
	uint32_t fps;
	uint32_t bitrate;
	uint32_t profile;
	uint32_t keyframe_interval;
	uint32_t rc_mode;
	uint32_t flags;
	uint32_t min_input_bytes;
	uint32_t min_output_bytes;
	uint32_t input_stride;
	uint32_t input_scanlines;
};

struct venus_enc_req {
	uint64_t input_addr;
	uint32_t input_bytes;
	uint32_t flags;
	int64_t pts;
};

struct venus_enc_dequeue_req {
	uint64_t output_addr;
	uint32_t output_capacity;
	uint32_t output_bytes;
	int64_t pts;
	uint32_t flags;
	uint32_t timeout_ms;
};

#define VENUS_IOC_ENC_CREATE  _IOWR('V', 7, struct venus_enc_params)
#define VENUS_IOC_ENC_ENCODE  _IOW('V', 8, struct venus_enc_req)
#define VENUS_IOC_ENC_DEQUEUE _IOWR('V', 9, struct venus_enc_dequeue_req)
#define VENUS_IOC_ENC_FLUSH   _IO('V', 10)
#define VENUS_IOC_ENC_DESTROY _IO('V', 11)

#endif
