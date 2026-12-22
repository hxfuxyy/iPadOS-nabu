#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "hakios-metal/fake_gpu.hpp"
#include "hakios-metal/gpu.hpp"
#include "hakios-metal/hakios_metal.h"
#include "hakios-metal/texture.hpp"
#include "../plugin/ycbcr_gpu.h"
#include "test.hpp"

namespace {

using namespace hakios::metal;

inline uint8_t fixed8(int32_t v) {
    v >>= 16;
    return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v);
}

void cpuConvertPixel(int matrix, bool full, unsigned format, uint8_t yv, uint8_t uv, uint8_t vv, uint8_t out[4]) {
    if (format == 540) {
        out[0] = vv;
        out[1] = yv;
        out[2] = uv;
        out[3] = 255;
        return;
    }
    const float kr = matrix == 2 ? 0.2126f : 0.299f;
    const float kb = matrix == 2 ? 0.0722f : 0.114f;
    const float kg = 1.0f - kr - kb;
    const float ys = full ? 1.0f : 255.0f / 219.0f;
    const float cs = full ? 1.0f : 255.0f / 224.0f;
    const int32_t yo = full ? 0 : 16;
    const int32_t ym = int32_t(ys * 65536.0f + 0.5f);
    const int32_t rv = int32_t(2.0f * (1.0f - kr) * cs * 65536.0f + 0.5f);
    const int32_t bu = int32_t(2.0f * (1.0f - kb) * cs * 65536.0f + 0.5f);
    const int32_t gv = int32_t(2.0f * kr * (1.0f - kr) / kg * cs * 65536.0f + 0.5f);
    const int32_t gu = int32_t(2.0f * kb * (1.0f - kb) / kg * cs * 65536.0f + 0.5f);
    const int32_t u = int32_t(uv) - 128;
    const int32_t v = int32_t(vv) - 128;
    const int32_t y = (int32_t(yv) - yo) * ym + 32768;
    out[0] = fixed8(y + rv * v);
    out[1] = fixed8(y - gv * v - gu * u);
    out[2] = fixed8(y + bu * u);
    out[3] = 255;
}

uint8_t floatToUnorm8(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    return uint8_t(std::lround(v * 255.0f));
}

void shaderConvertPixel(const hm_ycbcr_params& p, uint8_t yv, uint8_t uv, uint8_t vv, uint8_t out[4]) {
    const float y = float(yv) / 255.0f;
    const float u = float(uv) / 255.0f;
    const float v = float(vv) / 255.0f;
    out[0] = floatToUnorm8(p.m0[0] * y + p.m0[1] * u + p.m0[2] * v + p.m0[3]);
    out[1] = floatToUnorm8(p.m1[0] * y + p.m1[1] * u + p.m1[2] * v + p.m1[3]);
    out[2] = floatToUnorm8(p.m2[0] * y + p.m2[1] * u + p.m2[2] * v + p.m2[3]);
    out[3] = 255;
}

}  // namespace

TEST(ycbcr_gpu_matrix_matches_cpu_math) {
    static_assert(sizeof(hm_ycbcr_params) == 64, "params constant buffer is 64 bytes");
    const uint8_t samples[] = {0, 16, 32, 64, 96, 128, 160, 192, 235, 240, 255};
    for (unsigned format : {500u, 540u}) {
        for (int matrix : {1, 2}) {
            for (int full : {0, 1}) {
                hm_ycbcr_params p{};
                hm_ycbcr_fill_params(&p, matrix, full, format, 960, 540);
                CHECK_EQ(p.max_cx, 959u);
                CHECK_EQ(p.max_cy, 539u);
                for (uint8_t y : samples) {
                    for (uint8_t u : samples) {
                        for (uint8_t v : samples) {
                            uint8_t cpu[4], gpu[4];
                            cpuConvertPixel(matrix, full != 0, format, y, u, v, cpu);
                            shaderConvertPixel(p, y, u, v, gpu);
                            for (int c = 0; c < 4; c++) {
                                const int diff = std::abs(int(cpu[c]) - int(gpu[c]));
                                CHECK(diff <= 1);
                            }
                        }
                    }
                }
            }
        }
    }
}

