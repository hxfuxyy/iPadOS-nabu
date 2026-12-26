#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../drivers/board/venus_decode.h"
#include "../drivers/board/smmu.h"
#include "../components/videotoolbox/venus_enc_util.h"

static void
test_dma_tables(void)
{
	uint64_t tables[VENUS_SMMU_TABLE_BYTES / sizeof(uint64_t)] = { 0 };
	const uint64_t pool = 0xb1204000;
	const uint64_t pa[] = { 0x140001000, 0x180004000, 0x100005000, 0x170006000 };
	const uint64_t attrs = (3ull << 53) | 0xf43;
	const unsigned middle_index = (VENUS_IOVA >> 21) & 511;
	uint64_t *middle = tables + VENUS_SMMU_ENTRIES;
	uint64_t *leaf = middle + VENUS_SMMU_ENTRIES;

	venus_dma_tables(tables, pa, pool);
	for (unsigned i = 0; i < VENUS_SMMU_ENTRIES; i++) {
		assert(tables[i] == (i == VENUS_IOVA >> 30 ? (pa[1] | 3) : 0));
		if (i >= middle_index && i < middle_index + VENUS_SMMU_LEAVES) {
			assert(middle[i] == (pa[2 + i - middle_index] | 3));
		} else {
			assert(middle[i] == 0);
		}
	}
	for (unsigned i = 0; i < VENUS_SMMU_LEAVES * VENUS_SMMU_ENTRIES; i++) {
		unsigned offset = i * VENUS_SMMU_PAGE;
		assert(leaf[i] == (offset < VENUS_UC_SIZE ? ((pool + offset) | attrs) : 0));
	}
	assert((leaf[VENUS_SFR_OFFSET / VENUS_SMMU_PAGE] & ~attrs) == pool + VENUS_SFR_OFFSET);
}

static void
test_h264_nv12_config(void)
{
	const struct venus_h264_nv12 config = venus_h264_nv12_config(42, 1920, 1080);
	const uint32_t expected[][15] = {
		{ 32, 0x11001, 42, 1, 0x1001, 1, 1920, 1080 },
		{ 32, 0x11001, 42, 1, 0x1001, 3, 1920, 1080 },
		{ 28, 0x11001, 42, 1, 0x1003, 2, 0x8002 },
		{ 28, 0x11001, 42, 1, 0x1003, 3, 2 },
		{ 60, 0x11001, 42, 1, 0x201002, 3, 2, 128, 8192, 32, 256, 128, 8192, 16, 256 },
		{ 28, 0x11001, 42, 1, 0x1003001, 2, 0 },
		{ 28, 0x11001, 42, 1, 0x1003001, 3, 1 },
		{ 24, 0x11001, 42, 1, 0x100b, 1 },
	};

	assert(memcmp(config.input_size, expected[0], sizeof(config.input_size)) == 0);
	assert(memcmp(config.output_size, expected[1], sizeof(config.output_size)) == 0);
	assert(memcmp(config.dpb_format, expected[2], sizeof(config.dpb_format)) == 0);
	assert(memcmp(config.output_format, expected[3], sizeof(config.output_format)) == 0);
	assert(memcmp(config.output_planes, expected[4], sizeof(config.output_planes)) == 0);
	assert(memcmp(config.primary, expected[5], sizeof(config.primary)) == 0);
	assert(memcmp(config.secondary, expected[6], sizeof(config.secondary)) == 0);
	assert(memcmp(config.input_format, expected[7], sizeof(config.input_format)) == 0);
}

static void
test_decode_bufreq(void)
{
	uint32_t reply[] = {
		148, 0x221009, 42, 1, 0x202001,
		7, 0, 0, 0, 0, 0, 1, 256,
		2, 3133440, 0, 6, 6, 6, 1, 256,
		1, 1048576, 0, 2, 2, 2, 1, 256,
		3, 3133440, 0, 6, 6, 6, 1, 256,
	};
	const unsigned words = sizeof(reply) / sizeof(reply[0]);

	assert(venus_hfi_has_decode_buffers(reply, words, 42));
	assert(!venus_hfi_has_decode_buffers(reply, words - 1, 42));
	assert(!venus_hfi_has_decode_buffers(reply, words, 41));
	reply[0] -= 4;
	assert(!venus_hfi_has_decode_buffers(reply, words, 42));
	reply[0] += 4;
	reply[29] = 0;
	assert(venus_hfi_is_bufreq(reply, words, 42));
	assert(!venus_hfi_has_decode_buffers(reply, words, 42));
	reply[29] = 3;
	reply[21] = 2;
	assert(venus_hfi_is_bufreq(reply, words, 42));
	assert(!venus_hfi_has_decode_buffers(reply, words, 42));
	reply[5] = 2;
	reply[6] = 3133440;
	reply[21] = 1;
	assert(!venus_hfi_has_decode_buffers(reply, words, 42));
	reply[5] = 7;
	reply[14] = 0;
	assert(!venus_hfi_has_decode_buffers(reply, words, 42));
}

