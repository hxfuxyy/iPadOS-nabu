#ifndef HAKIOS_VENUS_HFI_H
#define HAKIOS_VENUS_HFI_H

#include <stdbool.h>
#include <stdint.h>
#include "cache.h"

enum {
	VENUS_CMD, VENUS_MSG, VENUS_DBG, VENUS_QUEUES,
	VENUS_RING_WORDS = 800 * 1024 / 4,
	VENUS_PACKET_WORDS = 12 * 1024 / 4,
	VENUS_UC_SIZE = 3 * 1024 * 1024,
	VENUS_IOVA = 0x25800000,
};

enum {
	VENUS_SYS_INIT = 0x10001,
	VENUS_SET_RESOURCE = 0x10003,
	VENUS_SET_PROPERTY = 0x10005,
	VENUS_GET_PROPERTY = 0x10006,
	VENUS_SESSION_INIT = 0x10007,
	VENUS_SESSION_END = 0x10008,
	VENUS_SESSION_SET_PROPERTY = 0x11001,
	VENUS_SESSION_SET_BUFFERS = 0x11002,
	VENUS_SESSION_LOAD_RESOURCES = 0x211001,
	VENUS_SESSION_START = 0x211002,
	VENUS_SESSION_STOP = 0x211003,
	VENUS_SESSION_EMPTY_BUFFER = 0x211004,
	VENUS_SESSION_FILL_BUFFER = 0x211005,
	VENUS_SESSION_FLUSH = 0x211008,
	VENUS_SESSION_GET_PROPERTY = 0x211009,
	VENUS_SESSION_RELEASE_BUFFERS = 0x21100b,
	VENUS_SESSION_RELEASE_RESOURCES = 0x21100c,
	VENUS_SESSION_CONTINUE = 0x21100d,
	VENUS_SYS_INIT_DONE = 0x20001,
	VENUS_SESSION_INIT_DONE = 0x20006,
	VENUS_SESSION_END_DONE = 0x20007,
	VENUS_PROPERTY_INFO = 0x2000a,
	VENUS_EVENT_NOTIFY = 0x21001,
	VENUS_LOAD_RESOURCES_DONE = 0x221001,
	VENUS_START_DONE = 0x221002,
	VENUS_STOP_DONE = 0x221003,
	VENUS_FLUSH_DONE = 0x221006,
	VENUS_EMPTY_BUFFER_DONE = 0x221007,
	VENUS_FILL_BUFFER_DONE = 0x221008,
	VENUS_SESSION_PROPERTY_INFO = 0x221009,
	VENUS_RELEASE_RESOURCES_DONE = 0x22100a,
	VENUS_RELEASE_BUFFERS_DONE = 0x22100b,
	VENUS_FRAME_SIZE = 0x1001,
	VENUS_UNCOMPRESSED_FORMAT_SELECT = 0x1003,
	VENUS_PROFILE_LEVEL_CURRENT = 0x1005,
	VENUS_NAL_STREAM_FORMAT_SELECT = 0x100b,
	VENUS_WORK_MODE = 0x1015,
	VENUS_FRAME_RATE = 0x2001,
	VENUS_VDEC_MULTI_STREAM = 0x1003001,
	VENUS_VDEC_PIXEL_BITDEPTH = 0x1003007,
	VENUS_VDEC_PIC_STRUCT = 0x1003009,
	VENUS_VDEC_COLOUR_SPACE = 0x100300a,
	VENUS_VDEC_ENTROPY = 0x1004004,
	VENUS_VDEC_OUTPUT_ORDER = 0x1203005,
	VENUS_OUTPUT_ORDER_DISPLAY = 0x1000001,
	VENUS_OUTPUT_ORDER_DECODE = 0x1000002,
	VENUS_VENC_H264_ENTROPY_CONTROL = 0x2005002,
	VENUS_VENC_RATE_CONTROL = 0x2005004,
	VENUS_VENC_TARGET_BITRATE = 0x2006001,
	VENUS_VENC_IDR_PERIOD = 0x2006002,
	VENUS_VENC_INTRA_PERIOD = 0x2006003,
	VENUS_VENC_REQUEST_SYNC_FRAME = 0x2006004,
	VENUS_VENC_MAX_BITRATE = 0x2006007,
	VENUS_VENC_SYNC_FRAME_SEQUENCE_HEADER = 0x2006008,
	VENUS_BITDEPTH_8 = 0,
	VENUS_BUFFER_COUNT_ACTUAL = 0x201001,
	VENUS_PLANE_CONSTRAINTS = 0x201002,
	VENUS_BUFFER_SIZE_ACTUAL = 0x20100c,
	VENUS_BUFFER_REQUIREMENTS = 0x202001,
	VENUS_CODEC_POWER_CONTROL = 5,
	VENUS_IMAGE_VERSION = 6,
	VENUS_ARCH_OX = 1,
	VENUS_ENCODER = 1,
	HFI_SESSION_TYPE_ENC = VENUS_ENCODER,
	VENUS_DECODER = 2,
	VENUS_H264 = 2,
	VENUS_HEVC = 0x2000,
	VENUS_RC_OFF = 0x1000001,
	VENUS_RC_VBR_VFR = 0x1000002,
	VENUS_RC_VBR_CFR = 0x1000003,
	VENUS_RC_CBR_VFR = 0x1000004,
	VENUS_RC_CBR_CFR = 0x1000005,
	VENUS_H264_PROFILE_BASELINE = 1,
	VENUS_H264_PROFILE_MAIN = 2,
	VENUS_H264_PROFILE_HIGH = 4,
	VENUS_H264_PROFILE_CONSTRAINED_BASE = 0x20,
	VENUS_H264_LEVEL_3 = 0x100,
	VENUS_H264_LEVEL_31 = 0x200,
	VENUS_H264_LEVEL_32 = 0x400,
	VENUS_H264_LEVEL_4 = 0x800,
	VENUS_H264_LEVEL_41 = 0x1000,
	VENUS_H264_LEVEL_42 = 0x2000,
	VENUS_H264_LEVEL_5 = 0x4000,
	VENUS_H264_LEVEL_51 = 0x8000,
	VENUS_H264_LEVEL_52 = 0x10000,
	VENUS_H264_ENTROPY_CAVLC = 1,
	VENUS_H264_ENTROPY_CABAC = 2,
	VENUS_H264_CABAC_MODEL_0 = 1,
	VENUS_PICTURE_I = 1,
	VENUS_PICTURE_P = 2,
	VENUS_PICTURE_B = 4,
	VENUS_PICTURE_IDR = 8,
	VENUS_BUFFER_INPUT = 1,
	VENUS_BUFFER_OUTPUT = 2,
	VENUS_BUFFER_OUTPUT2 = 3,
	VENUS_BUFFER_PERSIST = 4,
	VENUS_BUFFER_PERSIST_1 = 5,
	VENUS_BUFFER_SCRATCH = 6,
	VENUS_BUFFER_SCRATCH_1 = 7,
	VENUS_BUFFER_SCRATCH_2 = 8,
	VENUS_BUFFER_EXTRADATA_OUTPUT = 0xa,
	VENUS_BUFFER_EXTRADATA_OUTPUT2 = 0xb,
	VENUS_BUFFER_EXTRADATA_INPUT = 0xc,
	VENUS_FLUSH_INPUT = 0x1000001,
	VENUS_FLUSH_OUTPUT = 0x1000002,
	VENUS_FLUSH_OUTPUT2 = 0x1000003,
	VENUS_FLUSH_ALL = 0x1000004,
	VENUS_EVENT_SEQUENCE_CHANGED = 0x1000003,
	VENUS_SEQUENCE_SUFFICIENT = 0x1000001,
	VENUS_SEQUENCE_INSUFFICIENT = 0x1000002,
	VENUS_FLAG_EOS = 1,
	VENUS_FLAG_DECODE_ONLY = 4,
	VENUS_FLAG_CORRUPT = 8,
	VENUS_FLAG_END_OF_FRAME = 16,
	VENUS_FLAG_SYNCFRAME = 0x20,
	VENUS_FLAG_CODECCONFIG = 0x80,
	VENUS_FLAG_TIMESTAMP_INVALID = 0x100,
	VENUS_FLAG_DROP_FRAME = 0x20000000,
	VENUS_COLOR_NV12 = 2,
	VENUS_COLOR_NV12_UBWC = 0x8002,
	VENUS_NAL_START_CODES = 1,
	VENUS_BUFREQ_HEADER_WORDS = 5,
	VENUS_BUFREQ_WORDS = 8,
};

