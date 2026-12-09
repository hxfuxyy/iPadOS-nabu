/* SPDX-License-Identifier: MIT */
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

#include "hakios-metal/a6xx.hpp"
#include "hakios-metal/command.hpp"
#include "hakios-metal/kernel.hpp"

namespace hakios::metal {

enum class PixelFormat : uint32_t {
    kA8Unorm = 1,
    kB5G6R5Unorm = 40,
    kBGR5A1Unorm = 43,
    kR8Unorm = 10,
    kR8Snorm = 12,
    kR8Uint = 13,
    kR8Sint = 14,
    kR16Snorm = 22,
    kRG8Snorm = 32,
    kRG8Uint = 33,
    kRG8Sint = 34,
    kR32Sint = 54,
    kRG16Unorm = 60,
    kRG16Snorm = 62,
    kRG16Uint = 63,
    kRG16Sint = 64,
    kRGBA8Snorm = 72,
    kRGBA8Uint = 73,
    kRGBA8Sint = 74,
    kRG32Uint = 103,
    kRG32Sint = 104,
    kRGBA16Unorm = 110,
    kRGBA16Snorm = 112,
    kRGBA16Uint = 113,
    kRGBA16Sint = 114,
    kRGBA32Sint = 124,
    kR16Float = 25,
    kR16Unorm = 20,
    kR16Uint = 23,
    kR16Sint = 24,
    kRG8Unorm = 30,
    kRG16Float = 65,
    kR32Uint = 53,
    kR32Float = 55,
    kRGBA8Unorm = 70,
    kRGBA8UnormSrgb = 71,
    kBGRA8Unorm = 80,
    kBGRA8UnormSrgb = 81,
    kBGRA10_XR = 552,
    kBGRA10_XR_sRGB = 553,
    kBGR10_XR = 554,
    kBGR10_XR_sRGB = 555,
    kRG32Float = 105,
    kRGBA16Float = 115,
    kRG11B10Float = 92,
    kRGB10A2Unorm = 90,
    kBGR10A2Unorm = 94,
    kRGBA32Uint = 123,
    kRGBA32Float = 125,
    kDepth16Unorm = 250,
    kDepth32Float = 252,
    kDepth32FloatStencil8 = 260,
    kX32Stencil8 = 261,
    kYCbCr8_420_2P = 500,
    kEAC_R11Unorm = 170,
    kEAC_R11Snorm = 172,
    kEAC_RG11Unorm = 174,
    kEAC_RG11Snorm = 176,
    kEAC_RGBA8 = 178,
    kEAC_RGBA8_sRGB = 179,
    kETC2_RGB8 = 180,
    kETC2_RGB8_sRGB = 181,
    kETC2_RGB8A1 = 182,
    kETC2_RGB8A1_sRGB = 183,
    kASTC_4x4_sRGB = 186,
    kASTC_5x4_sRGB = 187,
    kASTC_5x5_sRGB = 188,
    kASTC_6x5_sRGB = 189,
    kASTC_6x6_sRGB = 190,
    kASTC_8x5_sRGB = 192,
    kASTC_8x6_sRGB = 193,
    kASTC_8x8_sRGB = 194,
    kASTC_10x5_sRGB = 195,
    kASTC_10x6_sRGB = 196,
    kASTC_10x8_sRGB = 197,
    kASTC_10x10_sRGB = 198,
    kASTC_12x10_sRGB = 199,
    kASTC_12x12_sRGB = 200,
    kASTC_4x4_LDR = 204,
    kASTC_5x4_LDR = 205,
    kASTC_5x5_LDR = 206,
    kASTC_6x5_LDR = 207,
    kASTC_6x6_LDR = 208,
    kASTC_8x5_LDR = 210,
    kASTC_8x6_LDR = 211,
    kASTC_8x8_LDR = 212,
    kASTC_10x5_LDR = 213,
    kASTC_10x6_LDR = 214,
    kASTC_10x8_LDR = 215,
    kASTC_10x10_LDR = 216,
    kASTC_12x10_LDR = 217,
    kASTC_12x12_LDR = 218,
    kPVRTC_RGB_2BPP = 160,
    kPVRTC_RGB_2BPP_sRGB = 161,
    kPVRTC_RGB_4BPP = 162,
    kPVRTC_RGB_4BPP_sRGB = 163,
    kPVRTC_RGBA_2BPP = 164,
    kPVRTC_RGBA_2BPP_sRGB = 165,
    kPVRTC_RGBA_4BPP = 166,
    kPVRTC_RGBA_4BPP_sRGB = 167,
    kASTC_4x4_HDR = 222,
    kASTC_5x4_HDR = 223,
    kASTC_5x5_HDR = 224,
    kASTC_6x5_HDR = 225,
    kASTC_6x6_HDR = 226,
    kASTC_8x5_HDR = 228,
    kASTC_8x6_HDR = 229,
    kASTC_8x8_HDR = 230,
    kASTC_10x5_HDR = 231,
    kASTC_10x6_HDR = 232,
    kASTC_10x8_HDR = 233,
    kASTC_10x10_HDR = 234,
    kASTC_12x10_HDR = 235,
    kASTC_12x12_HDR = 236,
};

enum class TextureType : uint32_t { k1D = 0, k1DArray = 1, k2D = 2, k2DArray = 3, k2DMultisample = 4, kCube = 5, kCubeArray = 6, k3D = 7 };

constexpr uint32_t kTextureUsageRead = 1;
constexpr uint32_t kTextureUsageWrite = 2;
constexpr uint32_t kTextureUsageRenderTarget = 4;

struct FormatInfo {
    PixelFormat format;
    a6xx::a6xx_format fmt6;
    uint32_t bytesPerPixel;
    a6xx::a3xx_color_swap swap;
    bool hasAlpha;
    bool srgb;
    KernelElement element;
    const char* name;
    bool depth = false;
    bool stencil = false;
    bool twoPlane = false;
    uint32_t blockW = 1, blockH = 1;
    a6xx::a6xx_format rbFmt = a6xx::FMT6_NONE;
    uint32_t pvrtcBpp = 0;
};
void decodePvrtc(const uint8_t* data, uint32_t w, uint32_t h, uint32_t bpp, uint8_t* rgba);
uint64_t pvrtcBytes(uint32_t w, uint32_t h, uint32_t bpp);
inline uint32_t blocksAcross(const FormatInfo& f, uint32_t width) { return (width + f.blockW - 1) / f.blockW; }
inline uint32_t blocksDown(const FormatInfo& f, uint32_t height) { return (height + f.blockH - 1) / f.blockH; }
const FormatInfo* formatInfo(PixelFormat format);

uint64_t texturePitch(const FormatInfo& format, uint32_t width);
uint64_t textureBytes(const FormatInfo& format, uint32_t width, uint32_t height, uint32_t levels = 1);

struct TextureLevel {
    uint64_t offset, pitch;
    uint32_t width, height;
};
TextureLevel textureLevel(const FormatInfo& format, uint32_t width, uint32_t height, uint32_t levels, uint32_t level);
TextureLevel depthLevel(const FormatInfo& format, uint32_t width, uint32_t height, uint32_t level);

struct TextureDesc {
    TextureType type = TextureType::k2D;
    PixelFormat format = PixelFormat::kRGBA8Unorm;
    uint32_t width = 1;
    uint32_t height = 1;
    uint32_t mipLevels = 1;
    uint32_t usage = kTextureUsageRead;
    uint32_t depth = 1;
    uint32_t samples = 1;
    bool compressed = false;
};

class Texture {
public:
    static std::shared_ptr<Texture> make(Gpu& gpu, const TextureDesc& desc, std::string* why);
    static bool plan(const TextureDesc& desc, const FormatInfo** info, uint64_t* pitch, uint64_t* bytes, std::string* why);
    struct SurfacePlane {
        uint64_t offset;
        uint32_t rowBytes;
    };
    static std::shared_ptr<Texture> wrapSurface(Gpu& gpu, uint32_t surfaceId, const TextureDesc& desc, std::string* why,
                                                const SurfacePlane* chroma = nullptr);
    static std::shared_ptr<Texture> overBuffer(std::shared_ptr<Buffer> buffer, uint64_t offset, uint64_t bytesPerRow, const TextureDesc& desc, std::string* why);
    static std::shared_ptr<Texture> view(const std::shared_ptr<Texture>& parent, PixelFormat format, TextureType type, uint32_t baseLevel, uint32_t levels,
                                         uint32_t baseSlice, uint32_t slices, std::string* why);
    uint32_t surface() const { return surface_; }
    uint64_t resourceId() const { return id_; }
    static std::shared_ptr<Texture> byResourceId(uint64_t id);
    static std::shared_ptr<Texture> swizzled(const std::shared_ptr<Texture>& texture, const uint8_t swizzle[4], std::string* why);