static void
test_frame_probe(void)
{
	uint32_t reply[] = {
		180, 0x221009, 42, 1, 0x202001,
		0x1000005, 8192, 0, 0, 0, 1, 1, 256,
		2, 49152, 0, 2, 1, 1, 1, 4096,
		1, 32768, 0, 1, 1, 1, 1, 256,
		3, 36864, 0, 2, 1, 1, 1, 65536,
		0xb, 1024, 0, 0, 0, 1, 1, 4096,
	};
	const unsigned words = sizeof(reply) / sizeof(reply[0]);
	struct venus_decode_plan plan, changed;
	assert(venus_plan_decode(&plan, reply, words, 42, 16384, sizeof(venus_probe_idr)));
	assert(plan.counts[1] == 1 && plan.counts[2] == 2 && plan.counts[3] == 2 && plan.count == 6);
	assert(plan.buffer[0].iova == VENUS_PAYLOAD_IOVA);
	assert(plan.buffer[1].iova == VENUS_PAYLOAD_IOVA + 49152);
	assert(plan.buffer[3].iova % 65536 == 0);
	assert(plan.buffer[3].extra_iova >= plan.buffer[3].iova + plan.buffer[3].size + 16384);
	assert(plan.buffer[4].iova >= plan.buffer[3].extra_iova + 32768);
	assert(plan.bytes <= VENUS_PAYLOAD_LIMIT);

	const struct venus_hfi_set_buffer scratch = venus_set_buffer(42, &plan.buffer[5]);
	const uint32_t set[] = { 36, 0x11002, 42, 0x1000005, 8192, 0, 8192, 1, plan.buffer[5].iova };
	assert(memcmp(scratch.words, set, sizeof(set)) == 0);
	const struct venus_hfi_etb empty = venus_empty_buffer(42, &plan.buffer[0], sizeof(venus_probe_idr));
	const uint32_t etb[] = { 60, 0x211004, 42, 0, 1, 17, 0, 0, 0, 32768, 120, 1, VENUS_PAYLOAD_IOVA, 0, 0 };
	assert(memcmp(empty.words, etb, sizeof(etb)) == 0);
	const struct venus_hfi_ftb fill = venus_fill_buffer(42, &plan.buffer[3], 3);
	const uint32_t ftb[] = { 44, 0x211005, 42, 1, 0, 36864, 0, 3,
	    plan.buffer[3].iova, plan.buffer[3].extra_iova, 1024 };
	assert(memcmp(fill.words, ftb, sizeof(ftb)) == 0);
	assert(venus_fill_buffer(42, &plan.buffer[1], 1).words[3] == 0);

	uint32_t ebd[] = { 36, 0x221007, 42, 0, 0, 0, 1, VENUS_PAYLOAD_IOVA, 0 };
	assert(venus_empty_done(ebd, 9, &plan.buffer[0]));
	assert(!venus_empty_done(ebd, 8, &plan.buffer[0]));
	ebd[7] += 4;
	assert(!venus_empty_done(ebd, 9, &plan.buffer[0]));
	ebd[7] -= 4;
	ebd[3] = 0x1001001;
	assert(venus_empty_done(ebd, 9, &plan.buffer[0]));
	ebd[4] = 1;
	ebd[5] = 32768;
	assert(!venus_empty_done(ebd, 9, &plan.buffer[0]));

	uint32_t fbd[] = { 100, 0x221008, 42, 1, 0, 0, 0, 1, 1, 0, 0, 0, 36864,
	    24576, 0, 128, 128, 0, 0, 1, 0, 3, 8, plan.buffer[3].iova, plan.buffer[3].extra_iova };
	assert(venus_fill_done(fbd, 25, &plan) == 1);
	assert(venus_fill_done(fbd, 24, &plan) == -1);
	fbd[13] = 0;
	assert(venus_fill_done(fbd, 25, &plan) == 0);
	fbd[13] = 24576;
	fbd[8] = VENUS_FLAG_CORRUPT;
	assert(venus_fill_done(fbd, 25, &plan) == -1);
	fbd[8] = 1;
	fbd[23]++;
	assert(venus_fill_done(fbd, 25, &plan) == -1);
	fbd[23] = plan.buffer[3].iova;
	fbd[14] = 36864;
	assert(venus_fill_done(fbd, 25, &plan) == -1);

	reply[16] = 1;
	assert(venus_plan_decode(&changed, reply, words, 42, 16384, sizeof(venus_probe_idr)));
	assert(venus_decode_plan_fits(&plan, &changed));
	assert(!venus_decode_plan_fits(&changed, &plan));
	reply[30] += 512;
	assert(venus_plan_decode(&changed, reply, words, 42, 16384, sizeof(venus_probe_idr)));
	assert(!venus_decode_plan_fits(&plan, &changed));
	reply[36] = 65535;
	assert(!venus_plan_decode(&changed, reply, words, 42, 16384, sizeof(venus_probe_idr)));
	reply[36] = 65536;
	reply[30] = VENUS_PAYLOAD_POOL;
	assert(!venus_plan_decode(&changed, reply, words, 42, 16384, sizeof(venus_probe_idr)));
	reply[30] = 36864;
	reply[26] = UINT32_MAX;
	assert(!venus_plan_decode(&changed, reply, words, 42, 16384, sizeof(venus_probe_idr)));
}

static void
test_probe_pixels(void)
{
	uint8_t frame[HAKIOS_VENUS_PROBE_BYTES] = { 0 };
	assert(!venus_probe_pixels(frame));
	for (unsigned i = 0; i < HAKIOS_VENUS_PROBE_HEIGHT; i++) {
		memset(frame + i * 128, 81, 64);
		memset(frame + i * 128 + 64, 41, 64);
	}
	for (unsigned i = HAKIOS_VENUS_PROBE_Y_BYTES; i < sizeof(frame); i += 2) {
		bool right = (i % 128) >= 64;
		frame[i] = right ? 240 : 90;
		frame[i + 1] = right ? 110 : 240;
	}
	assert(venus_probe_pixels(frame));
	frame[sizeof(frame) - 1] = 0;
	assert(!venus_probe_pixels(frame));
}

static void
test_hevc_and_flush_config(void)
{
	assert(VENUS_HEVC == 0x2000);
	assert(VENUS_SESSION_FLUSH == 0x211008);
	assert(VENUS_FLUSH_DONE == 0x221006);
	assert(venus_nv12_stride(1920) == 1920);
	assert(venus_nv12_stride(1280) == 1280);
	assert(venus_nv12_stride(854) == 896);
	assert(venus_nv12_scanlines(1080) == 1088);
	assert(venus_nv12_frame_bytes(1920, 1080) == 1920u * (1088u + 544u));

	const struct venus_h264_nv12 hevc = venus_nv12_config(7, VENUS_HEVC, 3840, 2160, 256, 64);
	const uint32_t expected_in[] = { 32, 0x11001, 7, 1, 0x1001, 1, 3840, 2160 };
	const uint32_t expected_out[] = { 32, 0x11001, 7, 1, 0x1001, 3, 3840, 2160 };
	const uint32_t expected_planes[] = {
		60, 0x11001, 7, 1, 0x201002, 3, 2, 256, 8192, 64, 256, 256, 8192, 32, 256
	};
	assert(memcmp(hevc.input_size, expected_in, sizeof(expected_in)) == 0);
	assert(memcmp(hevc.output_size, expected_out, sizeof(expected_out)) == 0);
	assert(memcmp(hevc.output_planes, expected_planes, sizeof(expected_planes)) == 0);

	const struct venus_hfi_flush flush = venus_session_flush(7, VENUS_FLUSH_ALL);
	const uint32_t expected_flush[] = { 16, 0x211008, 7, 0x1000004 };
	assert(memcmp(flush.words, expected_flush, sizeof(expected_flush)) == 0);
}

