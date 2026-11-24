/* SPDX-License-Identifier: MIT */
#include <cstdio>
#include <cstring>
#include <string>

#include "hakios-metal/a6xx.hpp"
#include "hakios-metal/render.hpp"
#include "fixtures/tri_color_fs_air.hpp"
#include "fixtures/tri_color_vs_air.hpp"
#include "fixtures/tri_flat_fs_air.hpp"
#include "fixtures/tri_flat_vs_air.hpp"
#include "test.hpp"

using namespace hakios::metal;
namespace kernels = hakios::metal::kernels;

namespace {

constexpr uint8_t kSlotPos = 0;
constexpr uint8_t kSlotVar0 = 32;
constexpr uint8_t kSlotVar1 = 33;
constexpr uint8_t kFragData0 = 4;
constexpr uint32_t regid(uint32_t n, uint32_t c) { return n * 4 + c; }

void expectRefusal(const std::string& got, const char* want) {
    CHECK(got == want);
    if (got != want) std::fprintf(stderr, "  got      \"%s\"\n  expected \"%s\"\n", got.c_str(), want);
}

bool sameVar(const Linkage::Var& v, uint8_t slot, uint8_t regid_, uint8_t compmask, uint8_t loc) {
    bool same = v.slot == slot && v.regid == regid_ && v.compmask == compmask && v.loc == loc;
    if (!same) std::fprintf(stderr, "  var {%u, 0x%02x, 0x%x, %u}, expected {%u, 0x%02x, 0x%x, %u}\n", v.slot, v.regid, v.compmask, v.loc, slot, regid_, compmask, loc);
    return same;
}

bool allZero(const uint32_t* a, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != 0) return false;
    }
    return true;
}

}

TEST(stage_fixtures_carry_what_the_listings_say) {
    const Stage& fvs = kernels::tri_flat_vs_air;
    CHECK_EQ(fvs.kind, uint8_t(kStageVertex));
    CHECK_EQ(fvs.numInputs, 1u);
    CHECK_EQ(fvs.inputs[0].slot, 9u);
    CHECK(fvs.inputs[0].sysval && !fvs.inputs[0].bary);
    CHECK_EQ(fvs.inputs[0].regid, regid(0, 0));
    CHECK_EQ(fvs.vertexIdRegid, regid(0, 0));
    CHECK_EQ(fvs.instanceIdRegid, a6xx::kRegidNone);
    CHECK_EQ(fvs.numOutputs, 1u);
    CHECK_EQ(fvs.outputs[0].slot, kSlotPos);
    CHECK_EQ(fvs.positionRegid, uint32_t(fvs.outputs[0].regid));
    CHECK_EQ(fvs.positionRegid, regid(1, 2));
    CHECK_EQ(fvs.numAttributes, 0u);
    CHECK_EQ(fvs.numColorOutputs, 0u);
    CHECK_EQ(fvs.k.constlen, 8u);
    CHECK_EQ(fvs.k.instrlen, 1u);
    CHECK_EQ(fvs.k.numWords, 64u);
    CHECK_EQ(fvs.k.numUboRanges, 0u);
    CHECK_EQ(fvs.k.numSsbos, 0u);
    CHECK_EQ(fvs.k.numUbos, 0u);
    CHECK(fvs.writesPos);

    const Stage& ffs = kernels::tri_flat_fs_air;
    CHECK_EQ(ffs.kind, uint8_t(kStageFragment));
    CHECK_EQ(ffs.totalIn, 0u);
    CHECK_EQ(ffs.numInputs, 1u);
    CHECK_EQ(ffs.inputs[0].slot, 56u);
    CHECK(ffs.inputs[0].sysval && !ffs.inputs[0].bary);
    CHECK_EQ(ffs.inputs[0].regid, a6xx::kRegidNone);
    CHECK_EQ(ffs.ijRegid[0], a6xx::kRegidNone);
    CHECK_EQ(ffs.numColorOutputs, 1u);
    CHECK_EQ(ffs.colorRegid[0], regid(0, 0));
    CHECK_EQ(ffs.outputs[0].slot, kFragData0);
    CHECK_EQ(ffs.outputs[0].pad, 0u);
    CHECK_EQ(ffs.k.constlen, 0u);
    CHECK_EQ(ffs.k.instrlen, 1u);
    CHECK_EQ(ffs.k.numImmediates, 0u);
    CHECK(!ffs.writesPos && !ffs.writesSmask && !ffs.writesStencilref && !ffs.hasKill && !ffs.fbRead);
    CHECK_EQ(ffs.numSamplerPrefetch, 0u);

    const Stage& cvs = kernels::tri_color_vs_air;
    CHECK_EQ(cvs.numOutputs, 2u);
    CHECK_EQ(cvs.outputs[0].slot, kSlotPos);
    CHECK_EQ(cvs.outputs[1].slot, kSlotVar0);
    CHECK_EQ(cvs.positionRegid, regid(3, 1));
    CHECK_EQ(cvs.outputs[1].regid, regid(4, 1));
    CHECK_EQ(cvs.k.constlen, 8u);
    CHECK_EQ(cvs.k.instrlen, 2u);
    CHECK_EQ(cvs.k.numWords, 96u);

    const Stage& cfs = kernels::tri_color_fs_air;
    CHECK_EQ(cfs.totalIn, 4u);
    CHECK_EQ(cfs.numInputs, 2u);
    CHECK_EQ(cfs.inputs[0].slot, kSlotVar0);
    CHECK(cfs.inputs[0].bary && !cfs.inputs[0].sysval && !cfs.inputs[0].flat);
    CHECK_EQ(cfs.inputs[0].compmask, 0xfu);
    CHECK_EQ(cfs.inputs[0].inloc, 0u);
    CHECK_EQ(cfs.inputs[0].regid, a6xx::kRegidNone);
    CHECK_EQ(cfs.inputs[1].slot, 56u);
    CHECK_EQ(cfs.inputs[1].regid, regid(0, 0));
    CHECK_EQ(cfs.ijRegid[0], regid(0, 0));
    for (uint32_t i = 1; i < kIjCount; i++) CHECK_EQ(cfs.ijRegid[i], a6xx::kRegidNone);
    CHECK_EQ(cfs.colorRegid[0], regid(0, 2));
    CHECK_EQ(cfs.k.constlen, 0u);
}

