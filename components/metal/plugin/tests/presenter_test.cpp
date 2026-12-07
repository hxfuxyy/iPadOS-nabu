#include "hakios-metal/a6xx.hpp"
#include "hakios-metal/device_profile.hpp"
#include "hakios-metal/fake_gpu.hpp"
#include "hakios-metal/gpu.hpp"
#include "hakios-metal/pm4.hpp"
#include "../../../../drivers/iokit/AdrenoPresent.h"
#include "test.hpp"
#include <cstring>
#include <map>
using namespace hakios::metal;

TEST(a640_presenter_full_panel_copy_and_guards) {
    auto transport = std::make_unique<FakeGpu>();
    Gpu gpu(std::move(transport));
    int error = 0;
    const uint32_t bytes = 6400 * 2560;
    auto from = gpu.newBo(bytes + 128, 0, &error);
    auto to = gpu.newBo(bytes + 128, 0, &error);
    auto commands = gpu.newBo(4096, 0, &error);
    CHECK(from && to && commands);
    auto *src = static_cast<uint8_t*>(from->cpu());
    auto *dst = static_cast<uint8_t*>(to->cpu());
    for (uint32_t i = 0; i < bytes + 128; ++i) src[i] = uint8_t(i * 37 + (i >> 14));
    memset(dst, 0xa5, bytes + 128);
    memset(commands->cpu(), 0, 4096);
    AdrenoPresentCommands c;
    CHECK(c.copy(from->gpuAddress() + 64, to->gpuAddress() + 64, commands->gpuAddress() + 2048, 1600, 2560, 6400));
    CHECK(c.count * 4 < 2048);
    c.cmd(a6xx::CP_EVENT_WRITE, 4);
    c.words[c.count++] = a6xx::CACHE_FLUSH_TS;
    c.words[c.count++] = uint32_t(commands->gpuAddress() + 2052);
    c.words[c.count++] = uint32_t((commands->gpuAddress() + 2052) >> 32);
    c.words[c.count++] = 7;
    std::map<uint32_t, uint32_t> regs;
    for (uint32_t i = 0; i < c.count;) {
        auto h = pm4::decode(c.words[i++]);
        CHECK(h.kind != pm4::Header::kBad);
        CHECK(i + h.count <= c.count);
        if (h.kind == pm4::Header::kRegisters) for (uint32_t n = 0; n < h.count; n++) regs[h.reg + n] = c.words[i + n];
        i += h.count;
    }
    using namespace a6xx;
    CHECK_EQ(regs[REG_A6XX_RB_2D_BLIT_CNTL], rb2dBlitCntlCopy(FMT6_8_8_8_8_UNORM, R2D_UNORM8));
    CHECK_EQ(regs[REG_A6XX_SP_2D_DST_FORMAT], sp2dDstFormat(FMT6_8_8_8_8_UNORM, false, false, false));
    CHECK_EQ(regs[REG_A6XX_SP_PS_2D_SRC_INFO], sp2dSrcInfo(FMT6_8_8_8_8_UNORM, WZYX, false, false));
    CHECK_EQ(regs[REG_A6XX_TPL1_DBG_ECO_CNTL], 0x8000u);
    CHECK_EQ(regs[REG_A6XX_SP_CHICKEN_BITS], 0x420u);
    memcpy(commands->cpu(), c.words, c.count * 4);
    uint32_t fence = 0;
    CHECK_EQ(gpu.submit(0, *commands, 0, c.count, {{from.get(), false}, {to.get(), true}, {commands.get(), true}}, &fence), 0);
    CHECK_EQ(gpu.wait(0, fence, 100000000), 0);
    CHECK(memcmp(src + 64, dst + 64, bytes) == 0);
    for (uint32_t i = 0; i < 64; ++i) { CHECK_EQ(dst[i], 0xa5); CHECK_EQ(dst[bytes + 64 + i], 0xa5); }
    CHECK_EQ(*reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(commands->cpu()) + 2048), 1u);
}
TEST(a640_presenter_rejects_invalid_rectangles_and_alignment) {
    AdrenoPresentCommands c;
    CHECK(!c.copy(0x1000, 0x2000, 0x3000, 0, 2560, 6400));
    CHECK(!c.copy(0x1001, 0x2000, 0x3000, 1600, 2560, 6400));
    CHECK(!c.copy(0x1000, 0x2000, 0x3000, 1600, 2560, 6399));
    CHECK(!c.copy(0x1000, 0x2000, 0x3000, 1600, 2560, 6336));
}
TEST(device_profiles_preserve_a635_and_select_a640_facts) {
    using namespace a6xx;
    CHECK(profileForChip(0) == &kA635Profile);
    CHECK(profileForChip(0x06030500) == &kA635Profile);
    CHECK(profileForChip(0x06060000) == nullptr);
    const auto *p = profileForChip(0x06040001);
    CHECK(p == &kA640Profile);
    CHECK(!p->hasLpac && !p->cubic && p->tiledRendering);
    CHECK_EQ(p->instrCacheSize, 64u); CHECK_EQ(p->fibersPerSp, 8192u);
    CHECK_EQ(p->gmemBase, 0x100000u); CHECK_EQ(p->gmemBytes, 1024u * 1024);
    for (const auto &w : kStaticState) CHECK_EQ(staticValue(kA635Profile, w), w.value);
    CHECK_EQ(staticValue(*p, {REG_A6XX_UCHE_CLIENT_PF, 0x84}), 4u);
    CHECK_EQ(staticValue(*p, {REG_A6XX_RB_UNKNOWN_8E01, 0}), 1u);
}
#include "hakios-metal/command.hpp"
#include "hakios-metal/compute.hpp"
#include "hakios-metal/render.hpp"
#include "hakios-metal/texture.hpp"
#include "fixtures/end_only.hpp"
TEST(runtime_profile_compute_spills_and_sysmem) {
    using namespace a6xx;
    const auto &profile = deviceProfile();
    bool a640 = profile.chipId == 0x06040001;
    Gpu gpu(std::make_unique<FakeGpu>());
    std::string why;
    auto queue = CommandQueue::make(gpu, &why);
    PrivateMemory privateMem;
    CHECK(queue->privateMemory(512, false, &privateMem, &why) != nullptr);
    CHECK_EQ(privateMem.perSp, 512u * (a640 ? 8192 : 4096));
    auto program = newBuffer(gpu, 128 * 128, &why);
    auto table = newBuffer(gpu, compute::kTableBytes, &why);
    Kernel kernel = kernels::end_only;
    kernel.instrlen = 100; kernel.numWords = 100 * 32;
    uint32_t groups[3] = {1, 1, 1}, local[3] = {1, 1, 1};
    pm4::Stream stream;
    CHECK(compute::encode(stream, kernel, groups, local, std::vector<Binding>{}, nullptr, program->gpuAddress(), table->gpuAddress(),
                          static_cast<uint8_t*>(table->contents()), &why));
    std::map<uint32_t, uint32_t> regs;
    bool sawPreload = false;
    for (size_t i = 0; i < stream.words().size();) {
        auto h = pm4::decode(stream.words()[i++]);
        CHECK(h.kind != pm4::Header::kBad);
        if (h.kind == pm4::Header::kRegisters) for (uint32_t n = 0; n < h.count; n++) regs[h.reg + n] = stream.words()[i + n];
        if (h.kind == pm4::Header::kCommand && h.opcode == CP_LOAD_STATE6_FRAG && h.count >= 3 &&
            ((stream.words()[i] >> 14) & 3) == ST6_SHADER) {
            CHECK_EQ(stream.words()[i] >> 22, a640 ? 64u : 100u);
            sawPreload = true;
        }
        i += h.count;
    }
    CHECK(sawPreload);
    CHECK_EQ(regs.count(REG_A6XX_HLSQ_CS_CTRL_REG1), a640 ? 0u : 1u);
    CHECK_EQ(regs.count(REG_A6XX_SP_CS_CNTL_0), a640 ? 0u : 1u);
    Sampler sampler;
    SamplerDesc desc; desc.minFilter = 2;
    CHECK(makeSampler(desc, &sampler, &why));
    CHECK_EQ((sampler.words[0] & A6XX_TEX_SAMP_0_XY_MIN__MASK) >> A6XX_TEX_SAMP_0_XY_MIN__SHIFT,
             uint32_t(a640 ? A6XX_TEX_LINEAR : A6XX_TEX_CUBIC));
    if (a640) {
        render::GmemPlan plan;
        CHECK(!render::gmemPlan(RenderPass{}, &plan, &why));
        CHECK(why.find("without colour attachment") != std::string::npos);
        CHECK(selectProfile(0x06040001));
        CHECK(!selectProfile(0x06030500));
        render::Options options;
        pm4::Stream start;
        auto rt = newBuffer(gpu, render::kTableBytes, &why);
        TextureDesc td;
        td.width = td.height = 16;
        auto from = Texture::make(gpu, td, &why);
        auto to = Texture::make(gpu, td, &why);
        CHECK(from && to);
        CHECK(render::encodeBlit(start, *from, 0, {0, 0, 16, 16}, *to, 0, {0, 0, 16, 16}, false,
                                 rt->gpuAddress(), static_cast<uint8_t*>(rt->contents()), &why, options));
        bool tpl = false, chicken = false;
        for (size_t i = 0; i < start.words().size();) {
            auto h = pm4::decode(start.words()[i++]);
            if (h.kind == pm4::Header::kRegisters) {
                if (h.reg == REG_A6XX_TPL1_DBG_ECO_CNTL) { CHECK_EQ(start.words()[i], 0x8000u); tpl = true; }
                if (h.reg == REG_A6XX_SP_CHICKEN_BITS) { CHECK_EQ(start.words()[i], 0x420u); chicken = true; }
            }
            i += h.count;
        }
        CHECK(tpl && chicken);
    }
}
