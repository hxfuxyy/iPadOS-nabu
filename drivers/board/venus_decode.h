#ifndef HAKIOS_VENUS_DECODE_H
#define HAKIOS_VENUS_DECODE_H

#include "venus_device.h"
#include "venus_dma.h"

enum {
	VENUS_MAX_SESSIONS = HAKIOS_VENUS_MAX_SESSIONS,
	VENUS_PAYLOAD_OFFSET = 2 * VENUS_SMMU_BLOCK,
	VENUS_PAYLOAD_IOVA = VENUS_IOVA + VENUS_PAYLOAD_OFFSET,
	VENUS_PAYLOAD_LIMIT = 192 * 1024 * 1024,
	VENUS_PAYLOAD_LEAVES = VENUS_PAYLOAD_LIMIT / VENUS_SMMU_BLOCK,
	/* the first session may take the others' share too while they have nothing: 1600x2560 is about 300 MB */
	VENUS_PAYLOAD_POOL = VENUS_MAX_SESSIONS * VENUS_PAYLOAD_LIMIT,
	VENUS_DECODE_TABLE_BYTES = VENUS_SMMU_TABLE_BYTES +
	    VENUS_MAX_SESSIONS * VENUS_PAYLOAD_LEAVES * VENUS_SMMU_PAGE,
	VENUS_MAX_DECODE_BUFFERS = 80,
	VENUS_PROBE_INPUT_TAG = 1,
	VENUS_EMPTY_OUTPUT_PENDING = 0x1001001,
	VENUS_PROBE_NV12_BYTES = HAKIOS_VENUS_PROBE_BYTES + 3 * VENUS_SMMU_PAGE,
	VENUS_PROBE_UBWC_BYTES = HAKIOS_VENUS_PROBE_BYTES + 6 * VENUS_SMMU_PAGE,
};

_Static_assert((VENUS_IOVA >> 30) ==
    ((VENUS_PAYLOAD_IOVA + (uint64_t)VENUS_MAX_SESSIONS * VENUS_PAYLOAD_LIMIT - 1) >> 30),
    "Venus payloads share the HFI middle table");
_Static_assert(((VENUS_PAYLOAD_IOVA >> 21) & (VENUS_SMMU_ENTRIES - 1)) +
    VENUS_MAX_SESSIONS * VENUS_PAYLOAD_LEAVES <= VENUS_SMMU_ENTRIES,
    "Venus payload leaves fit in the HFI middle table");

static inline uint32_t
venus_slot_iova(unsigned slot)
{
	return VENUS_PAYLOAD_IOVA + slot * VENUS_PAYLOAD_LIMIT;
}

static inline bool
venus_payload_fits(unsigned slot, uint64_t bytes, uint64_t other_bytes)
{
	return slot == 0 ? bytes <= VENUS_PAYLOAD_LIMIT || (bytes <= VENUS_PAYLOAD_POOL && other_bytes == 0) :
	    bytes <= VENUS_PAYLOAD_LIMIT && other_bytes <= VENUS_PAYLOAD_LIMIT;
}

struct venus_decode_buffer {
	uint32_t type, size, iova, extra_size, extra_iova;
	uint32_t alignment, extra_alignment;
};

struct venus_decode_plan {
	uint32_t bytes, count, counts[VENUS_BUFFER_OUTPUT2 + 1];
	struct venus_decode_buffer buffer[VENUS_MAX_DECODE_BUFFERS];
};

static inline uint32_t
venus_buffer_type(uint32_t type)
{
	switch (type) {
	case 0x1000001: return VENUS_BUFFER_SCRATCH;
	case 0x1000005: return VENUS_BUFFER_SCRATCH_1;
	case 0x1000006: return VENUS_BUFFER_SCRATCH_2;
	case 0x1000002: return VENUS_BUFFER_EXTRADATA_INPUT;
	case 0x1000003: return VENUS_BUFFER_EXTRADATA_OUTPUT;
	case 0x1000004: return VENUS_BUFFER_EXTRADATA_OUTPUT2;
	default: return type;
	}
}