TEST(link_tri_flat_is_the_position_alone) {
    Linkage l{};
    std::string why;
    CHECK(render::link(kernels::tri_flat_vs_air, kernels::tri_flat_fs_air, &l, &why));
    if (!why.empty()) std::printf("       %s\n", why.c_str());
    CHECK_EQ(l.cnt, 1u);
    CHECK_EQ(l.maxLoc, 4u);
    CHECK_EQ(l.positionLoc, 0u);
    CHECK(sameVar(l.var[0], kSlotPos, uint8_t(regid(1, 2)), 0xf, 0));
    CHECK(allZero(l.varmask, 4));
    CHECK(allZero(l.interpMode, 8));
    CHECK(allZero(l.psReplMode, 8));
    CHECK_EQ(l.mrtComponents, 0xfu);
    Stage vs = kernels::tri_flat_vs_air;
    vs.positionRegid = a6xx::kRegidNone;
    CHECK(!render::link(vs, kernels::tri_flat_fs_air, &l, &why));
    expectRefusal(why, "tri_flat_vs_air writes no position: nothing to rasterize");
    vs = kernels::tri_flat_vs_air;
    vs.positionRegid |= 0x100;
    CHECK(!render::link(vs, kernels::tri_flat_fs_air, &l, &why));
    expectRefusal(why, "tri_flat_vs_air writes its position in a half register: not served");
    CHECK(!render::link(kernels::tri_flat_fs_air, kernels::tri_flat_fs_air, &l, &why));
    expectRefusal(why, "tri_flat_fs_air is not a vertex stage");
    CHECK(!render::link(kernels::tri_flat_vs_air, kernels::tri_flat_vs_air, &l, &why));
    expectRefusal(why, "tri_flat_vs_air is not a fragment stage");
    Stage fs = kernels::tri_flat_fs_air;
    fs.colorRegid[0] = a6xx::kRegidNone;
    CHECK(render::link(kernels::tri_flat_vs_air, fs, &l, &why));
    CHECK_EQ(l.mrtComponents, 0u);
}

