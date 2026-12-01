#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../drivers/board/venus_dma.h"
#include "../drivers/board/smmu.h"

static void
test_dma_tables(void)
{
	uint64_t tables[VENUS_SMMU_TABLE_BYTES / sizeof(uint64_t)] = { 0 };
	/* A 16 KiB-aligned pool with no 2 MiB alignment requirement. */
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

	free(hfi);
	puts("Venus HFI DMA tables, queue rings and H.264 NV12 configuration passed");
	return 0;
}