static void
test_streaming_pts_tags_and_resize(void)
{
	uint32_t reply_720p[] = {
		148, 0x221009, 7, 1, 0x202001,
		7, 65536, 0, 0, 0, 1, 1, 256,
		2, 1600000, 0, 4, 4, 4, 1, 4096,
		1, 524288, 0, 2, 2, 2, 1, 256,
		3, 1500000, 0, 4, 4, 4, 1, 4096,
	};
	uint32_t reply_1080p[] = {
		148, 0x221009, 7, 1, 0x202001,
		7, 131072, 0, 0, 0, 1, 1, 256,
		2, 3400000, 0, 6, 6, 6, 1, 4096,
		1, 1048576, 0, 2, 2, 2, 1, 256,
		3, 3200000, 0, 6, 6, 6, 1, 4096,
	};
	const unsigned words = sizeof(reply_720p) / sizeof(reply_720p[0]);
	struct venus_decode_plan plan_720p, plan_1080p;
	assert(venus_plan_decode_ex(&plan_720p, reply_720p, words, 7, 16384, 0, 1280, 720));
	assert(venus_plan_decode_ex(&plan_1080p, reply_1080p, words, 7, 16384, 0, 1920, 1080));
	assert(plan_720p.bytes <= VENUS_PAYLOAD_LIMIT);
	assert(plan_1080p.bytes <= VENUS_PAYLOAD_LIMIT);
	assert(!venus_decode_plan_fits(&plan_720p, &plan_1080p));
	assert(venus_decode_plan_fits(&plan_1080p, &plan_720p));

	assert(VENUS_FLAG_SYNCFRAME == 0x20);
	assert(VENUS_FLAG_CODECCONFIG == 0x80);
	const uint64_t pts = 0x0000000512345678ULL;
	const uint32_t flags = VENUS_FLAG_END_OF_FRAME | VENUS_FLAG_SYNCFRAME;
	assert(flags == 0x30);
	assert(VENUS_FLAG_CODECCONFIG == 0x80);
	const struct venus_hfi_etb etb = venus_empty_buffer_ex(7, &plan_720p.buffer[1], 4096, pts, flags, 77);
	assert(etb.words[2] == 7);
	assert(etb.words[3] == 5);
	assert(etb.words[4] == 0x12345678u);
	assert(etb.words[5] == flags);
	assert(etb.words[10] == 4096);
	assert(etb.words[11] == 77);
	assert(etb.words[12] == plan_720p.buffer[1].iova);

	uint32_t ebd[] = { 36, 0x221007, 7, 0, 0, 0, 77, plan_720p.buffer[1].iova, 0 };
	assert(venus_empty_done_tag(ebd, 9, &plan_720p.buffer[1], 77));
	assert(!venus_empty_done_tag(ebd, 9, &plan_720p.buffer[1], 76));

	unsigned out2_idx = plan_720p.counts[VENUS_BUFFER_INPUT] + plan_720p.counts[VENUS_BUFFER_OUTPUT];
	uint32_t frame_bytes = venus_nv12_frame_bytes(1280, 720);
	assert(frame_bytes < plan_720p.buffer[out2_idx].size);
	unsigned out2_1080p = plan_1080p.counts[VENUS_BUFFER_INPUT] + plan_1080p.counts[VENUS_BUFFER_OUTPUT];
	assert(plan_1080p.buffer[out2_1080p].type == VENUS_BUFFER_OUTPUT2);
	assert(venus_nv12_frame_bytes(1920, 1080) < plan_1080p.buffer[out2_1080p].size);
	uint32_t fbd[] = {
		100, 0x221008, 7, 1, 0, 0, 5, 0x12345678u, 0, 0, 0, 0,
		plan_720p.buffer[out2_idx].size, frame_bytes, 0, 1280, 720, 0, 0,
		77, 0, out2_idx, 8, plan_720p.buffer[out2_idx].iova, 0
	};
	struct venus_frame_info info;
	assert(venus_fill_done_ex(fbd, 25, &plan_720p, 1280, 720, &info) == 1);
	assert(info.pts == pts);
	assert(info.width == 1280 && info.height == 720);
	assert(info.tag == out2_idx && info.is_output2);

	fbd[VENUS_FBD_FILLED] = 0;
	fbd[VENUS_FBD_FLAGS] = VENUS_FLAG_EOS;
	assert(venus_fill_done_ex(fbd, 25, &plan_720p, 1280, 720, &info) == 0);
	assert((info.flags & VENUS_FLAG_EOS) != 0);

	fbd[VENUS_FBD_FILLED] = 100;
	fbd[VENUS_FBD_FLAGS] = 0;
	assert(venus_fill_done_ex(fbd, 25, &plan_720p, 1280, 720, &info) == -1);

	unsigned dpb_idx = plan_720p.counts[VENUS_BUFFER_INPUT];
	uint32_t dpb_fbd[] = {
		100, 0x221008, 7, 0, 0, 0, 5, 0x12345678u, 0, 0, 0, 0,
		plan_720p.buffer[dpb_idx].size, 0, 0, 1280, 720, 0, 0,
		77, 0, dpb_idx, 8, plan_720p.buffer[dpb_idx].iova, 0
	};
	assert(venus_fill_done_ex(dpb_fbd, 25, &plan_720p, 1280, 720, &info) == 0);
	assert(!info.is_output2);

	assert((VENUS_FRAME_FLAG_RESIZE & (VENUS_FRAME_FLAG_EOS | VENUS_FRAME_FLAG_CONFIG |
	    VENUS_FRAME_FLAG_KEYFRAME | VENUS_FRAME_FLAG_CORRUPT | VENUS_FRAME_FLAG_DROP)) == 0);
	assert(VENUS_IOC_CREATE_SESSION != 0 && VENUS_IOC_DECODE != 0 &&
	    VENUS_IOC_DEQUEUE != 0 && VENUS_IOC_FLUSH != 0 && VENUS_IOC_DRAIN != 0);
}

static void
test_v4_buffer_config(void)
{
	uint32_t reply[] = {
		212, 0x221009, 2, 1, 0x202001,
		1, 32768, 0, 4, 1, 4, 0, 256,
		2, 32768, 0, 18, 0, 0, 0, 4096,
		3, 24576, 0, 18, 0, 0, 0, 256,
		6, 73728, 0, 1, 1, 1, 1, 256,
		7, 520192, 0, 1, 1, 1, 1, 256,
		5, 147456, 0, 1, 1, 1, 1, 256,
	};
	const unsigned words = sizeof(reply) / sizeof(reply[0]);
	struct venus_decode_plan plan;
	assert(venus_plan_decode(&plan, reply, words, 2, 16384, sizeof(venus_probe_idr)));
	assert(plan.counts[VENUS_BUFFER_INPUT] == 4);
	assert(plan.counts[VENUS_BUFFER_OUTPUT] == 18);
	assert(plan.counts[VENUS_BUFFER_OUTPUT2] == 18);
	assert(plan.count == 43);

	const struct venus_hfi_buf_count in_cnt = venus_buffer_count_actual(2, VENUS_BUFFER_INPUT, 4);
	const uint32_t exp_in_cnt[] = { 32, 0x11001, 2, 1, 0x201001, 1, 4, 4 };
	assert(memcmp(in_cnt.words, exp_in_cnt, sizeof(exp_in_cnt)) == 0);

	const struct venus_hfi_buf_count out_cnt = venus_buffer_count_actual(2, VENUS_BUFFER_OUTPUT, 18);
	const uint32_t exp_out_cnt[] = { 32, 0x11001, 2, 1, 0x201001, 2, 18, 18 };
	assert(memcmp(out_cnt.words, exp_out_cnt, sizeof(exp_out_cnt)) == 0);

	const struct venus_hfi_buf_size out_sz = venus_buffer_size_actual(2, VENUS_BUFFER_OUTPUT, plan.buffer[4].size);
	const uint32_t exp_out_sz[] = { 28, 0x11001, 2, 1, 0x20100c, 2, VENUS_PROBE_UBWC_BYTES };
	assert(memcmp(out_sz.words, exp_out_sz, sizeof(exp_out_sz)) == 0);

	const struct venus_hfi_buf_size out2_sz = venus_buffer_size_actual(2, VENUS_BUFFER_OUTPUT2, plan.buffer[22].size);
	const uint32_t exp_out2_sz[] = { 28, 0x11001, 2, 1, 0x20100c, 3, VENUS_PROBE_NV12_BYTES };
	assert(memcmp(out2_sz.words, exp_out2_sz, sizeof(exp_out2_sz)) == 0);

	unsigned first_internal = plan.counts[1] + plan.counts[2] + plan.counts[3];
	assert(first_internal == 40);
	assert(plan.buffer[40].type == VENUS_BUFFER_PERSIST_1 && plan.buffer[40].size == 147456);
	assert(plan.buffer[41].type == VENUS_BUFFER_SCRATCH && plan.buffer[41].size == 73728);
	assert(plan.buffer[42].type == VENUS_BUFFER_SCRATCH_1 && plan.buffer[42].size == 520192);
	for (unsigned i = first_internal; i < plan.count; i++) {
		const struct venus_hfi_set_buffer set = venus_set_buffer(2, &plan.buffer[i]);
		assert(set.words[0] == 36 && set.words[1] == VENUS_SESSION_SET_BUFFERS && set.words[2] == 2);
		assert(set.words[3] == plan.buffer[i].type && set.words[4] == plan.buffer[i].size);
		assert(set.words[5] == 0 && set.words[6] == plan.buffer[i].size && set.words[7] == 1);
		assert(set.words[8] == plan.buffer[i].iova);

		const struct venus_hfi_release_buffer rel = venus_release_buffer(2, &plan.buffer[i]);
		assert(rel.words[0] == 36 && rel.words[1] == VENUS_SESSION_RELEASE_BUFFERS && rel.words[2] == 2);
		assert(rel.words[3] == plan.buffer[i].type && rel.words[4] == plan.buffer[i].size);
		assert(rel.words[5] == 0 && rel.words[6] == 1 && rel.words[7] == 1);
		assert(rel.words[8] == plan.buffer[i].iova);
	}
	assert(VENUS_SESSION_RELEASE_BUFFERS == 0x21100b && VENUS_RELEASE_BUFFERS_DONE == 0x22100b);

	uint32_t reply_1080p_v4[] = {
		212, 0x221009, 1, 1, 0x202001,
		1, 2097152, 0, 4, 1, 4, 0, 256,
		2, 3670016, 0, 18, 0, 0, 0, 4096,
		3, 3276800, 0, 18, 0, 0, 0, 256,
		6, 2097152, 0, 1, 1, 1, 1, 256,
		7, 8388608, 0, 1, 1, 1, 1, 256,
		5, 147456, 0, 1, 1, 1, 1, 256,
	};
	struct venus_decode_plan plan_1080p_v4;
	assert(venus_plan_decode_ex(&plan_1080p_v4, reply_1080p_v4,
	    sizeof(reply_1080p_v4) / sizeof(reply_1080p_v4[0]), 1, 16384, 0, 1920, 1080));
	assert(plan_1080p_v4.bytes > 128u * 1024u * 1024u);
	assert(plan_1080p_v4.bytes <= VENUS_PAYLOAD_LIMIT);
	assert((plan_1080p_v4.bytes + VENUS_SMMU_BLOCK - 1) / VENUS_SMMU_BLOCK <= VENUS_PAYLOAD_LEAVES);
}