static inline uint32_t
venus_reserve_buffer(struct venus_decode_plan *plan, uint32_t size, uint32_t alignment, uint32_t page)
{
	if (alignment > VENUS_SMMU_BLOCK || (alignment & (alignment - 1)) ||
	    size > VENUS_PAYLOAD_POOL) {
		return 0;
	}
	if (alignment < page) {
		alignment = page;
	}
	uint32_t start = (plan->bytes + alignment - 1) & ~(alignment - 1);
	uint32_t end = (start + size + page - 1) & ~(page - 1);
	if (end > VENUS_PAYLOAD_POOL - page) {
		return 0;
	}
	plan->bytes = end + page;
	return VENUS_PAYLOAD_IOVA + start;
}

static inline bool
venus_plan_decode_ex(struct venus_decode_plan *plan, const uint32_t *p, unsigned words, uint32_t session,
    uint32_t page, uint32_t input_bytes, uint32_t width, uint32_t height)
{
	if (page < VENUS_SMMU_PAGE || page > VENUS_SMMU_BLOCK || (page & (page - 1)) ||
	    !venus_hfi_has_decode_buffers(p, words, session)) {
		return false;
	}
	*plan = (struct venus_decode_plan){ 0 };
	const uint32_t *req[VENUS_BUFFER_EXTRADATA_INPUT + 1] = { 0 };
	for (unsigned i = VENUS_BUFREQ_HEADER_WORDS; i < words; i += VENUS_BUFREQ_WORDS) {
		uint32_t type = venus_buffer_type(p[i]);
		if (type == 0 || type == 9 || type > VENUS_BUFFER_EXTRADATA_INPUT) {
			if (p[i + 1] && p[i + 5]) {
				return false;
			}
			continue;
		}
		if (req[type]) {
			return false;
		}
		req[type] = p + i;
	}
	if (req[VENUS_BUFFER_INPUT][1] < input_bytes) {
		return false;
	}
	const unsigned extra_type[] = { 0, VENUS_BUFFER_EXTRADATA_INPUT,
	    VENUS_BUFFER_EXTRADATA_OUTPUT, VENUS_BUFFER_EXTRADATA_OUTPUT2 };
	uint32_t nv12_floor = (width && height) ?
	    venus_nv12_frame_bytes(width, height) + 3 * VENUS_SMMU_PAGE : VENUS_PROBE_NV12_BYTES;
	uint32_t ubwc_floor = (width && height) ?
	    venus_nv12_frame_bytes(width, height) + 6 * VENUS_SMMU_PAGE : VENUS_PROBE_UBWC_BYTES;
	if (width == HAKIOS_VENUS_PROBE_WIDTH && height == HAKIOS_VENUS_PROBE_HEIGHT) {
		nv12_floor = VENUS_PROBE_NV12_BYTES;
		ubwc_floor = VENUS_PROBE_UBWC_BYTES;
	}
	const uint32_t output_floor[] = { 0, 0, ubwc_floor, nv12_floor };
	for (unsigned type = VENUS_BUFFER_INPUT; type <= VENUS_BUFFER_SCRATCH_2; type++) {
		const uint32_t *r = req[type];
		if (!r || !r[1]) {
			continue;
		}
		uint32_t count = r[5];
		uint32_t size = r[1];
		const uint32_t *extra = NULL;
		if (type <= VENUS_BUFFER_OUTPUT2) {
			if (count < r[3]) {
				count = r[3];
			}
			if (count < r[4]) {
				count = r[4];
			}
			if (!count) {
				return false;
			}
			plan->counts[type] = count;
			extra = req[extra_type[type]];
			if (size < output_floor[type]) {
				size = output_floor[type];
			}
		}
		if (count > VENUS_MAX_DECODE_BUFFERS - plan->count) {
			return false;
		}
		for (unsigned i = 0; i < count; i++) {
			struct venus_decode_buffer *b = &plan->buffer[plan->count++];
			b->type = r[0];
			b->size = size;
			b->alignment = r[7];
			b->iova = venus_reserve_buffer(plan, b->size, b->alignment, page);
			if (!b->iova) {
				return false;
			}
			if (extra && extra[1]) {
				b->extra_size = extra[1];
				b->extra_alignment = extra[7];
				b->extra_iova = venus_reserve_buffer(plan, b->extra_size, b->extra_alignment, page);
				if (!b->extra_iova) {
					return false;
				}
			}
		}
	}
	return true;
}