struct venus_h264_nv12 {
	uint32_t input_size[8], output_size[8], dpb_format[7], output_format[7], output_planes[15];
	uint32_t primary[7], secondary[7], input_format[6];
};

struct venus_hfi_flush {
	uint32_t words[4];
};

struct venus_hfi_output_order {
	uint32_t words[6];
};

struct venus_h264_enc_config {
	uint32_t input_size[8], output_size[8];
	uint32_t input_format[7], input_planes[15];
	uint32_t framerate[7], profile_level[7];
	uint32_t rate_control[6], bitrate[7], max_bitrate[7];
	uint32_t intra_period[7], idr_period[6];
	uint32_t seq_hdr[6], entropy[7];
};

struct venus_hfi_request_sync {
	uint32_t words[5];
};

static inline uint32_t
venus_nv12_stride(uint32_t width)
{
	return (width + 127u) & ~127u;
}

static inline uint32_t
venus_nv12_scanlines(uint32_t height)
{
	return (height + 31u) & ~31u;
}

static inline uint32_t
venus_nv12_frame_bytes(uint32_t width, uint32_t height)
{
	uint32_t stride = venus_nv12_stride(width);
	uint32_t y_lines = venus_nv12_scanlines(height);
	uint32_t uv_lines = (((height + 1u) / 2u) + 15u) & ~15u;
	return stride * (y_lines + uv_lines);
}

