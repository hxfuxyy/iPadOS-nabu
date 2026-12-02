/* SM8150 DPU 5.0, offsets relative to MDSS 0xae00000.
 * Linux v6.12 drivers/gpu/drm/msm/disp/dpu1/{dpu_hw_sspp.c,
 * dpu_hw_ctl.c,dpu_hw_intf.c,catalog/dpu_5_0_sm8150.h}.
 * Linux's MDP resource starts at MDSS+0x1000; the catalogue offsets
 * therefore need +0x1000 here. Nabu's vendor DT confirms these bases.
 * Pure helpers shared by the driver and host tests; no MMIO here. */
#ifndef HAKIOS_DPU_FLIP_H
#define HAKIOS_DPU_FLIP_H
#include <stdint.h>
#include <stdbool.h>
#define DPU_BOOT_FB 0x9c000000u
#define DPU_FRAME_BYTES (6400u * 2560u)
#define DPU_SRC_SIZE 0x000
#define DPU_IMG_SIZE 0x004
#define DPU_SRC_XY 0x008
#define DPU_OUT_SIZE 0x00c
#define DPU_OUT_XY 0x010
#define DPU_ADDR(n) (0x014 + 4 * (n))
#define DPU_STRIDE 0x024
#define DPU_FORMAT 0x030
#define DPU_UNPACK 0x034
#define DPU_OP_MODE 0x038
#define DPU_SECURE 0x070
#define DPU_CTL_TOP 0x014
#define DPU_CTL_FLUSH 0x018
#define DPU_CTL_INTF_ACTIVE 0x0f4
#define DPU_CTL_LAYER_EXT(n) (0x040 + 4 * (n))
#define DPU_INTF(n) (0x6b800u + 0x800u * (n)) /* n=0: INTF1, n=1: INTF2 */
#define DPU_INTF_HSYNC_CTL 0x008
#define DPU_INTF_VSYNC_PERIOD 0x00c
#define DPU_FRAME_COUNT 0x0ac
#define DPU_LINE_COUNT 0x0b0
static const uint32_t dpu_sspp[8] = {0x5000,0x7000,0x9000,0xb000,0x25000,0x27000,0x29000,0x2b000};
static inline uint32_t dpu_ctl(unsigned n) { return 0x2000 + n * 0x200; }
static inline uint32_t dpu_layer(unsigned n) { return n == 5 ? 0x024 : n * 4; }
/* dpu_hw_ctl_get_bitmask_sspp(): DMA2/3 have nonsequential flush bits. */
static inline uint32_t dpu_flush(unsigned p) {
    static const unsigned bits[8] = {0,1,2,18,11,12,24,25};
    return p < 8 ? 1u << bits[p] : 0;
}
/* Only rect0/base-stage routes are supported. DMA2/3 and multirect use
 * extension registers and are deliberately rejected by discovery. */
static inline unsigned dpu_stage(uint32_t route, unsigned p) {
    static const unsigned shifts[6] = {0,3,6,26,18,21};
    return p < 6 ? (route >> shifts[p]) & 7 : 0;
}
static inline bool dpu_address(uint64_t pa, uint32_t delta, uint32_t *out) {
    if (!pa || (pa & 63) || delta >= DPU_FRAME_BYTES ||
        pa > UINT32_MAX - (DPU_FRAME_BYTES - 1)) return false;
    *out = (uint32_t)pa + delta;
    return true;
}
/* Require a unique match for each of the four DT SID variants, and one
 * common translation context/privilege setting or bypass for all four. */
#define DPU_SMMU_BYPASS (1u << 16)
#define DPU_SMMU_UNKNOWN UINT32_MAX
static inline uint32_t dpu_stream(uint32_t scr0, const uint32_t *smr,
    const uint32_t *s2cr, unsigned count) {
    if (!count || count > 128 || (scr0 & (1u | 1u << 3))) return DPU_SMMU_UNKNOWN;
    uint32_t common = DPU_SMMU_UNKNOWN;
    for (unsigned variant = 0; variant < 4; variant++) {
        unsigned sid = 0x800 | ((variant & 1) ? 0x20 : 0) | ((variant & 2) ? 0x400 : 0);
        uint32_t route = DPU_SMMU_UNKNOWN;
        for (unsigned i = 0; i < count; i++) {
            if (!(smr[i] & 0x80000000u)) continue;
            unsigned mask = (smr[i] >> 16) & 0x7fff;
            if (((sid ^ smr[i]) & ~mask & 0x7fff) != 0) continue;
            unsigned type = (s2cr[i] >> 16) & 3;
            if (route != DPU_SMMU_UNKNOWN || type > 1) return DPU_SMMU_UNKNOWN;
            route = type == 1 ? DPU_SMMU_BYPASS : s2cr[i] & 0x030000ffu;
        }
        if (route == DPU_SMMU_UNKNOWN) {
            if (scr0 & (1u << 10)) return DPU_SMMU_UNKNOWN;
            route = DPU_SMMU_BYPASS;
        }
        if (variant && route != common) return DPU_SMMU_UNKNOWN;
        common = route;
    }
    return common;
}
/* Lines per refresh from INTF_HSYNC_CTL and INTF_VSYNC_PERIOD_F0
 * (dpu_hw_intf_setup_timing_engine(): vsync period in pixels). */
static inline uint32_t dpu_vsync_lines(uint32_t hsync_ctl, uint32_t vsync_period) {
    uint32_t h = hsync_ctl >> 16;
    if (!h || !vsync_period || vsync_period % h) return 0;
    uint32_t lines = vsync_period / h;
    return lines >= 2560 && lines <= 4096 ? lines : 0;
}
/* Unsigned difference handles counter wrap; two boundaries after flush
 * consumption conservatively cover the old frame's outstanding reads. */
static inline bool dpu_retired(uint32_t before, uint32_t now) {
    /* taken once the flush cleared (the address latched at that frame's start): one frame later the old buffer is no
     * longer read */
    return (uint32_t)(now - before) >= 1 && (uint32_t)(now - before) < 0x80000000u;
}
#endif
