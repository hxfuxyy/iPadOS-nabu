/*
 * What differs between the Adrenos this driver starts, as the driver wants it. The values are the
 * board's (gpu { } of devices/NAME/board.dts, through board/board.h); they come from the phone's device
 * tree (the SoC's -gpu.dtsi), Linux's adreno-gpulist.h and adreno_a6xx_gmu.c. A board has a profile
 * only if it lists the feature "gpu-a660" or "gpu-a640" and has a gpu { } section.
 */
#ifndef HAKIOS_ADRENO_PROFILE_H
#define HAKIOS_ADRENO_PROFILE_H

#include "board.h"

struct adreno_speed { uint32_t khz, level; };
struct adreno_board_profile {
	const char *board, *model, *firmware_directory;
	const char *alt_model;                  /* what the speed bins alt_bins are sold as (NULL: none) */
	uint32_t alt_bins[2];
	uint32_t chip_id, gmem_bytes, primitive_fifo, hang_cycles;
	uint32_t uche_cmdq_config;              /* 0: not written */
	uint32_t speed_fuse, gaming_fuse, highest_bank_bit;
	uint32_t gcc_debug_gpucc;
	bool zap_must_authenticate;             /* stop when TrustZone does not confirm the zap shader */
	uint32_t speed_count, default_speed;    /* speeds[0] is "off": the board's speeds follow from 1 */
	struct adreno_speed speeds[7];
	bool a640;
	const char *gmu_firmware, *sqe_firmware, *zap_header, *zap_segment;
	uint32_t gpll_vote, gx_clamp, dtcm_address, rsc_program[5], hidden_tcs_data;
};

/* A642's patch high nibble encodes target, not patch: GMU expects it in [31:28]. */
static uint32_t
adreno642_gmu_chip_id(uint32_t chip)
{
	return (chip & 0xffff0000) | ((chip >> 8 & 0xff) << 12) |
	       ((chip & 0xf) << 8) | ((chip >> 4 & 0xf) << 28);
}

static struct adreno_board_profile adreno_of_board;

/* The profile of the board this kernel runs on; NULL when it has no GPU this driver knows. */
static const struct adreno_board_profile *
adreno_profile_for_board(void)
{
	const struct hakios_board *board = hakios_board();
	struct adreno_board_profile *p = &adreno_of_board;

	if (!(hakios_board_has(HAKIOS_HAS_GPU_A660) || hakios_board_has(HAKIOS_HAS_GPU_A640)) || board->gpu.chip_id == 0 || board->gpu.speed_count == 0 ||
	    board->gpu.speed_count > (hakios_board_has(HAKIOS_HAS_GPU_A640) ? 6u : 5u)) {
		return NULL;
	}
	p->a640 = hakios_board_has(HAKIOS_HAS_GPU_A640);
	p->gmu_firmware = p->a640 ? "a640_gmu.bin" : "a660_gmu.bin";
	p->sqe_firmware = p->a640 ? "a630_sqe.fw" : "a660_sqe.fw";
	p->zap_header = p->a640 ? "a640_zap.mdt" : "a660_zap.mdt";
	p->zap_segment = p->a640 ? "a640_zap.b02" : "a660_zap.b02";
	p->gpll_vote = p->a640 ? 0x52004 : 0x52000;
	p->gx_clamp = p->a640 ? 0x1508 : 0x158c;
	p->dtcm_address = p->a640 ? 0x40000 : 0x10004000;
	const uint32_t old_program[5] = { 0xa7a506a0, 0xa1e6a6e7, 0xa2e081e1, 0xe9a982e2, 0x0020e8a8 };
	const uint32_t new_program[5] = { 0xeaaae5a0, 0xe1a1ebab, 0xa2e0a581, 0xecac82e2, 0x0020edad };
	for (unsigned i = 0; i < 5; i++) {
		p->rsc_program[i] = p->a640 ? old_program[i] : new_program[i];
	}
	p->hidden_tcs_data = p->a640 ? 0x80000000 : 0x80000021;
	p->board = board->name;
	p->model = board->gpu.model;
	p->firmware_directory = board->gpu.firmware;
	p->alt_model = board->gpu.alt_model;
	p->alt_bins[0] = board->gpu.alt_bins[0];
	p->alt_bins[1] = board->gpu.alt_bins[1];
	p->chip_id = board->gpu.chip_id;
	p->gmem_bytes = board->gpu.gmem_bytes;
	p->primitive_fifo = board->gpu.primitive_fifo;
	p->hang_cycles = board->gpu.hang_cycles;
	p->uche_cmdq_config = board->gpu.uche_cmdq_config;
	p->speed_fuse = board->gpu.speed_fuse;
	p->gaming_fuse = board->gpu.gaming_fuse;
	p->highest_bank_bit = board->gpu.highest_bank_bit;
	p->gcc_debug_gpucc = board->gpu.gcc_debug_gpucc;
	p->zap_must_authenticate = board->gpu.zap_must_authenticate != 0;
	p->speed_count = board->gpu.speed_count + 1u;
	p->default_speed = board->gpu.default_speed;
	p->speeds[0] = (struct adreno_speed){ 0, 0 };
	for (unsigned i = 0; i < board->gpu.speed_count; i++) {
		p->speeds[i + 1] = (struct adreno_speed){ board->gpu.speeds_khz[i], board->gpu.speed_levels[i] };
	}
	return p;
}

struct hfi_bw_table {
	uint32_t header, levels, cnoc_commands, ddr_commands, cnoc_wait, ddr_wait;
	uint32_t cnoc_address[6], cnoc_data[2][6], ddr_address[8], ddr_data[16][8];
};

/* Linux v6.12 a640_build_bw_table. UNVERIFIED on Nabu: confirm BCM addresses against cmd-db.
 * One DDR off entry is sufficient for upstream bring-up; this is not bus scaling. */
static inline void
adreno_a640_bw_table(struct hfi_bw_table *bw)
{
	bw->levels = 1;
	bw->ddr_commands = bw->cnoc_commands = 3;
	bw->ddr_wait = bw->cnoc_wait = 1;
	const uint32_t ddr[3] = { 0x50000, 0x5003c, 0x5000c };
	const uint32_t cnoc[3] = { 0x50034, 0x5007c, 0x5004c };
	const uint32_t off[3] = { 0x40000000, 0, 0x40000000 };
	const uint32_t on[3] = { 0x60000001, 0x20000001, 0x60000001 };
	for (unsigned i = 0; i < 3; i++) {
		bw->ddr_address[i] = ddr[i];
		bw->ddr_data[0][i] = 0x40000000;
		bw->cnoc_address[i] = cnoc[i];
		bw->cnoc_data[0][i] = off[i];
		bw->cnoc_data[1][i] = on[i];
	}
}

/* Nabu's DTS defines bins 0 and 1 only. Reject other fuse values rather than overclock them. */
static inline bool
adreno_profile_speed_bin(uint32_t bin)
{
	struct adreno_board_profile *p = &adreno_of_board;
	if (!p->a640) {
		return true;
	}
	if (bin > 1) {
		return false;
	}
	p->speed_count = hakios_board()->gpu.speed_count + 1u - (bin == 0 ? 1u : 0u);
	return true;
}

/* The old completion cookie contains bits of the new error mask: test success first. */
static inline bool
adreno_gmu_boot_result(uint32_t version, uint32_t result)
{
	return version <= 0x20010004 ? result == 0xbabeface : (result & 0x1ff) == 0x100;
}
#endif