static void
test_seq_change_and_flags(void)
{
	assert(venus_dims_valid(96, 96));
	assert(venus_dims_valid(854, 480));
	assert(venus_dims_valid(1920, 1080));
	assert(venus_dims_valid(3840, 2160));
	assert(venus_dims_valid(2160, 3840));
	assert(venus_dims_valid(4096, 2304));
	assert(!venus_dims_valid(2, 2));
	assert(!venus_dims_valid(15, 1080));
	assert(!venus_dims_valid(64, 64));
	assert(!venus_dims_valid(95, 96));
	assert(!venus_dims_valid(5120, 1160));
	assert(!venus_dims_valid(4096, 4096));
	assert(!venus_dims_valid(8192, 1080));

	uint32_t seq_pkt[] = {
		92, VENUS_EVENT_NOTIFY, 7, VENUS_EVENT_SEQUENCE_CHANGED, VENUS_SEQUENCE_INSUFFICIENT, 6,
		VENUS_PROFILE_LEVEL_CURRENT, 1, 120,
		VENUS_VDEC_PIC_STRUCT, 1,
		VENUS_VDEC_PIXEL_BITDEPTH, VENUS_BUFFER_OUTPUT, VENUS_BITDEPTH_8,
		VENUS_VDEC_COLOUR_SPACE, 1,
		VENUS_VDEC_ENTROPY, 1,
		VENUS_FRAME_SIZE, VENUS_BUFFER_OUTPUT, 1920, 1080,
	};
	struct venus_seq_change seq;
	venus_parse_seq_changed(seq_pkt, sizeof(seq_pkt) / sizeof(seq_pkt[0]), &seq);
	assert(seq.has_size && seq.width == 1920 && seq.height == 1080);
	assert(seq.has_bit_depth && seq.bit_depth == VENUS_BITDEPTH_8);

	seq_pkt[13] = 2;
	venus_parse_seq_changed(seq_pkt, sizeof(seq_pkt) / sizeof(seq_pkt[0]), &seq);
	assert(seq.has_bit_depth && seq.bit_depth == 2);

	venus_parse_seq_changed(seq_pkt, 20, &seq);
	assert(!seq.has_size && seq.has_bit_depth);

	uint32_t reply[] = {
		148, 0x221009, 7, 1, 0x202001,
		7, 65536, 0, 0, 0, 1, 1, 256,
		2, 1600000, 0, 4, 4, 4, 1, 4096,
		1, 524288, 0, 2, 2, 2, 1, 256,
		3, 1500000, 0, 4, 4, 4, 1, 4096,
	};
	struct venus_decode_plan plan;
	assert(venus_plan_decode_ex(&plan, reply, sizeof(reply) / sizeof(reply[0]), 7, 16384, 0, 1280, 720));
	unsigned out2_idx = plan.counts[VENUS_BUFFER_INPUT] + plan.counts[VENUS_BUFFER_OUTPUT];
	uint32_t frame_bytes = venus_nv12_frame_bytes(1280, 720);
	uint32_t fbd[] = {
		100, 0x221008, 7, 1, 0, 0, 0, 42, VENUS_FLAG_DECODE_ONLY | VENUS_FLAG_EOS, 0, 0, 0,
		plan.buffer[out2_idx].size, frame_bytes, 0, 1280, 720, 0, 0,
		42, 0, out2_idx, 8, plan.buffer[out2_idx].iova, 0
	};
	struct venus_frame_info info;
	assert(venus_fill_done_ex(fbd, 25, &plan, 1280, 720, &info) == 0);
	assert((info.flags & VENUS_FLAG_EOS) != 0 && info.is_output2);

	fbd[VENUS_FBD_FLAGS] = VENUS_FLAG_DROP_FRAME | VENUS_FLAG_EOS;
	assert(venus_fill_done_ex(fbd, 25, &plan, 1280, 720, &info) == 0);
	assert((info.flags & VENUS_FLAG_EOS) != 0);

	fbd[VENUS_FBD_FLAGS] = VENUS_FLAG_CORRUPT;
	assert(venus_fill_done_ex(fbd, 25, &plan, 1280, 720, &info) == 1);
	assert((info.flags & VENUS_FLAG_CORRUPT) != 0);

	fbd[VENUS_FBD_FLAGS] = VENUS_FLAG_CORRUPT | VENUS_FLAG_EOS;
	fbd[VENUS_FBD_FILLED] = 100;
	assert(venus_fill_done_ex(fbd, 25, &plan, 1280, 720, &info) == 0);
	assert((info.flags & VENUS_FLAG_EOS) != 0);
}