static inline struct venus_hfi_output_order
venus_output_order(uint32_t session, uint32_t order)
{
	return (struct venus_hfi_output_order) { { 24, VENUS_SESSION_SET_PROPERTY, session, 1,
	    VENUS_VDEC_OUTPUT_ORDER, order } };
}

static inline struct venus_hfi_flush
venus_session_flush(uint32_t session, uint32_t flush_type)
{
	return (struct venus_hfi_flush) { { 16, VENUS_SESSION_FLUSH, session, flush_type } };
}

static inline struct venus_h264_nv12
venus_nv12_config(uint32_t session, uint32_t codec, uint32_t width, uint32_t height,
    uint32_t stride_align, uint32_t scanline_align)
{
	(void)codec;
	if (!stride_align) {
		stride_align = 128;
	}
	if (!scanline_align) {
		scanline_align = 32;
	}
	uint32_t uv_align = scanline_align >= 2 ? scanline_align / 2 : 16;
	uint32_t max_stride = width > 8192 ? ((width + stride_align - 1u) & ~(stride_align - 1u)) : 8192;
	return (struct venus_h264_nv12) {
		.input_size = { 32, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_FRAME_SIZE, VENUS_BUFFER_INPUT, width, height },
		.output_size = { 32, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_FRAME_SIZE, VENUS_BUFFER_OUTPUT2, width, height },
		.dpb_format = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_UNCOMPRESSED_FORMAT_SELECT, VENUS_BUFFER_OUTPUT, VENUS_COLOR_NV12_UBWC },
		.output_format = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_UNCOMPRESSED_FORMAT_SELECT, VENUS_BUFFER_OUTPUT2, VENUS_COLOR_NV12 },
		.output_planes = { 60, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_PLANE_CONSTRAINTS, VENUS_BUFFER_OUTPUT2, 2,
		    stride_align, max_stride, scanline_align, 256,
		    stride_align, max_stride, uv_align, 256 },
		.primary = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VDEC_MULTI_STREAM, VENUS_BUFFER_OUTPUT, 0 },
		.secondary = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VDEC_MULTI_STREAM, VENUS_BUFFER_OUTPUT2, 1 },
		.input_format = { 24, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_NAL_STREAM_FORMAT_SELECT, VENUS_NAL_START_CODES },
	};
}