TEST(link_tri_color_puts_the_varying_first_and_the_position_at_4) {
    Linkage l{};
    std::string why;
    CHECK(render::link(kernels::tri_color_vs_air, kernels::tri_color_fs_air, &l, &why));
    if (!why.empty()) std::printf("       %s\n", why.c_str());
    CHECK_EQ(l.cnt, 2u);
    CHECK_EQ(l.maxLoc, 8u);
    CHECK_EQ(l.positionLoc, 4u);
    CHECK(sameVar(l.var[0], kSlotVar0, uint8_t(regid(4, 1)), 0xf, 0));
    CHECK(sameVar(l.var[1], kSlotPos, uint8_t(regid(3, 1)), 0xf, 4));
    CHECK_EQ(l.varmask[0], 0xfu);
    CHECK_EQ(l.varmask[1], 0u);
    CHECK_EQ(l.varmask[2], 0u);
    CHECK_EQ(l.varmask[3], 0u);
    CHECK(allZero(l.interpMode, 8));
    CHECK(allZero(l.psReplMode, 8));
    CHECK_EQ(l.mrtComponents, 0xfu);
    Stage fs = kernels::tri_color_fs_air;
    fs.inputs[0].flat = 1;
    CHECK(render::link(kernels::tri_color_vs_air, fs, &l, &why));
    CHECK_EQ(l.interpMode[0], 0x55u);
    CHECK(allZero(l.interpMode + 1, 7));
    fs = kernels::tri_color_fs_air;
    fs.inputs[0].inloc = 8;
    fs.inputs[0].compmask = 0x3;
    fs.inputs[0].flat = 1;
    fs.totalIn = 10;
    CHECK(render::link(kernels::tri_color_vs_air, fs, &l, &why));
    CHECK_EQ(l.cnt, 2u);
    CHECK(sameVar(l.var[0], kSlotVar0, uint8_t(regid(4, 1)), 0x3, 8));
    CHECK_EQ(l.maxLoc, 14u);
    CHECK_EQ(l.positionLoc, 10u);
    CHECK_EQ(l.varmask[0], 0x3u << 8);
    CHECK_EQ(l.interpMode[0], 0x5u << 16);
    fs = kernels::tri_color_fs_air;
    fs.totalIn = 0;
    CHECK(render::link(kernels::tri_color_vs_air, fs, &l, &why));
    CHECK_EQ(l.cnt, 1u);
    CHECK_EQ(l.maxLoc, 4u);
    CHECK_EQ(l.positionLoc, 0u);
    fs = kernels::tri_color_fs_air;
    fs.inputs[0].compmask = 0;
    CHECK(render::link(kernels::tri_color_vs_air, fs, &l, &why));
    CHECK_EQ(l.cnt, 1u);
}

TEST(link_refuses_a_varying_the_vertex_stage_does_not_write) {
    Linkage l{};
    std::string why;
    CHECK(render::link(kernels::tri_color_vs_air, kernels::tri_flat_fs_air, &l, &why));
    CHECK_EQ(l.cnt, 1u);
    CHECK_EQ(l.maxLoc, 4u);
    CHECK(sameVar(l.var[0], kSlotPos, uint8_t(regid(3, 1)), 0xf, 0));
    CHECK(!render::link(kernels::tri_flat_vs_air, kernels::tri_color_fs_air, &l, &why));
    expectRefusal(why, "the fragment stage reads varying slot 32 (VAR0), which the vertex stage does not write");
    Stage fs = kernels::tri_color_fs_air;
    fs.inputs[0].slot = kSlotVar1;
    CHECK(!render::link(kernels::tri_color_vs_air, fs, &l, &why));
    expectRefusal(why, "the fragment stage reads varying slot 33 (VAR1), which the vertex stage does not write");
    Stage vs = kernels::tri_color_vs_air;
    vs.outputs[1].slot = kSlotVar1;
    CHECK(render::link(vs, fs, &l, &why));
    CHECK_EQ(l.cnt, 2u);
    CHECK(sameVar(l.var[0], kSlotVar1, uint8_t(regid(4, 1)), 0xf, 0));
    vs = kernels::tri_color_vs_air;
    vs.positionRegid = a6xx::kRegidNone;
    CHECK(!render::link(vs, kernels::tri_color_fs_air, &l, &why));
    expectRefusal(why, "tri_color_vs_air writes no position: nothing to rasterize");
}

TEST(link_refuses_more_varyings_than_the_table_holds) {
    Stage vs = kernels::tri_color_vs_air;
    Stage fs = kernels::tri_color_fs_air;
    vs.numOutputs = kMaxStageOutputs;
    vs.outputs[0] = StageOutput{kSlotPos, uint8_t(regid(3, 1)), 0, 0};
    for (uint32_t i = 1; i < kMaxStageOutputs; i++) vs.outputs[i] = StageOutput{uint8_t(kSlotVar0 + i - 1), uint8_t(i), 0, 0};
    fs.numInputs = kMaxStageOutputs - 1;
    for (uint32_t i = 0; i < fs.numInputs; i++) fs.inputs[i] = StageInput{uint8_t(kSlotVar0 + i), a6xx::kRegidNone, 0x1, uint8_t(i), 0, 1, 0, 0};
    fs.totalIn = fs.numInputs;
    Linkage l{};
    std::string why;
    CHECK(render::link(vs, fs, &l, &why));
    CHECK_EQ(l.cnt, kMaxStageOutputs);
    CHECK_EQ(l.positionLoc, 31u);
    CHECK_EQ(l.maxLoc, 35u);
    vs.numOutputs = kMaxStageOutputs;
    vs.outputs[0] = StageOutput{uint8_t(kSlotVar0 + 31), 40, 0, 0};
    fs.numInputs = kMaxStageOutputs;
    fs.inputs[31] = StageInput{uint8_t(kSlotVar0 + 31), a6xx::kRegidNone, 0x1, 31, 0, 1, 0, 0};
    fs.totalIn = 32;
    CHECK(!render::link(vs, fs, &l, &why));
    expectRefusal(why, "the link holds 32 entries and has no room left for the position");
}