static void
test_h264_encode_hfi_and_buffers(void)
{
	assert(HFI_SESSION_TYPE_ENC == 1 && VENUS_ENCODER == 1);
	assert(VENUS_H264_LEVEL_3 == 0x100 && VENUS_H264_LEVEL_31 == 0x200 &&
	    VENUS_H264_LEVEL_32 == 0x400 && VENUS_H264_LEVEL_4 == 0x800);
	assert(venus_h264_level_for_dims(1280, 720, 30) == VENUS_H264_LEVEL_31);
	assert(venus_h264_level_for_dims(1920, 1080, 30) == VENUS_H264_LEVEL_4);
	assert(venus_h264_level_for_dims(1920, 1080, 60) == VENUS_H264_LEVEL_42);
	assert(venus_h264_level_for_dims(3840, 2160, 30) == VENUS_H264_LEVEL_51);
	assert(venus_h264_level_for_dims(3840, 2160, 60) == VENUS_H264_LEVEL_52);

	const struct venus_h264_enc_config cfg = venus_h264_enc_config(11, 1920, 1080, 30,
	    8000000, VENUS_H264_PROFILE_HIGH, 60, VENUS_RC_CBR_CFR);
	const uint32_t exp_in_sz[] = { 32, 0x11001, 11, 1, 0x1001, 1, 1920, 1080 };
	const uint32_t exp_out_sz[] = { 32, 0x11001, 11, 1, 0x1001, 2, 1920, 1080 };
	const uint32_t exp_in_fmt[] = { 28, 0x11001, 11, 1, 0x1003, 1, 2 };
	const uint32_t exp_planes[] = { 60, 0x11001, 11, 1, 0x201002, 1, 2, 128, 8192, 32, 256, 128, 8192, 16, 256 };
	const uint32_t exp_fps[] = { 28, 0x11001, 11, 1, 0x2001, 2, 30u << 16 };
	const uint32_t exp_pl[] = { 28, 0x11001, 11, 1, 0x1005, 4, 0x800 };
	const uint32_t exp_rc[] = { 24, 0x11001, 11, 1, 0x2005004, 0x1000005 };
	const uint32_t exp_br[] = { 28, 0x11001, 11, 1, 0x2006001, 8000000, 0 };
	const uint32_t exp_intra[] = { 28, 0x11001, 11, 1, 0x2006003, 59, 0 };
	const uint32_t exp_idr[] = { 24, 0x11001, 11, 1, 0x2006002, 1 };
	const uint32_t exp_seq[] = { 24, 0x11001, 11, 1, 0x2006008, 1 };
	const uint32_t exp_cabac[] = { 28, 0x11001, 11, 1, 0x2005002, 2, 1 };
	assert(memcmp(cfg.input_size, exp_in_sz, sizeof(exp_in_sz)) == 0);
	assert(memcmp(cfg.output_size, exp_out_sz, sizeof(exp_out_sz)) == 0);
	assert(memcmp(cfg.input_format, exp_in_fmt, sizeof(exp_in_fmt)) == 0);
	assert(memcmp(cfg.input_planes, exp_planes, sizeof(exp_planes)) == 0);
	assert(memcmp(cfg.framerate, exp_fps, sizeof(exp_fps)) == 0);
	assert(memcmp(cfg.profile_level, exp_pl, sizeof(exp_pl)) == 0);
	assert(memcmp(cfg.rate_control, exp_rc, sizeof(exp_rc)) == 0);
	assert(memcmp(cfg.bitrate, exp_br, sizeof(exp_br)) == 0);
	assert(memcmp(cfg.intra_period, exp_intra, sizeof(exp_intra)) == 0);
	assert(memcmp(cfg.idr_period, exp_idr, sizeof(exp_idr)) == 0);
	assert(memcmp(cfg.seq_hdr, exp_seq, sizeof(exp_seq)) == 0);
	assert(memcmp(cfg.entropy, exp_cabac, sizeof(exp_cabac)) == 0);

	const struct venus_h264_enc_config base_cfg = venus_h264_enc_config(11, 1280, 720, 0,
	    0, VENUS_H264_PROFILE_BASELINE, 0, 0);
	const uint32_t exp_cavlc[] = { 28, 0x11001, 11, 1, 0x2005002, 1, 0 };
	assert(memcmp(base_cfg.entropy, exp_cavlc, sizeof(exp_cavlc)) == 0);
	assert(base_cfg.framerate[6] == (30u << 16));
	assert(base_cfg.bitrate[5] == 4000000u);
	assert(base_cfg.profile_level[6] == VENUS_H264_LEVEL_31);
	assert(base_cfg.rate_control[5] == VENUS_RC_VBR_CFR);

	const struct venus_hfi_request_sync sync = venus_enc_request_sync(11);
	const uint32_t exp_sync[] = { 20, 0x11001, 11, 1, 0x2006004 };
	assert(memcmp(sync.words, exp_sync, sizeof(exp_sync)) == 0);

	uint32_t enc_bufreq[] = {
		180, 0x221009, 11, 1, 0x202001,
		1, 3133440, 0, 4, 4, 4, 1, 4096,
		2, 1048576, 0, 4, 4, 4, 1, 256,
		6, 1048576, 0, 1, 1, 1, 1, 256,
		7, 4194304, 0, 1, 1, 1, 1, 256,
		5, 147456, 0, 1, 1, 1, 1, 256,
	};
	const unsigned words = sizeof(enc_bufreq) / sizeof(enc_bufreq[0]);
	assert(venus_hfi_has_encode_buffers(enc_bufreq, words, 11));
	assert(!venus_hfi_has_encode_buffers(enc_bufreq, words, 12));
	assert(!venus_hfi_has_decode_buffers(enc_bufreq, words, 11));

	enc_bufreq[14] = 0;
	assert(!venus_hfi_has_encode_buffers(enc_bufreq, words, 11));
	enc_bufreq[14] = 1048576;

	struct venus_decode_plan plan;
	assert(venus_plan_encode(&plan, enc_bufreq, words, 11, 16384, 1920, 1080));
	assert(plan.counts[VENUS_BUFFER_INPUT] == 4);
	assert(plan.counts[VENUS_BUFFER_OUTPUT] == 4);
	assert(plan.counts[VENUS_BUFFER_OUTPUT2] == 0);
	assert(plan.count == 11);
	assert(plan.buffer[0].type == VENUS_BUFFER_INPUT);
	assert(plan.buffer[0].size >= venus_nv12_frame_bytes(1920, 1080));
	assert(plan.buffer[4].type == VENUS_BUFFER_OUTPUT);
	assert(plan.buffer[4].size >= venus_nv12_frame_bytes(1920, 1080) / 2u);
	assert(plan.bytes <= VENUS_PAYLOAD_LIMIT);

	assert(!venus_plan_encode(&plan, enc_bufreq, words, 11, 16384, 8, 8));
	assert(!venus_plan_encode(&plan, enc_bufreq, words, 11, 2048, 1920, 1080));

	const uint64_t pts = 0x0000000387654321ULL;
	const struct venus_hfi_enc_etb etb = venus_enc_empty_buffer(11, &plan.buffer[0],
	    venus_nv12_frame_bytes(1920, 1080), pts, VENUS_FLAG_EOS, 99);
	const uint32_t exp_etb[] = {
		64, 0x211004, 11, 0, 3, 0x87654321u, VENUS_FLAG_EOS, 0, 0,
		plan.buffer[0].size, venus_nv12_frame_bytes(1920, 1080), 0, 99,
		plan.buffer[0].iova, 0, 0
	};
	assert(memcmp(etb.words, exp_etb, sizeof(exp_etb)) == 0);

	uint32_t fbd[] = {
		72, 0x221008, 11, 3, 0x87654321u, 0, VENUS_FLAG_SYNCFRAME,
		0, 0, 0, 0, plan.buffer[4].size, 18432, 99, 4, VENUS_PICTURE_IDR,
		plan.buffer[4].iova, 0
	};
	struct venus_enc_frame_info einfo;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == 1);
	assert(einfo.tag == 4 && einfo.filled == 18432 && einfo.offset == 0);
	assert(einfo.pts == pts && einfo.picture_type == VENUS_PICTURE_IDR);
	assert((einfo.flags & VENUS_FLAG_SYNCFRAME) != 0);

	fbd[VENUS_ENC_FBD_FILLED] = 0;
	fbd[VENUS_ENC_FBD_FLAGS] = VENUS_FLAG_DROP_FRAME;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == 0);
	assert((einfo.flags & VENUS_FLAG_DROP_FRAME) != 0 && einfo.pts == pts);

	fbd[VENUS_ENC_FBD_FILLED] = 32;
	fbd[VENUS_ENC_FBD_FLAGS] = VENUS_FLAG_CODECCONFIG;
	fbd[VENUS_ENC_FBD_PICTYPE] = 0;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == 1);
	assert((einfo.flags & VENUS_FLAG_CODECCONFIG) != 0 && !(einfo.flags & VENUS_FLAG_SYNCFRAME));

	fbd[VENUS_ENC_FBD_FILLED] = 0;
	fbd[VENUS_ENC_FBD_FLAGS] = VENUS_FLAG_EOS;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == 0);
	assert((einfo.flags & VENUS_FLAG_EOS) != 0);

	assert(venus_enc_fill_done(fbd, 17, &plan, &einfo) == -1);
	fbd[VENUS_ENC_FBD_TAG] = 0;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == -1);
	fbd[VENUS_ENC_FBD_TAG] = 4;
	fbd[VENUS_ENC_FBD_ERROR] = 1;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == -1);
	fbd[VENUS_ENC_FBD_ERROR] = 0;
	fbd[VENUS_ENC_FBD_ADDRESS] += 4;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == -1);
	fbd[VENUS_ENC_FBD_ADDRESS] = plan.buffer[4].iova;
	fbd[VENUS_ENC_FBD_OFFSET] = plan.buffer[4].size;
	fbd[VENUS_ENC_FBD_FILLED] = 1;
	assert(venus_enc_fill_done(fbd, 18, &plan, &einfo) == -1);

	assert(VENUS_IOC_ENC_CREATE != 0 && VENUS_IOC_ENC_ENCODE != 0 &&
	    VENUS_IOC_ENC_DEQUEUE != 0 && VENUS_IOC_ENC_FLUSH != 0 && VENUS_IOC_ENC_DESTROY != 0);
}