static inline bool
venus_plan_decode(struct venus_decode_plan *plan, const uint32_t *p, unsigned words, uint32_t session,
    uint32_t page, uint32_t input_bytes)
{
	return venus_plan_decode_ex(plan, p, words, session, page, input_bytes,
	    HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT);
}

static inline bool
venus_decode_plan_fits(const struct venus_decode_plan *mapped, const struct venus_decode_plan *required)
{
	unsigned i = 0;
	for (unsigned j = 0; j < required->count; j++) {
		const struct venus_decode_buffer *want = &required->buffer[j];
		while (i < mapped->count && venus_buffer_type(mapped->buffer[i].type) < venus_buffer_type(want->type)) {
			i++;
		}
		if (i == mapped->count) {
			return false;
		}
		const struct venus_decode_buffer *have = &mapped->buffer[i++];
		if (have->type != want->type || have->size < want->size || have->extra_size < want->extra_size ||
		    (want->alignment && (have->iova & (want->alignment - 1))) ||
		    (want->extra_alignment && (have->extra_iova & (want->extra_alignment - 1)))) {
			return false;
		}
	}
	return true;
}

struct venus_hfi_buf_count { uint32_t words[8]; };
struct venus_hfi_buf_size { uint32_t words[7]; };
struct venus_hfi_set_buffer { uint32_t words[9]; };
struct venus_hfi_release_buffer { uint32_t words[9]; };
struct venus_hfi_etb { uint32_t words[15]; };
struct venus_hfi_ftb { uint32_t words[11]; };

enum {
	VENUS_FBD_STREAM = 3,
	VENUS_FBD_ERROR = 5,
	VENUS_FBD_TS_HI = 6,
	VENUS_FBD_TS_LO = 7,
	VENUS_FBD_FLAGS = 8,
	VENUS_FBD_ALLOC = 12,
	VENUS_FBD_FILLED,
	VENUS_FBD_OFFSET,
	VENUS_FBD_WIDTH,
	VENUS_FBD_HEIGHT,
	VENUS_FBD_X,
	VENUS_FBD_Y,
	VENUS_FBD_TAG = 21,
	VENUS_FBD_ADDRESS = 23,
	VENUS_FBD_WORDS = 25,
};

struct venus_frame_info {
	uint32_t tag;
	uint32_t offset;
	uint32_t filled;
	uint32_t width;
	uint32_t height;
	uint32_t crop_x;
	uint32_t crop_y;
	uint32_t flags;
	uint64_t pts;
	bool is_output2;
};

struct venus_seq_change {
	uint32_t width;
	uint32_t height;
	uint32_t bit_depth;
	bool has_size;
	bool has_bit_depth;
};

static inline void
venus_plan_rebase(struct venus_decode_plan *plan, uint32_t iova_base)
{
	if (!plan || iova_base == VENUS_PAYLOAD_IOVA) {
		return;
	}
	uint32_t delta = iova_base - VENUS_PAYLOAD_IOVA;
	for (unsigned i = 0; i < plan->count; i++) {
		plan->buffer[i].iova += delta;
		if (plan->buffer[i].extra_iova) {
			plan->buffer[i].extra_iova += delta;
		}
	}
}

static inline bool
venus_dims_valid(uint32_t width, uint32_t height)
{
	return venus_dims_supported(width, height);
}

static inline bool
venus_fbd_should_requeue(bool seq_change_pending, bool reconfiguring, bool flushing)
{
	return !seq_change_pending && !reconfiguring && !flushing;
}

enum venus_seq_step {
	VENUS_SEQ_REJECT = 0,
	VENUS_SEQ_RESUME = 1,
	VENUS_SEQ_REALLOC = 2,
};