    const TextureDesc& desc() const { return desc_; }
    uint32_t width() const { return desc_.width; }
    uint32_t height() const { return desc_.height; }
    uint32_t levels() const { return desc_.mipLevels; }
    TextureLevel level(uint32_t l) const;
    uint64_t levelAddress(uint32_t l) const { return gpuAddress() + level(l).offset; }
    uint64_t depthPlaneBytes() const;
    uint64_t stencilOffset() const;
    uint64_t stencilPitch() const;
    uint64_t stencilPlaneBytes() const;
    PixelFormat format() const { return desc_.format; }
    TextureType type() const { return desc_.type; }
    uint32_t samples() const { return desc_.samples; }
    uint32_t depth() const { return desc_.depth; }
    uint32_t usage() const { return desc_.usage; }
    const FormatInfo& info() const { return *info_; }
    uint64_t bytesPerRow() const { return pitch_; }
    const std::shared_ptr<Buffer>& buffer() const { return buffer_; }
    uint64_t gpuAddress() const { return buffer_->gpuAddress() + offset_; }
    void* contents() const {
        return buffer_->contents() != nullptr && !ubwc_ ? static_cast<uint8_t*>(buffer_->contents()) + offset_ : nullptr;
    }
    bool compressed() const { return ubwc_; }
    bool overBufferRows() const { return overBuffer_; }
    uint64_t flagAddress() const { return buffer_->gpuAddress() + ubwcOffset_; }
    uint32_t flagPitch() const { return ubwcPitch_; }
    uint32_t flagLayerSize() const { return ubwcLayerSize_; }