static void
test_encode_annexb_and_nv12_pack(void)
{
	struct venus_annexb_scan scan;
	venus_annexb_scan_nals(venus_probe_idr, sizeof(venus_probe_idr), &scan);
	assert(scan.sps != NULL && scan.sps_len == 22 && (scan.sps[0] & 0x1fu) == 7);
	assert(scan.pps != NULL && scan.pps_len == 4 && (scan.pps[0] & 0x1fu) == 8);
	assert(scan.has_idr && scan.has_vcl);
	assert(scan.avcc_bytes == 4 + (sizeof(venus_probe_idr) - 37));

	uint8_t avcc[256];
	size_t written = 0;
	assert(!venus_annexb_to_avcc(venus_probe_idr, sizeof(venus_probe_idr), avcc, scan.avcc_bytes - 1, &written));
	assert(venus_annexb_to_avcc(venus_probe_idr, sizeof(venus_probe_idr), avcc, sizeof(avcc), &written));
	assert(written == scan.avcc_bytes);
	uint32_t nal_len = ((uint32_t)avcc[0] << 24) | ((uint32_t)avcc[1] << 16) |
	    ((uint32_t)avcc[2] << 8) | avcc[3];
	assert(nal_len == sizeof(venus_probe_idr) - 37);
	assert(avcc[4] == 0x65);
	assert(memcmp(avcc + 4, venus_probe_idr + 37, nal_len) == 0);

	const uint8_t config_only[] = {
		0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x1f, 0x00,
		0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x0f, 0xc8, 0x00, 0x00,
	};
	venus_annexb_scan_nals(config_only, sizeof(config_only), &scan);
	assert(scan.sps_len == 4 && scan.pps_len == 4 && scan.avcc_bytes == 0 && !scan.has_idr && !scan.has_vcl);

	const uint8_t config_and_sei[] = {
		0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xc0, 0x1f,
		0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x0f, 0xc8,
		0x00, 0x00, 0x00, 0x01, 0x06, 0x05, 0x01, 0x80,
	};
	venus_annexb_scan_nals(config_and_sei, sizeof(config_and_sei), &scan);
	assert(scan.sps_len == 4 && scan.pps_len == 4 && scan.avcc_bytes == 8 && !scan.has_idr && !scan.has_vcl);

	const uint8_t p_slice[] = { 0x00, 0x00, 0x01, 0x41, 0x9a, 0x01, 0x02, 0x00 };
	venus_annexb_scan_nals(p_slice, sizeof(p_slice), &scan);
	assert(!scan.sps && !scan.pps && !scan.has_idr && scan.has_vcl && scan.avcc_bytes == 8);
	assert(venus_annexb_to_avcc(p_slice, sizeof(p_slice), avcc, sizeof(avcc), &written));
	assert(written == 8 && avcc[3] == 4 && avcc[4] == 0x41 && avcc[7] == 0x02);

	const uint32_t w = 20, h = 18;
	const uint32_t stride = venus_nv12_stride(w);
	const uint32_t scanlines = venus_nv12_scanlines(h);
	const uint32_t frame_bytes = venus_nv12_frame_bytes(w, h);
	assert(stride == 128 && scanlines == 32 && frame_bytes == 128u * (32u + 16u));
	uint8_t src_y[18 * 24], src_uv[9 * 24];
	memset(src_y, 0x55, sizeof(src_y));
	memset(src_uv, 0x66, sizeof(src_uv));
	uint8_t *dst = malloc(frame_bytes);
	assert(dst != NULL);
	memset(dst, 0xaa, frame_bytes);
	assert(venus_pack_nv12(src_y, 24, src_uv, 24, w, h, stride, scanlines, dst, frame_bytes));
	assert(dst[0] == 0x55 && dst[w - 1] == 0x55 && dst[w] == 0x00 && dst[stride - 1] == 0x00);
	assert(dst[(h - 1) * stride + w - 1] == 0x55 && dst[h * stride] == 0x00);
	const uint8_t *dst_uv = dst + stride * scanlines;
	assert(dst_uv[0] == 0x66 && dst_uv[w - 1] == 0x66 && dst_uv[w] == 0x80 && dst_uv[stride - 1] == 0x80);
	assert(dst_uv[9 * stride] == 0x80 && dst_uv[15 * stride + stride - 1] == 0x80);
	assert(!venus_pack_nv12(src_y, 24, src_uv, 24, w, h, stride, scanlines, dst, frame_bytes - 1));
	assert(!venus_pack_nv12(src_y, 24, src_uv, 24, w, h, 0, scanlines, dst, frame_bytes));
	assert(!venus_pack_nv12(src_y, 16, src_uv, 24, w, h, stride, scanlines, dst, frame_bytes));
	free(dst);

	assert(venus_h264_profile_from_level_name("H264_Baseline_AutoLevel") == 1);
	assert(venus_h264_profile_from_level_name("H264_ConstrainedBaseline_AutoLevel") == 1);
	assert(venus_h264_profile_from_level_name("H264_Main_4_1") == 2);
	assert(venus_h264_profile_from_level_name("H264_Extended_5_0") == 2);
	assert(venus_h264_profile_from_level_name("H264_High_AutoLevel") == 3);
	assert(venus_h264_profile_from_level_name("H264_ConstrainedHigh_AutoLevel") == 3);
	assert(venus_h264_profile_from_level_name("HEVC_Main_AutoLevel") == 0);
	assert(venus_h264_profile_from_level_name("") == 0);
	assert(venus_h264_profile_from_level_name(NULL) == 0);
}

