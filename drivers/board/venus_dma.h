#ifndef HAKIOS_VENUS_DMA_H
#define HAKIOS_VENUS_DMA_H

#include "venus_hfi.h"

enum {
	VENUS_SMMU_PAGE = 4096,
	VENUS_SMMU_ENTRIES = VENUS_SMMU_PAGE / sizeof(uint64_t),
	VENUS_SMMU_BLOCK = VENUS_SMMU_ENTRIES * VENUS_SMMU_PAGE,
	VENUS_SMMU_LEAVES = (VENUS_UC_SIZE + VENUS_SMMU_BLOCK - 1) / VENUS_SMMU_BLOCK,
	VENUS_SMMU_TABLE_BYTES = (2 + VENUS_SMMU_LEAVES) * VENUS_SMMU_PAGE,
	VENUS_SFR_OFFSET = (sizeof(struct venus_hfi) + VENUS_SMMU_PAGE - 1) & ~(VENUS_SMMU_PAGE - 1),
};

#define VENUS_DMA_PAGE_ATTRS (3ull | 1ull << 6 | 3ull << 8 | 1ull << 10 | 1ull << 11 | 3ull << 53)

_Static_assert(VENUS_SFR_OFFSET + VENUS_SMMU_PAGE <= VENUS_UC_SIZE, "HFI and SFR fit in the DMA window");
_Static_assert(VENUS_IOVA % VENUS_SMMU_BLOCK == 0, "HFI starts at a leaf table boundary");
_Static_assert((VENUS_IOVA >> 30) == ((VENUS_IOVA + VENUS_UC_SIZE - 1) >> 30),
    "HFI uses one middle table");

/* The caller supplies zeroed tables and the physical address of each 4 KiB table.
 * Only the HFI window is mapped. The allocator's guard pages stay outside it.
 */
static inline void
venus_dma_tables(uint64_t *tables, const uint64_t *table_pa, uint64_t queue_pa)
{
	uint64_t *middle = tables + VENUS_SMMU_ENTRIES;
	uint64_t *leaf = middle + VENUS_SMMU_ENTRIES;
	tables[VENUS_IOVA >> 30] = table_pa[1] | 3;
	for (unsigned i = 0; i < VENUS_SMMU_LEAVES; i++) {
		middle[((VENUS_IOVA >> 21) & 511) + i] = table_pa[2 + i] | 3;
	}
	/* RW at either privilege, AF, inner shareable, nG, XN, normal noncacheable. */
	for (unsigned offset = 0; offset < VENUS_UC_SIZE; offset += VENUS_SMMU_PAGE) {
		leaf[offset / VENUS_SMMU_PAGE] = (queue_pa + offset) | VENUS_DMA_PAGE_ATTRS;
	}
}

#endif