static inline enum venus_seq_step
venus_seq_change_step(uint32_t mode, const struct venus_seq_change *seq)
{
	if (seq->has_bit_depth && seq->bit_depth != VENUS_BITDEPTH_8) {
		return VENUS_SEQ_REJECT;
	}
	if (seq->has_size && !venus_dims_valid(seq->width, seq->height)) {
		return VENUS_SEQ_REJECT;
	}
	if (mode == VENUS_SEQUENCE_SUFFICIENT) {
		return VENUS_SEQ_RESUME;
	}
	if (mode == VENUS_SEQUENCE_INSUFFICIENT) {
		return VENUS_SEQ_REALLOC;
	}
	return VENUS_SEQ_REJECT;
}

static inline void
venus_parse_seq_changed(const uint32_t *p, unsigned words, struct venus_seq_change *out)
{
	*out = (struct venus_seq_change){ 0 };
	if (words < 6 || p[1] != VENUS_EVENT_NOTIFY || p[3] != VENUS_EVENT_SEQUENCE_CHANGED) {
		return;
	}
	unsigned props = p[5];
	unsigned at = 6;
	for (; at < words && props; props--) {
		uint32_t prop = p[at++];
		unsigned left = words - at;
		switch (prop) {
		case VENUS_FRAME_SIZE:
			if (left < 3) {
				return;
			}
			if (p[at + 1] && p[at + 2]) {
				out->width = p[at + 1];
				out->height = p[at + 2];
				out->has_size = true;
			}
			at += 3;
			break;
		case VENUS_PROFILE_LEVEL_CURRENT:
			if (left < 2) {
				return;
			}
			at += 2;
			break;
		case VENUS_VDEC_PIXEL_BITDEPTH:
			if (left < 2) {
				return;
			}
			out->bit_depth = p[at + 1];
			out->has_bit_depth = true;
			at += 2;
			break;
		case VENUS_VDEC_PIC_STRUCT:
		case VENUS_VDEC_COLOUR_SPACE:
		case VENUS_VDEC_ENTROPY:
			if (left < 1) {
				return;
			}
			at += 1;
			break;
		default:
			return;
		}
	}
}

static inline struct venus_hfi_buf_count
venus_buffer_count_actual(uint32_t session, uint32_t type, uint32_t count)
{
	return (struct venus_hfi_buf_count) { { 32, VENUS_SESSION_SET_PROPERTY,
	    session, 1, VENUS_BUFFER_COUNT_ACTUAL, type, count, count } };
}

static inline struct venus_hfi_buf_size
venus_buffer_size_actual(uint32_t session, uint32_t type, uint32_t size)
{
	return (struct venus_hfi_buf_size) { { 28, VENUS_SESSION_SET_PROPERTY,
	    session, 1, VENUS_BUFFER_SIZE_ACTUAL, type, size } };
}

static inline struct venus_hfi_set_buffer
venus_set_buffer(uint32_t session, const struct venus_decode_buffer *b)
{
	return (struct venus_hfi_set_buffer) { { 36, VENUS_SESSION_SET_BUFFERS,
	    session, b->type, b->size, 0, b->size, 1, b->iova } };
}

static inline struct venus_hfi_release_buffer
venus_release_buffer(uint32_t session, const struct venus_decode_buffer *b)
{
	return (struct venus_hfi_release_buffer) { { 36, VENUS_SESSION_RELEASE_BUFFERS,
	    session, b->type, b->size, 0, 1, 1, b->iova } };
}

static inline struct venus_hfi_etb
venus_empty_buffer_ex(uint32_t session, const struct venus_decode_buffer *b, uint32_t bytes,
    uint64_t pts, uint32_t flags, uint32_t tag)
{
	return (struct venus_hfi_etb) { { 60, VENUS_SESSION_EMPTY_BUFFER,
	    session, (uint32_t)(pts >> 32), (uint32_t)pts, flags, 0, 0, 0,
	    b->size, bytes, tag, b->iova, b->extra_iova, 0 } };
}

static inline struct venus_hfi_etb
venus_empty_buffer(uint32_t session, const struct venus_decode_buffer *b, uint32_t bytes)
{
	return venus_empty_buffer_ex(session, b, bytes, 1,
	    VENUS_FLAG_END_OF_FRAME | VENUS_FLAG_EOS, VENUS_PROBE_INPUT_TAG);
}