static inline struct venus_h264_nv12
venus_h264_nv12_config(uint32_t session, uint32_t width, uint32_t height)
{
	return venus_nv12_config(session, VENUS_H264, width, height, 128, 32);
}

static inline uint32_t
venus_h264_level_for_dims(uint32_t width, uint32_t height, uint32_t fps)
{
	uint64_t mbs = (uint64_t)((width + 15u) / 16u) * (uint64_t)((height + 15u) / 16u);
	uint64_t mbps = mbs * (fps ? fps : 30u);

	if (mbs <= 3600 && mbps <= 108000) {
		return VENUS_H264_LEVEL_31;
	}
	if (mbs <= 8192 && mbps <= 245760) {
		return VENUS_H264_LEVEL_4;
	}
	if (mbs <= 8704 && mbps <= 522240) {
		return VENUS_H264_LEVEL_42;
	}
	if (mbs <= 22080 && mbps <= 589824) {
		return VENUS_H264_LEVEL_5;
	}
	if (mbs <= 36864 && mbps <= 983040) {
		return VENUS_H264_LEVEL_51;
	}
	return VENUS_H264_LEVEL_52;
}

static inline struct venus_h264_enc_config
venus_h264_enc_config(uint32_t session, uint32_t width, uint32_t height, uint32_t fps,
    uint32_t bitrate, uint32_t profile, uint32_t keyframe_interval, uint32_t rc_mode)
{
	if (!fps) {
		fps = 30;
	}
	if (!bitrate) {
		bitrate = 4000000;
	}
	if (!profile) {
		profile = VENUS_H264_PROFILE_HIGH;
	}
	if (!keyframe_interval) {
		keyframe_interval = fps;
	}
	if (!rc_mode) {
		rc_mode = VENUS_RC_VBR_CFR;
	}
	uint32_t max_stride = width > 8192 ? ((width + 127u) & ~127u) : 8192;
	uint32_t level = venus_h264_level_for_dims(width, height, fps);
	uint32_t pframes = keyframe_interval > 1 ? keyframe_interval - 1u : 0u;
	bool baseline = profile == VENUS_H264_PROFILE_BASELINE ||
	    profile == VENUS_H264_PROFILE_CONSTRAINED_BASE;
	uint32_t entropy_mode = baseline ? VENUS_H264_ENTROPY_CAVLC : VENUS_H264_ENTROPY_CABAC;
	uint32_t cabac_model = baseline ? 0u : VENUS_H264_CABAC_MODEL_0;
	bool cbr = rc_mode == VENUS_RC_CBR_CFR || rc_mode == VENUS_RC_CBR_VFR;
	uint32_t max_bitrate = cbr ? bitrate :
	    (bitrate <= 66666666u ? bitrate + bitrate / 2u : 100000000u);

	return (struct venus_h264_enc_config) {
		.input_size = { 32, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_FRAME_SIZE, VENUS_BUFFER_INPUT, width, height },
		.output_size = { 32, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_FRAME_SIZE, VENUS_BUFFER_OUTPUT, width, height },
		.input_format = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_UNCOMPRESSED_FORMAT_SELECT, VENUS_BUFFER_INPUT, VENUS_COLOR_NV12 },
		.input_planes = { 60, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_PLANE_CONSTRAINTS, VENUS_BUFFER_INPUT, 2,
		    128, max_stride, 32, 256,
		    128, max_stride, 16, 256 },
		.framerate = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_FRAME_RATE, VENUS_BUFFER_OUTPUT, fps << 16 },
		.profile_level = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_PROFILE_LEVEL_CURRENT, profile, level },
		.rate_control = { 24, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_RATE_CONTROL, rc_mode },
		.bitrate = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_TARGET_BITRATE, bitrate, 0 },
		.max_bitrate = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_MAX_BITRATE, max_bitrate, 0 },
		.intra_period = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_INTRA_PERIOD, pframes, 0 },
		.idr_period = { 24, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_IDR_PERIOD, 1 },
		.seq_hdr = { 24, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_SYNC_FRAME_SEQUENCE_HEADER, 1 },
		.entropy = { 28, VENUS_SESSION_SET_PROPERTY, session, 1,
		    VENUS_VENC_H264_ENTROPY_CONTROL, entropy_mode, cabac_model },
	};
}

