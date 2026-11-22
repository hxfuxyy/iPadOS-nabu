/* ARM SMMUv2 AArch64 stage-1, 4 KiB granule, up to 48-bit addresses. */
#ifndef HAKIOS_DPU_SMMU_WALK_H
#define HAKIOS_DPU_SMMU_WALK_H
#include <stdint.h>
#include <stdbool.h>

#define DPU_PTE_ADDR 0x0000fffffffff000ull
#define DPU_PTE_AF (1ull << 10)
#define DPU_PTE_USER (1ull << 6)

enum dpu_walk_status { DPU_WALK_OK, DPU_WALK_HOLE, DPU_WALK_BAD, DPU_WALK_UNREADABLE };

struct dpu_walk {
    uint64_t pa, size, slot, pte;
    unsigned level;
    bool user;
};

typedef bool (*dpu_pte_read)(uint64_t slot, uint64_t *pte);

static inline uint64_t
dpu_s1_pa_limit(uint32_t tcr2)
{
    static const unsigned pa_bits[] = {32, 36, 40, 42, 44, 48};
    unsigned ips = tcr2 & 15;
    return ips < sizeof(pa_bits)/sizeof(pa_bits[0]) ? 1ull << pa_bits[ips] : 0;
}

static inline enum dpu_walk_status
dpu_walk_s1(uint64_t iova, uint32_t tcr, uint32_t tcr2, uint64_t ttbr0, uint64_t ttbr1,
    dpu_pte_read read_pte, struct dpu_walk *result)
{
    struct dpu_walk walk = {0, 0, 0, 0, 0, false};
    *result = walk;
    bool upper = iova >> 63;
    unsigned bits = 64 - ((tcr >> (upper ? 16 : 0)) & 63);
    uint64_t pa_limit = dpu_s1_pa_limit(tcr2);
    bool disabled = upper ? (tcr >> 30) != 2 || (tcr & (1u << 23)) :
        ((tcr >> 14) & 3) || (tcr & (1u << 7));
    if (bits < 16 || bits > 48 || !pa_limit || disabled) return DPU_WALK_BAD;
    uint64_t va_mask = (1ull << bits) - 1;
    if ((iova & ~va_mask) != (upper ? ~va_mask : 0)) return DPU_WALK_BAD;
    unsigned level = (48 - bits) / 9, shift = 39 - 9 * level;
    uint64_t index_mask = (1ull << (bits - shift)) - 1;
    uint64_t table = (upper ? ttbr1 : ttbr0) & 0x0000fffffffffffeull;
    if (!table || table >= pa_limit || (table & (index_mask * 8))) return DPU_WALK_BAD;
    bool user = true;

    for (; level < 4; level++, shift -= 9) {
        walk.slot = table + ((iova >> shift) & index_mask) * 8;
        walk.level = level;
        walk.user = user;
        walk.size = 1ull << shift;
        if (!read_pte(walk.slot, &walk.pte)) {
            *result = walk;
            return DPU_WALK_UNREADABLE;
        }
        *result = walk;
        if (!(walk.pte & 1)) return DPU_WALK_HOLE;
        uint64_t output = walk.pte & DPU_PTE_ADDR;
        if (output >= pa_limit) return DPU_WALK_BAD;
        if ((walk.pte & 2) && level < 3) {
            if (!output) return DPU_WALK_BAD;
            table = output;
            index_mask = 511;
            user &= !(walk.pte & (1ull << 61)); /* APTable prohibits EL0 */
            continue;
        }
        if (level == 0 || (level == 3 && !(walk.pte & 2)) ||
            (output & (walk.size - 1))) return DPU_WALK_BAD;
        result->pa = output | (iova & (walk.size - 1));
        result->user = user && (walk.pte & DPU_PTE_USER);
        return DPU_WALK_OK;
    }
    return DPU_WALK_BAD;
}
#endif