static inline struct venus_hfi_ftb
venus_fill_buffer(uint32_t session, const struct venus_decode_buffer *b, uint32_t tag)
{
	return (struct venus_hfi_ftb) { { 44, VENUS_SESSION_FILL_BUFFER,
	    session, b->type == VENUS_BUFFER_OUTPUT2, 0, b->size, 0, tag, b->iova,
	    b->extra_iova, b->extra_size } };
}

static inline bool
venus_empty_done_tag(const uint32_t *p, unsigned words, const struct venus_decode_buffer *input, uint32_t tag)
{
	return words >= 9 && (!p[3] || p[3] == VENUS_EMPTY_OUTPUT_PENDING) &&
	    p[6] == tag && p[7] == input->iova &&
	    p[4] <= input->size && p[5] <= input->size - p[4];
}

static inline bool
venus_empty_done(const uint32_t *p, unsigned words, const struct venus_decode_buffer *input)
{
	return venus_empty_done_tag(p, words, input, VENUS_PROBE_INPUT_TAG);
}

static inline int
venus_fill_done_ex(const uint32_t *p, unsigned words, const struct venus_decode_plan *plan,
    uint32_t expected_width, uint32_t expected_height, struct venus_frame_info *info)
{
	if (words < VENUS_FBD_WORDS || p[VENUS_FBD_TAG] >= plan->count) {
		return -1;
	}
	const struct venus_decode_buffer *b = &plan->buffer[p[VENUS_FBD_TAG]];
	uint32_t offset = p[VENUS_FBD_OFFSET], filled = p[VENUS_FBD_FILLED];
	if ((b->type != VENUS_BUFFER_OUTPUT && b->type != VENUS_BUFFER_OUTPUT2) ||
	    p[VENUS_FBD_STREAM] != (uint32_t)(b->type == VENUS_BUFFER_OUTPUT2) ||
	    p[VENUS_FBD_ERROR] || p[VENUS_FBD_ADDRESS] != b->iova ||
	    p[VENUS_FBD_ALLOC] > b->size || offset > b->size || filled > b->size - offset) {
		return -1;
	}
	uint32_t width = p[VENUS_FBD_WIDTH] ? p[VENUS_FBD_WIDTH] : expected_width;
	uint32_t height = p[VENUS_FBD_HEIGHT] ? p[VENUS_FBD_HEIGHT] : expected_height;
	if (info) {
		info->tag = p[VENUS_FBD_TAG];
		info->offset = offset;
		info->filled = filled;
		info->width = width;
		info->height = height;
		info->crop_x = p[VENUS_FBD_X];
		info->crop_y = p[VENUS_FBD_Y];
		info->flags = p[VENUS_FBD_FLAGS];
		info->pts = ((uint64_t)p[VENUS_FBD_TS_HI] << 32) | p[VENUS_FBD_TS_LO];
		info->is_output2 = b->type == VENUS_BUFFER_OUTPUT2;
	}
	if (b->type != VENUS_BUFFER_OUTPUT2 || !filled) {
		return 0;
	}
	if (p[VENUS_FBD_FLAGS] & (VENUS_FLAG_DECODE_ONLY | VENUS_FLAG_DROP_FRAME)) {
		return 0;
	}
	if (width && height) {
		uint64_t min_bytes = (uint64_t)width * height * 3 / 2;
		if (filled < min_bytes) {
			return (p[VENUS_FBD_FLAGS] & VENUS_FLAG_CORRUPT) ? 0 : -1;
		}
	}
	return 1;
}

static inline int
venus_fill_done(const uint32_t *p, unsigned words, const struct venus_decode_plan *plan)
{
	struct venus_frame_info info;
	int r = venus_fill_done_ex(p, words, plan, HAKIOS_VENUS_PROBE_WIDTH, HAKIOS_VENUS_PROBE_HEIGHT, &info);
	if (r <= 0) {
		return r;
	}
	if ((info.flags & VENUS_FLAG_CORRUPT) || info.filled < HAKIOS_VENUS_PROBE_BYTES || info.offset ||
	    info.width != HAKIOS_VENUS_PROBE_WIDTH || info.height != HAKIOS_VENUS_PROBE_HEIGHT ||
	    info.crop_x || info.crop_y) {
		return -1;
	}
	return 1;
}