static inline struct venus_hfi_request_sync
venus_enc_request_sync(uint32_t session)
{
	return (struct venus_hfi_request_sync) {
		{ 20, VENUS_SESSION_SET_PROPERTY, session, 1, VENUS_VENC_REQUEST_SYNC_FRAME }
	};
}

static inline bool
venus_hfi_is_bufreq(const uint32_t *packet, unsigned words, uint32_t session)
{
	return words >= VENUS_BUFREQ_HEADER_WORDS + VENUS_BUFREQ_WORDS && words <= VENUS_PACKET_WORDS &&
	    (words - VENUS_BUFREQ_HEADER_WORDS) % VENUS_BUFREQ_WORDS == 0 && packet[0] == words * 4 &&
	    packet[1] == VENUS_SESSION_PROPERTY_INFO && packet[2] == session && packet[3] == 1 &&
	    packet[4] == VENUS_BUFFER_REQUIREMENTS;
}

static inline bool
venus_hfi_has_decode_buffers(const uint32_t *packet, unsigned words, uint32_t session)
{
	unsigned found = 0;

	if (!venus_hfi_is_bufreq(packet, words, session)) {
		return false;
	}
	for (unsigned i = VENUS_BUFREQ_HEADER_WORDS; i < words; i += VENUS_BUFREQ_WORDS) {
		uint32_t type = packet[i];

		if (type == VENUS_BUFFER_INPUT || type == VENUS_BUFFER_OUTPUT || type == VENUS_BUFFER_OUTPUT2) {
			unsigned mask = 1u << type;

			if ((found & mask) || !packet[i + 1]) {
				return false;
			}
			found |= mask;
		}
	}
	return found == ((1u << VENUS_BUFFER_INPUT) | (1u << VENUS_BUFFER_OUTPUT) | (1u << VENUS_BUFFER_OUTPUT2));
}

static inline bool
venus_hfi_has_encode_buffers(const uint32_t *packet, unsigned words, uint32_t session)
{
	unsigned found = 0;

	if (!venus_hfi_is_bufreq(packet, words, session)) {
		return false;
	}
	for (unsigned i = VENUS_BUFREQ_HEADER_WORDS; i < words; i += VENUS_BUFREQ_WORDS) {
		uint32_t type = packet[i];

		if (type == VENUS_BUFFER_INPUT || type == VENUS_BUFFER_OUTPUT) {
			unsigned mask = 1u << type;

			if ((found & mask) || !packet[i + 1]) {
				return false;
			}
			found |= mask;
		}
	}
	return found == ((1u << VENUS_BUFFER_INPUT) | (1u << VENUS_BUFFER_OUTPUT));
}

struct venus_queue {
	uint32_t status, start, type, words, packet_size, drops;
	uint32_t rx_watermark, tx_watermark, rx_request, tx_request;
	uint32_t rx_irq, tx_irq, read, write;
};