    bool replace(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void* bytes, uint64_t bytesPerRow, std::string* why) {
        return replace(0, x, y, w, h, bytes, bytesPerRow, why);
    }
    bool replace(uint32_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void* bytes, uint64_t bytesPerRow, std::string* why);
    void* rows(uint64_t* bytesPerRow) const;
    void rowsWritten() const { if (staging_ != nullptr) stale_ = true; }
    bool read(uint32_t x, uint32_t y, uint32_t w, uint32_t h, void* bytes, uint64_t bytesPerRow, std::string* why) const {
        return read(0, x, y, w, h, bytes, bytesPerRow, why);
    }
    bool read(uint32_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h, void* bytes, uint64_t bytesPerRow, std::string* why) const;
    bool replaceSlices(uint32_t level, uint32_t x, uint32_t y, uint32_t z, uint32_t w, uint32_t h, uint32_t d, const void* bytes, uint64_t bytesPerRow,
                       uint64_t bytesPerImage, std::string* why);
    bool readSlices(uint32_t level, uint32_t x, uint32_t y, uint32_t z, uint32_t w, uint32_t h, uint32_t d, void* bytes, uint64_t bytesPerRow,
                    uint64_t bytesPerImage, std::string* why) const;
    uint64_t sliceBytes() const;

    const a6xx::TexConst& sampledDescriptor() const { return sampled_; }
    a6xx::TexConst levelDescriptor(uint32_t level) const;
    a6xx::TexConst storageDescriptor() const;
    bool isShaped(const KernelTexture& t) const;

private:
    static std::shared_ptr<Texture> wrapTwoPlanes(std::shared_ptr<Buffer> buffer, const SurfaceInfo& s, const std::string& name, const TextureDesc& desc,
                                                  const FormatInfo* info, const SurfacePlane* chroma, std::string* why);
    Texture(std::shared_ptr<Buffer> buffer, const TextureDesc& desc, const FormatInfo* info, uint64_t pitch, uint64_t offset = 0,
            uint32_t pitchAlign = ~0u, uint32_t surface = 0)
        : buffer_(std::move(buffer)), desc_(desc), info_(info), pitch_(pitch), offset_(offset), pitchAlign_(pitchAlign), surface_(surface) {}
    std::shared_ptr<Buffer> buffer_;
    TextureDesc desc_;
    const FormatInfo* info_;
    uint64_t pitch_;
    uint64_t offset_;
    uint32_t pitchAlign_;
    uint32_t surface_;
    uint64_t layerPitch_ = 0;
    uint8_t swizzle_[4] = {2, 3, 4, 5};
    a6xx::TexConst sampled_;
    a6xx::TexConst buildSampledDescriptor() const;
    uint32_t swizzleWord(uint32_t dword0) const;
    uint64_t id_ = 0;
    static std::shared_ptr<Texture> adopt(Texture* t);
    SurfacePlane chroma_{0, 0};
    bool overBuffer_ = false;
    bool ubwc_ = false;
    std::shared_ptr<Texture> staging_;
    mutable std::atomic<bool> stale_{false};
public:
    const Texture* staging() const { return staging_.get(); }
    bool takeStale() const { return stale_.exchange(false); }
    void markStale() const { stale_ = true; }
private:
    uint64_t ubwcOffset_ = 0;
    uint32_t ubwcPitch_ = 0, ubwcLayerSize_ = 0, ubwcLogW_ = 0, ubwcLogH_ = 0;
    void takeUbwc(const Texture& p) {
        ubwc_ = p.ubwc_;
        ubwcOffset_ = p.ubwcOffset_;
        ubwcPitch_ = p.ubwcPitch_;
        ubwcLayerSize_ = p.ubwcLayerSize_;
        ubwcLogW_ = p.ubwcLogW_;
        ubwcLogH_ = p.ubwcLogH_;
    }
};

void writeBorderColors(uint8_t* table);

struct SamplerDesc {
    uint32_t minFilter = 0;
    uint32_t magFilter = 0;
    uint32_t mipFilter = 0;
    uint32_t sAddress = 0;
    uint32_t tAddress = 0;
    uint32_t rAddress = 0;
    bool normalizedCoordinates = true;
    float lodMinClamp = 0.0f;
    float lodMaxClamp = 3.4028235e38f;
    uint32_t maxAnisotropy = 1;
    uint32_t compareFunction = 0;
    uint32_t borderColor = 0;
};

struct Sampler {
    uint32_t words[4] = {};
    uint64_t id = 0;
};
const Sampler* samplerById(uint64_t id);

bool makeSampler(const SamplerDesc& desc, Sampler* out, std::string* why);

}