struct venus_hfi_enc_etb { uint32_t words[16]; };

enum {
	VENUS_ENC_FBD_TS_HI = 3,
	VENUS_ENC_FBD_TS_LO = 4,
	VENUS_ENC_FBD_ERROR = 5,
	VENUS_ENC_FBD_FLAGS = 6,
	VENUS_ENC_FBD_OFFSET = 10,
	VENUS_ENC_FBD_ALLOC = 11,
	VENUS_ENC_FBD_FILLED = 12,
	VENUS_ENC_FBD_INPUT_TAG = 13,
	VENUS_ENC_FBD_TAG = 14,
	VENUS_ENC_FBD_PICTYPE = 15,
	VENUS_ENC_FBD_ADDRESS = 16,
	VENUS_ENC_FBD_WORDS = 18,
};

struct venus_enc_frame_info {
	uint32_t tag;
	uint32_t offset;
	uint32_t filled;
	uint32_t flags;
	uint32_t picture_type;
	uint64_t pts;
};

static inline bool
venus_plan_encode(struct venus_decode_plan *plan, const uint32_t *p, unsigned words, uint32_t session,
    uint32_t page, uint32_t width, uint32_t height)
{
	if (page < VENUS_SMMU_PAGE || page > VENUS_SMMU_BLOCK || (page & (page - 1)) ||
	    !venus_dims_valid(width, height) || !venus_hfi_has_encode_buffers(p, words, session)) {
		return false;
	}
	*plan = (struct venus_decode_plan){ 0 };
	const uint32_t *req[VENUS_BUFFER_EXTRADATA_INPUT + 1] = { 0 };
	for (unsigned i = VENUS_BUFREQ_HEADER_WORDS; i < words; i += VENUS_BUFREQ_WORDS) {
		uint32_t type = venus_buffer_type(p[i]);
		if (type == VENUS_BUFFER_RECON) {
			continue;
		}
		if (type == 0 || type > VENUS_BUFFER_EXTRADATA_INPUT) {
			if (p[i + 1] && p[i + 5]) {
				return false;
			}
			continue;
		}
		if (req[type]) {
			return false;
		}
		req[type] = p + i;
	}
	const unsigned extra_type[] = { 0, VENUS_BUFFER_EXTRADATA_INPUT, VENUS_BUFFER_EXTRADATA_OUTPUT };
	uint32_t input_floor = venus_nv12_frame_bytes(width, height);
	uint32_t output_floor = input_floor / 2u < 65536u ? 65536u : input_floor / 2u;
	for (unsigned type = VENUS_BUFFER_INPUT; type <= VENUS_BUFFER_SCRATCH_2; type++) {
		if (type == VENUS_BUFFER_OUTPUT2) {
			continue;
		}
		const uint32_t *r = req[type];
		if (!r || !r[1]) {
			continue;
		}
		uint32_t count = r[5];
		uint32_t size = r[1];
		const uint32_t *extra = NULL;
		if (type <= VENUS_BUFFER_OUTPUT) {
			if (count < r[3]) {
				count = r[3];
			}
			if (count < r[4]) {
				count = r[4];
			}
			if (!count) {
				return false;
			}
			plan->counts[type] = count;
			extra = req[extra_type[type]];
			uint32_t floor = type == VENUS_BUFFER_INPUT ? input_floor : output_floor;
			if (size < floor) {
				size = floor;
			}
		}
		if (count > VENUS_MAX_DECODE_BUFFERS - plan->count) {
			return false;
		}
		for (unsigned i = 0; i < count; i++) {
			struct venus_decode_buffer *b = &plan->buffer[plan->count++];
			b->type = r[0];
			b->size = size;
			b->alignment = r[7];
			b->iova = venus_reserve_buffer(plan, b->size, b->alignment, page);
			if (!b->iova) {
				return false;
			}
			if (extra && extra[1]) {
				b->extra_size = extra[1];
				b->extra_alignment = extra[7];
				b->extra_iova = venus_reserve_buffer(plan, b->extra_size, b->extra_alignment, page);
				if (!b->extra_iova) {
					return false;
				}
			}
		}
	}
	return true;
}