struct venus_hfi {
	uint32_t version, table_size, first_queue, queue_size, count, active;
	uint64_t host_cookie;
	char name[256];
	struct venus_queue queue[VENUS_QUEUES];
	uint32_t ring[VENUS_QUEUES][VENUS_RING_WORDS];
};

_Static_assert(sizeof(struct venus_queue) == 56, "HFI queue header size");
_Static_assert(__builtin_offsetof(struct venus_hfi, ring) == 456, "HFI table size");

static inline uint32_t
venus_next_session_id(uint32_t current)
{
	uint32_t next = current + 1u;
	return next ? next : 1u;
}

static inline void
venus_hfi_init(volatile struct venus_hfi *hfi)
{
	hfi->table_size = __builtin_offsetof(struct venus_hfi, ring);
	hfi->first_queue = __builtin_offsetof(struct venus_hfi, queue);
	hfi->queue_size = sizeof(struct venus_queue);
	hfi->count = hfi->active = VENUS_QUEUES;
	hfi->host_cookie = 1;
	hfi->name[0] = 'v';
	hfi->name[1] = 'i';
	hfi->name[2] = 'd';
	hfi->name[3] = 'c';
	for (unsigned i = 0; i < VENUS_QUEUES; i++) {
		hfi->queue[i].status = 1;
		hfi->queue[i].start = VENUS_IOVA + hfi->table_size + i * sizeof(hfi->ring[i]);
		hfi->queue[i].type = 0x01010000 | i;
		hfi->queue[i].words = VENUS_RING_WORDS;
		hfi->queue[i].rx_watermark = hfi->queue[i].tx_watermark = 1;
		hfi->queue[i].rx_request = i != VENUS_DBG;
	}
	hakios_barrier();
}

static inline bool
venus_hfi_write(volatile struct venus_hfi *hfi, const uint32_t *packet, unsigned words)
{
	volatile struct venus_queue *q = &hfi->queue[VENUS_CMD];
	unsigned read = q->read, write = q->write;

	if (words < 2 || words > VENUS_PACKET_WORDS || packet[0] != words * 4 ||
	    read >= VENUS_RING_WORDS || write >= VENUS_RING_WORDS ||
	    (read + VENUS_RING_WORDS - write - 1) % VENUS_RING_WORDS < words) {
		return false;
	}
	for (unsigned i = 0; i < words; i++) {
		hfi->ring[VENUS_CMD][(write + i) % VENUS_RING_WORDS] = packet[i];
	}
	hakios_barrier();
	q->write = (write + words) % VENUS_RING_WORDS;
	hakios_barrier();
	return true;
}

/* Returns packet words, zero for empty and -1 for a malformed ring/packet. */
static inline int
venus_hfi_read(volatile struct venus_hfi *hfi, unsigned queue, uint32_t *packet, unsigned capacity)
{
	volatile struct venus_queue *q = &hfi->queue[queue];
	unsigned read = q->read, write = q->write;

	if (read >= VENUS_RING_WORDS || write >= VENUS_RING_WORDS) {
		return -1;
	}
	if (read == write) {
		if (queue == VENUS_MSG) {
			q->rx_request = 1;
			hakios_barrier();
		}
		return 0;
	}
	hakios_barrier();
	unsigned size = hfi->ring[queue][read], words = size / 4;
	if ((size & 3) || words < 2 || words > capacity ||
	    words > (write + VENUS_RING_WORDS - read) % VENUS_RING_WORDS) {
		return -1;
	}
	for (unsigned i = 0; i < words; i++) {
		packet[i] = hfi->ring[queue][(read + i) % VENUS_RING_WORDS];
	}
	hakios_barrier();
	q->read = (read + words) % VENUS_RING_WORDS;
	hakios_barrier();
	return (int)words;
}

#endif