TEST(ycbcr_gpu_planes_wrap_and_fallback_on_unaligned) {
    auto fake = std::make_unique<FakeGpu>();
    FakeGpu* raw = fake.get();
    Gpu gpu(std::move(fake));
    const uint32_t k420v = 0x34323076u;
    raw->addSurface(42, 128, 64, 128, k420v, 0, 2);

    TextureDesc yDesc;
    yDesc.format = PixelFormat::kR8Unorm;
    yDesc.width = 128;
    yDesc.height = 64;
    yDesc.usage = kTextureUsageRead;
    const Texture::SurfacePlane p0{0, 128};
    std::string why;
    auto luma = Texture::wrapSurface(gpu, 42, yDesc, &why, &p0);
    CHECK(luma != nullptr);

    TextureDesc cDesc;
    cDesc.format = PixelFormat::kRG8Unorm;
    cDesc.width = 64;
    cDesc.height = 32;
    cDesc.usage = kTextureUsageRead;
    const Texture::SurfacePlane p1{128 * 64, 128};
    auto chroma = Texture::wrapSurface(gpu, 42, cDesc, &why, &p1);
    CHECK(chroma != nullptr);
    if (luma != nullptr && chroma != nullptr) {
        CHECK(luma->buffer() == chroma->buffer());
        CHECK_EQ(chroma->gpuAddress(), luma->gpuAddress() + 128 * 64);
    }

    const Texture::SurfacePlane badPitch{128 * 64, 96};
    CHECK(Texture::wrapSurface(gpu, 42, cDesc, &why, &badPitch) == nullptr);
    const Texture::SurfacePlane badOffset{128 * 64 + 32, 128};
    CHECK(Texture::wrapSurface(gpu, 42, cDesc, &why, &badOffset) == nullptr);
}

TEST(ycbcr_gpu_bitcode_and_draw_guard) {
    CHECK(sizeof(hm_ycbcr_vs_bc) > 16);
    CHECK(sizeof(hm_ycbcr_fs_bc) > 16);
    auto isBitcode = [](const uint8_t* p) {
        return (p[0] == 'B' && p[1] == 'C' && p[2] == 0xc0 && p[3] == 0xde) ||
               (p[0] == 0xde && p[1] == 0xc0 && p[2] == 0x17 && p[3] == 0x0b);
    };
    CHECK(isBitcode(hm_ycbcr_vs_bc));
    CHECK(isBitcode(hm_ycbcr_fs_bc));

    hakios_metal_device* d = hakios_metal_open_fake();
    CHECK(d != nullptr);
    hakios_metal_queue* q = hakios_metal_queue_new(d);
    hakios_metal_cb* cb = hakios_metal_cb_new(q);
    CHECK_EQ(hm_ycbcr_gpu_draw(cb, nullptr, nullptr, nullptr, nullptr, nullptr), -1);

    if (hakios_metal_has_compiler()) {
        hakios_metal_program* prog = hakios_metal_program_new_bitcode(
            hm_ycbcr_vs_bc, sizeof(hm_ycbcr_vs_bc), hm_ycbcr_fs_bc, sizeof(hm_ycbcr_fs_bc), 70);
        CHECK(prog != nullptr);
        if (prog != nullptr) {
            hakios_metal_texture* dst = hakios_metal_texture_new(d, 2, 70, 64, 64, 5);
            hakios_metal_texture* luma = hakios_metal_texture_new(d, 2, 10, 64, 64, 1);
            hakios_metal_texture* chroma = hakios_metal_texture_new(d, 2, 30, 32, 32, 1);
            hakios_metal_buffer* params = hakios_metal_buffer_new(d, sizeof(hm_ycbcr_params));
            CHECK(dst != nullptr && luma != nullptr && chroma != nullptr && params != nullptr);
            if (dst && luma && chroma && params) {
                hm_ycbcr_fill_params(static_cast<hm_ycbcr_params*>(hakios_metal_buffer_contents(params)), 2, 0, 500, 32, 32);
                CHECK_EQ(hm_ycbcr_gpu_draw(cb, prog, dst, luma, chroma, params), 0);
                hakios_metal_cb_commit(cb, nullptr, nullptr);
                hakios_metal_cb_wait(cb);
                CHECK_EQ(hakios_metal_cb_status(cb), HAKIOS_METAL_COMPLETED);
            }
            if (params) hakios_metal_buffer_free(params);
            if (chroma) hakios_metal_texture_free(chroma);
            if (luma) hakios_metal_texture_free(luma);
            if (dst) hakios_metal_texture_free(dst);
            hakios_metal_program_free(prog);
        }
    }
    hakios_metal_cb_free(cb);
    hakios_metal_queue_free(q);
    hakios_metal_close(d);
}