static inline struct venus_hfi_enc_etb
venus_enc_empty_buffer(uint32_t session, const struct venus_decode_buffer *b, uint32_t bytes,
    uint64_t pts, uint32_t flags, uint32_t tag)
{
	return (struct venus_hfi_enc_etb) { { 64, VENUS_SESSION_EMPTY_BUFFER,
	    session, 0, (uint32_t)(pts >> 32), (uint32_t)pts, flags, 0, 0,
	    b->size, bytes, 0, tag, b->iova, b->extra_iova, 0 } };
}

static inline int
venus_enc_fill_done(const uint32_t *p, unsigned words, const struct venus_decode_plan *plan,
    struct venus_enc_frame_info *info)
{
	if (words < VENUS_ENC_FBD_WORDS || p[VENUS_ENC_FBD_TAG] >= plan->count) {
		return -1;
	}
	const struct venus_decode_buffer *b = &plan->buffer[p[VENUS_ENC_FBD_TAG]];
	uint32_t offset = p[VENUS_ENC_FBD_OFFSET], filled = p[VENUS_ENC_FBD_FILLED];
	if (b->type != VENUS_BUFFER_OUTPUT || p[VENUS_ENC_FBD_ERROR] ||
	    p[VENUS_ENC_FBD_ADDRESS] != b->iova || p[VENUS_ENC_FBD_ALLOC] > b->size ||
	    offset > b->size || filled > b->size - offset) {
		return -1;
	}
	if (info) {
		info->tag = p[VENUS_ENC_FBD_TAG];
		info->offset = offset;
		info->filled = filled;
		info->flags = p[VENUS_ENC_FBD_FLAGS];
		info->picture_type = p[VENUS_ENC_FBD_PICTYPE];
		info->pts = ((uint64_t)p[VENUS_ENC_FBD_TS_HI] << 32) | p[VENUS_ENC_FBD_TS_LO];
	}
	return filled ? 1 : 0;
}

static inline bool
venus_probe_pixels(const uint8_t *nv12)
{
	for (unsigned i = 0; i < HAKIOS_VENUS_PROBE_BYTES; i++) {
		bool right = i % HAKIOS_VENUS_PROBE_WIDTH >= HAKIOS_VENUS_PROBE_WIDTH / 2;
		unsigned expected = right ? 41 : 81;
		if (i >= HAKIOS_VENUS_PROBE_Y_BYTES) {
			expected = right ? 240 : 90;
			if (i & 1) {
				expected = right ? 110 : 240;
			}
		}
		if (nv12[i] + 2u < expected || nv12[i] > expected + 2u) {
			return false;
		}
	}
	return true;
}

static const uint8_t venus_probe_idr[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x0b, 0xdc, 0x20, 0x46, 0xc0,
  0x44, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x03, 0x00, 0xc8, 0x3c,
  0x50, 0xae, 0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x0f, 0xc8, 0x00, 0x00,
  0x01, 0x65, 0x88, 0x84, 0x3a, 0x11, 0x8a, 0x00, 0x02, 0x18, 0xf1, 0xc0,
  0x00, 0x40, 0xf6, 0x38, 0x00, 0x08, 0x79, 0x49, 0xc9, 0xc9, 0xc4, 0x62,
  0x80, 0x00, 0x85, 0x1c, 0x70, 0x00, 0x11, 0x4e, 0x8e, 0x00, 0x02, 0x23,
  0xf2, 0x72, 0x72, 0x75, 0xd7, 0x5d, 0x74, 0xf5, 0xd7, 0x5d, 0x75, 0xd7,
  0x5d, 0x3d, 0x75, 0xd7, 0x5d, 0x75, 0xd7, 0x4f, 0x5d, 0x75, 0xd7, 0x5d,
  0x75, 0xd3, 0xd7, 0x5d, 0x75, 0xd7, 0x5d, 0x74, 0xf5, 0xd7, 0x5d, 0x75,
  0xd7, 0x5d, 0x3d, 0x75, 0xd7, 0x5d, 0x75, 0xd7, 0x4f, 0x5d, 0x75, 0xe0
};

#endif