static void
test_multi_session_slots(void)
{
	assert(VENUS_MAX_SESSIONS == 2);
	assert(venus_slot_iova(0) == VENUS_PAYLOAD_IOVA);
	assert(venus_slot_iova(1) == VENUS_PAYLOAD_IOVA + VENUS_PAYLOAD_LIMIT);
	assert((venus_slot_iova(1) & (VENUS_SMMU_BLOCK - 1)) == 0);
	assert(venus_slot_iova(0) + VENUS_PAYLOAD_LIMIT == venus_slot_iova(1));
	assert(venus_slot_iova(1) + VENUS_PAYLOAD_LIMIT <= 0x40000000u);
	assert(venus_payload_fits(0, 300u << 20, 0) && !venus_payload_fits(0, 300u << 20, 4096));
	assert(!venus_payload_fits(0, VENUS_PAYLOAD_POOL + 1ull, 0) && !venus_payload_fits(1, 300u << 20, 0));
	assert(venus_payload_fits(1, VENUS_PAYLOAD_LIMIT, VENUS_PAYLOAD_LIMIT) && !venus_payload_fits(1, 4096, 300u << 20));

	uint32_t reply_s0[] = {
		180, 0x221009, 10, 1, 0x202001,
		0x1000005, 8192, 0, 0, 0, 1, 1, 256,
		2, 49152, 0, 2, 1, 1, 1, 4096,
		1, 32768, 0, 1, 1, 1, 1, 256,
		3, 36864, 0, 2, 1, 1, 1, 65536,
		0xb, 1024, 0, 0, 0, 1, 1, 4096,
	};
	uint32_t reply_s1[] = {
		180, 0x221009, 11, 1, 0x202001,
		0x1000005, 8192, 0, 0, 0, 1, 1, 256,
		2, 49152, 0, 2, 1, 1, 1, 4096,
		1, 32768, 0, 1, 1, 1, 1, 256,
		3, 36864, 0, 2, 1, 1, 1, 65536,
		0xb, 1024, 0, 0, 0, 1, 1, 4096,
	};
	const unsigned words = sizeof(reply_s0) / sizeof(reply_s0[0]);
	struct venus_decode_plan p0, p1;
	assert(venus_plan_decode_ex(&p0, reply_s0, words, 10, 16384, 0, 854, 480));
	assert(venus_plan_decode_ex(&p1, reply_s1, words, 11, 16384, 0, 1920, 1080));
	venus_plan_rebase(&p0, venus_slot_iova(0));
	venus_plan_rebase(&p1, venus_slot_iova(1));

	assert(p0.buffer[0].iova == venus_slot_iova(0));
	assert(p1.buffer[0].iova == venus_slot_iova(1));
	for (unsigned i = 0; i < p0.count; i++) {
		assert(p0.buffer[i].iova >= venus_slot_iova(0));
		assert(p0.buffer[i].iova + p0.buffer[i].size <= venus_slot_iova(1));
	}
	for (unsigned i = 0; i < p1.count; i++) {
		assert(p1.buffer[i].iova >= venus_slot_iova(1));
		assert(p1.buffer[i].iova + p1.buffer[i].size <= venus_slot_iova(1) + VENUS_PAYLOAD_LIMIT);
		if (p1.buffer[i].alignment) {
			assert((p1.buffer[i].iova & (p1.buffer[i].alignment - 1)) == 0);
		}
		if (p1.buffer[i].extra_size) {
			assert(p1.buffer[i].extra_iova >= venus_slot_iova(1));
			assert((p1.buffer[i].extra_iova & (p1.buffer[i].extra_alignment - 1)) == 0);
		}
	}
	assert(venus_decode_plan_fits(&p1, &p0));
	assert(!venus_decode_plan_fits(&p0, &p1));
}

static void
test_requeue_and_eviction_policy(void)
{
	assert(venus_fbd_should_requeue(false, false, false));
	assert(!venus_fbd_should_requeue(true, false, false));
	assert(!venus_fbd_should_requeue(false, true, false));
	assert(!venus_fbd_should_requeue(false, false, true));
	assert(!venus_fbd_should_requeue(true, true, false));
	assert(!venus_fbd_should_requeue(true, false, true));
	assert(!venus_fbd_should_requeue(false, true, true));
	assert(!venus_fbd_should_requeue(true, true, true));

	assert(venus_is_tiny_thumbnail(128, 128));
	assert(venus_is_tiny_thumbnail(256, 256));
	assert(venus_is_tiny_thumbnail(320, 240));
	assert(!venus_is_tiny_thumbnail(640, 360));
	assert(!venus_is_tiny_thumbnail(854, 480));
	assert(!venus_is_tiny_thumbnail(1280, 720));
	assert(!venus_is_tiny_thumbnail(1920, 1080));

	const uint64_t p480 = 854ULL * 480ULL;
	const uint64_t p720 = 1280ULL * 720ULL;
	const uint64_t p1080 = 1920ULL * 1080ULL;

	struct venus_evict_candidate paused_preview[] = {
		{ .eligible = true, .is_encoder = false, .pixels = p480, .idle_ns = VENUS_IDLE_EVICT_NS, .submitted = 1 },
		{ .eligible = true, .is_encoder = false, .pixels = p1080, .idle_ns = 10000000ULL, .submitted = 120 },
	};
	assert(venus_pick_eviction_victim(paused_preview, 2, p1080, false, VENUS_IDLE_EVICT_NS) == 0);

	struct venus_evict_candidate both_active[] = {
		{ .eligible = true, .is_encoder = false, .pixels = p1080, .idle_ns = 10000000ULL, .submitted = 30 },
		{ .eligible = true, .is_encoder = false, .pixels = p720, .idle_ns = 20000000ULL, .submitted = 40 },
	};
	assert(venus_pick_eviction_victim(both_active, 2, p1080, false, VENUS_IDLE_EVICT_NS) == -1);

	struct venus_evict_candidate one_frame_preview[] = {
		{ .eligible = true, .is_encoder = false, .pixels = p1080, .idle_ns = 5000000ULL, .submitted = 50 },
		{ .eligible = true, .is_encoder = false, .pixels = p480, .idle_ns = 50000000ULL, .submitted = 1 },
	};
	assert(venus_pick_eviction_victim(one_frame_preview, 2, p1080, false, VENUS_IDLE_EVICT_NS) == 1);

	struct venus_evict_candidate encoder_protected[] = {
		{ .eligible = true, .is_encoder = true, .pixels = p1080, .idle_ns = 10000000000ULL, .submitted = 0 },
		{ .eligible = false, .is_encoder = false, .pixels = p480, .idle_ns = 10000000000ULL, .submitted = 1 },
	};
	assert(venus_pick_eviction_victim(encoder_protected, 2, p1080, false, VENUS_IDLE_EVICT_NS) == -1);

	struct venus_evict_candidate tie_break[] = {
		{ .eligible = true, .is_encoder = false, .pixels = p1080, .idle_ns = 800000000ULL, .submitted = 10 },
		{ .eligible = true, .is_encoder = false, .pixels = p480, .idle_ns = 800000000ULL, .submitted = 10 },
	};
	assert(venus_pick_eviction_victim(tie_break, 2, p720, false, VENUS_IDLE_EVICT_NS) == 1);

	struct venus_evict_candidate idle_vs_active_for_enc[] = {
		{ .eligible = true, .is_encoder = false, .pixels = p480, .idle_ns = VENUS_PREVIEW_EVICT_NS, .submitted = 1 },
		{ .eligible = true, .is_encoder = false, .pixels = p1080, .idle_ns = VENUS_KERNEL_IDLE_EVICT_NS, .submitted = 100 },
	};
	assert(venus_pick_eviction_victim(idle_vs_active_for_enc, 2, p1080, true, VENUS_KERNEL_IDLE_EVICT_NS) == 1);
}

