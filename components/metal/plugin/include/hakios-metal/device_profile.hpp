// Runtime chip facts. Mesa 25.0.7 freedreno_devices.py: A640 = base + gen2.
// The A635 constants in a6xx.hpp remain the default and its byte streams stay unchanged.
#pragma once
#include "a6xx.hpp"
#include <atomic>
namespace hakios::metal::a6xx {
struct DeviceMagic {
    uint32_t pcPower = kMagicPcPowerCntl, tpl1 = kMagicTpl1DbgEcoCntl, gras = kMagicGrasDbgEcoCntl;
    uint32_t spChicken = kMagicSpChickenBits, ucheClient = kMagicUcheClientPf, pcMode = kMagicPcModeCntl;
    uint32_t sp = kMagicSpDbgEcoCntl, rb = kMagicRbDbgEcoCntl, hlsq = kMagicHlsqDbgEcoCntl;
    uint32_t rb8e01 = kMagicRbUnknown8E01, vpc = kMagicVpcDbgEcoCntl, uche0e12 = kMagicUcheUnknown0E12;
};
struct DeviceProfile {
    uint32_t chipId, instrCacheSize, fibersPerSp, gmemBytes, gmemBase;
    bool hasLpac, cubic, tiledRendering;
    uint32_t numCcu, ccuColorOffsetGmem, ccuDepthOffsetGmem, ccuColorOffsetBypass, ccuDepthOffsetBypass;
    uint32_t tileAlignW, tileAlignH, tileMaxW, tileMaxH, gmemAlignW, gmemAlignH, numVscPipes;
    uint32_t vscDrawPitch, vscPrimPitch;
    a6xx_ccu_cache_size gmemColorCacheSize;
    bool hasCpRegWrite, concurrentResolve, hasGmemFastClear, hasZ24uintS8uint;
    DeviceMagic magic = {};
};
inline constexpr DeviceProfile kA635Profile{kChipId, 127, 128 * 2 * 16, 512 * 1024, 0, true, true, true,
    2, kGmemCcuColorOffset, 0, 0x20000, 0,
    32, 16, 1024, 1008, 16, 4, 32, 0x4000, 0x20000,
    CCU_CACHE_SIZE_QUARTER, false, false, true, true};
inline constexpr DeviceProfile kA640Profile{0x06040001, 64, 128 * 4 * 16, 1024 * 1024, 0x100000, false, false, true,
    // Mesa 25.0.7 freedreno_devices.py:327-345,377-386,604-634;
    // tu_device.cc:1410-1441: 1 MiB - 2 * 64 KiB / 4 = 0xf8000.
    2, 0xf8000, 0, 0x20000, 0,
    32, 16, 1024, 1008, 16, 4, 32, 0x4000, 0x20000,
    CCU_CACHE_SIZE_QUARTER, true, false, true, true,
    {1, 0x8000, 0, 0x420, 4, 0x1f, 0, 0x04100000, 0, 1, 0x02000000, 1}};
inline const DeviceProfile* profileForChip(uint32_t chip) {
    if (chip == kA640Profile.chipId) return &kA640Profile;
    if (chip == 0 || chip == kChipId) return &kA635Profile;
    return nullptr;
}
// Latched at device open; the escape only gates A640, never changes its hardware facts.
inline std::atomic<bool> a640Sysmem{false};
inline std::atomic<bool> a640FetchSysmem{false};
inline std::atomic<bool> a640FetchAuto{false};
inline std::atomic<bool> a640SplitAux{false};
// One physical GPU per process. Latch before making buffers/compiler threads; never switch a live device.
inline std::atomic<const DeviceProfile*> selectedProfile{nullptr};
inline bool selectProfile(uint32_t chip) {
    const auto* p = profileForChip(chip);
    if (!p) return false;
    const DeviceProfile* empty = nullptr;
    return selectedProfile.compare_exchange_strong(empty, p) || empty == p;
}
inline const DeviceProfile& deviceProfile() {
    const auto* p = selectedProfile.load();
    return p ? *p : kA635Profile;
}
inline bool tiledRenderingEnabled() {
    return deviceProfile().tiledRendering &&
           !(deviceProfile().chipId == kA640Profile.chipId && a640Sysmem.load());
}
// Offsets are GMEM-relative, including CCU; only texture descriptors add gmemBase.
inline uint32_t profileCcuCntl(bool gmem) {
    const auto& p = deviceProfile();
    const uint32_t color = gmem ? p.ccuColorOffsetGmem : p.ccuColorOffsetBypass;
    const uint32_t depth = gmem ? p.ccuDepthOffsetGmem : p.ccuDepthOffsetBypass;
    return (p.hasGmemFastClear ? 0u : A6XX_RB_CCU_CNTL_GMEM_FAST_CLEAR_DISABLE) |
           (p.concurrentResolve ? A6XX_RB_CCU_CNTL_CONCURRENT_RESOLVE : 0u) |
           A6XX_RB_CCU_CNTL_COLOR_OFFSET(color & 0x1fffff) | A6XX_RB_CCU_CNTL_COLOR_OFFSET_HI(color >> 21) |
           A6XX_RB_CCU_CNTL_DEPTH_OFFSET(depth & 0x1fffff) | A6XX_RB_CCU_CNTL_DEPTH_OFFSET_HI(depth >> 21) |
           A6XX_RB_CCU_CNTL_DEPTH_CACHE_SIZE(CCU_CACHE_SIZE_FULL) |
           A6XX_RB_CCU_CNTL_COLOR_CACHE_SIZE(gmem ? p.gmemColorCacheSize : CCU_CACHE_SIZE_FULL);
}
inline uint32_t staticValue(const DeviceProfile& p, const RegWrite& w) {
    switch (w.reg) {
    case REG_A6XX_PC_POWER_CNTL: case REG_A6XX_VFD_POWER_CNTL: return p.magic.pcPower;
    case REG_A6XX_TPL1_DBG_ECO_CNTL: return p.magic.tpl1;
    case REG_A6XX_GRAS_DBG_ECO_CNTL: return p.magic.gras;
    case REG_A6XX_SP_CHICKEN_BITS: return p.magic.spChicken;
    case REG_A6XX_UCHE_CLIENT_PF: return p.magic.ucheClient;
    case REG_A6XX_PC_MODE_CNTL: return p.magic.pcMode;
    case REG_A6XX_SP_DBG_ECO_CNTL: return p.magic.sp;
    case REG_A6XX_RB_DBG_ECO_CNTL: return p.magic.rb;
    case REG_A6XX_HLSQ_DBG_ECO_CNTL: return p.magic.hlsq;
    case REG_A6XX_RB_UNKNOWN_8E01: return p.magic.rb8e01;
    case REG_A6XX_VPC_DBG_ECO_CNTL: return p.magic.vpc;
    case REG_A6XX_UCHE_UNKNOWN_0E12: return p.magic.uche0e12;
    default: return w.value;
    }
}
} // namespace hakios::metal::a6xx