static void
test_seq_change_resume_and_output_order(void)
{
	const struct venus_hfi_output_order order = venus_output_order(9, VENUS_OUTPUT_ORDER_DECODE);
	const uint32_t expected[] = { 24, VENUS_SESSION_SET_PROPERTY, 9, 1, 0x1203005, 0x1000002 };
	assert(memcmp(order.words, expected, sizeof(expected)) == 0);
	assert(order.words[0] == sizeof(order.words));
	assert(VENUS_OUTPUT_ORDER_DECODE != VENUS_OUTPUT_ORDER_DISPLAY);

	uint32_t live_pkt[] = {
		64, VENUS_EVENT_NOTIFY, 7, VENUS_EVENT_SEQUENCE_CHANGED, 16777217, 3,
		VENUS_FRAME_SIZE, VENUS_BUFFER_OUTPUT, 1088, 1088,
		VENUS_VDEC_PIXEL_BITDEPTH, VENUS_BUFFER_OUTPUT, VENUS_BITDEPTH_8,
		VENUS_VDEC_PIC_STRUCT, 1,
	};
	struct venus_seq_change seq;
	venus_parse_seq_changed(live_pkt, sizeof(live_pkt) / sizeof(live_pkt[0]), &seq);
	assert(seq.has_size && seq.width == 1088 && seq.height == 1088);
	assert(live_pkt[4] == VENUS_SEQUENCE_SUFFICIENT);
	assert(venus_seq_change_step(live_pkt[4], &seq) == VENUS_SEQ_RESUME);
	assert(venus_seq_change_step(VENUS_SEQUENCE_INSUFFICIENT, &seq) == VENUS_SEQ_REALLOC);
	assert(venus_seq_change_step(0, &seq) == VENUS_SEQ_REJECT);
	assert(venus_seq_change_step(VENUS_SEQUENCE_SUFFICIENT + 7, &seq) == VENUS_SEQ_REJECT);

	struct venus_seq_change ten_bit = seq;
	ten_bit.bit_depth = 2;
	assert(venus_seq_change_step(VENUS_SEQUENCE_SUFFICIENT, &ten_bit) == VENUS_SEQ_REJECT);
	struct venus_seq_change tiny = seq;
	tiny.width = 16;
	tiny.height = 16;
	assert(venus_seq_change_step(VENUS_SEQUENCE_SUFFICIENT, &tiny) == VENUS_SEQ_REJECT);
	struct venus_seq_change no_size = { 0 };
	assert(venus_seq_change_step(VENUS_SEQUENCE_SUFFICIENT, &no_size) == VENUS_SEQ_RESUME);
}

int
main(void)
{
	assert(hakios_smmu_retry_fault_restore(0x2f0406, 0, 0, 0x200ff, 4, 4));
	assert(!hakios_smmu_retry_fault_restore(0, 0, 0, 0x200ff, 4, 4));
	assert(!hakios_smmu_retry_fault_restore(0x408, 0, 0, 0x200ff, 4, 4));
	assert(!hakios_smmu_retry_fault_restore(0x400, 0x80002300, 0x80002300, 0x200ff, 4, 4));
	assert(!hakios_smmu_retry_fault_restore(0x400, 0, 0x80002300, 0x200ff, 4, 4));
	assert(!hakios_smmu_retry_fault_restore(0x400, 0, 0, 0x200ff, 5, 4));
	assert(!hakios_smmu_retry_fault_restore(0x400, 0, 0, 0x200ff, 0x200ff, 4));
	test_dma_tables();
	test_h264_nv12_config();
	test_decode_bufreq();
	test_frame_probe();
	test_probe_pixels();
	test_hevc_and_flush_config();
	test_streaming_pts_tags_and_resize();
	test_v4_buffer_config();
	test_seq_change_and_flags();
	test_h264_encode_hfi_and_buffers();
	test_encode_annexb_and_nv12_pack();
	test_multi_session_slots();
	test_requeue_and_eviction_policy();
	test_seq_change_resume_and_output_order();
	struct venus_hfi *hfi = calloc(1, sizeof(*hfi));
	assert(hfi != NULL);
	venus_hfi_init(hfi);
	assert(hfi->version == 0 && hfi->first_queue == 288 && hfi->table_size == 456);
	assert(hfi->count == 3 && hfi->active == 3 && hfi->queue_size == 56);
	assert(strcmp(hfi->name, "vidc") == 0);
	for (unsigned i = 0; i < VENUS_QUEUES; i++) {
		assert(hfi->queue[i].start == VENUS_IOVA + 456 + i * 819200);
		assert(hfi->queue[i].type == (0x01010000 | i));
		assert(hfi->queue[i].words == 204800);
		assert(hfi->queue[i].rx_request == (i != VENUS_DBG));
	}

	const uint32_t init[] = { 12, VENUS_SYS_INIT, VENUS_ARCH_OX };
	struct venus_queue *cmd = &hfi->queue[VENUS_CMD];
	cmd->read = cmd->write = VENUS_RING_WORDS - 1;
	assert(venus_hfi_write(hfi, init, 3));
	assert(hfi->ring[VENUS_CMD][VENUS_RING_WORDS - 1] == 12);
	assert(hfi->ring[VENUS_CMD][0] == VENUS_SYS_INIT);
	assert(hfi->ring[VENUS_CMD][1] == VENUS_ARCH_OX);
	assert(cmd->write == 2);
	cmd->read = 5;
	assert(!venus_hfi_write(hfi, init, 3));
	assert(!venus_hfi_write(hfi, init, 2));
	cmd->read = VENUS_RING_WORDS;
	assert(!venus_hfi_write(hfi, init, 3));
	assert(cmd->write == 2);

	const uint32_t done[] = { 16, VENUS_SYS_INIT_DONE, 0, 0 };
	struct venus_queue *msg = &hfi->queue[VENUS_MSG];
	uint32_t packet[4];
	msg->rx_request = 0;
	assert(venus_hfi_read(hfi, VENUS_MSG, packet, 4) == 0);
	assert(msg->rx_request == 1);
	msg->read = VENUS_RING_WORDS - 2;
	msg->write = 2;
	for (unsigned i = 0; i < 4; i++) {
		hfi->ring[VENUS_MSG][(msg->read + i) % VENUS_RING_WORDS] = done[i];
	}
	assert(venus_hfi_read(hfi, VENUS_MSG, packet, 3) == -1);
	assert(msg->read == VENUS_RING_WORDS - 2);
	assert(venus_hfi_read(hfi, VENUS_MSG, packet, 4) == 4);
	assert(memcmp(packet, done, sizeof(done)) == 0 && msg->read == 2);

	msg->write = 3;
	hfi->ring[VENUS_MSG][2] = 5;
	assert(venus_hfi_read(hfi, VENUS_MSG, packet, 4) == -1);
	hfi->ring[VENUS_MSG][2] = 16;
	assert(venus_hfi_read(hfi, VENUS_MSG, packet, 4) == -1);
	msg->write = VENUS_RING_WORDS;
	assert(venus_hfi_read(hfi, VENUS_MSG, packet, 4) == -1);
	assert(msg->read == 2);

	assert(venus_next_session_id(0) == 1);
	assert(venus_next_session_id(2) == 3);
	assert(venus_next_session_id(UINT32_MAX) == 1);

	free(hfi);
	puts("Venus HFI queues, DMA bounds, H.264 packets and NV12 validation passed");
	return 0;
}
