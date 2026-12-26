#include "hakios-metal/device_profile.hpp"
/* SPDX-License-Identifier: MIT */
#include "hakios-metal/render.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <tuple>

#include "hakios-metal/a6xx.hpp"
#include "hakios-metal/command.hpp"
#include "hakios-metal/texture.hpp"

namespace hakios::metal {

namespace render {

namespace {

using namespace a6xx;

std::string n(uint64_t v) { return std::to_string(v); }

a6xx_format colorFmt(const FormatInfo& f) { return f.rbFmt != FMT6_NONE ? f.rbFmt : f.fmt6; }

bool refuse(std::string* why, const std::string& text) {
    if (why != nullptr) *why = text;
    return false;
}

const char* stageName(const Stage& s) { return s.k.name != nullptr ? s.k.name : s.kind == kStageVertex ? "the vertex stage" : "the fragment stage"; }

void reg(pm4::Stream& st, uint32_t r, uint32_t v) { st.registers(r, &v, 1); }

void reg64(pm4::Stream& st, uint32_t r, uint64_t a) {
    uint32_t v[2] = {uint32_t(a), uint32_t(a >> 32)};
    st.registers(r, v, 2);
}

void regs(pm4::Stream& st, uint32_t r, std::initializer_list<uint32_t> values) {
    st.registers(r, values.begin(), uint32_t(values.size()));
}

void command1(pm4::Stream& st, uint32_t opcode, uint32_t word) { st.packet(opcode, &word, 1); }

void event(pm4::Stream& st, vgt_event_type e) {
    uint32_t w = eventWrite0(e, false);
    st.packet(CP_EVENT_WRITE, &w, 1);
}

void eventTimestamp(pm4::Stream& st, vgt_event_type e, uint64_t address, uint32_t value, bool timestampBit) {
    uint32_t w[4] = {eventWrite0(e, timestampBit), uint32_t(address), uint32_t(address >> 32), value};
    st.packet(CP_EVENT_WRITE, w, 4);
}

void waitForWord(pm4::Stream& st, uint64_t address, uint32_t value) {
    uint32_t w[6] = {waitRegMem0(WRITE_EQ, POLL_MEMORY), uint32_t(address), uint32_t(address >> 32), value, ~0u, kDelayLoopCycles};
    st.packet(CP_WAIT_REG_MEM, w, 6);
}

void waitForWordNot(pm4::Stream& st, uint64_t address, uint32_t value) {
    uint32_t w[6] = {waitRegMem0(WRITE_NE, POLL_MEMORY), uint32_t(address), uint32_t(address >> 32), value, ~0u, kDelayLoopCycles};
    st.packet(CP_WAIT_REG_MEM, w, 6);
}

void waitForWordAtLeast(pm4::Stream& st, uint64_t address, uint32_t value) {
    uint32_t w[4] = {0, uint32_t(address), uint32_t(address >> 32), value};
    st.packet(CP_WAIT_MEM_GTE, w, 4);
}

uint32_t loadOpcode(const Stage& s) { return s.kind == kStageVertex ? uint32_t(CP_LOAD_STATE6_GEOM) : uint32_t(CP_LOAD_STATE6_FRAG); }
a6xx_state_block shaderBlock(const Stage& s) { return s.kind == kStageVertex ? SB6_VS_SHADER : SB6_FS_SHADER; }

void loadIndirect(pm4::Stream& st, const Stage& s, a6xx_state_type type, uint32_t dstOff, uint32_t units, uint64_t from) {
    uint32_t w[3] = {loadState6_0(dstOff, type, SS6_INDIRECT, shaderBlock(s), units), CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t(from)),
                     CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t(from >> 32))};
    st.packet(loadOpcode(s), w, 3);
}

void loadDirect(pm4::Stream& st, const Stage& s, a6xx_state_type type, uint32_t dstOff, uint32_t units, const uint32_t* data, uint32_t dwords) {
    std::vector<uint32_t> w;
    w.reserve(3 + dwords);
    w.push_back(loadState6_0(dstOff, type, SS6_DIRECT, shaderBlock(s), units));
    w.push_back(0);
    w.push_back(0);
    w.insert(w.end(), data, data + dwords);
    st.packet(loadOpcode(s), w.data(), uint32_t(w.size()));
}

struct MrtWords {
    uint32_t bufInfo, pitch, arrayPitch, baseLo, baseHi, baseGmem, spFsMrtReg;
    bool srgb;
    uint32_t flagLo = 0, flagHi = 0, flagPitch = 0;
};

a6xx_format mrtFormatOf(uint32_t bufInfo) {
    return a6xx_format((bufInfo & A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT__MASK) >> A6XX_RB_MRT_BUF_INFO_COLOR_FORMAT__SHIFT);
}

MrtWords mrtWords(const Texture& t, uint32_t level, uint32_t slice = 0) {
    const FormatInfo& f = t.info();
    const TextureLevel L = t.level(level);
    MrtWords m{};
    const uint64_t base = t.levelAddress(level) + (slice != 0 ? uint64_t(slice) * t.sliceBytes() : 0);
    m.bufInfo = rbMrtBufInfo(colorFmt(f), t.compressed() ? TILE6_3 : TILE6_LINEAR, t.compressed() ? WZYX : f.swap);
    if (t.compressed()) {
        m.flagLo = uint32_t(t.flagAddress());
        m.flagHi = uint32_t(t.flagAddress() >> 32);
        m.flagPitch = A6XX_RB_MRT_FLAG_BUFFER_PITCH_PITCH(t.flagPitch()) | A6XX_RB_MRT_FLAG_BUFFER_PITCH_ARRAY_PITCH(t.flagLayerSize() >> 2);
    }
    m.pitch = rbMrtPitch(uint32_t(L.pitch));
    m.arrayPitch = rbMrtArrayPitch(uint32_t(t.buffer()->length()));
    m.baseLo = uint32_t(base);
    m.baseHi = uint32_t(base >> 32);
    m.baseGmem = 0;
    m.spFsMrtReg = spFsMrtReg(colorFmt(f), f.element == kElemInt, f.element == kElemUint);
    m.srgb = f.srgb;
    return m;
}

bool checkStage(const Stage& s, std::string* why) {
    const Kernel& k = s.k;
    auto name = [&s]() { return std::string(stageName(s)); };
    if (k.instrlen == 0 || uint64_t(k.numWords) * 4 < uint64_t(k.instrlen) * 128) {
        return refuse(why, name() + ": " + n(k.numWords) + " words do not hold its instrlen of " + n(k.instrlen) + " units");
    }
    if (k.numSamp > 31) {
        return refuse(why, name() + ": numSamp " + n(k.numSamp) + " does not fit SP_xS_CONFIG.NSAMP's 5 bits (31 at most)");
    }
    if (k.numIbos > k.numSsbos || k.numSsbos > kMaxVertexBuffers) {
        return refuse(why, name() + " has " + n(k.numIbos) + " IBO slots for " + n(k.numSsbos) + " device buffer(s): images in a draw are not served");
    }
    if (k.numUbos > kMaxVertexBuffers) {
        return refuse(why, name() + " indexes " + n(k.numUbos) + " constant buffers: Metal's buffer table has " + n(kMaxVertexBuffers));
    }
    for (uint32_t i = 0; i < kMaxTextureSlots; i++) {
        if (k.textures[i].kind == kTexImage) {
            return refuse(why, name() + " stores through texture " + n(i) + " as an image: images in a draw (the 3D IBO table) are not served");
        }
    }
    if (k.numTextureSlots > (s.kind == kStageVertex ? kMaxVertexTextureSlots : kMaxTextureSlots) || (k.samplerMask >> kMaxSamplerSlots) != 0) {
        return refuse(why, name() + " names texture or sampler indices past the tables: " +
                               n(s.kind == kStageVertex ? kMaxVertexTextureSlots : kMaxTextureSlots) + " textures, " + n(kMaxSamplerSlots) + " samplers");
    }
    for (uint32_t i = k.numTextureSlots; i < kMaxTextureSlots; i++) {
        if (k.textures[i].kind == kTexSampled) {
            return refuse(why, name() + " samples texture " + n(i) + " past its numTextureSlots of " + n(k.numTextureSlots) + ": the stage's tables disagree");
        }
    }
    if (k.driverParamsOffsetVec4 >= 0 && s.kind != kStageVertex) {
        return refuse(why, name() + " reads driver params at vec4 " + n(uint32_t(k.driverParamsOffsetVec4)) + ": only a vertex stage's are served");
    }
    if (k.driverParamsOffsetVec4 >= 0 && uint32_t(k.driverParamsOffsetVec4) + 1 > k.constlen) {
        return refuse(why, name() + ": its driver params at vec4 " + n(uint32_t(k.driverParamsOffsetVec4)) + " run past its constlen of " + n(k.constlen));
    }
    if (k.constantDataSize != 0 && (k.constantDataUbo == 0 || uint64_t(k.constantDataOffset) + k.constantDataSize > 4ull * k.numWords)) {
        return refuse(why, name() + " carries " + n(k.constantDataSize) + " bytes of constant data that no UBO of ir3's reads, or outside its words");
    }
    uint32_t immUnits = (k.numImmediates + 3) / 4;
    if (immUnits != 0 && k.immediatesOffsetVec4 + immUnits > k.constlen) {
        return refuse(why, name() + ": " + n(immUnits) + " vec4 of constants at " + n(k.immediatesOffsetVec4) + " run past its constlen of " + n(k.constlen));
    }
    return true;
}

struct PushedRange {
    uint32_t offsetVec4 = 0, units = 0;
    uint64_t from = 0;
    std::vector<uint32_t> words;
    bool copy = false;
    uint32_t copyAt = 0;
    const Buffer* buffer = nullptr;
    uint64_t bufferOffset = 0;
};

struct PushedList {
    PushedRange items[kMaxUboRanges];
    uint32_t count = 0;
};

bool pushedRanges(const Stage& s, const Bindings& b, PushedList* out, std::string* why) {
    const Kernel& k = s.k;
    auto name = [&s]() { return std::string(stageName(s)); };
    const uint32_t nRanges = std::min(k.numUboRanges, kMaxUboRanges);
    for (uint32_t i = 0; i < nRanges; i++) {
        const KernelUboRange& r = k.uboRanges[i];
        if (k.constantDataUbo != 0 && r.block == k.constantDataUbo - 1) {
            if (r.offsetVec4 + r.sizeDwords / 4 > k.constlen) {
                return refuse(why, name() + ": its constant data's range at vec4 " + n(r.offsetVec4) + " runs past its constlen of " + n(k.constlen));
            }
            PushedRange& p = out->items[out->count++];
            p.offsetVec4 = r.offsetVec4;
            p.units = r.sizeDwords / 4;
            p.from = 0;
            p.words.assign(r.sizeDwords, 0u);
            for (uint32_t d = 0; d < r.sizeDwords; d++) {
                const uint64_t at = uint64_t(r.startDword + d) * 4;
                if (at + 4 <= k.constantDataSize) p.words[d] = k.words[k.constantDataOffset / 4 + r.startDword + d];
            }
            continue;
        }
        if (r.block >= b.buffers.size() || b.buffers[r.block].buffer == nullptr) {
            return refuse(why, name() + ": no buffer bound at index " + n(r.block) + " (its constant buffer)");
        }
        const Binding& x = b.buffers[r.block];
        if (x.offset % 4 != 0 || x.offset > x.buffer->length()) {
            return refuse(why, name() + ": buffer " + n(r.block) + ": offset " + n(x.offset) + " is not a multiple of 4 inside it");
        }
        uint64_t bytes = x.buffer->length() - x.offset, mapped = x.buffer->bo().size() - x.offset;
        if (r.sizeDwords == 0 || r.sizeDwords % 4 != 0) {
            return refuse(why, name() + ": a constant range of " + n(r.sizeDwords) + " dwords, not a whole number of vec4");
        }
        if (r.offsetVec4 + r.sizeDwords / 4 > k.constlen) {
            return refuse(why, name() + ": constant buffer " + n(r.block) + "'s range at vec4 " + n(r.offsetVec4) + " runs past its constlen of " + n(k.constlen));
        }
        if (uint64_t(r.startDword) * 4 + uint64_t(r.sizeDwords) * 4 > mapped) {
            if (x.buffer->contents() == nullptr) {
                return refuse(why, name() + " reads " + n(r.sizeDwords * 4) + " bytes at " + n(r.startDword * 4) + " of constant buffer " + n(r.block) + "; " +
                                       n(bytes) + " are bound and " + n(mapped) + " mapped behind the offset, and nothing maps them here to load from");
            }
            PushedRange& p = out->items[out->count++];
            p.offsetVec4 = r.offsetVec4;
            p.units = r.sizeDwords / 4;
            p.from = 0;
            p.words.assign(r.sizeDwords, 0u);
            const uint8_t* at = static_cast<const uint8_t*>(x.buffer->contents()) + x.offset;
            for (uint32_t d = 0; d < r.sizeDwords; d++) {
                const uint64_t byte = uint64_t(r.startDword + d) * 4;
                if (byte + 4 <= bytes) memcpy(&p.words[d], at + byte, 4);
            }
            continue;
        }
        PushedRange& p = out->items[out->count++];
        p.offsetVec4 = r.offsetVec4;
        p.units = r.sizeDwords / 4;
        p.from = x.buffer->gpuAddress() + x.offset + 4ull * r.startDword;
        if (p.from % 16 != 0) {
            p.copy = true;
            p.buffer = x.buffer;
            p.bufferOffset = x.offset + 4ull * r.startDword;
        }
    }
    return true;
}

constexpr uint32_t kVertAttribGeneric0 = 15;

struct VertexFormatInfo {
    VertexFormat format;
    a6xx_format fmt6;
    a3xx_color_swap swap;
    uint32_t bytes;
    bool isFloat;
    const char* name;
};
const VertexFormatInfo kVertexFormats[] = {
    {VertexFormat::kUChar2, FMT6_8_8_UINT, WZYX, 2, false, "UChar2"},
    {VertexFormat::kUChar3, FMT6_8_8_8_UINT, WZYX, 3, false, "UChar3"},
    {VertexFormat::kUChar4, FMT6_8_8_8_8_UINT, WZYX, 4, false, "UChar4"},
    {VertexFormat::kChar2, FMT6_8_8_SINT, WZYX, 2, false, "Char2"},
    {VertexFormat::kChar3, FMT6_8_8_8_SINT, WZYX, 3, false, "Char3"},
    {VertexFormat::kChar4, FMT6_8_8_8_8_SINT, WZYX, 4, false, "Char4"},
    {VertexFormat::kUChar2Normalized, FMT6_8_8_UNORM, WZYX, 2, true, "UChar2Normalized"},
    {VertexFormat::kUChar3Normalized, FMT6_8_8_8_UNORM, WZYX, 3, true, "UChar3Normalized"},
    {VertexFormat::kUChar4Normalized, FMT6_8_8_8_8_UNORM, WZYX, 4, true, "UChar4Normalized"},
    {VertexFormat::kChar2Normalized, FMT6_8_8_SNORM, WZYX, 2, true, "Char2Normalized"},
    {VertexFormat::kChar3Normalized, FMT6_8_8_8_SNORM, WZYX, 3, true, "Char3Normalized"},
    {VertexFormat::kChar4Normalized, FMT6_8_8_8_8_SNORM, WZYX, 4, true, "Char4Normalized"},
    {VertexFormat::kUShort2, FMT6_16_16_UINT, WZYX, 4, false, "UShort2"},
    {VertexFormat::kUShort3, FMT6_16_16_16_UINT, WZYX, 6, false, "UShort3"},
    {VertexFormat::kUShort4, FMT6_16_16_16_16_UINT, WZYX, 8, false, "UShort4"},
    {VertexFormat::kShort2, FMT6_16_16_SINT, WZYX, 4, false, "Short2"},
    {VertexFormat::kShort3, FMT6_16_16_16_SINT, WZYX, 6, false, "Short3"},
    {VertexFormat::kShort4, FMT6_16_16_16_16_SINT, WZYX, 8, false, "Short4"},
    {VertexFormat::kUShort2Normalized, FMT6_16_16_UNORM, WZYX, 4, true, "UShort2Normalized"},
    {VertexFormat::kUShort3Normalized, FMT6_16_16_16_UNORM, WZYX, 6, true, "UShort3Normalized"},
    {VertexFormat::kUShort4Normalized, FMT6_16_16_16_16_UNORM, WZYX, 8, true, "UShort4Normalized"},
    {VertexFormat::kShort2Normalized, FMT6_16_16_SNORM, WZYX, 4, true, "Short2Normalized"},
    {VertexFormat::kShort3Normalized, FMT6_16_16_16_SNORM, WZYX, 6, true, "Short3Normalized"},
    {VertexFormat::kShort4Normalized, FMT6_16_16_16_16_SNORM, WZYX, 8, true, "Short4Normalized"},
    {VertexFormat::kHalf2, FMT6_16_16_FLOAT, WZYX, 4, true, "Half2"},
    {VertexFormat::kHalf3, FMT6_16_16_16_FLOAT, WZYX, 6, true, "Half3"},
    {VertexFormat::kHalf4, FMT6_16_16_16_16_FLOAT, WZYX, 8, true, "Half4"},
    {VertexFormat::kFloat, FMT6_32_FLOAT, WZYX, 4, true, "Float"},
    {VertexFormat::kFloat2, FMT6_32_32_FLOAT, WZYX, 8, true, "Float2"},
    {VertexFormat::kFloat3, FMT6_32_32_32_FLOAT, WZYX, 12, true, "Float3"},
    {VertexFormat::kFloat4, FMT6_32_32_32_32_FLOAT, WZYX, 16, true, "Float4"},
    {VertexFormat::kInt, FMT6_32_SINT, WZYX, 4, false, "Int"},
    {VertexFormat::kInt2, FMT6_32_32_SINT, WZYX, 8, false, "Int2"},
    {VertexFormat::kInt3, FMT6_32_32_32_SINT, WZYX, 12, false, "Int3"},
    {VertexFormat::kInt4, FMT6_32_32_32_32_SINT, WZYX, 16, false, "Int4"},
    {VertexFormat::kUInt, FMT6_32_UINT, WZYX, 4, false, "UInt"},
    {VertexFormat::kUInt2, FMT6_32_32_UINT, WZYX, 8, false, "UInt2"},
    {VertexFormat::kUInt3, FMT6_32_32_32_UINT, WZYX, 12, false, "UInt3"},
    {VertexFormat::kUInt4, FMT6_32_32_32_32_UINT, WZYX, 16, false, "UInt4"},
    {VertexFormat::kUChar4Normalized_BGRA, FMT6_8_8_8_8_UNORM, WXYZ, 4, true, "UChar4Normalized_BGRA"},
    {VertexFormat::kUChar, FMT6_8_UINT, WZYX, 1, false, "UChar"},
    {VertexFormat::kChar, FMT6_8_SINT, WZYX, 1, false, "Char"},
    {VertexFormat::kUCharNormalized, FMT6_8_UNORM, WZYX, 1, true, "UCharNormalized"},
    {VertexFormat::kCharNormalized, FMT6_8_SNORM, WZYX, 1, true, "CharNormalized"},
    {VertexFormat::kUShort, FMT6_16_UINT, WZYX, 2, false, "UShort"},
    {VertexFormat::kShort, FMT6_16_SINT, WZYX, 2, false, "Short"},
    {VertexFormat::kUShortNormalized, FMT6_16_UNORM, WZYX, 2, true, "UShortNormalized"},
    {VertexFormat::kShortNormalized, FMT6_16_SNORM, WZYX, 2, true, "ShortNormalized"},
    {VertexFormat::kHalf, FMT6_16_FLOAT, WZYX, 2, true, "Half"},
};
const VertexFormatInfo* vertexFormatInfo(VertexFormat f) {
    for (const VertexFormatInfo& i : kVertexFormats) {
        if (i.format == f) return &i;
    }
    return nullptr;
}

struct VertexFetch {
    uint32_t count = 0;
    uint32_t decode[kMaxVertexAttributes] = {};
    uint32_t stepRate[kMaxVertexAttributes] = {};
    uint32_t dest[kMaxVertexAttributes] = {};
    bool used[kMaxVertexBuffers] = {};
    uint64_t base[kMaxVertexBuffers] = {};
    uint32_t size[kMaxVertexBuffers] = {};
    uint32_t stride[kMaxVertexBuffers] = {};
};

bool vertexFetch(const Stage& vs, const VertexDescriptor& vd, const Draw& draw, const Bindings& b, VertexFetch* f, std::string* why) {
    const std::string name = stageName(vs);
    for (uint32_t i = 0; i < vs.numInputs; i++) {
        const StageInput& in = vs.inputs[i];
        if (in.sysval || in.regid == kRegidNone) continue;
        if (in.slot < kVertAttribGeneric0 || in.slot - kVertAttribGeneric0 >= kMaxVertexAttributes) {
            return refuse(why, name + ": an input at slot " + n(in.slot) + " that is not a [[stage_in]] attribute");
        }
        const uint32_t loc = in.slot - kVertAttribGeneric0;
        const VertexAttribute& a = vd.attributes[loc];
        if (a.format == VertexFormat::kInvalid) {
            return refuse(why, name + " reads [[attribute(" + n(loc) + ")]], which the vertex descriptor does not describe");
        }
        const VertexFormatInfo* fi = vertexFormatInfo(a.format);
        if (fi == nullptr) {
            return refuse(why, name + ": [[attribute(" + n(loc) + ")]] is MTLVertexFormat " + n(uint32_t(a.format)) +
                                   ": the 1010102, RG11B10 and RGB9E5 formats are not served");
        }
        if (a.bufferIndex >= kMaxVertexBuffers) {
            return refuse(why, name + ": [[attribute(" + n(loc) + ")]] is fetched from buffer " + n(a.bufferIndex) + ": the layouts are 0 to 30");
        }
        if (a.offset > 0xfff) {
            return refuse(why, name + ": [[attribute(" + n(loc) + ")]] at offset " + n(a.offset) + ": VFD_DECODE_INSTR.OFFSET holds 12 bits");
        }
        const VertexLayout& l = vd.layouts[a.bufferIndex];
        const bool perInstance = l.step == VertexStep::kPerInstance;
        if (l.step != VertexStep::kPerVertex && !perInstance) {
            return refuse(why, name + ": buffer " + n(a.bufferIndex) + " steps " + (l.step == VertexStep::kConstant ? "constantly" : "in an unknown way") +
                                   ": per-vertex and per-instance fetch are served");
        }
        if (perInstance && l.stepRate == 0) {
            return refuse(why, name + ": buffer " + n(a.bufferIndex) + " steps per instance at a rate of 0: Metal's step rate is 1 or more");
        }
        if (l.stride == 0 || l.stride > 0xfff) {
            return refuse(why, name + ": buffer " + n(a.bufferIndex) + "'s stride of " + n(l.stride) + ": 1 to 4095 bytes (VFD_FETCH_STRIDE holds 12 bits)");
        }
        if (a.bufferIndex >= b.buffers.size() || b.buffers[a.bufferIndex].buffer == nullptr) {
            return refuse(why, name + ": no buffer bound at index " + n(a.bufferIndex) + " (the vertex buffer of [[attribute(" + n(loc) + ")]])");
        }
        const Binding& x = b.buffers[a.bufferIndex];
        if (x.offset > x.buffer->length()) {
            return refuse(why, name + ": buffer " + n(a.bufferIndex) + ": offset " + n(x.offset) + " lies past its end");
        }
        const uint64_t bytes = x.buffer->length() - x.offset;
        if ((!perInstance && draw.indexBuffer != nullptr) || draw.indirect != nullptr) {
            f->decode[loc] = vfdDecodeInstr(a.bufferIndex, a.offset, perInstance, fi->fmt6, fi->swap, fi->isFloat);
            f->stepRate[loc] = perInstance ? l.stepRate : 0;
        } else {
            const uint64_t last = perInstance ? uint64_t(draw.baseInstance) + uint64_t(draw.instanceCount == 0 ? 0 : draw.instanceCount - 1) / l.stepRate
                                              : uint64_t(draw.vertexStart) + (draw.vertexCount == 0 ? 0 : draw.vertexCount - 1);
            const uint64_t need = last * l.stride + a.offset + fi->bytes;
            if (need > bytes) {
                return refuse(why, name + ": [[attribute(" + n(loc) + ")]] of " + (perInstance ? "instance step " : "vertex ") + n(uint32_t(last)) + " ends at byte " +
                                       n(need) + " of buffer " + n(a.bufferIndex) + "; " + n(bytes) + " are bound");
            }
            f->decode[loc] = vfdDecodeInstr(a.bufferIndex, a.offset, perInstance, fi->fmt6, fi->swap, fi->isFloat);
            f->stepRate[loc] = perInstance ? l.stepRate : 0;
        }
        f->dest[loc] = vfdDestCntlInstr(in.compmask, in.regid);
        f->count = std::max(f->count, loc + 1);
        f->used[a.bufferIndex] = true;
        f->base[a.bufferIndex] = x.buffer->gpuAddress() + x.offset;
        f->size[a.bufferIndex] = uint32_t(std::min<uint64_t>(bytes, 0xffffffffu));
        f->stride[a.bufferIndex] = l.stride;
    }
    for (uint32_t loc = 0; loc < f->count; loc++) {
        if (f->decode[loc] == 0) f->dest[loc] = vfdDestCntlInstr(0, kRegidNone);
    }
    return true;
}

bool finite(double v) { return std::isfinite(v); }

uint32_t halfOf(float f) {
    uint32_t x;
    memcpy(&x, &f, 4);
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t absx = x & 0x7fffffffu;
    if (absx > 0x7f800000u) return sign | 0x7e00u;
    if (absx >= 0x477ff000u) return sign | 0x7c00u;
    if (absx < 0x38800000u) {
        float a;
        memcpy(&a, &absx, 4);
        return sign | uint32_t(std::nearbyint(double(a) * 16777216.0));
    }
    const uint32_t mant = absx & 0x007fffffu;
    uint32_t h = ((absx >> 23) - 112u) << 10 | (mant >> 13);
    const uint32_t rest = mant & 0x1fffu;
    if (rest > 0x1000u || (rest == 0x1000u && (h & 1u))) h++;
    return sign | h;
}

float linearToSrgb(float c) {
    if (!(c > 0.0f)) return 0.0f;
    if (c < 0.0031308f) return 12.92f * c;
    if (c < 1.0f) return 1.055f * std::pow(c, 0.41666f) - 0.055f;
    return 1.0f;
}

uint32_t unorm8Of(float v) {
    float c = v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f;
    return uint32_t(std::nearbyint(c * 255.0f));
}

struct ClearWords {
    uint32_t ifmt;
    uint32_t value[4];
};

uint32_t channelsOf(const FormatInfo& f) {
    switch (f.fmt6) {
    case FMT6_8_UNORM: case FMT6_16_FLOAT: case FMT6_32_UINT: case FMT6_32_FLOAT: case FMT6_16_UNORM: case FMT6_16_UINT: case FMT6_16_SINT: return 1;
    case FMT6_8_8_UNORM: case FMT6_16_16_FLOAT: case FMT6_32_32_FLOAT: return 2;
    case FMT6_5_6_5_UNORM: case FMT6_11_11_10_FLOAT: return 3;
    default: return 4;
    }
}

bool clearWords(const FormatInfo& f, const double colour[4], ClearWords* out, std::string* why) {
    for (int i = 0; i < 4; i++) {
        if (!std::isfinite(colour[i])) {
            return refuse(why, std::string("a clear colour with a non-finite channel (") + "channel " + n(uint32_t(i)) + ") into " + f.name);
        }
    }
    *out = ClearWords{};
    const uint32_t channels = channelsOf(f);
    switch (f.fmt6) {
    case FMT6_A8_UNORM:
        out->ifmt = R2D_UNORM8;
        out->value[3] = unorm8Of(float(colour[3]));
        return true;
    case FMT6_8_UNORM: case FMT6_8_8_UNORM: case FMT6_8_8_8_8_UNORM: case FMT6_5_6_5_UNORM: case FMT6_5_5_5_1_UNORM:
        out->ifmt = f.srgb ? R2D_UNORM8_SRGB : R2D_UNORM8;
        for (uint32_t i = 0; i < channels; i++) {
            const float linear = float(colour[i]);
            out->value[i] = unorm8Of(f.srgb && i < 3 ? linearToSrgb(linear) : linear);
        }
        return true;
    case FMT6_16_FLOAT: case FMT6_16_16_FLOAT: case FMT6_16_16_16_16_FLOAT: case FMT6_11_11_10_FLOAT: case FMT6_10_10_10_2_UNORM:
        out->ifmt = R2D_FLOAT16;
        for (uint32_t i = 0; i < channels; i++) out->value[i] = halfOf(float(colour[i]));
        return true;
    case FMT6_32_FLOAT: case FMT6_32_32_FLOAT: case FMT6_32_32_32_32_FLOAT:
        out->ifmt = R2D_FLOAT32;
        for (uint32_t i = 0; i < channels; i++) out->value[i] = fui(float(colour[i]));
        return true;
    case FMT6_32_UINT: case FMT6_32_32_32_32_UINT:
        out->ifmt = R2D_INT32;
        for (uint32_t i = 0; i < channels; i++) {
            const double c = colour[i];
            if (c < 0.0 || c > 4294967295.0 || c != std::floor(c)) {
                return refuse(why, "a clear colour of " + std::to_string(c) + " in channel " + n(i) + " of " + f.name + ": an integer target takes whole numbers 0 to 4294967295");
            }
            out->value[i] = uint32_t(c);
        }
        return true;
    default:
        return refuse(why, std::string("a Clear of ") + f.name + ": the 2D engine's intermediate format for it is not worked out here");
    }
}

constexpr uint32_t kFsTexConstAt = kTableFsAt;
constexpr uint32_t kFsTexSampAt = kTableFsAt + kMaxTextureSlots * 64;
constexpr uint32_t kVsTexConstAt = kFsTexSampAt + kMaxSamplerSlots * 16;
constexpr uint32_t kVsTexSampAt = kVsTexConstAt + kMaxVertexTextureSlots * 64;
static_assert(kVsTexConstAt % 64 == 0 && kVsTexSampAt + kMaxSamplerSlots * 16 <= kTableFsAt + 4096, "the two stages' tables fit the FS's part of the pass's table");
constexpr uint32_t kGroupVsProgAt = kTableGroupsAt, kGroupFsProgAt = kGroupVsProgAt + 16, kGroupVsTexAt = kGroupFsProgAt + 16,
                   kGroupFsTexAt = kGroupVsTexAt + 32, kGroupsEnd = kGroupFsTexAt + 32;
static_assert(kTableGroupsAt >= kTableHoleAt + 64 && kGroupsEnd <= kTableVsAt, "the draw-state groups fit between the hole and the vertex stage's part");
constexpr uint32_t kGroupVsProg = 8, kGroupFsProg = 9, kGroupVsTex = 10, kGroupFsTex = 11;
constexpr uint32_t kConstCopyAt = kVsTexSampAt + kMaxSamplerSlots * 16;
constexpr uint32_t kConstCopyEnd = kTableFsAt + 4096;
static_assert(kConstCopyAt % 16 == 0 && kConstCopyAt < kConstCopyEnd, "room for the constant copies, 16-aligned");

bool placeCopies(PushedList* ranges, uint32_t* at, const Stage& stage, std::string* why) {
    for (uint32_t i = 0; i < ranges->count; i++) {
        PushedRange& r = ranges->items[i];
        if (!r.copy) continue;
        if (*at + r.units * 16 <= kConstCopyEnd) {
            r.copyAt = *at;
            *at += r.units * 16;
            continue;
        }
        if (r.buffer->contents() == nullptr) {
            return refuse(why, std::string(stageName(stage)) + ": a constant buffer is bound at an address the CP cannot load from (not a multiple of 16), the table has no room to copy it to, and it is mapped nowhere to copy from");
        }
        r.copy = false;
        r.words.resize(r.units * 4);
        memcpy(r.words.data(), static_cast<const uint8_t*>(r.buffer->contents()) + r.bufferOffset, 16ull * r.units);
    }
    return true;
}

struct StageTextures {
    uint32_t numTex = 0, numSamp = 0;
    uint32_t texWords[kMaxTextureSlots][16];
    uint32_t sampWords[kMaxSamplerSlots][4];
};

const char* elementOf(uint8_t e) { return e == kElemFloat ? "float" : e == kElemUint ? "uint" : e == kElemInt ? "int" : "?"; }

struct Attachment {
    const Texture* texture;
    uint32_t level;
    LoadAction load;
    StoreAction store;
    const double* clearColor;
    uint32_t slice = 0;
};
Attachment attachmentOf(const RenderPass& p, uint32_t i);

std::pair<uint32_t, uint32_t> windowOf(const RenderPass& pass) {
    uint32_t w = ~0u, h = ~0u;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture == nullptr || a.level >= a.texture->levels()) continue;
        const TextureLevel L = a.texture->level(a.level);
        w = std::min(w, L.width);
        h = std::min(h, L.height);
    }
    if (pass.depth != nullptr) {
        w = std::min(w, pass.depth->level(pass.depthLevel).width);
        h = std::min(h, pass.depth->level(pass.depthLevel).height);
    }
    return {w, h};
}

const Texture* firstAttachment(const RenderPass& pass) {
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        if (attachmentOf(pass, i).texture != nullptr) return attachmentOf(pass, i).texture;
    }
    return pass.depth;
}

Attachment attachmentOf(const RenderPass& p, uint32_t i) {
    if (i == 0) return Attachment{p.color0, p.level, p.load, p.store, p.clearColor, p.slice};
    const ColorAttachment& c = p.more[i - 1];
    return Attachment{c.texture, c.level, c.load, c.store, c.clearColor, c.slice};
}

static void gmemFetchAddress(uint32_t* words, const GmemPlan& plan, uint32_t attachment) {
    words[2] = A6XX_TEX_CONST_2_TYPE(A6XX_TEX_2D) | A6XX_TEX_CONST_2_PITCH(plan.binW * plan.bpp[attachment]);
    words[4] = deviceProfile().gmemBase + plan.base[attachment];
}

bool stageTextures(const Stage& fs, const Bindings& b, const RenderPass& pass, StageTextures* out, std::string* why, const GmemPlan* gmem = nullptr) {
    const Kernel& k = fs.k;
    auto name = [&fs]() { return std::string(stageName(fs)); };
    out->numTex = k.numTextureSlots;
    if (out->numTex == 0) {
        if (fs.numSamplerPrefetch != 0) {
            return refuse(why, name() + " prefetches a texture and loads none: ir3's tables disagree");
        }
        return true;
    }
    for (uint32_t t = 0; t < out->numTex; t++) {
        const KernelTexture& kt = k.textures[t];
        if (kt.kind != kTexSampled) {
            memset(out->texWords[t], 0, sizeof out->texWords[t]);
            continue;
        }
        if (kt.fbTarget != 0) {
            const Attachment a = attachmentOf(pass, kt.fbTarget - 1u);
            if (a.texture == nullptr) {
                return refuse(why, name() + " reads [[color(" + n(kt.fbTarget - 1u) + ")]] through framebuffer fetch and the pass has no colour attachment " +
                                       n(kt.fbTarget - 1u));
            }
            if (a.slice != 0) {
                return refuse(why, name() + " reads [[color(" + n(kt.fbTarget - 1u) + ")]] through framebuffer fetch from slice " + n(a.slice) +
                                       ": a fetch from a layer, face or plane past the first is not served");
            }
            TexConst d = a.texture->levelDescriptor(a.level);
            if (gmem != nullptr) {
                d.dword[0] &= ~(A6XX_TEX_CONST_0_TILE_MODE__MASK | A6XX_TEX_CONST_0_SWAP__MASK);
                d.dword[0] |= A6XX_TEX_CONST_0_TILE_MODE(TILE6_2);
                gmemFetchAddress(d.dword, *gmem, kt.fbTarget - 1u);
                d.dword[3] = 0;
                d.dword[5] &= A6XX_TEX_CONST_5_DEPTH__MASK;
                for (uint32_t w = 6; w < 16; w++) d.dword[w] = 0;
            }
            memcpy(out->texWords[t], d.dword, sizeof d.dword);
            continue;
        }
        if (t >= b.textures.size() || b.textures[t] == nullptr) {
            return refuse(why, name() + ": no texture bound at index " + n(t));
        }
        const Texture* tex = b.textures[t];
        if (kt.isNull || ((b.nullMask >> t) & 1) != 0) {
            const TexConst& d = tex->sampledDescriptor();
            memcpy(out->texWords[t], d.dword, sizeof d.dword);
            continue;
        }
        if (!tex->isShaped(kt)) {
            return refuse(why, name() + " samples texture " + n(t) + " as " +
                                   (kt.dim == kTexDim1D ? "1D" : kt.dim == kTexDim2D ? "2D" : kt.dim == kTexDim3D ? "3D" : kt.dim == kTexDimCube ? "a cube" : kt.dim == kTexDimMS ? "2D multisample" : "another kind") +
                                   (kt.isArray ? " array" : "") + " and texture " + n(t) + " is of type " + n(uint32_t(tex->type())) +
                                   ": 1D, 2D, 2D array, 2D multisample, cube and 3D, each as itself, are served in a draw");
        }
        if (kt.element != tex->info().element) {
            return refuse(why, "texture " + n(t) + " is " + tex->info().name + " (" + elementOf(tex->info().element) + "); " + name() + " reads it as texture2d<" +
                                   elementOf(kt.element) + ">");
        }
        if ((tex->usage() & kTextureUsageRead) == 0) {
            return refuse(why, "texture " + n(t) + " was made without shader-read usage; " + name() + " samples it");
        }
        const TexConst& d = tex->sampledDescriptor();
        memcpy(out->texWords[t], d.dword, sizeof d.dword);
    }
    out->numSamp = 1;
    for (uint32_t m = 0; m < kMaxSamplerSlots; m++) {
        if ((k.samplerMask >> m) & 1) out->numSamp = m + 1;
    }
    for (uint32_t m = 0; m < out->numSamp; m++) {
        if (((k.samplerMask >> m) & 1) == 0 || m >= b.samplers.size() || b.samplers[m] == nullptr) {
            memset(out->sampWords[m], 0, 16);
            continue;
        }
        memcpy(out->sampWords[m], b.samplers[m]->words, 16);
    }
    if (fs.numSamplerPrefetch > kMaxSamplerPrefetch) {
        return refuse(why, name() + " has " + n(fs.numSamplerPrefetch) + " texture prefetches: ir3 makes at most " + n(kMaxSamplerPrefetch));
    }
    for (uint32_t i = 0; i < fs.numSamplerPrefetch; i++) {
        const SamplerPrefetch& pf = fs.prefetch[i];
        if (pf.bindless != 0) {
            return refuse(why, name() + "'s prefetch " + n(i) + " is bindless: the textures here are SB6_FS_TEX tables");
        }
        if (pf.cmd != TEX_PREFETCH_SAM) {
            return refuse(why, name() + "'s prefetch " + n(i) + " is not a plain sample (TEX_PREFETCH_SAM): no other prefetch is written here");
        }
        if (pf.texId >= out->numTex || k.textures[pf.texId].kind != kTexSampled || ((k.samplerMask >> pf.sampId) & 1) == 0) {
            return refuse(why, name() + "'s prefetch " + n(i) + " samples texture " + n(pf.texId) + " with sampler " + n(pf.sampId) +
                                   ": not a texture and a sampler the FS declares");
        }
    }
    return true;
}

struct UboDescriptors {
    uint32_t words[2 * kMaxVertexBuffers];
    uint32_t count = 0;
};

bool uboDescriptors(const Stage& s, const Bindings& b, uint64_t program, UboDescriptors* out, std::string* why) {
    auto name = [&s]() { return std::string(stageName(s)); };
    out->count = 0;
    for (uint32_t u = 0; u < s.k.numUbos; u++) {
        if (s.k.constantDataUbo != 0 && u == s.k.constantDataUbo - 1) {
            uint32_t d[2];
            uboDescriptor(program + s.k.constantDataOffset, (s.k.constantDataSize + 15) / 16, d);
            out->words[out->count++] = d[0];
            out->words[out->count++] = d[1];
            continue;
        }
        if (u >= b.buffers.size() || b.buffers[u].buffer == nullptr) {
            if (u + 1 == s.k.numUbos) {
                return refuse(why, name() + ": no buffer bound at index " + n(u) + " (a constant buffer it indexes)");
            }
            out->words[out->count++] = 0;
            out->words[out->count++] = 0;
            continue;
        }
        const Binding& x = b.buffers[u];
        if (x.offset % 4 != 0 || x.offset > x.buffer->length()) {
            return refuse(why, name() + ": buffer " + n(u) + ": offset " + n(x.offset) + " is not a multiple of 4 inside it");
        }
        const uint64_t vec4s = (x.buffer->length() - x.offset + 15) / 16;
        uint32_t d[2];
        uboDescriptor(x.buffer->gpuAddress() + x.offset, uint32_t(std::min<uint64_t>(vec4s, kUboMaxVec4)), d);
        out->words[out->count++] = d[0];
        out->words[out->count++] = d[1];
    }
    return true;
}

constexpr uint32_t kGfxIboAt = kTableVsAt;
constexpr uint32_t kMaxGfxIbos = (kTableFsAt - kTableVsAt) / 64;
static_assert(kMaxGfxIbos >= kMaxVertexBuffers, "the table holds an IBO per Metal buffer index");

struct GfxIbos {
    uint32_t count = 0;
    uint32_t words[kMaxVertexBuffers][16];
};

bool gfxIbos(const Stage& vs, const Bindings& vsb, const Stage& fs, const Bindings& fsb, uint32_t fsBase, GfxIbos* out, std::string* why) {
    if (vs.k.numSsbos == 0 && fs.k.numSsbos == 0) return true;
    const Binding* chosen[kMaxVertexBuffers] = {};
    for (const auto& [s, b] : {std::pair<const Stage*, const Bindings*>{&vs, &vsb}, {&fs, &fsb}}) {
        const uint32_t base = s == &fs ? fsBase : 0;
        for (uint32_t tableSlot = base; tableSlot < s->k.numSsbos; tableSlot++) {
            const uint32_t slot = tableSlot - base;
            if (slot >= b->buffers.size() || b->buffers[slot].buffer == nullptr) {
                if (tableSlot + 1 == s->k.numSsbos) {
                    return refuse(why, std::string(stageName(*s)) + ": no buffer bound at index " + n(slot) + " (a device buffer it addresses)");
                }
                out->count = std::max(out->count, tableSlot + 1);
                continue;
            }
            const Binding& x = b->buffers[slot];
            if (x.offset % 4 != 0 || x.offset >= x.buffer->length()) {
                return refuse(why, std::string(stageName(*s)) + ": buffer " + n(slot) + ": offset " + n(x.offset) + " is not a multiple of 4 inside it");
            }
            if (chosen[tableSlot] != nullptr && (chosen[tableSlot]->buffer != x.buffer || chosen[tableSlot]->offset != x.offset)) {
                return refuse(why, "the vertex and fragment stages bind different device buffers at table slot " + n(tableSlot) +
                                       ": the 3D pipeline has one IBO table for both");
            }
            if (chosen[tableSlot] == nullptr) {
                chosen[tableSlot] = &x;
                const uint64_t elements = (x.buffer->length() - x.offset) / 4;
                if (elements >= (1ull << 30)) {
                    return refuse(why, "buffer " + n(slot) + " is longer than a descriptor counts");
                }
                TexConst d = bufferIbo(x.buffer->gpuAddress() + x.offset, uint32_t(elements));
                memcpy(out->words[tableSlot], d.dword, sizeof d.dword);
            }
            out->count = std::max(out->count, tableSlot + 1);
        }
    }
    for (uint32_t i = 0; i < out->count; i++) {
        if (chosen[i] == nullptr) memset(out->words[i], 0, sizeof out->words[i]);
    }
    return true;
}

struct BlendWords {
    bool enabled;
    uint32_t mrtControl, mrtBlendControl;
};

bool blendWords(const ColorBlend& b, const FormatInfo& f, BlendWords* out, std::string* why) {
    static const adreno_rb_blend_factor kFactor[] = {
        FACTOR_ZERO, FACTOR_ONE, FACTOR_SRC_COLOR, FACTOR_ONE_MINUS_SRC_COLOR, FACTOR_SRC_ALPHA, FACTOR_ONE_MINUS_SRC_ALPHA,
        FACTOR_DST_COLOR, FACTOR_ONE_MINUS_DST_COLOR, FACTOR_DST_ALPHA, FACTOR_ONE_MINUS_DST_ALPHA, FACTOR_SRC_ALPHA_SATURATE,
        FACTOR_CONSTANT_COLOR, FACTOR_ONE_MINUS_CONSTANT_COLOR, FACTOR_CONSTANT_ALPHA, FACTOR_ONE_MINUS_CONSTANT_ALPHA,
        FACTOR_SRC1_COLOR, FACTOR_ONE_MINUS_SRC1_COLOR, FACTOR_SRC1_ALPHA, FACTOR_ONE_MINUS_SRC1_ALPHA,
    };
    if (b.writeMask > 0xf) {
        return refuse(why, "a colour write mask of " + n(b.writeMask) + ": MTLColorWriteMask has the four bits Red 8, Green 4, Blue 2, Alpha 1");
    }
    uint32_t components = 0;
    for (uint32_t c = 0; c < 4; c++) {
        if (b.writeMask & (8u >> c)) components |= 1u << c;
    }
    *out = BlendWords{};
    out->enabled = b.enabled;
    out->mrtControl = rbMrtControl(components);
    if (!b.enabled) {
        return true;
    }
    if (f.element != kElemFloat) {
        return refuse(why, std::string("blending into ") + f.name + ": an integer format has no blend (Metal refuses the pipeline too)");
    }
    const uint32_t factors[4] = {b.srcRgb, b.dstRgb, b.srcAlpha, b.dstAlpha};
    static const char* const kWhich[4] = {"source RGB", "destination RGB", "source alpha", "destination alpha"};
    for (int i = 0; i < 4; i++) {
        if (factors[i] > 18) {
            return refuse(why, std::string("the ") + kWhich[i] + " blend factor " + n(factors[i]) + ": MTLBlendFactor runs 0 to 18");
        }
    }
    if (b.rgbOp > 4 || b.alphaOp > 4) {
        return refuse(why, "blend operation " + n(b.rgbOp > 4 ? b.rgbOp : b.alphaOp) + ": MTLBlendOperation runs Add 0 to Max 4");
    }
    out->mrtControl |= A6XX_RB_MRT_CONTROL_BLEND | A6XX_RB_MRT_CONTROL_BLEND2;
    out->mrtBlendControl = A6XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR(kFactor[b.srcRgb]) |
                           A6XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE(a3xx_rb_blend_opcode(b.rgbOp)) |
                           A6XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR(kFactor[b.dstRgb]) |
                           A6XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR(kFactor[b.srcAlpha]) |
                           A6XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE(a3xx_rb_blend_opcode(b.alphaOp)) |
                           A6XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR(kFactor[b.dstAlpha]);
    return true;
}

void fillStream(pm4::Stream& stream, const Texture& target, const ClearWords& c, a6xx_tile_mode tile, uint32_t level = 0, uint32_t slice = 0) {
    const FormatInfo& f = target.info();
    const TextureLevel L = target.level(level);
    const bool wholeLayout = tile != TILE6_LINEAR && target.samples() > 1;
    const uint32_t W = wholeLayout ? uint32_t(L.pitch / f.bytesPerPixel) : L.width * target.samples();
    const uint32_t H = wholeLayout ? (L.height + 15) / 16 * 16 : L.height;
    const uint64_t at = target.levelAddress(level) + (slice != 0 ? uint64_t(slice) * target.sliceBytes() : 0);
    const uint32_t blit = rb2dBlitCntlClear(colorFmt(f), c.ifmt);
    reg(stream, REG_A6XX_RB_2D_UNKNOWN_8C01, 0);
    reg(stream, REG_A6XX_RB_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_GRAS_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_SP_2D_DST_FORMAT, sp2dDstFormat(colorFmt(f), f.element == kElemInt, f.element == kElemUint, f.srgb));
    regs(stream, REG_A6XX_GRAS_2D_DST_TL, {regXY(0, 0), regXY(W - 1, H - 1)});
    regs(stream, REG_A6XX_RB_2D_SRC_SOLID_C0, {c.value[0], c.value[1], c.value[2], c.value[3]});
    if (target.compressed()) {
        regs(stream, REG_A6XX_RB_2D_DST_INFO, {rb2dDstInfo(colorFmt(f), TILE6_3, WZYX, f.srgb) | A6XX_RB_2D_DST_INFO_FLAGS, uint32_t(at), uint32_t(at >> 32),
                                                A6XX_RB_2D_DST_PITCH(uint32_t(L.pitch))});
        regs(stream, REG_A6XX_RB_2D_DST_FLAGS, {uint32_t(target.flagAddress()), uint32_t(target.flagAddress() >> 32), A6XX_RB_2D_DST_FLAGS_PITCH(target.flagPitch())});
    } else {
        regs(stream, REG_A6XX_RB_2D_DST_INFO, {rb2dDstInfo(colorFmt(f), tile, f.swap, f.srgb), uint32_t(at), uint32_t(at >> 32), A6XX_RB_2D_DST_PITCH(uint32_t(L.pitch))});
        regs(stream, REG_A6XX_RB_2D_DST_FLAGS, {0, 0, 0});
    }
    command1(stream, CP_BLIT, cpBlit0(BLIT_OP_SCALE));
}

void clearStream(pm4::Stream& stream, const Texture& target, const ClearWords& c, uint64_t ts, uint32_t level = 0, uint32_t slice = 0) {
    fillStream(stream, target, c, TILE6_LINEAR, level, slice);
    eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, ts, kClearFlushValue, false);
    waitForWord(stream, ts, kClearFlushValue);
    event(stream, PC_CCU_INVALIDATE_COLOR);
    stream.waitForIdle();
}

void depthClearStream(pm4::Stream& stream, const Texture& depth, double clearDepth, uint64_t table, uint32_t level = 0, uint32_t slice = 0) {
    ClearWords c{};
    c.ifmt = R2D_FLOAT32;
    c.value[0] = fui(float(clearDepth));
    fillStream(stream, depth, c, TILE6_3, level, slice);
    eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, table + kTableDepthClearFlushAt, kDepthClearFlushValue, false);
    waitForWord(stream, table + kTableDepthClearFlushAt, kDepthClearFlushValue);
    eventTimestamp(stream, PC_CCU_FLUSH_DEPTH_TS, table + kTableDepthClearDepthFlushAt, kDepthClearDepthFlushValue, false);
    waitForWord(stream, table + kTableDepthClearDepthFlushAt, kDepthClearDepthFlushValue);
    event(stream, PC_CCU_INVALIDATE_DEPTH);
    stream.waitForIdle();
}

void stencilClearStream(pm4::Stream& stream, const Texture& t, uint32_t value, uint64_t table) {
    /* One sample's plane is cleared pixel for pixel; with samples the whole layout is covered as fillStream covers a
     * multisample depth plane's, the row's stencilPitch bytes being one row of FMT6_8_UINT pixels over the samples. */
    const bool wholeLayout = t.samples() > 1;
    const uint32_t W = wholeLayout ? uint32_t(t.stencilPitch()) : t.width();
    const uint32_t H = wholeLayout ? (t.height() + 15) / 16 * 16 : t.height();
    const uint32_t blit = rb2dBlitCntlClear(FMT6_8_UINT, R2D_INT8);
    const uint64_t at = t.gpuAddress() + t.stencilOffset();
    reg(stream, REG_A6XX_RB_2D_UNKNOWN_8C01, 0);
    reg(stream, REG_A6XX_RB_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_GRAS_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_SP_2D_DST_FORMAT, sp2dDstFormat(FMT6_8_UINT, false, true, false));
    regs(stream, REG_A6XX_GRAS_2D_DST_TL, {regXY(0, 0), regXY(W - 1, H - 1)});
    regs(stream, REG_A6XX_RB_2D_SRC_SOLID_C0, {value & 0xffu, 0, 0, 0});
    regs(stream, REG_A6XX_RB_2D_DST_INFO, {rb2dDstInfo(FMT6_8_UINT, TILE6_3, WZYX, false), uint32_t(at), uint32_t(at >> 32), A6XX_RB_2D_DST_PITCH(uint32_t(t.stencilPitch()))});
    regs(stream, REG_A6XX_RB_2D_DST_FLAGS, {0, 0, 0});
    command1(stream, CP_BLIT, cpBlit0(BLIT_OP_SCALE));
    eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, table + kTableStencilClearFlushAt, kStencilClearFlushValue, false);
    waitForWord(stream, table + kTableStencilClearFlushAt, kStencilClearFlushValue);
    eventTimestamp(stream, PC_CCU_FLUSH_DEPTH_TS, table + kTableStencilClearDepthFlushAt, kStencilClearDepthFlushValue, false);
    waitForWord(stream, table + kTableStencilClearDepthFlushAt, kStencilClearDepthFlushValue);
    event(stream, PC_CCU_INVALIDATE_DEPTH);
    stream.waitForIdle();
}

void zsClears(pm4::Stream& stream, const RenderPass& pass, uint64_t table) {
    if (pass.depth != nullptr && pass.depthLoad == LoadAction::kClear) {
        depthClearStream(stream, *pass.depth, pass.clearDepth, table, pass.depthLevel, pass.depthSlice);
    }
    if (pass.stencil != nullptr && pass.stencilLoad == LoadAction::kClear) {
        stencilClearStream(stream, *pass.stencil, pass.clearStencil, table);
    }
}

constexpr uint8_t kFragResultData0 = 4;

uint64_t clearFlushAt(uint64_t table, uint32_t i) { return table + (i == 0 ? kTableClearFlushAt : kTableMoreClearFlushAt + 4 * (i - 1)); }

bool checkTarget(const RenderPass& pass, std::string* why) {
    if (firstAttachment(pass) == nullptr) {
        return refuse(why, "a render pass with no attachment at all: nothing to draw into");
    }
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture == nullptr) continue;
        const Texture& t = *a.texture;
        const FormatInfo& f = t.info();
        const std::string which = "colour attachment " + n(i), of = i == 0 ? std::string() : " of " + which, at = i == 0 ? std::string() : which + ": ";
        if ((t.usage() & kTextureUsageRenderTarget) == 0) {
            return refuse(why, "the " + n(t.width()) + " x " + n(t.height()) + " " + f.name + " texture" + of +
                                   " was made without render-target usage (MTLTextureUsageRenderTarget, 4); a draw needs it");
        }
        if (t.type() != TextureType::k2D && t.type() != TextureType::k2DMultisample && t.type() != TextureType::k2DArray && t.type() != TextureType::kCube &&
            t.type() != TextureType::k3D && t.type() != TextureType::kCubeArray) {
            return refuse(why, at + "a colour attachment of texture type " + n(uint32_t(t.type())) +
                                   ": 2D (2), 2D multisample (4), a 2D array's layer (3), a cube's or cube array's face (5, 6) and a 3D texture's plane (7) are served");
        }
        const uint32_t slices = (t.type() == TextureType::k2DArray || t.type() == TextureType::kCube || t.type() == TextureType::kCubeArray ||
                                 t.type() == TextureType::k3D) ? t.depth() : 1;
        if (a.slice >= slices) {
            return refuse(why, at + "slice " + n(a.slice) + " of a texture of " + n(slices));
        }
        if (!rbMrtPitchValid(uint32_t(t.bytesPerRow())) || t.buffer()->length() >= (1ull << 32)) {
            return refuse(why, at + "the target's pitch of " + n(t.bytesPerRow()) + " bytes or its " + n(t.buffer()->length()) +
                                   " bytes do not fit RB_MRT_PITCH / RB_MRT_ARRAY_PITCH");
        }
        if (a.load != LoadAction::kLoad && a.load != LoadAction::kDontCare && a.load != LoadAction::kClear) {
            return refuse(why, at + "load action " + n(uint32_t(a.load)) + ": MTLLoadAction is DontCare (0), Load (1) or Clear (2)");
        }
        if (a.store != StoreAction::kStore && a.store != StoreAction::kDontCare) {
            return refuse(why, at + "store action " + n(uint32_t(a.store)) + ": Store (1) and DontCare (0) are served");
        }
        if (f.depth) {
            return refuse(why, std::string("a ") + f.name + " texture as " + which + ": a depth format is the depth attachment's");
        }
        if (a.level >= t.levels()) {
            return refuse(why, which + " names mip level " + n(a.level) + " of a texture of " + n(t.levels()));
        }
        if (t.samples() != firstAttachment(pass)->samples()) {
            return refuse(why, which + " has " + n(t.samples()) + " sample(s) beside another attachment's " + n(firstAttachment(pass)->samples()) +
                                   ": a pass's attachments share one sample count");
        }
    }
    if (pass.depth != nullptr) {
        const Texture& d = *pass.depth;
        if (!d.info().depth) {
            return refuse(why, std::string("a ") + d.info().name + " texture as the depth attachment: Depth32Float (252) is served");
        }
        if (d.samples() != firstAttachment(pass)->samples()) {
            return refuse(why, "a depth attachment of " + n(d.samples()) + " sample(s) beside colour of " + n(firstAttachment(pass)->samples()) +
                                   ": a pass's attachments share one sample count");
        }
        if ((d.usage() & kTextureUsageRenderTarget) == 0) {
            return refuse(why, "the depth texture was made without render-target usage (MTLTextureUsageRenderTarget, 4)");
        }
        const Attachment c = attachmentOf(pass, 0).texture != nullptr ? attachmentOf(pass, 0) : Attachment{nullptr, 0, LoadAction::kLoad, StoreAction::kStore, nullptr, 0};
        if (pass.depthLevel >= d.levels()) {
            return refuse(why, "the depth attachment names mip level " + n(pass.depthLevel) + " of a texture of " + n(d.levels()));
        }
        const TextureLevel DL = d.level(pass.depthLevel);
        if (c.texture != nullptr && (DL.width < c.texture->level(c.level).width || DL.height < c.texture->level(c.level).height)) {
            return refuse(why, "a " + n(DL.width) + " x " + n(DL.height) + " depth attachment (level " + n(pass.depthLevel) + ") beside a " +
                                   n(c.texture->level(c.level).width) + " x " + n(c.texture->level(c.level).height) + " colour attachment (level " + n(c.level) +
                                   "): a depth attachment smaller than the colour leaves pixels without one");
        }
        if ((d.bytesPerRow() >> A6XX_RB_DEPTH_BUFFER_PITCH__SCALE) > A6XX_RB_DEPTH_BUFFER_PITCH__MASK || d.buffer()->length() >= (1ull << 32)) {
            return refuse(why, "the depth texture's pitch of " + n(d.bytesPerRow()) + " bytes or its " + n(d.buffer()->length()) +
                                   " bytes do not fit RB_DEPTH_BUFFER_PITCH / ARRAY_PITCH");
        }
        const uint32_t depthLayers = d.type() == TextureType::k2DArray ? d.depth() : 1;
        if (pass.depthSlice >= depthLayers) {
            return refuse(why, "depth slice " + n(pass.depthSlice) + " of a depth texture of " + n(depthLayers) + " layer(s)");
        }
        if (pass.depthLoad != LoadAction::kLoad && pass.depthLoad != LoadAction::kDontCare && pass.depthLoad != LoadAction::kClear) {
            return refuse(why, "depth load action " + n(uint32_t(pass.depthLoad)) + ": MTLLoadAction is DontCare (0), Load (1) or Clear (2)");
        }
        if (pass.depthStore != StoreAction::kStore && pass.depthStore != StoreAction::kDontCare) {
            return refuse(why, "depth store action " + n(uint32_t(pass.depthStore)) + ": DontCare (0) and Store (1) are served");
        }
        if (pass.depthLoad == LoadAction::kClear && !(pass.clearDepth >= 0.0 && pass.clearDepth <= 1.0)) {
            return refuse(why, "a clear depth of " + std::to_string(pass.clearDepth) + ": Metal's clearDepth is 0 to 1");
        }
    }
    if (pass.stencil != nullptr) {
        if (pass.stencil != pass.depth || !pass.stencil->info().stencil) {
            return refuse(why, "a stencil attachment that is not the depth attachment's own Depth32Float_Stencil8 texture: the S8 plane of that one texture is what is served");
        }
        if (pass.stencilLoad != LoadAction::kLoad && pass.stencilLoad != LoadAction::kDontCare && pass.stencilLoad != LoadAction::kClear) {
            return refuse(why, "stencil load action " + n(uint32_t(pass.stencilLoad)) + ": MTLLoadAction is DontCare (0), Load (1) or Clear (2)");
        }
        if (pass.stencilStore != StoreAction::kStore && pass.stencilStore != StoreAction::kDontCare) {
            return refuse(why, "stencil store action " + n(uint32_t(pass.stencilStore)) + ": DontCare (0) and Store (1) are served");
        }
    }
    return true;
}

bool clearsOf(const RenderPass& pass, ClearWords out[kMaxColorOutputs], std::string* why) {
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        out[i] = ClearWords{};
        if (a.texture != nullptr && a.load == LoadAction::kClear && !clearWords(a.texture->info(), a.clearColor, &out[i], why)) {
            return i == 0 ? false : refuse(why, "colour attachment " + n(i) + ": " + *why);
        }
    }
    return true;
}

bool anyColorClear(const RenderPass& pass) {
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture != nullptr && a.load == LoadAction::kClear) return true;
    }
    return false;
}

void clearAll(pm4::Stream& stream, const RenderPass& pass, const ClearWords c[kMaxColorOutputs], uint64_t table, uint32_t skip = 0) {
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture != nullptr && a.load == LoadAction::kClear && !((skip >> i) & 1)) clearStream(stream, *a.texture, c[i], clearFlushAt(table, i), a.level, a.slice);
    }
}

void tableStart(uint8_t* tableCpu) {
    memset(tableCpu + kTableTimestampsAt, 0, kTableZeroedBytes);
    writeBorderColors(tableCpu + kTableBorderColorAt);
    memset(tableCpu + kTableHoleAt, 0, 64);
}

void passStart(pm4::Stream& stream, uint32_t W, uint32_t H, uint64_t table, const Options& o) {
    if (o.batchStart) {
        command1(stream, CP_SET_MODE, 0);
        event(stream, PC_CCU_INVALIDATE_COLOR);
        event(stream, PC_CCU_INVALIDATE_DEPTH);
        event(stream, CACHE_INVALIDATE);
        reg(stream, REG_A6XX_HLSQ_INVALIDATE_CMD, hlsqInvalidateCmdAll());
        stream.waitForIdle();
        for (const RegWrite& w : kStaticState) reg(stream, w.reg, staticValue(deviceProfile(), w));
        {
            uint32_t w[3] = {setDrawState0(0, CP_SET_DRAW_STATE__0_DISABLE_ALL_GROUPS, 0), 0, 0};
            stream.packet(CP_SET_DRAW_STATE, w, 3);
        }
        for (const RegWrite& w : kStaticStateAfterDrawState) reg(stream, w.reg, w.value);
        for (uint32_t i = 0; i < kVfdFetchCount; i++) reg(stream, vfdFetchSize(i), 0);
        reg64(stream, REG_A6XX_SP_TP_BORDER_COLOR_BASE_ADDR, table + kTableBorderColorAt);
        reg64(stream, REG_A6XX_SP_PS_TP_BORDER_COLOR_BASE_ADDR, table + kTableBorderColorAt);
        for (const RegWrite& w : kStaticStateTail) reg(stream, w.reg, w.value);
    }
    if (o.ccuCntl) {
        stream.waitForIdle();
        reg(stream, REG_A6XX_RB_CCU_CNTL, profileCcuCntl(false) | (o.ccuConcurrentResolve ? A6XX_RB_CCU_CNTL_CONCURRENT_RESOLVE : 0u));
    }
    if (o.lrzOff) {
        event(stream, LRZ_FLUSH);
    }
    if (o.passBegin) {
        regs(stream, REG_A6XX_GRAS_SC_WINDOW_SCISSOR_TL, {regXY(0, 0), regXY(W - 1, H - 1)});
        regs(stream, REG_A6XX_GRAS_2D_RESOLVE_CNTL_1, {regXY(0, 0), regXY(W - 1, H - 1)});
        reg(stream, REG_A6XX_RB_WINDOW_OFFSET, regXY(0, 0));
        reg(stream, REG_A6XX_RB_WINDOW_OFFSET2, regXY(0, 0));
        reg(stream, REG_A6XX_SP_WINDOW_OFFSET, regXY(0, 0));
        reg(stream, REG_A6XX_SP_TP_WINDOW_OFFSET, regXY(0, 0));
        reg(stream, REG_A6XX_GRAS_BIN_CONTROL, binControlSysmem(o.binControlLrzFeedback));
        reg(stream, REG_A6XX_RB_BIN_CONTROL, binControlSysmem(o.binControlLrzFeedback));
        reg(stream, REG_A6XX_RB_BIN_CONTROL2, 0);
    }
    if (o.marker) {
        command1(stream, CP_SET_MARKER, setMarker0(RM6_DIRECT_RENDER));
    }
    if (o.passBegin) {
        command1(stream, CP_SKIP_IB2_ENABLE_GLOBAL, 0);
        command1(stream, CP_SET_VISIBILITY_OVERRIDE, 1);
        command1(stream, CP_SET_MODE, 0);
    }
}

void passTail(pm4::Stream& stream, uint64_t table, const Options& o, bool depth = false) {
    stream.waitForIdle();
    {
        const uint64_t ts = table + kTableTimestampsAt;
        if (o.tailCcuFlush) {
            eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, ts, 1, o.tailTimestampBit);
            waitForWord(stream, ts, 1);
        }
        if (depth && o.tailDepthFlush) {
            eventTimestamp(stream, PC_CCU_FLUSH_DEPTH_TS, table + kTableDepthFlushAt, kDepthFlushValue, false);
            waitForWord(stream, table + kTableDepthFlushAt, kDepthFlushValue);
        }
        if (o.tailLrzFlush) {
            event(stream, LRZ_FLUSH);
        }
        if (o.tailRbDone) {
            eventTimestamp(stream, RB_DONE_TS, ts + 8, 3, o.tailTimestampBit);
            waitForWord(stream, ts + 8, 3);
        }
        if (o.tailCacheFlush) {
            eventTimestamp(stream, CACHE_FLUSH_TS, ts + 4, 2, o.tailTimestampBit);
            waitForWordAtLeast(stream, ts + 4, 2);
        }
    }
}

}

namespace {
bool encodeDraw(pm4::Stream& stream, const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings,
                const Bindings& fsBindings, uint64_t vsProgram, uint64_t fsProgram, uint64_t table, uint8_t* tableCpu, std::string* why,
                const Options& o, bool whole, const GmemPlan* gmem = nullptr, bool afterFetch = false) {
    const Stage& vs = program.vs;
    bool maskColors = false;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        if (i == 1 && program.fs.dualSrcBlend) continue;
        if (program.fs.colorRegid[i] != kRegidNone && attachmentOf(pass, i).texture == nullptr) {
            maskColors = true;
            break;
        }
    }
    Stage fsDrawn;
    if (maskColors) {
        fsDrawn = program.fs;
        for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
            if (i == 1 && program.fs.dualSrcBlend) continue;
            if (fsDrawn.colorRegid[i] != kRegidNone && attachmentOf(pass, i).texture == nullptr) fsDrawn.colorRegid[i] = kRegidNone;
        }
    }
    const Stage& fs = maskColors ? fsDrawn : program.fs;
    if (vs.kind != kStageVertex) {
        return refuse(why, std::string(stageName(vs)) + " is not a vertex stage");
    }
    if (fs.kind != kStageFragment) {
        return refuse(why, std::string(stageName(fs)) + " is not a fragment stage");
    }
    if (!checkStage(vs, why) || !checkStage(fs, why)) {
        return false;
    }
    PushedList vsRanges, fsRanges;
    if (!pushedRanges(vs, vsBindings, &vsRanges, why) || !pushedRanges(fs, fsBindings, &fsRanges, why)) {
        return false;
    }
    {
        uint32_t copyAt = kConstCopyAt;
        if (!placeCopies(&vsRanges, &copyAt, vs, why) || !placeCopies(&fsRanges, &copyAt, fs, why)) return false;
    }
    if (vs.k.constlen + fs.k.constlen > kMaxConstPipeline) {
        return refuse(why, "the two stages need " + n(vs.k.constlen + fs.k.constlen) + " vec4 of constants together (" + n(vs.k.constlen) + " + " +
                               n(fs.k.constlen) + "): the pipeline has " + n(kMaxConstPipeline) + " (ir3_compiler.c max_const_pipeline)");
    }
    VertexFetch fetch;
    if (!vertexFetch(vs, program.vertexDescriptor, draw, vsBindings, &fetch, why)) {
        return false;
    }

    if (vs.clipMask != 0 || vs.cullMask != 0) {
        return refuse(why, std::string(stageName(vs)) + " writes clip or cull distances: not served");
    }
    if (vs.writesLayer || vs.writesViewport) {
        return refuse(why, std::string(stageName(vs)) + " writes a layer or viewport index: not served");
    }
    if (fs.numColorOutputs > kMaxColorOutputs) {
        return refuse(why, std::string(stageName(fs)) + " writes " + n(fs.numColorOutputs) + " colour output(s): 8 at most are served");
    }
    if (fs.stencilRefRegid != kRegidNone || fs.writesStencilref) {
        return refuse(why, std::string(stageName(fs)) + " writes a stencil reference: no stencil attachment is served");
    }
    if (fs.sampleMaskRegid != kRegidNone || fs.writesSmask) {
        return refuse(why, std::string(stageName(fs)) + " writes a sample mask: no multisampling is served");
    }
    if (fs.sampleIdRegid != kRegidNone || fs.sampleMaskInRegid != kRegidNone) {
        return refuse(why, std::string(stageName(fs)) + " reads the sample id or the sample mask: no multisampling is served");
    }
    if (validReg(fs.ijRegid[IJ_PERSP_SAMPLE]) || validReg(fs.ijRegid[IJ_PERSP_CENTROID]) || validReg(fs.ijRegid[IJ_LINEAR_SAMPLE]) ||
        validReg(fs.ijRegid[IJ_LINEAR_CENTROID])) {
        return refuse(why, std::string(stageName(fs)) + " reads centroid or per-sample barycentrics: no multisampling is served");
    }
    if (fs.perSamp) {
        return refuse(why, std::string(stageName(fs)) + " runs per sample: no multisampling is served");
    }
    if (fs.readsPrimid) {
        return refuse(why, std::string(stageName(fs)) + " reads the primitive id: not served");
    }
    for (const auto& [s, b] : {std::pair<const Stage*, const Bindings*>{&vs, &vsBindings}, {&fs, &fsBindings}}) {
        if (s->k.pvtmemSize == 0) continue;
        const PrivateMemory& pm = b->privateMemory;
        if (pm.address == 0) {
            return refuse(why, std::string(stageName(*s)) + " wants " + n(s->k.pvtmemSize) + " bytes of private memory a fiber and none is bound");
        }
        if (pm.perFiber < s->k.pvtmemSize || pm.perWave != s->k.pvtmemPerWave || pm.address % 32 != 0) {
            return refuse(why, std::string(stageName(*s)) + " wants " + n(s->k.pvtmemSize) + " bytes a fiber" + (s->k.pvtmemPerWave ? " laid out a wave" : "") +
                                   ": the private memory bound has " + n(pm.perFiber) + (pm.perWave ? " laid out a wave" : "") + " at " + n(pm.address));
        }
    }
    if (!checkTarget(pass, why)) {
        return false;
    }
    const uint32_t samples = firstAttachment(pass)->samples();
    const bool dual = fs.dualSrcBlend != 0;
    const uint32_t numRt = dual ? 1u : std::max<uint32_t>(fs.numColorOutputs, 1);
    const uint32_t numOut = dual ? 2u : numRt;
    for (uint32_t i = 0; i < numRt; i++) {
        const Texture* t = attachmentOf(pass, i).texture;
        if (fs.colorRegid[i] == kRegidNone) continue;
        if (t == nullptr) {
            return refuse(why, std::string(stageName(fs)) + " writes [[color(" + n(i) + ")]] and the pass has no colour attachment " + n(i));
        }
        uint8_t fsClass = kElemFloat;
        for (uint32_t k = 0; k < fs.numOutputs && k < kMaxStageOutputs; k++) {
            if (fs.outputs[k].slot == kFragResultData0 + i) fsClass = fs.outputs[k].pad;
        }
        const FormatInfo& f = t->info();
        uint8_t formatClass = f.element == kElemFloat ? kElemFloat : kElemUint;
        if ((fsClass == kElemFloat) != (formatClass == kElemFloat)) {
            return refuse(why, std::string(stageName(fs)) + " returns " + (fsClass == kElemFloat ? "floats" : "integers") + " into " + f.name +
                                   (i != 0 ? " (colour attachment " + n(i) + ")" : std::string()) + ", which holds " +
                                   (formatClass == kElemFloat ? "floats" : "integers"));
        }
    }
    ClearWords clears[kMaxColorOutputs];
    if (whole && !clearsOf(pass, clears, why)) {
        return false;
    }
    BlendWords blends[kMaxColorOutputs] = {};
    uint32_t blendMask = 0;
    for (uint32_t i = 0; i < numRt; i++) {
        if (fs.colorRegid[i] == kRegidNone) continue;
        const ColorBlend& cb = i == 0 ? program.blend : program.moreBlend[i - 1];
        if (cb.enabled && !dual) {
            const uint32_t factors[4] = {cb.srcRgb, cb.dstRgb, cb.srcAlpha, cb.dstAlpha};
            static const char* const kWhich[4] = {"source RGB", "destination RGB", "source alpha", "destination alpha"};
            for (int f = 0; f < 4; f++) {
                if (factors[f] >= 15 && factors[f] <= 18) {
                    return refuse(why, std::string("the ") + kWhich[f] + " blend factor " + n(factors[f]) + " reads a second source colour, and " +
                                           stageName(fs) + " writes none ([[color(0), index(1)]])");
                }
            }
        }
        if (!blendWords(cb, attachmentOf(pass, i).texture->info(), &blends[i], why)) {
            return i == 0 ? false : refuse(why, "colour attachment " + n(i) + ": " + *why);
        }
        if (blends[i].enabled) blendMask |= 1u << i;
    }
    StageTextures vsTex, fsTex;
    if (!stageTextures(vs, vsBindings, pass, &vsTex, why, gmem) || !stageTextures(fs, fsBindings, pass, &fsTex, why, gmem)) {
        return false;
    }
    UboDescriptors vsUbos, fsUbos;
    if (!uboDescriptors(vs, vsBindings, vsProgram, &vsUbos, why) || !uboDescriptors(fs, fsBindings, fsProgram, &fsUbos, why)) {
        return false;
    }
    GfxIbos ibos;
    if (!gfxIbos(vs, vsBindings, fs, fsBindings, program.fsIboBase, &ibos, why)) {
        return false;
    }
    for (int i = 0; i < 4; i++) {
        if (!std::isfinite(draw.blendColor[i])) {
            return refuse(why, "a blend colour with a non-finite channel (channel " + n(uint32_t(i)) + ")");
        }
    }
    if (draw.depth.compare > 7) {
        return refuse(why, "depth compare function " + n(draw.depth.compare) + ": MTLCompareFunction runs Never 0 to Always 7");
    }
    const bool depthTest = draw.depth.compare != 7 || draw.depth.write;
    const StencilState& st = draw.stencil;
    if (st.enabled && pass.stencil == nullptr) {
        return refuse(why, "a stencil test with no stencil attachment");
    }
    for (const StencilFace* f : {&st.front, &st.back}) {
        if (st.enabled && (f->compare > 7 || f->stencilFail > 7 || f->depthFail > 7 || f->pass > 7)) {
            return refuse(why, "a stencil face of compare " + n(f->compare) + " and operations " + n(f->stencilFail) + " / " + n(f->depthFail) + " / " + n(f->pass) +
                                   ": MTLCompareFunction and MTLStencilOperation run 0 to 7");
        }
    }
    if (depthTest && pass.depth == nullptr) {
        return refuse(why, "a depth test (compare " + n(draw.depth.compare) + (draw.depth.write ? ", write" : "") + ") with no depth attachment");
    }
    pc_di_primtype prim = DI_PT_TRILIST;
    switch (draw.primitive) {
    case Primitive::kTriangle: prim = DI_PT_TRILIST; break;
    case Primitive::kTriangleStrip: prim = DI_PT_TRISTRIP; break;
    case Primitive::kLine: prim = DI_PT_LINELIST; break;
    case Primitive::kLineStrip: prim = DI_PT_LINESTRIP; break;
    case Primitive::kPoint: prim = DI_PT_POINTLIST; break;
    default:
        return refuse(why, "primitive " + n(uint32_t(draw.primitive)) + ": MTLPrimitiveType is Point (0), Line (1), LineStrip (2), Triangle (3) or TriangleStrip (4)");
    }
    const bool indirect = draw.indirect != nullptr;
    if (indirect) {
        const uint64_t words = draw.indexBuffer != nullptr ? 5 : 4;
        if (draw.indirectOffset % 4 != 0 || draw.indirectOffset + 4 * words > draw.indirect->length()) {
            return refuse(why, "an indirect draw's arguments at " + n(draw.indirectOffset) + " of a " + n(draw.indirect->length()) + "-byte buffer: " + n(words) +
                                   " words inside it, at a multiple of 4");
        }
        if (vs.k.driverParamsOffsetVec4 == 0) {
            return refuse(why, std::string(stageName(vs)) + " reads its base vertex and instance from c0, which an indirect draw cannot write (DST_OFF 0 is none)");
        }
    } else if (draw.vertexCount == 0) {
        return refuse(why, "a draw of 0 vertices");
    } else if (draw.instanceCount == 0) {
        return refuse(why, "a draw of 0 instances");
    }
    if (draw.visibilityMode > 2) {
        return refuse(why, "visibility result mode " + n(draw.visibilityMode) + ": MTLVisibilityResultMode is Disabled (0), Boolean (1) or Counting (2)");
    }
    if (draw.visibilityMode != 0) {
        if (draw.visibility == nullptr) {
            return refuse(why, "a visibility result mode and no visibility result buffer in the pass");
        }
        if (draw.visibilityOffset % 8 != 0 || draw.visibilityOffset + 8 > draw.visibility->length()) {
            return refuse(why, "a visibility result at offset " + n(draw.visibilityOffset) + ": a multiple of 8 with its 8 bytes inside the " +
                                   n(draw.visibility->length()) + "-byte buffer");
        }
    }
    uint32_t indexSize = 0;
    uint64_t maxIndices = 0;
    if (draw.indexBuffer != nullptr) {
        if (draw.indexType > 1) {
            return refuse(why, "index type " + n(draw.indexType) + ": MTLIndexType is UInt16 (0) or UInt32 (1)");
        }
        indexSize = draw.indexType == 0 ? 2 : 4;
        if (draw.indexOffset % indexSize != 0 || draw.indexOffset > draw.indexBuffer->length()) {
            return refuse(why, "an index buffer offset of " + n(draw.indexOffset) + ": a multiple of the index size (" + n(indexSize) + ") inside the buffer");
        }
        maxIndices = (draw.indexBuffer->length() - draw.indexOffset) / indexSize;
        if (!indirect && draw.vertexCount > maxIndices) {
            return refuse(why, "a draw of " + n(draw.vertexCount) + " indices from an index buffer holding " + n(maxIndices) + " past its offset");
        }
        if (draw.baseVertex < 0) {
            return refuse(why, "a base vertex of " + std::to_string(draw.baseVertex) + ": a negative one is not served (VFD_INDEX_OFFSET is added unsigned)");
        }
        if (maxIndices > 0xffffffffull) maxIndices = 0xffffffffull;
    }
    if (draw.cullMode > 2 || draw.winding > 1) {
        return refuse(why, "cull mode " + n(draw.cullMode) + ", winding " + n(draw.winding) + ": MTLCullMode is 0 to 2, MTLWinding 0 or 1");
    }
    const auto [W, H] = windowOf(pass);
    const Viewport& vp = draw.viewport;
    if (!finite(vp.x) || !finite(vp.y) || !finite(vp.width) || !finite(vp.height) || !finite(vp.znear) || !finite(vp.zfar)) {
        return refuse(why, "a viewport with a non-finite value");
    }
    if (!(vp.width > 0.0) || !(vp.height > 0.0)) {
        return refuse(why, "a viewport of " + n(uint64_t(std::max(vp.width, 0.0))) + " x " + n(uint64_t(std::max(vp.height, 0.0))) + " pixels: both sides must be positive");
    }
    if (vp.x >= double(W) || vp.y >= double(H) || vp.x + vp.width <= 0.0 || vp.y + vp.height <= 0.0) {
        return refuse(why, "viewport (" + std::to_string(vp.x) + ", " + std::to_string(vp.y) + ", " + std::to_string(vp.width) + ", " + std::to_string(vp.height) +
                               ") covers no pixel of the " + n(W) + " x " + n(H) + " target");
    }
    Scissor sc = draw.scissor;
    if (sc.width == 0) {
        sc = Scissor{0, 0, W, H};
    } else if (sc.height == 0) {
        return refuse(why, "a scissor of " + n(sc.width) + " x 0 pixels: an empty scissor draws nothing (width 0 means the whole target)");
    } else if (uint64_t(sc.x) + sc.width > W || uint64_t(sc.y) + sc.height > H) {
        return refuse(why, "scissor (" + n(sc.x) + ", " + n(sc.y) + ", " + n(sc.width) + ", " + n(sc.height) + ") lies outside the " + n(W) + " x " + n(H) + " target");
    }
    Linkage link{};
    if (o.vpc || o.fsInputs || o.fsOutputs) {
        if (!render::link(vs, fs, &link, why)) {
            return false;
        }
        if (link.cnt == 0 || link.cnt > kMaxStageOutputs || link.positionLoc == kLocNone || link.maxLoc == 0) {
            return refuse(why, "the link of " + std::string(stageName(vs)) + " and " + stageName(fs) + " has no position entry");
        }
    }

    if (whole) {
        tableStart(tableCpu);
    }
    memset(tableCpu + kTableFbReadFlushAt, 0, 4);
    memcpy(tableCpu + kGfxIboAt, ibos.words, size_t(ibos.count) * 64);
    memcpy(tableCpu + kFsTexConstAt, fsTex.texWords, fsTex.numTex * sizeof fsTex.texWords[0]);
    memcpy(tableCpu + kFsTexSampAt, fsTex.sampWords, fsTex.numSamp * sizeof fsTex.sampWords[0]);
    memcpy(tableCpu + kVsTexConstAt, vsTex.texWords, vsTex.numTex * sizeof vsTex.texWords[0]);
    memcpy(tableCpu + kVsTexSampAt, vsTex.sampWords, vsTex.numSamp * sizeof vsTex.sampWords[0]);
    MrtWords mrts[kMaxColorOutputs] = {};
    uint32_t srgbMask = 0;
    for (uint32_t i = 0; i < numRt; i++) {
        const Attachment a = attachmentOf(pass, i);
        const Texture* named = a.texture != nullptr ? a.texture : firstAttachment(pass) != pass.depth ? firstAttachment(pass) : nullptr;
        if (named == nullptr) {
            const FormatInfo& rgba = *formatInfo(PixelFormat::kRGBA8Unorm);
            const Texture& d = *pass.depth;
            mrts[i] = MrtWords{rbMrtBufInfo(rgba.fmt6, TILE6_LINEAR, rgba.swap), rbMrtPitch(uint32_t(d.bytesPerRow())), rbMrtArrayPitch(uint32_t(d.buffer()->length())),
                               uint32_t(d.gpuAddress()), uint32_t(d.gpuAddress() >> 32), 0, spFsMrtReg(rgba.fmt6, false, false), false};
            continue;
        }
        mrts[i] = a.texture != nullptr ? mrtWords(*named, a.level, a.slice)
                                       : mrtWords(*named, named == attachmentOf(pass, 0).texture ? attachmentOf(pass, 0).level : 0,
                                                  named == attachmentOf(pass, 0).texture ? attachmentOf(pass, 0).slice : 0);
        if (mrts[i].srgb && fs.colorRegid[i] != kRegidNone) srgbMask |= 1u << i;
    }
    for (uint32_t i = 0; gmem != nullptr && i < numRt; i++) {
        if (attachmentOf(pass, i).texture != nullptr) mrts[i].baseGmem = gmem->base[i];
    }
    const a6xx_threadsize fsThreads = fs.k.doubleThreadsize ? THREAD128 : THREAD64;
    const uint32_t* ij = fs.ijRegid;

    if (whole) {
        passStart(stream, W, H, table, o);
        clearAll(stream, pass, clears, table);
        zsClears(stream, pass, table);
    }
    const bool ordered = (fs.fbRead || o.fbReadOrderAll) && o.fbReadOrdered && gmem != nullptr;
    const bool orderedSysmem = fs.fbRead && o.fbReadOrderedSysmem && gmem == nullptr;
    const bool barrier = fs.fbRead && o.fbReadBarrier && (!ordered || !afterFetch);
    if (barrier && gmem != nullptr) {
        if (o.visCullUse && deviceProfile().chipId == kA640Profile.chipId) {
            const uint32_t guard[] = {CP_COND_REG_EXEC_RENDER_GMEM_SYSMEM, o.fbReadBarrierLight ? 3u : 4u};
            stream.packet(CP_COND_REG_EXEC, guard, 2);
        }
        if (!o.fbReadBarrierLight) stream.waitForIdle();
        event(stream, CACHE_INVALIDATE);
        stream.waitForIdle();
    }
    if (barrier && gmem == nullptr) {
        stream.waitForIdle();
        eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, table + kTableFbReadFlushAt, kFbReadFlushValue, false);
        waitForWord(stream, table + kTableFbReadFlushAt, kFbReadFlushValue);
        event(stream, CACHE_INVALIDATE);
        stream.waitForIdle();
    }
    if (o.zsNone && pass.depth == nullptr) {
        regs(stream, REG_A6XX_RB_DEPTH_BUFFER_INFO, {A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT(DEPTH6_NONE), 0, 0, 0, 0, 0});
        reg(stream, REG_A6XX_GRAS_SU_DEPTH_BUFFER_INFO, A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT(DEPTH6_NONE));
        reg(stream, REG_A6XX_RB_STENCIL_INFO, 0);
    }
    if (pass.depth != nullptr) {
        const Texture& d = *pass.depth;
        const uint64_t depthAt = d.levelAddress(pass.depthLevel) + uint64_t(pass.depthSlice) * d.sliceBytes();
        const a6xx_depth_format dfmt = d.format() == PixelFormat::kDepth16Unorm ? DEPTH6_16 : DEPTH6_32;
        regs(stream, REG_A6XX_RB_DEPTH_BUFFER_INFO,
             {A6XX_RB_DEPTH_BUFFER_INFO_DEPTH_FORMAT(dfmt), A6XX_RB_DEPTH_BUFFER_PITCH(uint32_t(d.level(pass.depthLevel).pitch)),
              A6XX_RB_DEPTH_BUFFER_ARRAY_PITCH(uint32_t(d.depthPlaneBytes())), uint32_t(depthAt), uint32_t(depthAt >> 32), 0});
        reg(stream, REG_A6XX_GRAS_SU_DEPTH_BUFFER_INFO, A6XX_GRAS_SU_DEPTH_BUFFER_INFO_DEPTH_FORMAT(dfmt));
        regs(stream, REG_A6XX_RB_DEPTH_FLAG_BUFFER_BASE, {0, 0, 0});
        if (pass.stencil != nullptr) {
            const uint64_t sb = d.gpuAddress() + d.stencilOffset();
            regs(stream, REG_A6XX_RB_STENCIL_INFO, {A6XX_RB_STENCIL_INFO_SEPARATE_STENCIL, uint32_t(d.stencilPitch() >> 6), uint32_t(d.stencilPlaneBytes() >> 6),
                                                    uint32_t(sb), uint32_t(sb >> 32), 0});
        } else {
            reg(stream, REG_A6XX_RB_STENCIL_INFO, 0);
        }
    }
    if (o.mrt) {
        for (uint32_t i = 0; i < numRt; i++) {
            const MrtWords& m = mrts[i];
            regs(stream, regRbMrt(REG_A6XX_RB_MRT_BUF_INFO, i), {m.bufInfo, m.pitch, m.arrayPitch, m.baseLo, m.baseHi, m.baseGmem});
            reg(stream, regSpFsMrtReg(i), m.spFsMrtReg);
            regs(stream, regRbMrtFlagBuffer(REG_A6XX_RB_MRT_FLAG_BUFFER_ADDR, i), {m.flagLo, m.flagHi, m.flagPitch});
        }
        reg(stream, REG_A6XX_GRAS_LRZ_MRT_BUF_INFO_0, A6XX_GRAS_LRZ_MRT_BUF_INFO_0_COLOR_FORMAT(mrtFormatOf(mrts[0].bufInfo)));
        reg(stream, REG_A6XX_RB_DITHER_CNTL, 0);
        reg(stream, REG_A6XX_RB_SRGB_CNTL, srgbMask);
        reg(stream, REG_A6XX_SP_SRGB_CNTL, srgbMask);
        reg(stream, REG_A6XX_GRAS_MAX_LAYER_INDEX, 0);
    }
    if (o.msaaOff) {
        const a3xx_msaa_samples m = samples == 4 ? MSAA_FOUR : samples == 2 ? MSAA_TWO : MSAA_ONE;
        regs(stream, REG_A6XX_SP_TP_RAS_MSAA_CNTL, {A6XX_SP_TP_RAS_MSAA_CNTL_SAMPLES(m),
                                                    m == MSAA_ONE ? A6XX_SP_TP_DEST_MSAA_CNTL_MSAA_DISABLE : A6XX_SP_TP_DEST_MSAA_CNTL_SAMPLES(m)});
        reg(stream, REG_A6XX_SP_TP_SAMPLE_CONFIG, 0);
        regs(stream, REG_A6XX_GRAS_RAS_MSAA_CNTL, {A6XX_GRAS_RAS_MSAA_CNTL_SAMPLES(m),
                                                   m == MSAA_ONE ? A6XX_GRAS_DEST_MSAA_CNTL_MSAA_DISABLE : A6XX_GRAS_DEST_MSAA_CNTL_SAMPLES(m), 0});
        regs(stream, REG_A6XX_RB_RAS_MSAA_CNTL, {A6XX_RB_RAS_MSAA_CNTL_SAMPLES(m),
                                                 m == MSAA_ONE ? A6XX_RB_DEST_MSAA_CNTL_MSAA_DISABLE : A6XX_RB_DEST_MSAA_CNTL_SAMPLES(m), 0});
        reg(stream, REG_A6XX_RB_BLIT_GMEM_MSAA_CNTL, 0);
    }
    if (o.renderCntl) {
        uint32_t flagMrts = 0;
        for (uint32_t i = 0; i < numRt; i++) flagMrts |= mrts[i].flagPitch != 0 ? 1u << i : 0u;
        const uint32_t value = o.renderCntlZero ? 0u : rbRenderCntlSysmem() | A6XX_RB_RENDER_CNTL_FLAG_MRTS(flagMrts);
        if (deviceProfile().hasCpRegWrite) {
            const uint32_t guard[] = {CP_COND_REG_EXEC_RENDER_GMEM_SYSMEM, 4};
            stream.packet(CP_COND_REG_EXEC, guard, 2);
            const uint32_t words[] = {2, REG_A6XX_RB_RENDER_CNTL, value};
            stream.packet(CP_REG_WRITE, words, 3);
        } else {
            reg(stream, REG_A6XX_RB_RENDER_CNTL, value);
        }
    }
    if (o.lrzOff) {
        reg(stream, REG_A6XX_GRAS_LRZ_CNTL, 0);
        reg(stream, REG_A6XX_RB_LRZ_CNTL, 0);
        regs(stream, REG_A6XX_GRAS_LRZ_BUFFER_BASE, {0, 0, 0, 0, 0});
    }
    if (o.programConfig) {
        if (o.programPreload) {
            reg(stream, REG_A6XX_HLSQ_INVALIDATE_CMD,
                A6XX_HLSQ_INVALIDATE_CMD_VS_STATE | A6XX_HLSQ_INVALIDATE_CMD_HS_STATE | A6XX_HLSQ_INVALIDATE_CMD_DS_STATE |
                    A6XX_HLSQ_INVALIDATE_CMD_GS_STATE | A6XX_HLSQ_INVALIDATE_CMD_FS_STATE | A6XX_HLSQ_INVALIDATE_CMD_GFX_IBO);
        }
        reg(stream, REG_A6XX_SP_VS_CONFIG, spXsConfig(vs.k.numSamp, vs.k.numSamp, vs.k.numSsbos));
        reg(stream, REG_A6XX_HLSQ_VS_CNTL, hlsqVsCntl(vs.k.constlen));
        reg(stream, REG_A6XX_SP_HS_CONFIG, 0);
        reg(stream, REG_A6XX_HLSQ_HS_CNTL, 0);
        reg(stream, REG_A6XX_SP_DS_CONFIG, 0);
        reg(stream, REG_A6XX_HLSQ_DS_CNTL, 0);
        reg(stream, REG_A6XX_SP_GS_CONFIG, 0);
        reg(stream, REG_A6XX_HLSQ_GS_CNTL, 0);
        reg(stream, REG_A6XX_SP_FS_CONFIG, spXsConfig(fs.k.numSamp, fs.k.numSamp, fs.k.numSsbos));
        reg(stream, REG_A6XX_HLSQ_FS_CNTL, hlsqFsCntl(fs.k.constlen));
        reg(stream, REG_A6XX_SP_IBO_COUNT, ibos.count);
        if (ibos.count != 0) {
            uint32_t w[3] = {loadState6_0(0, ST6_SHADER, SS6_INDIRECT, SB6_IBO, ibos.count), CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t(table + kGfxIboAt)),
                             CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t((table + kGfxIboAt) >> 32))};
            stream.packet(CP_LOAD_STATE6, w, 3);
            reg64(stream, REG_A6XX_SP_IBO, table + kGfxIboAt);
        }
    }
    pm4::Stream groupProg[2], groupTex[2];
    auto progOut = [&](const Stage& s) -> pm4::Stream& { return o.drawStateGroups ? groupProg[s.kind == kStageVertex ? 0 : 1] : stream; };
    auto texOut = [&](bool vertex) -> pm4::Stream& { return o.drawStateGroups ? groupTex[vertex ? 0 : 1] : stream; };
    auto programOf = [&](const Stage& s, const Bindings& b, const PushedList& ranges, const UboDescriptors& ubos, uint64_t address,
                         uint32_t ctrlReg0, uint32_t regCtrl0, uint32_t regInstrlen, uint32_t regObjFirstExec, uint32_t regHwStackOffset) {
        reg(stream, regCtrl0, ctrlReg0);
        reg(stream, regInstrlen, s.k.instrlen);
        const PrivateMemory pm = s.k.pvtmemSize != 0 ? b.privateMemory : PrivateMemory{};
        regs(stream, regObjFirstExec,
             {0, uint32_t(address), uint32_t(address >> 32), A6XX_SP_CS_PVT_MEM_PARAM_MEMSIZEPERITEM(pm.perFiber), uint32_t(pm.address),
              uint32_t(pm.address >> 32), A6XX_SP_CS_PVT_MEM_SIZE_TOTALPVTMEMSIZE(pm.perSp) | (pm.perWave ? A6XX_SP_CS_PVT_MEM_SIZE_PERWAVEMEMLAYOUT : 0u)});
        reg(stream, regHwStackOffset, A6XX_SP_CS_PVT_MEM_HW_STACK_OFFSET_OFFSET(pm.perSp));
        if (o.programPreload || (o.stagePreload >> (s.kind == kStageVertex ? 0 : 1) & 1))
            loadIndirect(progOut(s), s, ST6_SHADER, 0, std::min(s.k.instrlen, deviceProfile().instrCacheSize), address);
        if (s.k.numImmediates != 0) {
            const uint32_t padded = (s.k.numImmediates + 3u) & ~3u;
            if (padded <= 256) {
                uint32_t imm[256];
                memcpy(imm, s.k.immediates, 4ull * s.k.numImmediates);
                for (uint32_t i = s.k.numImmediates; i < padded; i++) imm[i] = 0;
                loadDirect(stream, s, ST6_CONSTANTS, s.k.immediatesOffsetVec4, padded / 4, imm, padded);
            } else {
                std::vector<uint32_t> imm(s.k.immediates, s.k.immediates + s.k.numImmediates);
                imm.resize(padded, 0);
                loadDirect(stream, s, ST6_CONSTANTS, s.k.immediatesOffsetVec4, padded / 4, imm.data(), padded);
            }
        }
        for (uint32_t ri = 0; ri < ranges.count; ri++) {
            const PushedRange& r = ranges.items[ri];
            if (r.copy) {
                stream.memcpy(table + r.copyAt, r.from, r.units * 4);
                stream.packet(pm4::kWaitMemWrites, nullptr, 0);
                stream.waitForMe();
                loadIndirect(stream, s, ST6_CONSTANTS, r.offsetVec4, r.units, table + r.copyAt);
            } else if (!r.words.empty()) {
                loadDirect(stream, s, ST6_CONSTANTS, r.offsetVec4, r.units, r.words.data(), uint32_t(r.words.size()));
            } else {
                loadIndirect(stream, s, ST6_CONSTANTS, r.offsetVec4, r.units, r.from);
            }
        }
        if (ubos.count != 0) {
            loadDirect(stream, s, ST6_UBO, 0, ubos.count / 2, ubos.words, ubos.count);
        }
    };
    if (o.programVs) {
        programOf(vs, vsBindings, vsRanges, vsUbos, vsProgram, spVsCtrlReg0(uint32_t(vs.k.maxReg + 1), uint32_t(vs.k.maxHalfReg + 1), vs.k.branchstackHw, vs.k.mergedRegs, vs.k.earlyPreamble),
                  REG_A6XX_SP_VS_CTRL_REG0, REG_A6XX_SP_VS_INSTRLEN, REG_A6XX_SP_VS_OBJ_FIRST_EXEC_OFFSET, REG_A6XX_SP_VS_PVT_MEM_HW_STACK_OFFSET);
    }
    if (vs.k.driverParamsOffsetVec4 >= 0) {
        const uint32_t params[4] = {0, draw.indexBuffer != nullptr ? uint32_t(draw.baseVertex) : draw.vertexStart, draw.baseInstance, 0};
        loadDirect(stream, vs, ST6_CONSTANTS, uint32_t(vs.k.driverParamsOffsetVec4), 1, params, 4);
    }
    if (o.programFs) {
        programOf(fs, fsBindings, fsRanges, fsUbos, fsProgram,
                  spFsCtrlReg0(uint32_t(fs.k.maxReg + 1), uint32_t(fs.k.maxHalfReg + 1), fs.k.branchstackHw, fsThreads, fs.totalIn != 0, fs.needFullQuad != 0,
                               fs.needPixlod != 0, fs.k.earlyPreamble, fs.k.mergedRegs),
                  REG_A6XX_SP_FS_CTRL_REG0, REG_A6XX_SP_FS_INSTRLEN, REG_A6XX_SP_FS_OBJ_FIRST_EXEC_OFFSET, REG_A6XX_SP_FS_PVT_MEM_HW_STACK_OFFSET);
    }
    if (o.fsTextures) {
        if (fsTex.numTex != 0) {
            uint32_t w[3] = {loadState6_0(0, ST6_SHADER, SS6_INDIRECT, SB6_FS_TEX, fsTex.numSamp), CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t(table + kFsTexSampAt)),
                             CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t((table + kFsTexSampAt) >> 32))};
            texOut(false).packet(CP_LOAD_STATE6_FRAG, w, 3);
            reg64(stream, REG_A6XX_SP_FS_TEX_SAMP, table + kFsTexSampAt);
            uint32_t t[3] = {loadState6_0(0, ST6_CONSTANTS, SS6_INDIRECT, SB6_FS_TEX, fsTex.numTex), CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t(table + kFsTexConstAt)),
                             CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t((table + kFsTexConstAt) >> 32))};
            texOut(false).packet(CP_LOAD_STATE6_FRAG, t, 3);
            reg64(stream, REG_A6XX_SP_FS_TEX_CONST, table + kFsTexConstAt);
        }
        reg(stream, REG_A6XX_SP_FS_TEX_COUNT, fsTex.numTex);
    }
    if (o.vsTextures) {
        if (vsTex.numTex != 0) {
            uint32_t w[3] = {loadState6_0(0, ST6_SHADER, SS6_INDIRECT, SB6_VS_TEX, vsTex.numSamp), CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t(table + kVsTexSampAt)),
                             CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t((table + kVsTexSampAt) >> 32))};
            texOut(true).packet(CP_LOAD_STATE6_GEOM, w, 3);
            reg64(stream, REG_A6XX_SP_VS_TEX_SAMP, table + kVsTexSampAt);
            uint32_t t[3] = {loadState6_0(0, ST6_CONSTANTS, SS6_INDIRECT, SB6_VS_TEX, vsTex.numTex), CP_LOAD_STATE6_1_EXT_SRC_ADDR(uint32_t(table + kVsTexConstAt)),
                             CP_LOAD_STATE6_2_EXT_SRC_ADDR_HI(uint32_t((table + kVsTexConstAt) >> 32))};
            texOut(true).packet(CP_LOAD_STATE6_GEOM, t, 3);
            reg64(stream, REG_A6XX_SP_VS_TEX_CONST, table + kVsTexConstAt);
        }
        reg(stream, REG_A6XX_SP_VS_TEX_COUNT, vsTex.numTex);
    }
    if (o.vfd) {
        reg(stream, REG_A6XX_PC_MULTIVIEW_CNTL, 0);
        reg(stream, REG_A6XX_VFD_MULTIVIEW_CNTL, 0);
        regs(stream, REG_A6XX_VFD_CONTROL_0,
             {A6XX_VFD_CONTROL_0_FETCH_CNT(fetch.count) | A6XX_VFD_CONTROL_0_DECODE_CNT(fetch.count),
              vfdControl1(vs.vertexIdRegid, vs.instanceIdRegid, kRegidNone, kRegidNone), vfdControl2None(), vfdControl3None(), vfdControl4None(),
              vfdControl5None(), 0});
        if (fetch.count != 0) {
            uint32_t dec[2 * kMaxVertexAttributes], dst[kMaxVertexAttributes];
            for (uint32_t loc = 0; loc < fetch.count; loc++) {
                dec[2 * loc] = fetch.decode[loc];
                dec[2 * loc + 1] = fetch.stepRate[loc];
                dst[loc] = fetch.dest[loc];
            }
            stream.registers(REG_A6XX_VFD_DECODE_INSTR, dec, 2 * fetch.count);
            stream.registers(REG_A6XX_VFD_DEST_CNTL_INSTR, dst, fetch.count);
            for (uint32_t bi = 0; bi < kMaxVertexBuffers; bi++) {
                if (!fetch.used[bi]) continue;
                regs(stream, regVfdFetchBase(bi), {uint32_t(fetch.base[bi]), uint32_t(fetch.base[bi] >> 32), fetch.size[bi], fetch.stride[bi]});
            }
        }
        regs(stream, REG_A6XX_VFD_INDEX_OFFSET, {draw.indexBuffer != nullptr ? uint32_t(draw.baseVertex) : draw.vertexStart, draw.baseInstance});
        reg(stream, REG_A6XX_PC_RESTART_INDEX, draw.indexBuffer != nullptr && draw.indexType == 0 ? 0xffffu : 0xffffffffu);
    }
    if (o.vpc) {
        for (uint32_t i = 0; i < (link.cnt + 1) / 2; i++) {
            const Linkage::Var& a = link.var[2 * i];
            const bool hasB = 2 * i + 1 < link.cnt;
            const Linkage::Var& b = link.var[hasB ? 2 * i + 1 : 2 * i];
            reg(stream, regSpVsOutReg(i), spVsOutReg(a.regid, a.compmask, hasB ? b.regid : 0u, hasB ? b.compmask : 0u));
        }
        for (uint32_t i = 0; i < (link.cnt + 3) / 4; i++) {
            uint32_t loc[4] = {0, 0, 0, 0};
            for (uint32_t j = 0; j < 4 && 4 * i + j < link.cnt; j++) loc[j] = link.var[4 * i + j].loc;
            reg(stream, regSpVsVpcDstReg(i), spVsVpcDstReg(loc[0], loc[1], loc[2], loc[3]));
        }
        reg(stream, REG_A6XX_VPC_VS_PACK, vpcVsPack(link.maxLoc, link.positionLoc, link.psizeLoc));
        reg(stream, REG_A6XX_VPC_VS_CLIP_CNTL, vpcVsClipCntl(0));
        reg(stream, REG_A6XX_VPC_VS_CLIP_CNTL_V2, vpcVsClipCntl(0));
        reg(stream, REG_A6XX_GRAS_VS_CL_CNTL, grasVsClCntl(0, 0));
        reg(stream, REG_A6XX_PC_VS_OUT_CNTL, pcVsOutCntl(link.maxLoc, link.psizeLoc != kLocNone));
        reg(stream, REG_A6XX_SP_VS_PRIMITIVE_CNTL, spVsPrimitiveCntl(link.cnt));
        reg(stream, REG_A6XX_VPC_VS_LAYER_CNTL, vpcVsLayerCntl());
        reg(stream, REG_A6XX_VPC_VS_LAYER_CNTL_V2, vpcVsLayerCntl());
        reg(stream, REG_A6XX_GRAS_VS_LAYER_CNTL, 0);
        stream.registers(regVpcVaryingInterpMode(0), link.interpMode, kVpcVaryingRegs);
        stream.registers(regVpcVaryingPsReplMode(0), link.psReplMode, kVpcVaryingRegs);
        reg(stream, REG_A6XX_PC_PS_CNTL, 0);
        reg(stream, REG_A6XX_VPC_SO_CNTL, 0);
        reg(stream, REG_A6XX_VPC_SO_STREAM_CNTL, 0);
        reg(stream, REG_A6XX_PC_SO_STREAM_CNTL, 0);
    }
    const bool needSize = validReg(fs.faceRegid) || fs.fragcoordCompmask != 0;
    const uint32_t ijbits = ijBits(ij, needSize, false);
    if (o.fsInputs) {
        {
            uint32_t w[1 + kMaxSamplerPrefetch];
            w[0] = spFsPrefetchCntl(fs.numSamplerPrefetch, !validReg(ij[IJ_PERSP_PIXEL]), fs.prefetchEndOfQuad != 0);
            for (uint32_t i = 0; i < fs.numSamplerPrefetch; i++) {
                const SamplerPrefetch& pf = fs.prefetch[i];
                w[1 + i] = spFsPrefetchCmd(pf.src, pf.sampId, pf.texId, pf.dst, pf.wrmask, pf.half != 0, pf.cmd);
            }
            stream.registers(REG_A6XX_SP_FS_PREFETCH_CNTL, w, 1 + fs.numSamplerPrefetch);
        }
        regs(stream, REG_A6XX_HLSQ_CONTROL_1_REG,
             {hlsqControl1Reg(), hlsqControl2Reg(fs.faceRegid, fs.sampleIdRegid, fs.sampleMaskInRegid, ij[IJ_PERSP_CENTER_RHW]),
              hlsqControl3Reg(ij[IJ_PERSP_PIXEL], ij[IJ_LINEAR_PIXEL], ij[IJ_PERSP_CENTROID], ij[IJ_LINEAR_CENTROID]),
              hlsqControl4Reg(ij[IJ_PERSP_SAMPLE], ij[IJ_LINEAR_SAMPLE], fs.fragCoordRegid, validReg(fs.fragCoordRegid) ? fs.fragCoordRegid + 2 : kRegidNone),
              hlsqControl5Reg()});
        reg(stream, REG_A6XX_HLSQ_FS_CNTL_0, hlsqFsCntl0(fsThreads, fs.totalIn != 0));
        reg(stream, REG_A6XX_GRAS_CNTL, grasCntl(ijbits, fs.fragcoordCompmask));
        regs(stream, REG_A6XX_RB_RENDER_CONTROL0,
             {rbRenderControl0(ijbits, fs.fragcoordCompmask, fs.totalIn != 0),
              rbRenderControl1(validReg(fs.faceRegid), validReg(fs.sampleIdRegid), validReg(fs.sampleMaskInRegid), validReg(ij[IJ_PERSP_CENTER_RHW]))});
        reg(stream, REG_A6XX_RB_SAMPLE_CNTL, 0);
        reg(stream, REG_A6XX_GRAS_LRZ_PS_INPUT_CNTL, 0);
        reg(stream, REG_A6XX_GRAS_SAMPLE_CNTL, 0);
        uint32_t disable[kVpcVarDisableRegs];
        for (uint32_t i = 0; i < kVpcVarDisableRegs; i++) disable[i] = vpcVarDisable(link.varmask[i]);
        stream.registers(regVpcVarDisable(0), disable, kVpcVarDisableRegs);
        reg(stream, REG_A6XX_VPC_CNTL_0, vpcCntl0(fs.totalIn, kLocNone, fs.totalIn != 0, kLocNone));
    }
    if (o.fsOutputs) {
        uint32_t components = link.mrtComponents;
        for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
            if (fs.colorRegid[i] == kRegidNone) components &= ~(0xfu << (4 * i));
        }
        const bool fragDepth = fs.depthRegid != kRegidNone && pass.depth != nullptr;
        uint32_t out[3 + kMaxColorOutputs];
        out[0] = components;
        out[1] = spFsOutputCntl0(fragDepth ? fs.depthRegid : kRegidNone, kRegidNone, kRegidNone, dual);
        out[2] = A6XX_SP_FS_OUTPUT_CNTL1_MRT(numRt);
        for (uint32_t i = 0; i < numOut; i++) out[3 + i] = spFsOutputReg(fs.colorRegid[i], fs.colorHalf[i] != 0);
        stream.registers(REG_A6XX_SP_FS_RENDER_COMPONENTS, out, 3 + numOut);
        regs(stream, REG_A6XX_RB_FS_OUTPUT_CNTL0, {(fragDepth ? A6XX_RB_FS_OUTPUT_CNTL0_FRAG_WRITES_Z : 0u) | (dual ? A6XX_RB_FS_OUTPUT_CNTL0_DUAL_COLOR_IN_ENABLE : 0u),
                                                   A6XX_RB_FS_OUTPUT_CNTL1_MRT(numRt), components});
    }
    if (o.rast) {
        reg(stream, REG_A6XX_GRAS_CL_CNTL, grasClCntl());
        reg(stream, REG_A6XX_GRAS_SU_CNTL, grasSuCntl(draw.cullMode == 1, draw.cullMode == 2, draw.winding == 0));
        reg(stream, REG_A6XX_VPC_POLYGON_MODE, A6XX_VPC_POLYGON_MODE_MODE(POLYMODE6_TRIANGLES));
        reg(stream, REG_A6XX_PC_POLYGON_MODE, A6XX_PC_POLYGON_MODE_MODE(POLYMODE6_TRIANGLES));
        reg(stream, REG_A6XX_PC_RASTER_CNTL, 0);
        reg(stream, REG_A6XX_VPC_UNKNOWN_9107, 0);
        regs(stream, REG_A6XX_GRAS_SU_POINT_MINMAX, {grasSuPointMinmax(1, 0xffc0), grasSuPointSize(16)});
        regs(stream, REG_A6XX_GRAS_SU_POLY_OFFSET_SCALE, {0, 0, 0});
        reg(stream, REG_A6XX_RB_UNKNOWN_8A00, 0);
        reg(stream, REG_A6XX_RB_UNKNOWN_8A10, 0);
        reg(stream, REG_A6XX_RB_UNKNOWN_8A20, 0);
        reg(stream, REG_A6XX_RB_UNKNOWN_8A30, 0);
        reg(stream, REG_A6XX_GRAS_SC_CNTL,
            ordered         ? A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE(2) | A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE(FLUSH_PER_OVERLAP)
            : orderedSysmem ? A6XX_GRAS_SC_CNTL_CCUSINGLECACHELINESIZE(2) | A6XX_GRAS_SC_CNTL_SINGLE_PRIM_MODE(FLUSH_PER_OVERLAP_AND_OVERWRITE)
                            : grasScCntlSysmem());
        reg(stream, REG_A6XX_PC_PRIMITIVE_CNTL_0, draw.indexBuffer != nullptr ? A6XX_PC_PRIMITIVE_CNTL_0_PRIMITIVE_RESTART : 0u);
    }
    if (o.viewportScissor) {
        const ViewportWords v = viewportWords(vp.x, vp.y, vp.width, vp.height, vp.znear, vp.zfar);
        regs(stream, regGrasClVport(REG_A6XX_GRAS_CL_VPORT_XOFFSET, 0), {v.xoffset, v.xscale, v.yoffset, v.yscale, v.zoffset, v.zscale});
        const uint32_t vx0 = uint32_t(std::max(0.0, std::floor(vp.x))), vy0 = uint32_t(std::max(0.0, std::floor(vp.y)));
        const uint32_t vx1 = std::min(W, uint32_t(std::ceil(vp.x + vp.width))) - 1, vy1 = std::min(H, uint32_t(std::ceil(vp.y + vp.height))) - 1;
        regs(stream, regGrasScViewportScissor(REG_A6XX_GRAS_SC_VIEWPORT_SCISSOR_TL, 0), {scissorXY(vx0, vy0), scissorXY(vx1, vy1)});
        const float zmin = float(std::min(vp.znear, vp.zfar)), zmax = float(std::max(vp.znear, vp.zfar));
        regs(stream, regGrasClZClamp(REG_A6XX_GRAS_CL_Z_CLAMP_MIN, 0), {fui(zmin), fui(zmax)});
        reg(stream, REG_A6XX_GRAS_CL_GUARDBAND_CLIP_ADJ, guardbandClipAdj(vp.x + vp.width / 2, vp.width / 2, vp.y + vp.height / 2, -vp.height / 2));
        regs(stream, REG_A6XX_RB_Z_CLAMP_MIN, {fui(zmin), fui(zmax)});
        regs(stream, regGrasScScreenScissor(REG_A6XX_GRAS_SC_SCREEN_SCISSOR_TL, 0), {scissorXY(sc.x, sc.y), scissorXY(sc.x + sc.width - 1, sc.y + sc.height - 1)});
    }
    if (o.blendZsa) {
        reg(stream, REG_A6XX_SP_BLEND_CNTL,
            A6XX_SP_BLEND_CNTL_ENABLE_BLEND(blendMask) | A6XX_SP_BLEND_CNTL_UNK8 | (dual ? A6XX_SP_BLEND_CNTL_DUAL_COLOR_IN_ENABLE : 0u));
        reg(stream, REG_A6XX_RB_BLEND_CNTL,
            rbBlendCntl(true) | A6XX_RB_BLEND_CNTL_ENABLE_BLEND(blendMask) | (dual ? A6XX_RB_BLEND_CNTL_DUAL_COLOR_IN_ENABLE : 0u));
        for (uint32_t i = 0; i < numRt; i++) {
            regs(stream, regRbMrt(REG_A6XX_RB_MRT_CONTROL, i), {blends[i].mrtControl, blends[i].mrtBlendControl});
        }
        regs(stream, REG_A6XX_RB_BLEND_RED_F32, {fui(draw.blendColor[0]), fui(draw.blendColor[1]), fui(draw.blendColor[2]), fui(draw.blendColor[3]), 0});
        const bool stencilWrites = st.enabled && (st.front.writeMask != 0 || st.back.writeMask != 0);
        const a6xx_ztest_mode zmode = pass.depth == nullptr ? A6XX_EARLY_Z
                                      : (!depthTest && !st.enabled) || (fs.hasKill && (draw.depth.write || stencilWrites)) || fs.depthRegid != kRegidNone
                                          ? A6XX_LATE_Z
                                          : A6XX_EARLY_Z;
        const uint32_t depthCntl = pass.depth == nullptr ? 0u
                                   : (depthTest ? A6XX_RB_DEPTH_CNTL_Z_TEST_ENABLE | A6XX_RB_DEPTH_CNTL_Z_READ_ENABLE : 0u) |
                                         (depthTest && draw.depth.write ? A6XX_RB_DEPTH_CNTL_Z_WRITE_ENABLE : 0u) |
                                         A6XX_RB_DEPTH_CNTL_ZFUNC(adreno_compare_func(draw.depth.compare));
        regs(stream, REG_A6XX_RB_DEPTH_PLANE_CNTL, {A6XX_RB_DEPTH_PLANE_CNTL_Z_MODE(zmode), depthCntl});
        regs(stream, REG_A6XX_GRAS_SU_DEPTH_CNTL, {depthTest && pass.depth != nullptr ? A6XX_GRAS_SU_DEPTH_CNTL_Z_TEST_ENABLE : 0u,
                                                  st.enabled ? A6XX_GRAS_SU_STENCIL_CNTL_STENCIL_ENABLE : 0u});
        reg(stream, REG_A6XX_GRAS_SU_DEPTH_PLANE_CNTL, A6XX_GRAS_SU_DEPTH_PLANE_CNTL_Z_MODE(zmode));
        if (st.enabled) {
            const StencilFace &f = st.front, &bk = st.back;
            reg(stream, REG_A6XX_RB_STENCIL_CONTROL,
                A6XX_RB_STENCIL_CONTROL_STENCIL_ENABLE | A6XX_RB_STENCIL_CONTROL_STENCIL_ENABLE_BF | A6XX_RB_STENCIL_CONTROL_STENCIL_READ |
                    A6XX_RB_STENCIL_CONTROL_FUNC(adreno_compare_func(f.compare)) | A6XX_RB_STENCIL_CONTROL_FAIL(adreno_stencil_op(f.stencilFail)) |
                    A6XX_RB_STENCIL_CONTROL_ZPASS(adreno_stencil_op(f.pass)) | A6XX_RB_STENCIL_CONTROL_ZFAIL(adreno_stencil_op(f.depthFail)) |
                    A6XX_RB_STENCIL_CONTROL_FUNC_BF(adreno_compare_func(bk.compare)) | A6XX_RB_STENCIL_CONTROL_FAIL_BF(adreno_stencil_op(bk.stencilFail)) |
                    A6XX_RB_STENCIL_CONTROL_ZPASS_BF(adreno_stencil_op(bk.pass)) | A6XX_RB_STENCIL_CONTROL_ZFAIL_BF(adreno_stencil_op(bk.depthFail)));
            regs(stream, REG_A6XX_RB_STENCILREF, {(st.frontReference & 0xffu) | (st.backReference & 0xffu) << 8, (f.readMask & 0xffu) | (bk.readMask & 0xffu) << 8,
                                                  (f.writeMask & 0xffu) | (bk.writeMask & 0xffu) << 8});
        } else {
            reg(stream, REG_A6XX_RB_STENCIL_CONTROL, 0);
            regs(stream, REG_A6XX_RB_STENCILREF, {0, 0, 0});
        }
        regs(stream, REG_A6XX_RB_Z_BOUNDS_MIN, {fui(0.0f), fui(1.0f)});
    }
    if (o.drawStateGroups) {
        const uint32_t vertexModes = CP_SET_DRAW_STATE__0_DIRTY | CP_SET_DRAW_STATE__0_BINNING | CP_SET_DRAW_STATE__0_GMEM | CP_SET_DRAW_STATE__0_SYSMEM;
        const uint32_t fragmentModes = CP_SET_DRAW_STATE__0_DIRTY | CP_SET_DRAW_STATE__0_GMEM | CP_SET_DRAW_STATE__0_SYSMEM;
        const struct {
            const pm4::Stream& words;
            uint32_t at, room, id, modes;
            bool always;
        } groups[4] = {{groupProg[0], kGroupVsProgAt, 16, kGroupVsProg, vertexModes, false},
                       {groupProg[1], kGroupFsProgAt, 16, kGroupFsProg, fragmentModes, false},
                       {groupTex[0], kGroupVsTexAt, 32, kGroupVsTex, vertexModes, o.vsTextures},
                       {groupTex[1], kGroupFsTexAt, 32, kGroupFsTex, fragmentModes, o.fsTextures}};
        uint32_t entries[12];
        uint32_t count = 0;
        for (const auto& g : groups) {
            const uint32_t words = uint32_t(g.words.size());
            if (words == 0) {
                if (g.always) {
                    entries[count++] = setDrawState0(0, CP_SET_DRAW_STATE__0_DISABLE, g.id);
                    entries[count++] = 0;
                    entries[count++] = 0;
                }
                continue;
            }
            if (4 * words > g.room) return refuse(why, "a draw-state group of " + n(words) + " words: its room in the table holds " + n(g.room / 4));
            memcpy(tableCpu + g.at, g.words.words().data(), 4ull * words);
            entries[count++] = setDrawState0(words, g.modes, g.id);
            entries[count++] = uint32_t(table + g.at);
            entries[count++] = uint32_t((table + g.at) >> 32);
        }
        if (count != 0) stream.packet(CP_SET_DRAW_STATE, entries, count);
    }
    const bool counting = draw.visibilityMode != 0;
    const uint64_t snapshots = table + kTableVisibilityAt;
    uint64_t result = 0;
    if (counting) {
        result = draw.visibility->gpuAddress() + draw.visibilityOffset;
        if (draw.visibilityReset) {
            uint32_t w[4] = {uint32_t(result), uint32_t(result >> 32), 0, 0};
            stream.packet(pm4::kMemWrite, w, 4);
        }
        reg(stream, REG_A6XX_RB_SAMPLE_COUNT_CONTROL, A6XX_RB_SAMPLE_COUNT_CONTROL_COPY);
        reg64(stream, REG_A6XX_RB_SAMPLE_COUNT_ADDR, snapshots);
        event(stream, ZPASS_DONE);
    }
    if (indirect) {
        const uint64_t args = draw.indirect->gpuAddress() + draw.indirectOffset;
        const uint32_t dstOff = vs.k.driverParamsOffsetVec4 > 0 ? uint32_t(vs.k.driverParamsOffsetVec4) : 0;
        if (draw.indexBuffer != nullptr) {
            const uint64_t base = draw.indexBuffer->gpuAddress() + draw.indexOffset;
            uint32_t w[9] = {drawIndxOffset0(prim, DI_SRC_SEL_DMA, o.visCullUse ? USE_VISIBILITY : IGNORE_VISIBILITY) |
                                 CP_DRAW_INDX_OFFSET_0_INDEX_SIZE(draw.indexType == 0 ? INDEX4_SIZE_16_BIT : INDEX4_SIZE_32_BIT),
                             drawIndirectMulti1(INDIRECT_OP_INDEXED, dstOff), 1, uint32_t(base), uint32_t(base >> 32), uint32_t(maxIndices),
                             uint32_t(args), uint32_t(args >> 32), 20};
            stream.packet(CP_DRAW_INDIRECT_MULTI, w, 9);
        } else {
            uint32_t w[6] = {drawIndxOffset0(prim, DI_SRC_SEL_AUTO_INDEX, o.visCullUse ? USE_VISIBILITY : IGNORE_VISIBILITY),
                             drawIndirectMulti1(INDIRECT_OP_NORMAL, dstOff), 1, uint32_t(args), uint32_t(args >> 32), 16};
            stream.packet(CP_DRAW_INDIRECT_MULTI, w, 6);
        }
    } else if (draw.indexBuffer != nullptr) {
        const uint64_t base = draw.indexBuffer->gpuAddress() + draw.indexOffset;
        uint32_t w[7] = {drawIndxOffset0(prim, DI_SRC_SEL_DMA, o.visCullUse ? USE_VISIBILITY : IGNORE_VISIBILITY) |
                             CP_DRAW_INDX_OFFSET_0_INDEX_SIZE(draw.indexType == 0 ? INDEX4_SIZE_16_BIT : INDEX4_SIZE_32_BIT),
                         draw.instanceCount, draw.vertexCount, 0, uint32_t(base), uint32_t(base >> 32), uint32_t(maxIndices)};
        stream.packet(CP_DRAW_INDX_OFFSET, w, 7);
    } else {
        uint32_t w[3] = {drawIndxOffset0(prim, DI_SRC_SEL_AUTO_INDEX, o.visCullUse ? USE_VISIBILITY : IGNORE_VISIBILITY), draw.instanceCount, draw.vertexCount};
        stream.packet(CP_DRAW_INDX_OFFSET, w, 3);
    }
    if (counting) {
        const uint64_t end = snapshots + kVisibilityEndAt;
        uint32_t ones[4] = {uint32_t(end), uint32_t(end >> 32), ~0u, ~0u};
        stream.packet(pm4::kMemWrite, ones, 4);
        stream.packet(pm4::kWaitMemWrites, nullptr, 0);
        reg(stream, REG_A6XX_RB_SAMPLE_COUNT_CONTROL, A6XX_RB_SAMPLE_COUNT_CONTROL_COPY);
        reg64(stream, REG_A6XX_RB_SAMPLE_COUNT_ADDR, end);
        event(stream, ZPASS_DONE);
        waitForWordNot(stream, end, ~0u);
        uint32_t w[9] = {CP_MEM_TO_MEM_0_DOUBLE | CP_MEM_TO_MEM_0_NEG_C, uint32_t(result), uint32_t(result >> 32), uint32_t(result), uint32_t(result >> 32),
                         uint32_t(end), uint32_t(end >> 32), uint32_t(snapshots), uint32_t(snapshots >> 32)};
        stream.packet(CP_MEM_TO_MEM, w, 9);
        stream.packet(pm4::kWaitMemWrites, nullptr, 0);
    }
    if (whole) {
        passTail(stream, table, o, pass.depth != nullptr);
    }
    return true;
}
}

bool encode(pm4::Stream& stream, const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings,
            const Bindings& fsBindings, uint64_t vsProgram, uint64_t fsProgram, uint64_t table, uint8_t* tableCpu, std::string* why,
            const Options& o) {
    return encodeDraw(stream, program, pass, draw, vsBindings, fsBindings, vsProgram, fsProgram, table, tableCpu, why, o, true);
}

bool encodeInPass(pm4::Stream& stream, const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings,
                  const Bindings& fsBindings, uint64_t vsProgram, uint64_t fsProgram, uint64_t table, uint8_t* tableCpu, std::string* why,
                  const Options& o, const GmemPlan* gmem, bool afterFetch) {
    return encodeDraw(stream, program, pass, draw, vsBindings, fsBindings, vsProgram, fsProgram, table, tableCpu, why, o, false, gmem, afterFetch);
}

bool encodeBegin(pm4::Stream& stream, const RenderPass& pass, uint64_t table, uint8_t* tableCpu, std::string* why, const Options& o, uint32_t skipClears) {
    if (!checkTarget(pass, why)) {
        return false;
    }
    ClearWords clears[kMaxColorOutputs];
    if (!clearsOf(pass, clears, why)) {
        return false;
    }
    tableStart(tableCpu);
    passStart(stream, windowOf(pass).first, windowOf(pass).second, table, o);
    clearAll(stream, pass, clears, table, skipClears);
    zsClears(stream, pass, table);
    return true;
}

void encodeEnd(pm4::Stream& stream, const RenderPass& pass, uint64_t table, const Options& o) { passTail(stream, table, o, pass.depth != nullptr); }

namespace {
uint32_t alignUp(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }
uint32_t divUp(uint32_t v, uint32_t d) { return (v + d - 1) / d; }
}

bool gmemPlan(const RenderPass& pass, GmemPlan* plan, std::string* why, uint32_t likely) {
    if (!tiledRenderingEnabled()) return refuse(why, "A640 escape: sysmem only; GMEM/binning disabled");
    likely |= 1u;
    if (pass.color0 == nullptr || pass.depth != nullptr || pass.stencil != nullptr) {
        return refuse(why, "a pass without colour attachment 0, or with depth or stencil: sysmem");
    }
    const auto [W, H] = windowOf(pass);
    if (W == 0 || H == 0 || W > 0x3fff || H > 0x3fff) return refuse(why, "an empty or oversized window");
    uint32_t bytes = 0;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture == nullptr) continue;
        const Texture& t = *a.texture;
        const FormatInfo& f = t.info();
        const auto which = [&] { return "colour attachment " + n(i) + " (" + f.name + " " + n(t.width()) + "x" + n(t.height()) + ")"; };
        if (t.samples() != 1 || f.depth || f.twoPlane || f.blockW != 1 || f.blockH != 1 || f.pvrtcBpp != 0 ||
            (f.bytesPerPixel != 4 && f.bytesPerPixel != 8) || f.element != kElemFloat) {
            return refuse(why, which() + ": GMEM takes single-sampled 4- and 8-byte float formats");
        }
        if (a.level >= t.levels()) return refuse(why, which() + ": no such level");
        const TextureLevel L = t.level(a.level);
        if ((L.width != W || L.height != H) &&
            (deviceProfile().chipId != kA640Profile.chipId || t.compressed()))
            return refuse(why, which() + ": not the window's size, " + n(W) + "x" + n(H));
        if (deviceProfile().chipId == kA640Profile.chipId &&
            ((L.width > W && alignUp(W, deviceProfile().gmemAlignW) != W) ||
             (L.height > H && alignUp(H, deviceProfile().gmemAlignH) != H)))
            return refuse(why, which() + ": mixed-size window cuts an event-blit granule");
        const uint64_t base = t.levelAddress(a.level) + (a.slice != 0 ? uint64_t(a.slice) * t.sliceBytes() : 0);
        const uint64_t start = base - t.buffer()->gpuAddress();
        if (L.pitch < uint64_t(alignUp(W, deviceProfile().gmemAlignW)) * f.bytesPerPixel || L.pitch % 64 != 0 ||
            start + uint64_t(alignUp(H, deviceProfile().gmemAlignH)) * L.pitch > t.buffer()->length()) {
            return refuse(why, which() + ": rows without room for the event blit's granules past the edge");
        }
        if ((likely >> i) & 1) bytes += f.bytesPerPixel;
    }
    GmemPlan p;
    uint32_t before = 0;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture == nullptr) continue;
        p.bpp[i] = a.texture->info().bytesPerPixel;
        if (((likely >> i) & 1) == 0) {
            p.unplanned |= 1u << i;
            continue;
        }
        p.base[i] = uint32_t(uint64_t(deviceProfile().ccuColorOffsetGmem) * before / bytes) & ~0x3fffu;
        before += p.bpp[i];
        p.room[i] = (uint32_t(uint64_t(deviceProfile().ccuColorOffsetGmem) * before / bytes) & ~0x3fffu) - p.base[i];
    }
    const uint32_t whole[4] = {0, 0, W - 1, H - 1};
    struct Searched {
        uint32_t chip = 0, w = 0, h = 0, likely = 0, unplanned = 0, bpp[kMaxColorOutputs] = {};
        bool found = false;
        GmemPlan plan;
        bool same(const Searched& o) const {
            return chip == o.chip && w == o.w && h == o.h && likely == o.likely && unplanned == o.unplanned &&
                   std::equal(std::begin(bpp), std::end(bpp), std::begin(o.bpp));
        }
    };
    thread_local Searched searched[8];
    thread_local uint32_t searchedNext = 0;
    Searched asked;
    asked.chip = deviceProfile().chipId, asked.w = W, asked.h = H, asked.likely = likely, asked.unplanned = p.unplanned;
    std::copy(std::begin(p.bpp), std::end(p.bpp), std::begin(asked.bpp));
    const Searched* hit = nullptr;
    for (const Searched& c : searched)
        if (c.chip != 0 && c.same(asked)) hit = &c;
    if (hit != nullptr && deviceProfile().chipId == kA640Profile.chipId) {
        if (!hit->found) return refuse(why, "a bin too wide for GMEM");
        p = hit->plan;
    } else if (deviceProfile().chipId == kA640Profile.chipId) {
        GmemPlan best;
        uint32_t bestTiles = ~0u;
        for (uint32_t bw = deviceProfile().tileAlignW; bw <= deviceProfile().tileMaxW; bw += deviceProfile().tileAlignW) {
            if (bw > alignUp(W, deviceProfile().tileAlignW)) break;
            GmemPlan candidate = p;
            candidate.binW = bw;
            uint32_t bh = deviceProfile().tileMaxH;
            for (; bh >= deviceProfile().tileAlignH; bh -= deviceProfile().tileAlignH) {
                uint32_t end = 0;
                for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                    if (candidate.bpp[i] == 0 || ((candidate.unplanned >> i) & 1)) continue;
                    candidate.base[i] = alignUp(end, 0x4000);
                    candidate.room[i] = bw * bh * candidate.bpp[i];
                    end = candidate.base[i] + candidate.room[i];
                }
                if (end <= deviceProfile().ccuColorOffsetGmem) break;
            }
            if (bh < deviceProfile().tileAlignH) continue;
            gmemShare(&candidate, likely);
            if (!gmemTiles(&candidate, whole)) continue;
            if (candidate.tiles() < bestTiles || (candidate.tiles() == bestTiles && candidate.binW > best.binW)) {
                best = candidate;
                bestTiles = candidate.tiles();
            }
        }
        asked.found = bestTiles != ~0u;
        asked.plan = best;
        searched[searchedNext++ % 8] = asked;
        if (bestTiles == ~0u) return refuse(why, "a bin too wide for GMEM");
        p = best;
    }
    if (!gmemTiles(&p, whole)) return refuse(why, "a bin too wide for GMEM");
    *plan = p;
    return true;
}

bool gmemTiles(GmemPlan* plan, const uint32_t area[4]) {
    GmemPlan p = *plan;
    p.x0 = area[0] & ~(deviceProfile().tileAlignW - 1);
    p.y0 = area[1] & ~(deviceProfile().tileAlignH - 1);
    const uint32_t w = area[2] + 1 - p.x0, h = area[3] + 1 - p.y0;
    if (p.binW == 0) {
        p.cols = divUp(alignUp(w, deviceProfile().tileAlignW), deviceProfile().tileMaxW);
        p.binW = alignUp(divUp(w, p.cols), deviceProfile().tileAlignW);
    } else {
        p.cols = divUp(w, p.binW);
    }
    uint32_t fit = deviceProfile().tileMaxH;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        if (p.bpp[i] != 0 && ((p.unplanned >> i) & 1) == 0) fit = std::min(fit, p.room[i] / (p.binW * p.bpp[i]) / deviceProfile().tileAlignH * deviceProfile().tileAlignH);
    }
    if (fit < deviceProfile().tileAlignH) return false;
    p.rows = divUp(h, fit);
    p.binH = alignUp(divUp(h, p.rows), deviceProfile().tileAlignH);
    for (uint32_t k = 0; k < 4; k++) p.area[k] = area[k];
    *plan = p;
    return true;
}

static std::pair<uint32_t, uint32_t> gmemPipeTiles(const GmemPlan& plan) {
    uint32_t x = 1, y = 1;
    while (divUp(plan.rows, y) > deviceProfile().numVscPipes) y += 2;
    while (divUp(plan.rows, y) * divUp(plan.cols, x) > deviceProfile().numVscPipes) x++;
    return {x, y};
}

static bool gmemRetile(GmemPlan* plan) {
    if (plan->tiles() == 1) return false;
    const auto& profile = deviceProfile();
    GmemPlan best = *plan;
    const uint32_t width = plan->area[2] + 1 - plan->x0;
    for (uint32_t w = profile.tileAlignW; w <= std::min(alignUp(width, profile.tileAlignW), profile.tileMaxW); w += profile.tileAlignW) {
        if (divUp(width, w) > best.tiles()) continue;
        GmemPlan candidate = *plan;
        candidate.binW = w;
        if (!gmemTiles(&candidate, plan->area) || candidate.x0 + candidate.cols * w > 0x4000u ||
            candidate.y0 + candidate.rows * candidate.binH > 0x4000u) continue;
        const auto [pipeW, pipeH] = gmemPipeTiles(candidate);
        if (pipeW * pipeH > 32) continue;
        if (candidate.tiles() < best.tiles() ||
            (candidate.tiles() == best.tiles() && candidate.binW > best.binW)) best = candidate;
    }
    if (best.tiles() == plan->tiles()) return false;
    *plan = best;
    return true;
}

static bool gmemSplitAux(const GmemPlan& plan, const uint32_t aux[4], bool binned,
                         GmemPlan (&strips)[2], uint32_t* colorOnly) {
    const uint32_t align = deviceProfile().tileAlignH;
    if (plan.x0 || plan.y0 || plan.area[0] || plan.area[1] || aux[1] > aux[3]) return false;
    const uint32_t height = plan.area[3] + 1;
    uint32_t best = plan.tiles();
    for (uint32_t single = 0; single < 2; single++) {
        const uint32_t cut = single == 0 ? aux[1] & ~(align - 1) : alignUp(aux[3] + 1, align);
        if (cut == 0 || cut >= height) continue;
        uint32_t areas[2][4] = {{0, 0, plan.area[2], cut - 1}, {0, cut, plan.area[2], plan.area[3]}};
        GmemPlan candidate[2] = {plan, plan};
        gmemShare(&candidate[single], 1);
        if (!gmemTiles(&candidate[0], areas[0]) || !gmemTiles(&candidate[1], areas[1])) continue;
        const uint32_t tiles = candidate[0].tiles() + candidate[1].tiles();
        if ((binned && candidate[1].tiles() > plan.tiles() / 4) || tiles > plan.tiles() * 3 / 4 || tiles >= best)
            continue;
        best = tiles;
        strips[0] = candidate[0];
        strips[1] = candidate[1];
        *colorOnly = single;
    }
    return best < plan.tiles();
}

bool gmemShare(GmemPlan* plan, uint32_t touched) {
    const uint32_t top = deviceProfile().chipId == kA640Profile.chipId
                             ? deviceProfile().ccuColorOffsetGmem
                             : deviceProfile().ccuColorOffsetGmem & ~0x3fffu;
    bool changed = false;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        if (plan->bpp[i] == 0) continue;
        if (((touched >> i) & 1) == 0 || ((plan->unplanned >> i) & 1) != 0) {
            plan->bpp[i] = 0;
            plan->room[i] = 0;
            changed = true;
            continue;
        }
        uint32_t end = top;
        for (uint32_t j = i + 1; j < kMaxColorOutputs; j++) {
            if (plan->bpp[j] != 0 && ((touched >> j) & 1) != 0 && ((plan->unplanned >> j) & 1) == 0) {
                end = plan->base[j];
                break;
            }
        }
        if (end - plan->base[i] != plan->room[i]) changed = true;
        plan->room[i] = end - plan->base[i];
    }
    return changed;
}

uint64_t tuneKeyOf(const RenderPass& pass) {
    uint64_t k = 0xcbf29ce484222325ull;
    auto mix = [&](uint64_t v) {
        for (int i = 0; i < 8; i++) k = (k ^ ((v >> (8 * i)) & 0xff)) * 0x100000001b3ull;
    };
    const auto [W, H] = windowOf(pass);
    mix(uint64_t(W) << 32 | H);
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        mix(a.texture != nullptr ? uint64_t(a.texture->format()) + 1 : 0);
    }
    return k | 1;
}

bool gmemClearWords(const FormatInfo& f, const double rgba[4], uint32_t out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    for (int c = 0; c < 4; c++) {
        if (!finite(rgba[c])) return false;
    }
    if (f.fmt6 == FMT6_8_8_8_8_UNORM && f.bytesPerPixel == 4 && f.element == kElemFloat) {
        for (int c = 0; c < 4; c++) {
            const double v = f.srgb && c < 3 ? linearToSrgb(float(rgba[c])) : rgba[c];
            out[0] |= unorm8Of(float(v)) << (8 * c);
        }
        return true;
    }
    if (f.fmt6 == FMT6_16_16_16_16_FLOAT && f.bytesPerPixel == 8) {
        out[0] = halfOf(float(rgba[0])) | halfOf(float(rgba[1])) << 16;
        out[1] = halfOf(float(rgba[2])) | halfOf(float(rgba[3])) << 16;
        return true;
    }
    if (deviceProfile().chipId == kA640Profile.chipId && f.fmt6 == FMT6_32_FLOAT) {
        const float value = float(rgba[0]);
        memcpy(&out[0], &value, sizeof value);
        return true;
    }
    return false;
}

bool drawArea(const RenderPass& pass, const Draw& draw, uint32_t area[4]) {
    const auto [W, H] = windowOf(pass);
    const Viewport& vp = draw.viewport;
    if (!finite(vp.x) || !finite(vp.y) || !finite(vp.width) || !finite(vp.height) || !(vp.width > 0.0) || !(vp.height > 0.0) || vp.x >= double(W) ||
        vp.y >= double(H) || vp.x + vp.width <= 0.0 || vp.y + vp.height <= 0.0) {
        return false;
    }
    uint32_t x0 = uint32_t(std::max(0.0, std::floor(vp.x))), y0 = uint32_t(std::max(0.0, std::floor(vp.y)));
    uint32_t x1 = std::min(W, uint32_t(std::ceil(vp.x + vp.width))) - 1, y1 = std::min(H, uint32_t(std::ceil(vp.y + vp.height))) - 1;
    const Scissor& sc = draw.scissor;
    if (sc.width != 0) {
        if (sc.height == 0 || uint64_t(sc.x) + sc.width > W || uint64_t(sc.y) + sc.height > H) return false;
        x0 = std::max(x0, sc.x);
        y0 = std::max(y0, sc.y);
        x1 = std::min(x1, sc.x + sc.width - 1);
        y1 = std::min(y1, sc.y + sc.height - 1);
    }
    if (x0 > x1 || y0 > y1) return false;
    area[0] = x0, area[1] = y0, area[2] = x1, area[3] = y1;
    return true;
}

static bool quadCorners(const Quad& quad, double x[6], double y[6]) {
    float m[16];
    std::memcpy(m, quad.matrix, sizeof m);
    int64_t index[6] = {0, 1, 2, 3, 4, 5};
    if (quad.indexSize == 2) {
        uint16_t v[6];
        std::memcpy(v, quad.indices, sizeof v);
        std::copy(v, v + 6, index);
    } else if (quad.indexSize == 4) {
        uint32_t v[6];
        std::memcpy(v, quad.indices, sizeof v);
        std::copy(v, v + 6, index);
    }
    for (uint32_t i = 0; i < 6; i++) {
        const uint32_t like = uint32_t(std::find(index, index + i, index[i]) - index);
        if (like < i) {
            x[i] = x[like], y[i] = y[like];
            continue;
        }
        const int64_t at = index[i] + quad.firstVertex;
        if (at < 0 || uint64_t(at) * quad.stride + 16 > quad.vertexBytes) return false;
        float v[4];
        double p[4];
        std::memcpy(v, quad.vertices + uint64_t(at) * quad.stride, sizeof v);
        for (uint32_t r = 0; r < 4; r++) p[r] = double(m[r]) * v[0] + double(m[4 + r]) * v[1] + double(m[8 + r]) * v[2] + double(m[12 + r]) * v[3];
        if (!finite(p[0]) || !finite(p[1]) || !finite(p[2]) || !finite(p[3]) || !(p[3] > 1e-6) || p[2] < 0.0 || p[2] > p[3]) return false;
        x[i] = quad.viewport.x + (p[0] / p[3] + 1.0) * 0.5 * quad.viewport.width;
        y[i] = quad.viewport.y + (1.0 - p[1] / p[3]) * 0.5 * quad.viewport.height;
    }
    return true;
}

static bool quadRect(const Quad& quad, double rect[4]) {
    constexpr double kSlack = 1.0 / 16.0;
    double x[6], y[6];
    if (!quadCorners(quad, x, y)) return false;
    const auto [x0, x1] = std::minmax_element(x, x + 6);
    const auto [y0, y1] = std::minmax_element(y, y + 6);
    if (*x1 - *x0 < 1.0 || *y1 - *y0 < 1.0) return false;
    uint32_t missing[2] = {0, 0};
    for (uint32_t t = 0; t < 2; t++) {
        uint32_t seen = 0;
        for (uint32_t i = 3 * t; i < 3 * t + 3; i++) {
            const bool right = *x1 - x[i] <= kSlack, low = *y1 - y[i] <= kSlack;
            if ((!right && x[i] - *x0 > kSlack) || (!low && y[i] - *y0 > kSlack)) return false;
            seen |= 1u << ((right ? 1 : 0) | (low ? 2 : 0));
        }
        if (__builtin_popcount(seen) != 3) return false;
        missing[t] = uint32_t(__builtin_ctz(~seen));
    }
    if ((missing[0] ^ missing[1]) != 3) return false;
    rect[0] = *x0, rect[1] = *y0, rect[2] = *x1, rect[3] = *y1;
    return true;
}

bool quadCovers(const Quad& quad) {
    constexpr double kSlack = 1.0 / 16.0;
    double r[4];
    return quadRect(quad, r) && r[0] <= kSlack && r[1] <= kSlack && r[2] >= double(quad.width) - kSlack && r[3] >= double(quad.height) - kSlack;
}

bool quadInside(const Quad& quad, const uint32_t area[4], uint32_t inside[4]) {
    constexpr double kSlack = 1.0 / 16.0;
    double r[4];
    if (!quadRect(quad, r)) return false;
    const double x0 = std::max(double(area[0]), std::ceil(r[0] - kSlack)), y0 = std::max(double(area[1]), std::ceil(r[1] - kSlack));
    const double x1 = std::min(double(area[2]) + 1, std::floor(r[2] + kSlack)), y1 = std::min(double(area[3]) + 1, std::floor(r[3] + kSlack));
    if (x0 >= x1 || y0 >= y1) return false;
    inside[0] = uint32_t(x0), inside[1] = uint32_t(y0), inside[2] = uint32_t(x1) - 1, inside[3] = uint32_t(y1) - 1;
    return true;
}

void quadAround(const Quad& quad, const uint32_t area[4], uint32_t around[4]) {
    double x[6], y[6];
    for (uint32_t i = 0; i < 4; i++) around[i] = area[i];
    if (!quadCorners(quad, x, y)) return;
    const auto [x0, x1] = std::minmax_element(x, x + 6);
    const auto [y0, y1] = std::minmax_element(y, y + 6);
    const double left = std::floor(*x0), top = std::floor(*y0), right = std::ceil(*x1), bottom = std::ceil(*y1);
    if (left > double(area[2]) || top > double(area[3]) || right <= double(area[0]) || bottom <= double(area[1])) {
        around[2] = around[0], around[3] = around[1];
        return;
    }
    around[0] = uint32_t(std::max(double(area[0]), left)), around[1] = uint32_t(std::max(double(area[1]), top));
    around[2] = uint32_t(std::min(double(area[2]), right - 1)), around[3] = uint32_t(std::min(double(area[3]), bottom - 1));
    around[2] = std::max(around[2], around[0]), around[3] = std::max(around[3], around[1]);
}

bool onlyColours(const Program& program, const Draw& draw) {
    if (draw.visibilityMode != 0 || draw.visibilityReset) return false;
    if ((program.vs.k.numSsbos != 0 && (program.ssboWrites & 1)) || (program.fs.k.numSsbos != 0 && (program.ssboWrites & 2))) return false;
    for (const Stage* s : {&program.vs, &program.fs}) {
        for (uint32_t i = 0; i < kMaxTextureSlots && i < s->k.numTextureSlots; i++) {
            if (s->k.textures[i].kind == kTexImage) return false;
        }
    }
    return true;
}

bool quadOf(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, Quad* quad) {
    constexpr uint32_t kMatrixBuffer = 2;
    if (program.name == nullptr || std::strncmp(program.name, "Vfx", 3) != 0) return false;
    if (draw.primitive != Primitive::kTriangle || draw.vertexCount != 6 || draw.instanceCount != 1 || draw.indirect != nullptr || draw.indexType > 1) {
        return false;
    }
    const VertexAttribute& a = program.vertexDescriptor.attributes[0];
    if (a.format != VertexFormat::kFloat4 || a.bufferIndex >= vsBindings.buffers.size() || a.bufferIndex >= kMaxVertexBuffers ||
        kMatrixBuffer >= vsBindings.buffers.size()) {
        return false;
    }
    const VertexLayout& l = program.vertexDescriptor.layouts[a.bufferIndex];
    const Binding &v = vsBindings.buffers[a.bufferIndex], &m = vsBindings.buffers[kMatrixBuffer];
    if (l.step != VertexStep::kPerVertex || l.stride < 16 || v.buffer == nullptr || m.buffer == nullptr || v.buffer->contents() == nullptr ||
        m.buffer->contents() == nullptr || v.offset + a.offset > v.buffer->length() || m.offset > m.buffer->length() || m.buffer->length() - m.offset < 64) {
        return false;
    }
    Quad q;
    q.matrix = static_cast<const uint8_t*>(m.buffer->contents()) + m.offset;
    q.vertices = static_cast<const uint8_t*>(v.buffer->contents()) + v.offset + a.offset;
    q.vertexBytes = v.buffer->length() - v.offset - a.offset;
    q.stride = l.stride;
    std::tie(q.width, q.height) = windowOf(pass);
    q.viewport = draw.viewport;
    q.firstVertex = draw.vertexStart;
    if (draw.indexBuffer != nullptr) {
        q.indexSize = draw.indexType == 0 ? 2 : 4;
        if (draw.indexBuffer->contents() == nullptr || draw.indexOffset > draw.indexBuffer->length() ||
            draw.indexBuffer->length() - draw.indexOffset < 6 * q.indexSize) {
            return false;
        }
        q.indices = static_cast<const uint8_t*>(draw.indexBuffer->contents()) + draw.indexOffset;
        q.firstVertex = draw.baseVertex;
    }
    *quad = q;
    return true;
}

bool opaqueQuad(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, Quad* quad) {
    if (pass.color0 == nullptr || pass.depth != nullptr || pass.stencil != nullptr || program.samples != 1) return false;
    if (program.blend.enabled || (program.blend.writeMask & 0xf) != 0xf || program.fs.fbRead || program.fs.dualSrcBlend || program.fs.hasKill ||
        program.fs.writesPos || program.fs.writesSmask || program.fs.writesStencilref || program.vs.clipMask || program.vs.cullMask ||
        program.vs.writesLayer || program.vs.writesViewport || draw.cullMode != 0 || !onlyColours(program, draw)) {
        return false;
    }
    return quadOf(program, pass, draw, vsBindings, quad);
}

bool replacesTarget(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, Quad* quad) {
    uint32_t area[4];
    const auto [W, H] = windowOf(pass);
    Quad q;
    if (!opaqueQuad(program, pass, draw, vsBindings, &q)) return false;
    if (!drawArea(pass, draw, area) || area[0] != 0 || area[1] != 0 || area[2] != W - 1 || area[3] != H - 1) return false;
    if (!quadCovers(q)) return false;
    *quad = q;
    return true;
}

static uint32_t gmemReads(const Program& program) {
    uint32_t mask = 0;
    for (const Stage* stage : {&program.vs, &program.fs}) {
        for (uint32_t i = 0; i < kMaxTextureSlots && i < stage->k.numTextureSlots; i++) {
            const auto& slot = stage->k.textures[i];
            if (slot.kind == kTexSampled && slot.fbTarget != 0) mask |= 1u << (slot.fbTarget - 1u);
        }
    }
    return mask;
}

uint32_t gmemNeeds(const Program& program, const RenderPass& pass) {
    return drawnAttachments(program, pass) | gmemReads(program);
}

uint32_t drawnAttachments(const Program& program, const RenderPass& pass) {
    uint32_t mask = 0;
    for (uint32_t i = 0; i < kMaxColorOutputs && i < program.fs.numColorOutputs; i++) {
        if (i == 1 && program.fs.dualSrcBlend) continue;
        const ColorBlend& cb = i == 0 ? program.blend : program.moreBlend[i - 1];
        if (program.fs.colorRegid[i] != kRegidNone && attachmentOf(pass, i).texture != nullptr && (cb.writeMask & 0xf) != 0) mask |= 1u << i;
    }
    return mask;
}

bool gmemDrawOk(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, const Bindings& fsBindings, std::string* why) {
    if ((program.vs.k.numSsbos != 0 && (program.ssboWrites & 1)) || (program.fs.k.numSsbos != 0 && (program.ssboWrites & 2))) {
        return refuse(why, "a stage that writes its device buffers: replayed per tile it would write them per tile");
    }
    for (const Stage* s : {&program.vs, &program.fs}) {
        for (uint32_t i = 0; i < kMaxTextureSlots && i < s->k.numTextureSlots; i++) {
            if (s->k.textures[i].kind == kTexImage) return refuse(why, "a stage that writes a texture");
        }
    }
    if (draw.visibilityMode != 0) return refuse(why, "a visibility result: the tiles would count each sample once a tile");
    for (const Bindings* b : {&vsBindings, &fsBindings}) {
        for (const Texture* t : b->textures) {
            for (uint32_t i = 0; t != nullptr && i < kMaxColorOutputs; i++) {
                if (attachmentOf(pass, i).texture != nullptr && t->buffer() == attachmentOf(pass, i).texture->buffer()) {
                    return refuse(why, "a texture over colour attachment " + n(i) + "'s memory");
                }
            }
        }
    }
    return true;
}

bool encodeGmem(pm4::Stream& stream, const RenderPass& pass, const GmemPlan& plan, uint64_t bodies, uint32_t bodyWords, uint64_t table, const Options& o,
                uint32_t load, uint32_t store, bool fetch, uint32_t clear, const uint32_t (*clearWords)[4], uint64_t vsc,
                bool conditionalBlits, const uint32_t (*attachmentArea)[4], bool clipBottom) {
    const auto [W, H] = windowOf(pass);
    stream.waitForIdle();
    reg(stream, REG_A6XX_RB_CCU_CNTL, profileCcuCntl(true));
    const uint32_t bx1 = std::min(alignUp(plan.area[2] + 1, deviceProfile().gmemAlignW), alignUp(W, deviceProfile().gmemAlignW)) - 1;
    const uint32_t by1 = std::min(alignUp(plan.area[3] + 1, deviceProfile().gmemAlignH), alignUp(H, deviceProfile().gmemAlignH)) - 1;
    regs(stream, REG_A6XX_RB_BLIT_SCISSOR_TL, {regXY(plan.area[0] & ~(deviceProfile().gmemAlignW - 1), plan.area[1] & ~(deviceProfile().gmemAlignH - 1)), regXY(bx1, by1)});
    reg(stream, REG_A6XX_RB_BLIT_GMEM_MSAA_CNTL, 0);
    reg(stream, REG_A6XX_RB_UNKNOWN_88D0, 0);
    auto blit = [&](uint32_t i, a6xx_blit_event_type type, bool conditional) {
        const Attachment a = attachmentOf(pass, i);
        const Texture& t = *a.texture;
        const FormatInfo& f = t.info();
        const uint64_t base = t.levelAddress(a.level) + (a.slice != 0 ? uint64_t(a.slice) * t.sliceBytes() : 0);
        if (t.compressed()) {
            regs(stream, REG_A6XX_RB_BLIT_DST_INFO, {rbBlitDstInfo(colorFmt(f), TILE6_3, WZYX) | A6XX_RB_BLIT_DST_INFO_FLAGS, uint32_t(base), uint32_t(base >> 32),
                                                     uint32_t(t.level(a.level).pitch) >> 6});
            regs(stream, REG_A6XX_RB_BLIT_FLAG_DST, {uint32_t(t.flagAddress()), uint32_t(t.flagAddress() >> 32),
                                                     A6XX_RB_BLIT_FLAG_DST_PITCH_PITCH(t.flagPitch()) | A6XX_RB_BLIT_FLAG_DST_PITCH_ARRAY_PITCH(t.flagLayerSize() >> 2)});
        } else {
            regs(stream, REG_A6XX_RB_BLIT_DST_INFO,
                 {rbBlitDstInfo(colorFmt(f), TILE6_LINEAR, f.swap), uint32_t(base), uint32_t(base >> 32), uint32_t(t.level(a.level).pitch) >> 6});
            regs(stream, REG_A6XX_RB_BLIT_FLAG_DST, {0, 0, 0});
        }
        reg(stream, REG_A6XX_RB_BLIT_BASE_GMEM, plan.base[i]);
        reg(stream, REG_A6XX_RB_BLIT_INFO, rbBlitInfo(type, false));
        if (conditional) {
            const uint32_t guard[] = {CP_COND_REG_EXEC_PRED_TEST, 2};
            stream.packet(CP_COND_REG_EXEC, guard, 2);
        }
        event(stream, BLIT);
    };
    const bool tileWfi = o.gmemTileWfi && !(deviceProfile().chipId == kA640Profile.chipId && a640NoTileWfi.load());
    const uint32_t bin = binControlGmem(o.binControlLrzFeedback, plan.binW, plan.binH);
    const auto [tppX, tppY] = gmemPipeTiles(plan);
    const uint32_t pipesX = divUp(plan.cols, tppX);
    const bool predicateBlits = conditionalBlits && deviceProfile().chipId == kA640Profile.chipId && vsc != 0 &&
                                o.gmemBinningStage == 0 && tppX * tppY <= 32 && ((o.gmemLoad && load != 0) || (store & ~clear) != 0);
    const uint64_t drawStrm = vsc, drawSizes = vsc + uint64_t(deviceProfile().numVscPipes) * deviceProfile().vscDrawPitch, primStrm = drawSizes + kVscSizesBytes;
    auto crumb = [&](uint32_t v) {
        if (o.gmemBinningTrace && vsc != 0) stream.memWrite(drawSizes + kVscTraceAt, &v, 1);
    };
    crumb(0xa);
    if (vsc != 0) {
        const uint32_t bottom = clipBottom ? plan.area[3] : plan.y0 + plan.rows * plan.binH - 1;
        regs(stream, REG_A6XX_GRAS_SC_WINDOW_SCISSOR_TL, {regXY(plan.x0, plan.y0), regXY(plan.x0 + plan.cols * plan.binW - 1, bottom)});
        command1(stream, CP_SET_MARKER, setMarker0(RM6_BIN_VISIBILITY));
        command1(stream, CP_SET_VISIBILITY_OVERRIDE, 1);
        command1(stream, CP_SET_MODE, 1);
        stream.waitForIdle();
        reg(stream, REG_A6XX_VFD_MODE_CNTL, A6XX_VFD_MODE_CNTL_RENDER_MODE(BINNING_PASS));
        const uint32_t binning = binControl(BINNING_PASS, BUFFERS_IN_GMEM, o.binControlLrzFeedback ? LRZ_FEEDBACK_EARLY_LRZ_LATE_Z : LRZ_FEEDBACK_NONE,
                                            plan.binW, plan.binH) | (o.binControlLrzFeedback ? 0u : A6XX_GRAS_BIN_CONTROL_FORCE_LRZ_WRITE_DIS);
        reg(stream, REG_A6XX_GRAS_BIN_CONTROL, binning);
        reg(stream, REG_A6XX_RB_BIN_CONTROL, binning);
        reg(stream, REG_A6XX_RB_BIN_CONTROL2, A6XX_RB_BIN_CONTROL2_BINW(plan.binW) | A6XX_RB_BIN_CONTROL2_BINH(plan.binH));
        reg(stream, REG_A6XX_VSC_BIN_SIZE, vscBinSize(plan.binW, plan.binH));
        reg64(stream, REG_A6XX_VSC_DRAW_STRM_SIZE_ADDRESS, drawSizes);
        reg(stream, REG_A6XX_VSC_BIN_COUNT, vscBinCount(plan.cols, plan.rows));
        {
            uint32_t pipes[32] = {};
            uint32_t p = 0;
            for (uint32_t y = 0; y < plan.rows; y += tppY) {
                for (uint32_t x = 0; x < plan.cols; x += tppX) {
                    pipes[p++] = vscPipeConfig(x, y, std::min(tppX, plan.cols - x), std::min(tppY, plan.rows - y));
                }
            }
            stream.registers(REG_A6XX_VSC_PIPE_CONFIG_REG, pipes, deviceProfile().numVscPipes);
        }
        regs(stream, REG_A6XX_VSC_PRIM_STRM_ADDRESS, {uint32_t(primStrm), uint32_t(primStrm >> 32), deviceProfile().vscPrimPitch, deviceProfile().vscPrimPitch - 64});
        regs(stream, REG_A6XX_VSC_DRAW_STRM_ADDRESS, {uint32_t(drawStrm), uint32_t(drawStrm >> 32), deviceProfile().vscDrawPitch, deviceProfile().vscDrawPitch - 64});
        reg(stream, REG_A6XX_PC_POWER_CNTL, deviceProfile().magic.pcPower);
        reg(stream, REG_A6XX_VFD_POWER_CNTL, deviceProfile().magic.pcPower);
        event(stream, UNK_2C);
        reg(stream, REG_A6XX_RB_WINDOW_OFFSET, regXY(0, 0));
        reg(stream, REG_A6XX_SP_TP_WINDOW_OFFSET, regXY(0, 0));
        if (deviceProfile().hasCpRegWrite) {
            const uint32_t words[] = {2, REG_A6XX_RB_RENDER_CNTL, rbRenderCntlSysmem() | A6XX_RB_RENDER_CNTL_BINNING};
            stream.packet(CP_REG_WRITE, words, 3);
        }
        if (o.gmemBinningStage != 1) stream.indirect(bodies, bodyWords);
        event(stream, UNK_2D);
        stream.waitForIdle();
        eventTimestamp(stream, CACHE_FLUSH_TS, table + kTableBinFlushAt, kBinFlushValue, false);
        waitForWord(stream, table + kTableBinFlushAt, kBinFlushValue);
        stream.waitForMe();
        crumb(1);
        {
            uint32_t used = 0;
            for (uint32_t y = 0; y < plan.rows; y += tppY) used += divUp(plan.cols, tppX);
            const uint64_t flag = drawSizes + kVscOverflowAt;
            for (uint32_t p = 0; p < used; p++) {
                for (uint32_t k = 0; k < 2; k++) {
                    const uint32_t limit = k == 0 ? deviceProfile().vscDrawPitch - 64 : deviceProfile().vscPrimPitch - 64;
                    const uint32_t w[8] = {uint32_t(WRITE_GE) | 1u << 8, (k == 0 ? 0x0c78u : 0x0c58u) + p, 0, limit, ~0u, uint32_t(flag), uint32_t(flag >> 32), 1u + k};
                    stream.packet(CP_COND_WRITE5, w, 8);
                }
            }
            stream.packet(CP_WAIT_MEM_WRITES, nullptr, 0);
        }
        for (uint32_t k = 0; o.gmemBinningTrace && k < 3; k++) {
            const uint64_t at = drawSizes + kVscTraceAt + 0x80 * (k + 1);
            const uint32_t w[3] = {(0x0c38u + 0x20u * k) | deviceProfile().numVscPipes << CP_REG_TO_MEM_0_CNT__SHIFT, uint32_t(at), uint32_t(at >> 32)};
            stream.packet(CP_REG_TO_MEM, w, 3);
        }
    }
    for (uint32_t ry = 0; ry < plan.rows; ry++) {
        for (uint32_t rx = 0; rx < plan.cols; rx++) {
            const bool reverse = o.gmemBinningStage == 8;
            const uint32_t ty = reverse ? plan.rows - 1 - ry : ry, tx = reverse ? plan.cols - 1 - rx : rx;
            const uint32_t x1 = plan.x0 + tx * plan.binW, y1 = plan.y0 + ty * plan.binH;
            const uint32_t x2 = x1 + plan.binW - 1, y2 = y1 + plan.binH - 1;
            command1(stream, CP_SET_MARKER, setMarker0(RM6_BIN_RENDER_START) | A6XX_CP_SET_MARKER_0_USES_GMEM);
            reg(stream, REG_A6XX_GRAS_BIN_CONTROL, bin);
            reg(stream, REG_A6XX_RB_BIN_CONTROL, bin);
            reg(stream, REG_A6XX_RB_BIN_CONTROL2, A6XX_RB_BIN_CONTROL2_BINW(plan.binW) | A6XX_RB_BIN_CONTROL2_BINH(plan.binH));
            reg(stream, REG_A6XX_VFD_MODE_CNTL, A6XX_VFD_MODE_CNTL_RENDER_MODE(RENDERING_PASS));
            regs(stream, REG_A6XX_GRAS_SC_WINDOW_SCISSOR_TL, {regXY(x1, y1), regXY(x2, clipBottom ? std::min(y2, plan.area[3]) : y2)});
            regs(stream, REG_A6XX_GRAS_2D_RESOLVE_CNTL_1, {regXY(x1, y1), regXY(x2, y2)});
            reg(stream, REG_A6XX_RB_WINDOW_OFFSET, regXY(x1, y1));
            reg(stream, REG_A6XX_RB_WINDOW_OFFSET2, regXY(x1, y1));
            reg(stream, REG_A6XX_SP_WINDOW_OFFSET, regXY(x1, y1));
            reg(stream, REG_A6XX_SP_TP_WINDOW_OFFSET, regXY(x1, y1));
            const bool streams = vsc != 0 && (o.gmemBinningStage == 0 || o.gmemBinningStage >= 3);
            if (streams) {
                const uint32_t pipe = (ty / tppY) * pipesX + tx / tppX;
                const uint32_t px = (tx / tppX) * tppX, py = (ty / tppY) * tppY;
                const uint32_t pw = std::min(tppX, plan.cols - px), ph = std::min(tppY, plan.rows - py);
                const uint32_t n = (ty - py) * pw + (tx - px);
                crumb(0x100 + ty * plan.cols + tx);
                stream.waitForMe();
                command1(stream, CP_SET_MODE, 0);
                const uint32_t w[4] = {cpSetBinData5_0(pw * ph, n), pipe * deviceProfile().vscDrawPitch, pipe * 4, pipe * deviceProfile().vscPrimPitch};
                if (o.gmemBinningStage == 7) {
                    const uint64_t d = drawStrm + uint64_t(pipe) * deviceProfile().vscDrawPitch, z = drawSizes + pipe * 4ull, q = primStrm + uint64_t(pipe) * deviceProfile().vscPrimPitch;
                    const uint32_t a[7] = {w[0], uint32_t(d), uint32_t(d >> 32), uint32_t(z), uint32_t(z >> 32), uint32_t(q), uint32_t(q >> 32)};
                    stream.packet(CP_SET_BIN_DATA5, a, 7);
                } else if (o.gmemBinningStage != 6) {
                    stream.packet(CP_SET_BIN_DATA5_OFFSET, w, 4);
                }
                if (predicateBlits) command1(stream, CP_REG_TEST, vscTileRegTest(pipe, n));
                command1(stream, CP_SET_VISIBILITY_OVERRIDE, o.gmemBinningStage == 5 ? 1 : 0);
                if (o.gmemBinningStage != 4) command1(stream, CP_SKIP_IB2_ENABLE_GLOBAL, 1);
                crumb(0x200 + ty * plan.cols + tx);
            } else {
                command1(stream, CP_SET_VISIBILITY_OVERRIDE, 1);
                command1(stream, CP_SET_MODE, 0);
            }
            uint32_t tileAttachments = ~0u;
            if (attachmentArea != nullptr) {
                tileAttachments = clear;
                for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                    const uint32_t* a = attachmentArea[i];
                    if (a[0] <= x2 && a[2] >= x1 && a[1] <= y2 && a[3] >= y1)
                        tileAttachments |= 1u << i;
                }
            }
            const uint32_t tileLoads = o.gmemLoad ? load & tileAttachments : 0;
            for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                if ((tileLoads >> i) & 1) blit(i, BLIT_EVENT_LOAD, predicateBlits);
            }
            for (uint32_t i = 0; clearWords != nullptr && i < kMaxColorOutputs; i++) {
                if (!((clear >> i) & 1)) continue;
                reg(stream, REG_A6XX_RB_BLIT_DST_INFO, rbBlitDstInfo(colorFmt(attachmentOf(pass, i).texture->info()), TILE6_LINEAR, WZYX));
                reg(stream, REG_A6XX_RB_BLIT_INFO, rbBlitInfo(BLIT_EVENT_CLEAR, false, 0xf));
                reg(stream, REG_A6XX_RB_BLIT_BASE_GMEM, plan.base[i]);
                reg(stream, REG_A6XX_RB_UNKNOWN_88D0, 0);
                regs(stream, REG_A6XX_RB_BLIT_CLEAR_COLOR_DW0, {clearWords[i][0], clearWords[i][1], clearWords[i][2], clearWords[i][3]});
                event(stream, BLIT);
            }
            if (fetch) {
                if (deviceProfile().chipId != kA640Profile.chipId || !tileWfi ||
                    tileLoads != 0 || (clearWords != nullptr && clear != 0)) stream.waitForIdle();
                event(stream, CACHE_INVALIDATE);
            }
            const bool skipInvisible = streams && o.gmemBinningStage == 0 && deviceProfile().chipId == kA640Profile.chipId;
            if (skipInvisible) command1(stream, CP_SKIP_IB2_ENABLE_LOCAL, 1);
            stream.indirect(bodies, bodyWords);
            crumb(0x300 + ty * plan.cols + tx);
            if (streams && o.gmemBinningStage != 9) command1(stream, CP_SET_MARKER, setMarker0(RM6_BIN_END_OF_DRAWS) | A6XX_CP_SET_MARKER_0_USES_GMEM);
            command1(stream, CP_SKIP_IB2_ENABLE_GLOBAL, 0);
            if (skipInvisible) command1(stream, CP_SKIP_IB2_ENABLE_LOCAL, 0);
            command1(stream, CP_SET_MARKER, setMarker0(RM6_BIN_RESOLVE) | A6XX_CP_SET_MARKER_0_USES_GMEM);
            for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                if (((store & tileAttachments) >> i) & 1) blit(i, BLIT_EVENT_STORE, predicateBlits && ((clear >> i) & 1) == 0);
            }
            if (tileWfi) stream.waitForIdle();
            command1(stream, CP_SET_MARKER, setMarker0(RM6_BIN_RENDER_END));
            crumb(0x400 + ty * plan.cols + tx);
        }
    }
    eventTimestamp(stream, PC_CCU_RESOLVE_TS, table + kTableBlitFlushAt, kBlitFlushValue, false);
    waitForWord(stream, table + kTableBlitFlushAt, kBlitFlushValue);
    stream.waitForIdle();
    reg(stream, REG_A6XX_RB_CCU_CNTL, profileCcuCntl(false) | (o.ccuConcurrentResolve ? A6XX_RB_CCU_CNTL_CONCURRENT_RESOLVE : 0u));
    crumb(0x999);
    return predicateBlits;
}

bool encodeClear(pm4::Stream& stream, const RenderPass& pass, uint64_t table, uint8_t* tableCpu, std::string* why, const Options& o) {
    if (!checkTarget(pass, why)) {
        return false;
    }
    const bool depthClear = (pass.depth != nullptr && pass.depthLoad == LoadAction::kClear) || (pass.stencil != nullptr && pass.stencilLoad == LoadAction::kClear);
    if (!anyColorClear(pass) && !depthClear) {
        return refuse(why, "a pass without a draw and with load action " + n(uint32_t(pass.load)) + ": only a Clear writes anything then");
    }
    ClearWords clears[kMaxColorOutputs];
    if (!clearsOf(pass, clears, why)) {
        return false;
    }
    uint32_t discard = 0;
    bool storeColor = false;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const Attachment a = attachmentOf(pass, i);
        if (a.texture == nullptr || a.load != LoadAction::kClear) continue;
        if (a.store == StoreAction::kDontCare) discard |= 1u << i;
        else storeColor = true;
    }
    const bool keepDepth = pass.depth != nullptr && pass.depthLoad == LoadAction::kClear && pass.depthStore != StoreAction::kDontCare;
    const bool keepStencil = pass.stencil != nullptr && pass.stencilLoad == LoadAction::kClear && pass.stencilStore != StoreAction::kDontCare;
    if (!keepDepth && !keepStencil && !storeColor) return true;
    tableStart(tableCpu);
    passStart(stream, windowOf(pass).first, windowOf(pass).second, table, o);
    clearAll(stream, pass, clears, table, discard);
    if (keepDepth) depthClearStream(stream, *pass.depth, pass.clearDepth, table, pass.depthLevel, pass.depthSlice);
    if (keepStencil) stencilClearStream(stream, *pass.stencil, pass.clearStencil, table);
    passTail(stream, table, o, keepDepth || keepStencil);
    return true;
}

uint32_t halfBitsOf(float f) { return halfOf(f); }

bool encodeBlit(pm4::Stream& stream, const Texture& src, uint32_t srcLevel, BlitRect s, const Texture& dst, uint32_t dstLevel, BlitRect d, bool linear,
                uint64_t table, uint8_t* tableCpu, std::string* why, const Options& o) {
    const FormatInfo &sf = src.info(), &df = dst.info();
    if (sf.depth || df.depth) {
        return refuse(why, std::string("a copy of a ") + (sf.depth ? sf.name : df.name) + " texture: a depth texture is tiled, the 2D copy is written for linear ones");
    }
    if ((src.compressed() || dst.compressed()) &&
        (sf.fmt6 != df.fmt6 || sf.swap != df.swap || srcLevel != 0 || dstLevel != 0 || linear || o.rotate2d != 0 || s.w != d.w || s.h != d.h)) {
        return refuse(why, std::string("a copy ") + (src.compressed() ? "from" : "into") + " a compressed texture: of its own format, pixel for pixel, unturned, " +
                               "from and into level 0 is what is served");
    }
    if (sf.fmt6 != df.fmt6 || sf.swap != df.swap) {
        return refuse(why, std::string("a copy from ") + sf.name + " to " + df.name + ": the two must be one pixel format (an sRGB pair is one)");
    }
    if (srcLevel >= src.levels() || dstLevel >= dst.levels()) {
        return refuse(why, "a copy from mip level " + n(srcLevel) + " of " + n(src.levels()) + " into level " + n(dstLevel) + " of " + n(dst.levels()));
    }
    const TextureLevel SL = src.level(srcLevel), DL = dst.level(dstLevel);
    auto inside = [](const BlitRect& r, const TextureLevel& l) { return r.w != 0 && r.h != 0 && uint64_t(r.x) + r.w <= l.width && uint64_t(r.y) + r.h <= l.height; };
    if (!inside(s, SL) || !inside(d, DL)) {
        return refuse(why, "a copy of " + n(s.w) + " x " + n(s.h) + " at (" + n(s.x) + ", " + n(s.y) + ") of a " + n(SL.width) + " x " + n(SL.height) + " level into " +
                               n(d.w) + " x " + n(d.h) + " at (" + n(d.x) + ", " + n(d.y) + ") of a " + n(DL.width) + " x " + n(DL.height) + " one: a rectangle outside its level or empty");
    }
    if (o.rotate2d > 5) {
        return refuse(why, "a copy turned by rotation " + n(o.rotate2d) + ": a6xx_rotation has 0 to 5");
    }
    const bool quarter = o.rotate2d == 1 || o.rotate2d == 3;
    const bool scaled = quarter ? (s.w != d.h || s.h != d.w) : (s.w != d.w || s.h != d.h);
    if (o.rotate2d != 0 && (scaled || linear || src.samples() != 1)) {
        return refuse(why, "a turned copy that scales, filters or resolves: " + n(s.w) + " x " + n(s.h) + " into " + n(d.w) + " x " + n(d.h) +
                               " by rotation " + n(o.rotate2d) + " is copied pixel for pixel or not at all");
    }
    if (dst.samples() != 1) {
        return refuse(why, "a copy into a multisample texture: its samples are drawn, cleared or resolved from, not copied into");
    }
    if (src.samples() != 1 && (scaled || linear)) {
        return refuse(why, "a resolve that scales or filters: a multisample source is resolved pixel for pixel");
    }
    if (linear && scaled && sf.element != kElemFloat) {
        return refuse(why, std::string("a linear scale of ") + sf.name + ": an integer format is not filtered");
    }
    if (&src == &dst && srcLevel == dstLevel && s.x < d.x + d.w && d.x < s.x + s.w && s.y < d.y + d.h && d.y < s.y + s.h) {
        return refuse(why, "a copy within one level whose two rectangles overlap: the engine reads and writes the same memory in no order");
    }
    a6xx_format srcFmt = sf.fmt6, dstFmt = colorFmt(df);
    a3xx_color_swap srcSwap = sf.swap, dstSwap = df.swap;
    bool dstInt = df.element == kElemInt, dstUint = df.element == kElemUint;
    uint32_t ifmt;
    switch (df.fmt6) {
    case FMT6_A8_UNORM: case FMT6_8_UNORM: case FMT6_8_8_UNORM: case FMT6_8_8_8_8_UNORM: case FMT6_5_6_5_UNORM: case FMT6_5_5_5_1_UNORM:
        ifmt = R2D_UNORM8;
        break;
    case FMT6_16_FLOAT: case FMT6_16_16_FLOAT: case FMT6_16_16_16_16_FLOAT: case FMT6_11_11_10_FLOAT: case FMT6_10_10_10_2_UNORM: ifmt = R2D_FLOAT16; break;
    case FMT6_32_FLOAT: case FMT6_32_32_FLOAT: case FMT6_32_32_32_32_FLOAT: ifmt = R2D_FLOAT32; break;
    case FMT6_32_UINT: case FMT6_32_32_32_32_UINT: ifmt = R2D_INT32; break;
    default: {
        const uint32_t bpp = df.bytesPerPixel;
        if (scaled || linear || src.samples() != 1 || sf.bytesPerPixel != bpp || df.blockW != 1 || sf.blockW != 1 ||
            (bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8 && bpp != 16)) {
            return refuse(why, std::string("a copy of ") + df.name + ": the 2D engine's intermediate format for it is not worked out here, and the copy " +
                                   "is not one of the same size pixel for pixel that could move the bits as they are");
        }
        srcFmt = dstFmt = bpp == 1 ? FMT6_8_UNORM : bpp == 2 ? FMT6_8_8_UNORM : bpp == 4 ? FMT6_8_8_8_8_UNORM : bpp == 8 ? FMT6_32_32_UINT : FMT6_32_32_32_32_UINT;
        srcSwap = dstSwap = WZYX;
        dstInt = false;
        dstUint = bpp >= 8;
        ifmt = bpp >= 8 ? R2D_INT32 : R2D_UNORM8;
        break;
    }
    }
    const bool srgb = linear && scaled && sf.srgb;
    if (srgb) ifmt = R2D_UNORM8_SRGB;
    tableStart(tableCpu);
    passStart(stream, DL.width, DL.height, table, o);
    const uint32_t blit = rb2dBlitCntlCopy(dstFmt, ifmt) | (o.rotate2d & A6XX_RB_2D_BLIT_CNTL_ROTATE__MASK);
    reg(stream, REG_A6XX_RB_2D_UNKNOWN_8C01, 0);
    reg(stream, REG_A6XX_RB_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_GRAS_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_SP_2D_DST_FORMAT, sp2dDstFormat(dstFmt, dstInt, dstUint, srgb));
    regs(stream, REG_A6XX_GRAS_2D_SRC_TL_X, {gras2dSrc(s.x), gras2dSrc(s.x + s.w - 1), gras2dSrc(s.y), gras2dSrc(s.y + s.h - 1), regXY(d.x, d.y),
                                            regXY(d.x + d.w - 1, d.y + d.h - 1)});
    const uint64_t from = src.levelAddress(srcLevel), to = dst.levelAddress(dstLevel);
    const a3xx_msaa_samples srcSamples = src.samples() == 4 ? MSAA_FOUR : src.samples() == 2 ? MSAA_TWO : MSAA_ONE;
    const uint32_t srcInfo = sp2dSrcInfo(srcFmt, srcSwap, srgb, linear && scaled) | A6XX_SP_PS_2D_SRC_INFO_SAMPLES(srcSamples) |
                             (srcSamples != MSAA_ONE && sf.element == kElemFloat ? A6XX_SP_PS_2D_SRC_INFO_SAMPLES_AVERAGE : 0u);
    if (src.compressed()) {
        const uint32_t tiled = (srcInfo & ~(A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__MASK | A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__MASK)) |
                               field(TILE6_3, A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__SHIFT, A6XX_SP_PS_2D_SRC_INFO_TILE_MODE__MASK) |
                               field(WZYX, A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__SHIFT, A6XX_SP_PS_2D_SRC_INFO_COLOR_SWAP__MASK) | A6XX_SP_PS_2D_SRC_INFO_FLAGS;
        regs(stream, REG_A6XX_SP_PS_2D_SRC_INFO, {tiled, sp2dSrcSize(SL.width, SL.height), uint32_t(from), uint32_t(from >> 32), sp2dSrcPitch(uint32_t(SL.pitch))});
        regs(stream, REG_A6XX_SP_PS_2D_SRC_FLAGS, {uint32_t(src.flagAddress()), uint32_t(src.flagAddress() >> 32), A6XX_SP_PS_2D_SRC_FLAGS_PITCH(src.flagPitch())});
    } else {
        regs(stream, REG_A6XX_SP_PS_2D_SRC_INFO, {srcInfo, sp2dSrcSize(SL.width, SL.height), uint32_t(from),
                                                  uint32_t(from >> 32), sp2dSrcPitch(uint32_t(SL.pitch))});
        regs(stream, REG_A6XX_SP_PS_2D_SRC_FLAGS, {0, 0, 0});
    }
    if (dst.compressed()) {
        regs(stream, REG_A6XX_RB_2D_DST_INFO, {rb2dDstInfo(dstFmt, TILE6_3, WZYX, srgb) | A6XX_RB_2D_DST_INFO_FLAGS, uint32_t(to), uint32_t(to >> 32),
                                                A6XX_RB_2D_DST_PITCH(uint32_t(DL.pitch))});
        regs(stream, REG_A6XX_RB_2D_DST_FLAGS, {uint32_t(dst.flagAddress()), uint32_t(dst.flagAddress() >> 32), A6XX_RB_2D_DST_FLAGS_PITCH(dst.flagPitch())});
    } else {
        regs(stream, REG_A6XX_RB_2D_DST_INFO, {rb2dDstInfo(dstFmt, TILE6_LINEAR, dstSwap, srgb), uint32_t(to), uint32_t(to >> 32), A6XX_RB_2D_DST_PITCH(uint32_t(DL.pitch))});
        regs(stream, REG_A6XX_RB_2D_DST_FLAGS, {0, 0, 0});
    }
    command1(stream, CP_BLIT, cpBlit0(BLIT_OP_SCALE));
    eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, table + kTableClearFlushAt, kClearFlushValue, false);
    waitForWord(stream, table + kTableClearFlushAt, kClearFlushValue);
    event(stream, PC_CCU_INVALIDATE_COLOR);
    stream.waitForIdle();
    passTail(stream, table, o, false);
    return true;
}

void encodeBytes(pm4::Stream& stream, uint64_t from, uint64_t to, uint64_t length, uint64_t table, uint8_t* tableCpu, const Options& o) {
    constexpr uint32_t kRow = 0x4000;
    tableStart(tableCpu);
    passStart(stream, kRow, 1, table, o);
    const uint32_t blit = rb2dBlitCntlCopy(FMT6_8_UNORM, R2D_UNORM8);
    reg(stream, REG_A6XX_RB_2D_UNKNOWN_8C01, 0);
    reg(stream, REG_A6XX_RB_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_GRAS_2D_BLIT_CNTL, blit);
    reg(stream, REG_A6XX_SP_2D_DST_FORMAT, sp2dDstFormat(FMT6_8_UNORM, false, false, false));
    while (length != 0) {
        const uint32_t sx = uint32_t(from & 63), dx = uint32_t(to & 63);
        const uint32_t w = uint32_t(std::min<uint64_t>(length, kRow - std::max(sx, dx)));
        const uint64_t sbase = from & ~uint64_t(63), dbase = to & ~uint64_t(63);
        const uint32_t spitch = (sx + w + 63) & ~63u, dpitch = (dx + w + 63) & ~63u;
        regs(stream, REG_A6XX_GRAS_2D_SRC_TL_X, {gras2dSrc(sx), gras2dSrc(sx + w - 1), gras2dSrc(0), gras2dSrc(0), regXY(dx, 0), regXY(dx + w - 1, 0)});
        regs(stream, REG_A6XX_SP_PS_2D_SRC_INFO, {sp2dSrcInfo(FMT6_8_UNORM, WZYX, false, false), sp2dSrcSize(sx + w, 1), uint32_t(sbase),
                                                  uint32_t(sbase >> 32), sp2dSrcPitch(spitch)});
        regs(stream, REG_A6XX_SP_PS_2D_SRC_FLAGS, {0, 0, 0});
        regs(stream, REG_A6XX_RB_2D_DST_INFO, {rb2dDstInfo(FMT6_8_UNORM, TILE6_LINEAR, WZYX, false), uint32_t(dbase), uint32_t(dbase >> 32), A6XX_RB_2D_DST_PITCH(dpitch)});
        regs(stream, REG_A6XX_RB_2D_DST_FLAGS, {0, 0, 0});
        command1(stream, CP_BLIT, cpBlit0(BLIT_OP_SCALE));
        from += w;
        to += w;
        length -= w;
    }
    eventTimestamp(stream, PC_CCU_FLUSH_COLOR_TS, table + kTableClearFlushAt, kClearFlushValue, false);
    waitForWord(stream, table + kTableClearFlushAt, kClearFlushValue);
    event(stream, PC_CCU_INVALIDATE_COLOR);
    stream.waitForIdle();
    passTail(stream, table, o, false);
}

}

void appendStream(pm4::Stream& to, const pm4::Stream& from) {
    const pm4::Words& w = from.words();
    uint32_t* out = to.appendRegion(w.size() + 1);
    *out++ = pm4::type7(pm4::kNop, 0);
    if (!w.empty()) std::memcpy(out, w.data(), w.size() * sizeof(uint32_t));
}

bool appendDeduped(pm4::Stream& to, const pm4::Stream& from, CommandBuffer::RegShadow& regs, size_t* drawAt = nullptr) {
    bool forgot = false;
    using namespace a6xx;
    const pm4::Words& w = from.words();
    const size_t start = to.size();
    uint32_t* const begin = to.appendRegion(2 * w.size() + 1);
    uint32_t* out = begin;
    *out++ = pm4::type7(pm4::kNop, 0);
    const bool cpRegWrite = deviceProfile().hasCpRegWrite;
    for (size_t i = 0; i < w.size();) {
        struct { bool registers; uint32_t reg, opcode, count; } h{w[i] >> 28 == 4, w[i] >> 8 & 0x3ffff, w[i] >> 16 & 0x7f, w[i] >> 28 == 4 ? w[i] & 0x7f : w[i] & 0x3fff};
        if (h.registers) {
            uint32_t* header = nullptr;
            uint32_t runStart = 0, runLen = 0;
            for (uint32_t k = 0; k < h.count; k++) {
                const uint32_t reg = h.reg + k, value = w[i + 1 + k];
                const bool same = regs.hold(reg, value) && reg != REG_A6XX_HLSQ_INVALIDATE_CMD &&
                                  !(cpRegWrite && reg == REG_A6XX_RB_RENDER_CNTL);
                if (!same) {
                    if (runLen == 0) { runStart = reg; header = out++; }
                    *out++ = value;
                    ++runLen;
                } else if (runLen) {
                    *header = pm4::type4(runStart, runLen);
                    runLen = 0;
                }
            }
            if (runLen) *header = pm4::type4(runStart, runLen);
        } else {
            switch (h.opcode) {
            case CP_COND_REG_EXEC:
                if (h.count == 2 && w.size() - i >= 3 && w[i + 1] == CP_COND_REG_EXEC_RENDER_GMEM_SYSMEM &&
                    w[i + 2] <= w.size() - i - 3) {
                    const uint32_t count = w[i + 2];
                    const uint32_t* payload = w.data() + i + 3;
                    const bool renderCntl = count == 4 && payload[0] == pm4::type7(CP_REG_WRITE, 3) &&
                                            payload[1] == 2 && payload[2] == REG_A6XX_RB_RENDER_CNTL;
                    const bool heavy = count == 4 && payload[0] == pm4::type7(CP_WAIT_FOR_IDLE, 0);
                    const bool fetch = (count == 3 || heavy) && payload[heavy] == pm4::type7(CP_EVENT_WRITE, 1) &&
                                       payload[heavy + 1] == eventWrite0(CACHE_INVALIDATE, false) &&
                                       payload[heavy + 2] == pm4::type7(CP_WAIT_FOR_IDLE, 0);
                    if (renderCntl || fetch) {
                        h.count += count;
                        break;
                    }
                }
                [[fallthrough]];
            default:
                regs.clear();
                forgot = true;
                break;
            case pm4::kNop: case CP_WAIT_MEM_GTE: case CP_SKIP_IB2_ENABLE_GLOBAL: case CP_WAIT_FOR_IDLE: case CP_SET_DRAW_STATE: case CP_LOAD_STATE6_GEOM:
            case CP_LOAD_STATE6_FRAG: case CP_LOAD_STATE6: case CP_DRAW_INDX_OFFSET: case CP_WAIT_REG_MEM:
            case CP_EVENT_WRITE: case CP_SET_MODE: case CP_SET_VISIBILITY_OVERRIDE: case CP_SET_MARKER: case CP_REG_TO_MEM:
            case pm4::kMemcpy: case pm4::kWaitMemWrites: case pm4::kWaitForMe:
                break;
            }
            if (drawAt != nullptr && h.opcode == CP_DRAW_INDX_OFFSET) *drawAt = start + size_t(out - begin);
            *out++ = w[i];
            if (h.count) {
                std::memcpy(out, &w[i + 1], h.count * sizeof(uint32_t));
                out += h.count;
            }
        }
        i += 1 + h.count;
    }
    to.trim(start + size_t(out - begin));
    return forgot;
}

bool CommandBuffer::draw(const Program& program, const RenderPass& pass, const Draw& d, const Bindings& vsBindings, const Bindings& fsBindings,
                         const render::Options& options) {
    if (status_ > kEnqueued) {
        return fail("draw after commit");
    }
    if (!freshen(vsBindings, options) || !freshen(fsBindings, options)) return false;
    std::string why;
    Bindings vsWithNull, fsWithNull;
    const Bindings* vsb = &vsBindings;
    const Bindings* fsb = &fsBindings;
    std::shared_ptr<Texture> null;
    for (const auto& [k, given, with, at] : {std::tuple<const Kernel*, const Bindings*, Bindings*, const Bindings**>{&program.vs.k, &vsBindings, &vsWithNull, &vsb},
                                             {&program.fs.k, &fsBindings, &fsWithNull, &fsb}}) {
        for (uint32_t i = 0; i < kMaxTextureSlots && i < k->numTextureSlots; i++) {
            const KernelTexture& kt = k->textures[i];
            if (kt.kind != kTexSampled || kt.fbTarget != 0) continue;
            const bool unbound = i >= given->textures.size() || given->textures[i] == nullptr;
            const bool measured = nullFsTextures_ && k == &program.fs.k;
            if (!kt.isNull && !unbound && !measured) continue;
            if (null == nullptr && (null = queue_.nullTexture(&why)) == nullptr) {
                return fail(std::string("no null texture: ") + why);
            }
            if (*at != with) {
                *with = *given;
                *at = with;
            }
            if (with->textures.size() <= i) with->textures.resize(i + 1, nullptr);
            with->textures[i] = null.get();
            if (!kt.isNull) with->nullMask |= 1u << i;
        }
    }
    for (const auto& [k, from, to] : {std::tuple<const Kernel*, const Bindings**, Bindings*>{&program.vs.k, &vsb, &vsWithNull}, {&program.fs.k, &fsb, &fsWithNull}}) {
        if (k->pvtmemSize == 0) continue;
        PrivateMemory pm;
        std::shared_ptr<Buffer> scratch = queue_.privateMemory(k->pvtmemSize, k->pvtmemPerWave, &pm, &why);
        if (scratch == nullptr) {
            return fail(std::string("no private memory: ") + why);
        }
        if (*from != to) {
            *to = **from;
            *from = to;
        }
        to->privateMemory = pm;
        use(*scratch, true);
    }
    const uint64_t vsProgram = programAddress(program.vs.k, &why);
    if (vsProgram == 0) {
        return fail(std::string("no memory for the vertex program: ") + why);
    }
    const uint64_t fsProgram = programAddress(program.fs.k, &why);
    if (fsProgram == 0) {
        return fail(std::string("no memory for the fragment program: ") + why);
    }
    Piece table;
    if (!piece(render::kTableBytes, &table, &why)) {
        return fail(std::string("no memory for the draw's table: ") + why);
    }
    bool joins = open_ != nullptr && open_->pass.color0 == pass.color0 && open_->pass.level == pass.level && open_->pass.depth == pass.depth &&
                 open_->pass.stencil == pass.stencil && !(pass.stencil != nullptr && pass.stencilLoad == LoadAction::kClear) &&
                 pass.load != LoadAction::kClear &&
                 !(pass.depth != nullptr && pass.depthLoad == LoadAction::kClear) && pass.store == open_->pass.store &&
                 pass.depthStore == open_->pass.depthStore && std::memcmp(&open_->options, &options, sizeof options) == 0;
    for (uint32_t i = 0; joins && i < kMaxColorOutputs - 1; i++) {
        const ColorAttachment &a = pass.more[i], &b = open_->pass.more[i];
        joins = a.texture == b.texture && a.level == b.level && a.store == b.store && (a.texture == nullptr || a.load != LoadAction::kClear);
    }
    std::string gmemWhy;
    const bool a640Retile = gmemRetile_ && a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId;
    const bool tileable = a6xx::tiledRenderingEnabled() && options.gmem && gmem_ && render::gmemDrawOk(program, pass, d, *vsb, *fsb, &gmemWhy);
    const uint32_t reads = render::gmemReads(program);
    const uint32_t writes = render::drawnAttachments(program, pass);
    const uint32_t needs = reads | writes;
    const bool missed = tileable && joins && open_->gmem && (needs & open_->plan.unplanned) != 0;
    if (missed) {
        open_->missed |= needs & open_->plan.unplanned;
        gmemWhy = "a draw into attachments " + std::to_string(needs & open_->plan.unplanned) + ", which the pass's like had not touched: no bin";
    }
    if (joins && open_->dual && (!tileable || (missed && a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId))) {
        gmemWhy_ = gmemWhy;
        if (auto* timing = activePassTime()) timing->sysmemWhy = gmemWhy;
        const size_t base = stream_.size();
        appendStream(stream_, open_->sysStream);
        moveClearBlits(1, base);
        for (auto& p : open_->placed) {
            p.at = p.sysAt == ~size_t(0) ? p.sysAt : p.sysAt + base + 1;
            p.sysAt = ~size_t(0);
        }
        open_->drawsAt = base + 1 + open_->sysDrawsAt;
        open_->sysStream.clear();
        open_->bodies.clear();
        open_->dual = open_->gmem = false;
    }
    if (joins && open_->gmem && (!tileable || missed)) {
        gmemWhy_ = gmemWhy;
        joins = false;
        open_->goesOn = true;
    }
    if (!joins) {
        if (open_ != nullptr) {
            for (uint32_t i = 0; i < kMaxColorOutputs && !open_->continued; i++) {
                const Texture* t = i == 0 ? pass.color0 : pass.more[i - 1].texture;
                const LoadAction la = i == 0 ? pass.load : pass.more[i - 1].load;
                if (t == nullptr || la != LoadAction::kLoad) continue;
                for (uint32_t j = 0; j < kMaxColorOutputs; j++) {
                    if (t == (j == 0 ? open_->pass.color0 : open_->pass.more[j - 1].texture)) open_->continued = true;
                }
            }
        }
        closePass();
    }
    render::GmemPlan plan;
    bool gmem = false, dual = false, canSwitchFetchToSysmem = false, compareLargeColorPass = false;
    uint64_t tuneKey = 0, kind = 0;
    uint32_t ordinal = 0;
    if (joins) {
        gmem = open_->gmem;
        dual = open_->dual;
        plan = open_->plan;
    } else if (a6xx::tiledRenderingEnabled() && options.gmem && gmem_) {
        gmem = render::gmemPlan(pass, &plan, &gmemWhy_) && tileable;
        if (!tileable) gmemWhy_ = gmemWhy;
        if (gmem && a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId) {
            kind = render::tuneKeyOf(pass);
            ordinal = ordinals_[kind]++;
            const auto [width, height] = render::windowOf(pass);
            const bool measureFetch = a6xx::a640FetchAuto.load() && !gmemOff_ && options.gmemBinningStage == 0;
            bool hasExtraColor = false;
            for (uint32_t i = 0; i < kMaxColorOutputs - 1; i++) {
                if (pass.more[i].texture != nullptr) hasExtraColor = true;
            }
            const bool largeColor = uint64_t(width) * height >= 1920u * 1080u && pass.color0 != nullptr &&
                                    (pass.color0->info().bytesPerPixel == 4 || pass.color0->info().bytesPerPixel == 8);
            compareLargeColorPass = measureFetch && largeColor && !pass.depth && !pass.stencil && plan.tiles() >= 12;
            if ((a6xx::a640FetchSysmem.load() || measureFetch) && largeColor && hasExtraColor) {
                const bool wideAux = pass.more[0].texture != nullptr &&
                                     (pass.more[0].texture->format() == PixelFormat::kRGBA16Float ||
                                      pass.more[0].texture->format() == PixelFormat::kR32Float);
                canSwitchFetchToSysmem = wideAux || (measureFetch && plan.tiles() >= 32);
            }
            const bool forceDual = (gmemOff_ & kGmemAlwaysDual) ||
                (canSwitchFetchToSysmem && (!measureFetch || a6xx::a640FetchSysmem.load()));
            const int mode = forceDual ? -1 : queue_.recordingMode(kind, ordinal, gmemMinDraws_, canSwitchFetchToSysmem || compareLargeColorPass);
            dual = mode < 0;
            gmem = mode != 0;
            if (!gmem) gmemWhy_ = "its like has a stable sysmem draw-count class";
        } else if (gmem && gmemMinDraws_ != 0) {
            kind = render::tuneKeyOf(pass);
            ordinal = ordinals_[kind]++;
            const uint32_t peak = queue_.peakDraws(kind, ordinal), last = queue_.lastDraws(kind, ordinal);
            if (peak != 0 && peak < gmemMinDraws_ / 2) {
                gmem = false;
                gmemWhy_ = "its like weighed " + std::to_string(peak) + " at most lately (draws, fetching ones weighted)";
            } else if (last >= gmemMinDraws_ && !(gmemOff_ & kGmemAlwaysDual)) {
            } else {
                dual = true;
            }
        } else if (gmem && tuning_) {
            kind = render::tuneKeyOf(pass);
            ordinal = ordinals_[kind]++;
            const uint32_t last = queue_.lastDraws(kind, ordinal);
            const uint32_t cls = last <= 1 ? 0 : last < 16 ? 1 : last < 64 ? 2 : last < 128 ? 3 : 4;
            tuneKey = (kind * 0x100000001b3ull ^ (uint64_t(ordinal) << 8 | cls)) | 1;
            gmem = queue_.preferGmem(tuneKey);
        }
        if (gmem && kind != 0 && !a640Retile && !(gmemOff_ & (kGmemEveryAttachment | kGmemNoLikely))) {
            uint32_t likely = queue_.likelyTouched(kind, ordinal), attached = 0;
            for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                const Texture* t = i == 0 ? pass.color0 : pass.more[i - 1].texture;
                if (t == nullptr) continue;
                attached |= 1u << i;
                if ((i == 0 ? pass.load : pass.more[i - 1].load) == LoadAction::kClear) likely |= 1u << i;
            }
            likely |= needs;
            render::GmemPlan narrow;
            std::string unused;
            if ((attached & ~likely) != 0 && render::gmemPlan(pass, &narrow, &unused, likely)) plan = narrow;
            if ((canSwitchFetchToSysmem || compareLargeColorPass) && plan.unplanned) dual = true;
        }
    }
    auto aliasesColor0 = [&]() {
        if (pass.color0 == nullptr) return true;
        const Buffer* buf = pass.color0->buffer().get();
        for (const Bindings* b : {vsb, fsb}) {
            for (const Texture* t : b->textures) {
                if (t != nullptr && t->buffer().get() == buf) return true;
            }
        }
        for (uint32_t j = 1; j < kMaxColorOutputs; j++) {
            if (pass.more[j - 1].texture == pass.color0) return true;
        }
        return false;
    };
    render::Quad quad;
    const bool replacesFirst = a6xx::dropCovered.load() && !joins && !profileDraws_ && needs == 1u &&
                               (pass.load == LoadAction::kClear || pass.load == LoadAction::kLoad) &&
                               render::replacesTarget(program, pass, d, *vsb, &quad) && !aliasesColor0();
    Piece passTable;
    pm4::Stream head, headSys;
    pm4::Stream& body = drawBody_;
    pm4::Stream& bodySys = drawBodySys_;
    body.clear();
    bodySys.clear();
    const uint32_t skipFirst = replacesFirst ? 1u : 0u;
    if (!joins) {
        if (!piece(render::kTableBytes, &passTable, &why)) {
            return fail(std::string("no memory for the pass's table: ") + why);
        }
        if (gmem) {
            for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                if ((skipFirst >> i) & 1) continue;
                const Texture* t = i == 0 ? pass.color0 : pass.more[i - 1].texture;
                const LoadAction la = i == 0 ? pass.load : pass.more[i - 1].load;
                const double* cc = i == 0 ? pass.clearColor : pass.more[i - 1].clearColor;
                if (t != nullptr && la == LoadAction::kClear && render::gmemClearWords(t->info(), cc, gmemClearWords_[i])) gmemClears_ |= 1u << i;
            }
        }
        if (!render::encodeBegin(head, pass, passTable.gpuAddress(), passTable.contents(), &why, options, gmemClears_ | skipFirst) ||
            (dual && !render::encodeBegin(headSys, pass, passTable.gpuAddress(), passTable.contents(), &why, options, skipFirst))) {
            gmemClears_ = 0;
            return refuseWork(why);
        }
    }
    const bool trackSplit = gmem && a640Retile && !gmemOff_ && a6xx::a640SplitAux.load() &&
                            pass.more[0].texture != nullptr && options.gmemLoad && options.gmemBinningStage == 0;
    const bool prefixBoundary = joins && trackSplit &&
                                (needs & ~1u) && !((open_->read | open_->written) & ~1u);
    const bool suffixBoundary = joins && trackSplit && !(needs & ~1u) &&
                                ((open_->read | open_->written) & ~1u) && open_->suffixWords == 0;
    const bool boundary = prefixBoundary || suffixBoundary;
    const bool replaces = a6xx::dropCovered.load() && joins && !boundary && !profileDraws_ && needs == 1u && open_->draws != 0 && !open_->sideEffects &&
                          open_->read == 0 && (open_->written & ~1u) == 0 && open_->prefixWords == 0 && open_->suffixWords == 0 &&
                          render::replacesTarget(program, pass, d, *vsb, &quad) && !aliasesColor0();
    render::Options encodeOptions = options;
    std::vector<uint8_t>& staticKey = drawStaticKey_;
    staticKey.clear();
    if (options.dedupRegs) {
        staticKey.reserve(2 * sizeof(void*) + 2 * sizeof(uint64_t) + 3 * sizeof(uint32_t) + sizeof program.blend + sizeof program.moreBlend + sizeof encodeOptions);
        const void* ptrs[2] = {program.vs.k.words, program.fs.k.words};
        const uint64_t addresses[2] = {vsProgram, fsProgram};
        const uint32_t sizes[3] = {program.vs.k.numWords, program.fs.k.numWords, program.samples};
        auto add = [&](const void* p, size_t n) { staticKey.insert(staticKey.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
        add(ptrs, sizeof ptrs);
        add(addresses, sizeof addresses);
        add(sizes, sizeof sizes);
        add(&program.blend, sizeof program.blend);
        add(program.moreBlend, sizeof program.moreBlend);
        add(&encodeOptions, sizeof encodeOptions);
        if (joins && !boundary && !replaces && !open_->staticKey.empty() && open_->staticKey == staticKey) {
            encodeOptions.zsNone = encodeOptions.mrt = encodeOptions.msaaOff = encodeOptions.renderCntl = encodeOptions.lrzOff = false;
            encodeOptions.vpc = encodeOptions.fsInputs = encodeOptions.fsOutputs = false;
        }
        if (joins && !boundary && !replaces && open_->preloaded[0] != 0 && !a6xx::programPreloadEvery.load()) {
            const uint8_t changed = uint8_t((open_->preloaded[0] != vsProgram ? 1u : 0u) | (open_->preloaded[1] != fsProgram ? 2u : 0u));
            if (changed == 0 || a6xx::programPreloadChanged.load()) {
                encodeOptions.programPreload = false;
                encodeOptions.stagePreload = changed;
            }
        }
    }
    if (gmemOff_ & kGmemFetchBarrier) encodeOptions.fbReadOrdered = false;
    if (gmemOff_ & kGmemSysmemUnordered) encodeOptions.fbReadOrderedSysmem = false;
    if (gmem && (gmemOff_ & (kGmemFetchNoBarrier | kGmemOrderAll))) encodeOptions.fbReadBarrier = false;
    if (gmem && (gmemOff_ & kGmemOrderAll)) encodeOptions.fbReadOrderAll = true;
    if (gmem && (gmemOff_ & kGmemHeavyBarrier)) encodeOptions.fbReadBarrierLight = false;
    const bool afterFetch = joins && open_->lastFetched;
    if (gmem && (options.gmemBinning || gmemBinning_) && queue_.binningOk() && options.gmemBinningStage < 3) encodeOptions.visCullUse = true;
    encodeOptions.drawStateGroups = gmem && encodeOptions.visCullUse && options.gmemBinningStage == 0 && a6xx::drawStateGroups.load();
    if (!render::encodeInPass(body, program, pass, d, *vsb, *fsb, vsProgram, fsProgram, table.gpuAddress(), table.contents(), &why, encodeOptions,
                              gmem ? &plan : nullptr, afterFetch)) {
        gmemClears_ = 0;
        return refuseWork(why);
    }
    if (dual) {
        Piece sysTable = table;
        if (reads && !piece(render::kTableBytes, &sysTable, &why)) {
            gmemClears_ = 0;
            return fail(std::string("no memory for the draw's table: ") + why);
        }
        render::Options sysOptions = encodeOptions;
        sysOptions.visCullUse = options.visCullUse;
        sysOptions.drawStateGroups = false;
        sysOptions.fbReadBarrier = options.fbReadBarrier;
        sysOptions.fbReadOrderAll = false;
        sysOptions.fbReadBarrierLight = options.fbReadBarrierLight;
        if (!render::encodeInPass(bodySys, program, pass, d, *vsb, *fsb, vsProgram, fsProgram, sysTable.gpuAddress(), sysTable.contents(), &why,
                                  sysOptions, nullptr, joins && open_->lastFetched)) {
            gmemClears_ = 0;
            return refuseWork(why);
        }
    }
    if (!joins) {
        {
            const Texture* first = pass.color0 != nullptr ? pass.color0 : pass.depth;
            stampStart(kPassDraw, first ? first->width() : 0, first ? first->height() : 0,
                       compareLargeColorPass || (canSwitchFetchToSysmem && a6xx::a640FetchAuto.load() && !a6xx::a640FetchSysmem.load()));
            if (auto* timing = activePassTime()) {
                timing->tuneKey = tuneKey;
                if (!gmem) {
                    timing->sysmemWhy = !(a6xx::tiledRenderingEnabled() && options.gmem && gmem_) ? std::string(a6xx::tiledRenderingEnabled() ? "GMEM off (metal_gmem=1 turns it on)" : "A640: sysmem only (GMEM/binning disabled)")
                                                 : tuneKey != 0           ? std::string("the queue measured such passes cheaper in sysmem")
                                                 : gmemWhy_.empty()       ? std::string("not said")
                                                                          : gmemWhy_;
                }
            }
        }
        open_ = takePass();
        open_->pass = pass;
        open_->options = options;
        open_->table = passTable.gpuAddress();
        const uint32_t headSkips = (gmem ? gmemClears_ : 0u) | skipFirst;
        if (dual) {
            appendDeduped(open_->sysStream, headSys, open_->regs);
            noteClearBlits(pass, open_->sysStream, 0, skipFirst, 1);
            open_->headGmem = std::move(head);
            noteClearBlits(pass, open_->headGmem, 0, headSkips, 2);
        } else {
            const size_t from = stream_.size();
            if (options.dedupRegs) {
                appendDeduped(stream_, head, open_->regs);
            } else {
                appendStream(stream_, head);
            }
            noteClearBlits(pass, stream_, from, headSkips, 0);
        }
        open_->drawsAt = stream_.size();
        open_->sysDrawsAt = open_->sysStream.size();
        open_->dual = dual;
        open_->canSwitchFetchToSysmem = canSwitchFetchToSysmem;
        open_->compareLargeColorPass = compareLargeColorPass;
        open_->gmem = gmem;
        open_->plan = plan;
        for (auto& area : open_->attachmentArea) area[0] = area[1] = ~0u;
        open_->clears = gmemClears_;
        memcpy(open_->clearWords, gmemClearWords_, sizeof open_->clearWords);
        gmemClears_ = 0;
        open_->kind = kind;
        open_->ordinal = ordinal;
        open_->replacedColor0 = replacesFirst;
        if (replacesFirst) {
            quads_.push_back(quad);
            if (pass.load == LoadAction::kClear) counts_.clearsDropped++;
        }
        useAttachments(pass);
        counts_.passes++;
    }
    if (open_->gmem || (open_->kind != 0 && a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId)) {
        uint32_t a[4];
        bool hasArea = true;
        if (options.viewportScissor) {
            hasArea = render::drawArea(pass, d, a);
        } else {
            const auto [width, height] = render::windowOf(pass);
            a[0] = a[1] = 0;
            a[2] = width - 1;
            a[3] = height - 1;
        }
        if (hasArea) {
            auto extend = [&a](uint32_t* bounds) {
                bounds[0] = std::min(bounds[0], a[0]);
                bounds[1] = std::min(bounds[1], a[1]);
                bounds[2] = std::max(bounds[2], a[2]);
                bounds[3] = std::max(bounds[3], a[3]);
            };
            extend(open_->area);
            if (a640Retile) {
                for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                    if ((needs >> i) & 1) extend(open_->attachmentArea[i]);
                }
            }
        }
    }
    if (replaces) {
        dropDraws();
        open_->replacedColor0 = true;
        quads_.push_back(quad);
    }
    if (!render::onlyColours(program, d)) open_->sideEffects = true;
    open_->written |= writes;
    open_->read |= reads;
    if (trackSplit && !open_->colorBufferRead) {
        const Buffer* color = pass.color0->buffer().get();
        const auto readsColor = [color](const Binding& binding) { return binding.buffer == color; };
        open_->colorBufferRead = d.indexBuffer == color || d.indirect == color ||
            std::any_of(vsb->buffers.begin(), vsb->buffers.end(), readsColor) ||
            std::any_of(fsb->buffers.begin(), fsb->buffers.end(), readsColor);
    }
    if (prefixBoundary) {
        open_->prefixDraws = open_->draws;
        open_->prefixWords = open_->bodies.size();
        open_->prefixFetchDescriptors = open_->fetchDescriptors.size();
        open_->bodyRegs.clear();
    }
    if (suffixBoundary) {
        open_->suffixDraws = open_->draws;
        open_->suffixWords = open_->bodies.size();
        open_->suffixFetchDescriptors = open_->fetchDescriptors.size();
        open_->bodyRegs.clear();
    } else if (joins && trackSplit && (needs & ~1u)) {
        open_->suffixWords = 0;
    }
    if (open_->gmem && a640Retile && reads) {
        for (const Stage* stage : {&program.vs, &program.fs}) {
            const uint32_t start = stage == &program.vs ? render::kVsTexConstAt : render::kFsTexConstAt;
            for (uint32_t i = 0; i < kMaxTextureSlots && i < stage->k.numTextureSlots; i++) {
                const auto& slot = stage->k.textures[i];
                if (slot.kind == kTexSampled && slot.fbTarget != 0)
                    open_->fetchDescriptors.push_back({table.contents() + start + i * sizeof(a6xx::TexConst), slot.fbTarget - 1u});
            }
        }
    }
    open_->lastFetched = program.fs.fbRead != 0;
    open_->drawStates = open_->drawStates || encodeOptions.drawStateGroups;
    open_->fetches += program.fs.fbRead != 0 ? 1 : 0;
    {
        bool blended = (writes & 1u) != 0 && program.blend.enabled;
        for (uint32_t i = 1; !blended && i < kMaxColorOutputs; i++) {
            if (((writes >> i) & 1u) != 0 && program.moreBlend[i - 1].enabled) blended = true;
        }
        if (blended) open_->blends++;
    }
    open_->draws++;
    pm4::Stream& into = open_->gmem ? open_->bodies : stream_;
    const bool listed = profileDraws_ && drawsProfiled_.size() < kMaxProfiledDraws;
    const bool timed = listed;
    if (listed) {
        DrawTime dt{program.name != nullptr ? program.name : "?", 0};
        dt.name += " fs:" + std::to_string(program.fs.k.numWords) + "w v:" + std::to_string(d.vertexCount) + (program.blend.enabled ? " blend" : "");
        char attachments[48];
        snprintf(attachments, sizeof attachments, " fb-read:%#x mrt-write:%#x", reads, writes);
        dt.name += attachments;
        for (size_t i = 0; i < fsBindings.textures.size(); i++) {
            const Texture* t = fsBindings.textures[i];
            if (t == nullptr || ((fsBindings.nullMask >> i) & 1)) continue;
            dt.name += " " + std::to_string(i) + ":" + std::to_string(t->width()) + "x" + std::to_string(t->height()) + "/" + t->info().name +
                       (t->levels() > 1 ? "/" + std::to_string(t->levels()) + "levels" : std::string());
        }
        for (size_t i = 0; i < fsBindings.samplers.size(); i++) {
            const Sampler* sm = fsBindings.samplers[i];
            if (sm == nullptr) continue;
            char w[40];
            snprintf(w, sizeof w, " s%zu:%x", i, sm->words[0]);
            dt.name += w;
        }
        dt.pass = passStamped_ ? uint32_t(profiled_.size() - 1) : ~0u;
        render::drawArea(pass, d, dt.area);
        if (timed) dt.slot = int32_t(timedDraws_++);
        dt.inBin = open_->gmem;
        drawsProfiled_.push_back(dt);
        if (timed) drawStamp(uint32_t(2 * dt.slot), &into);
    }
    if (options.dedupRegs && open_->options.dedupRegs) {
        size_t at = ~size_t(0), sysAt = ~size_t(0);
        bool forgot = appendDeduped(into, body, open_->gmem ? open_->bodyRegs : open_->regs, &at);
        if (open_->dual) forgot = appendDeduped(open_->sysStream, bodySys, open_->regs, &sysAt) || forgot;
        const bool aliases = aliasesColor0();
        if (aliases) open_->placed.clear();
        placeDraw(program, pass, d, *vsb, writes, needs == 1u && !aliases, at, sysAt);
        if (forgot) {
            open_->staticKey.clear();
            open_->preloaded[0] = open_->preloaded[1] = 0;
        } else {
            open_->staticKey.swap(staticKey);
            open_->preloaded[0] = vsProgram;
            open_->preloaded[1] = fsProgram;
        }
    } else {
        appendStream(into, body);
        if (open_->dual) appendStream(open_->sysStream, bodySys);
    }
    if (timed) drawStamp(uint32_t(2 * (timedDraws_ - 1) + 1), &into);
    counts_.draws++;
    if (auto* timing = activePassTime()) timing->draws++;
    for (const auto& [b, writes] : {std::pair<const Bindings*, bool>{vsb, program.vs.k.numSsbos != 0}, {fsb, program.fs.k.numSsbos != 0}}) {
        for (const Binding& x : b->buffers) {
            if (x.buffer != nullptr) {
                use(*x.buffer, writes);
            }
        }
    }
    if (d.indexBuffer != nullptr) {
        use(*d.indexBuffer, false);
    }
    if (d.indirect != nullptr) {
        use(*d.indirect, false);
    }
    if (d.visibilityMode != 0 && d.visibility != nullptr) {
        use(*d.visibility, true);
    }
    for (const Bindings* b : {vsb, fsb}) {
        for (const Texture* t : b->textures) {
            if (t != nullptr) {
                use(*t->buffer(), false);
                keep(t->buffer());
            }
        }
    }
    return true;
}

bool CommandBuffer::blit(const Texture& src, uint32_t srcLevel, render::BlitRect s, const Texture& dst, uint32_t dstLevel, render::BlitRect d, bool linear,
                         const render::Options& options) {
    if (src.staging() != nullptr || dst.staging() != nullptr) {
        const bool ok = blitInto(src.staging() != nullptr ? *src.staging() : src, srcLevel, s, dst.staging() != nullptr ? *dst.staging() : dst, dstLevel, d,
                                 linear, options);
        if (ok && dst.staging() != nullptr) dst.markStale();
        return ok;
    }
    return blitInto(src, srcLevel, s, dst, dstLevel, d, linear, options);
}

bool CommandBuffer::freshen(const Bindings& b, const render::Options& options) {
    for (const Texture* t : b.textures) {
        if (t == nullptr || t->staging() == nullptr || !t->takeStale()) continue;
        const render::BlitRect all{0, 0, t->width(), t->height()};
        if (!blitInto(*t->staging(), 0, all, *t, 0, all, false, options)) {
            t->markStale();
            return false;
        }
    }
    return true;
}

bool CommandBuffer::blitInto(const Texture& src, uint32_t srcLevel, render::BlitRect s, const Texture& dst, uint32_t dstLevel, render::BlitRect d, bool linear,
                             const render::Options& options) {
    if (status_ > kEnqueued) {
        return fail("blit after commit");
    }
    if (options.rotate2d == 0 && s.x == d.x && s.y == d.y && s.w == d.w && s.h == d.h &&
        s.w != 0 && s.h != 0 && srcLevel < src.levels() && dstLevel < dst.levels()) {
        const TextureLevel from = src.level(srcLevel), to = dst.level(dstLevel);
        const bool sameRows = &src == &dst ? srcLevel == dstLevel :
            src.type() == TextureType::k2D && dst.type() == TextureType::k2D &&
            !src.compressed() && !dst.compressed() && !src.info().depth &&
            src.format() == dst.format() && src.buffer() == dst.buffer() && from.pitch == to.pitch &&
            src.levelAddress(srcLevel) == dst.levelAddress(dstLevel);
        if (sameRows && uint64_t(s.x) + s.w <= std::min(from.width, to.width) &&
            uint64_t(s.y) + s.h <= std::min(from.height, to.height)) return true;
    }
    closePass();
    std::string why;
    if (&src == &dst && srcLevel == dstLevel && s.x < d.x + d.w && d.x < s.x + s.w && s.y < d.y + d.h && d.y < s.y + s.h) {
        const TextureLevel L = src.level(srcLevel);
        if (uint64_t(s.x) + s.w > L.width || uint64_t(s.y) + s.h > L.height || uint64_t(d.x) + d.w > L.width || uint64_t(d.y) + d.h > L.height) {
            return fail("a copy within one level whose rectangles fall outside it");
        }
        if (s.x == d.x && s.y == d.y && s.w == d.w && s.h == d.h) {
            return true;
        }
        TextureDesc between;
        between.format = src.format();
        between.width = s.w;
        between.height = s.h;
        std::shared_ptr<Texture> t = Texture::make(queue_.gpu(), between, &why);
        if (t == nullptr) {
            return fail("no texture to copy an overlapping rectangle through: " + why);
        }
        keep(t->buffer());
        return blit(src, srcLevel, s, *t, 0, render::BlitRect{0, 0, s.w, s.h}, false, options) &&
               blit(*t, 0, render::BlitRect{0, 0, s.w, s.h}, dst, dstLevel, d, linear, options);
    }
    Piece table;
    if (!piece(render::kTableBytes, &table, &why)) {
        return fail(std::string("no memory for the copy's table: ") + why);
    }
    pm4::Stream added;
    if (!render::encodeBlit(added, src, srcLevel, s, dst, dstLevel, d, linear, table.gpuAddress(), table.contents(), &why, options)) {
        return refuseWork(why);
    }
    counts_.copies++;
    stampStart(kPassCopy, d.w, d.h);
    appendStream(stream_, added);
    stampEnd();
    use(*src.buffer(), false);
    use(*dst.buffer(), true);
    keep(src.buffer());
    keep(dst.buffer());
    return true;
}

bool CommandBuffer::generateMipmaps(const Texture& t, const render::Options& options) {
    const bool layered = t.type() == TextureType::k2DArray || t.type() == TextureType::kCube || t.type() == TextureType::kCubeArray;
    if (layered && t.depth() > 1 && t.levels() > 1) {
        std::shared_ptr<Texture> self = Texture::byResourceId(t.resourceId());
        if (self == nullptr) return fail("generateMipmaps of a texture the registry does not know");
        for (uint32_t z = 0; z < t.depth(); z++) {
            for (uint32_t l = 1; l < t.levels(); l++) {
                std::string why;
                std::shared_ptr<Texture> a = Texture::view(self, t.format(), TextureType::k2D, l - 1, 1, z, 1, &why);
                std::shared_ptr<Texture> b = a != nullptr ? Texture::view(self, t.format(), TextureType::k2D, l, 1, z, 1, &why) : nullptr;
                if (b == nullptr) return fail("generateMipmaps of slice " + std::to_string(z) + ": " + why);
                keepAlive(a);
                keepAlive(b);
                if (!blit(*a, 0, render::BlitRect{0, 0, a->width(), a->height()}, *b, 0, render::BlitRect{0, 0, b->width(), b->height()}, true, options)) {
                    return false;
                }
            }
        }
        return true;
    }
    for (uint32_t l = 1; l < t.levels(); l++) {
        const TextureLevel a = t.level(l - 1), b = t.level(l);
        if (!blit(t, l - 1, render::BlitRect{0, 0, a.width, a.height}, t, l, render::BlitRect{0, 0, b.width, b.height}, true, options)) {
            return false;
        }
    }
    return true;
}

void CommandBuffer::useAttachments(const RenderPass& pass) {
    for (const Texture* t : {pass.color0, pass.depth}) {
        if (t == nullptr) continue;
        use(*t->buffer(), true);
        keep(t->buffer());
    }
    for (const ColorAttachment& a : pass.more) {
        if (a.texture == nullptr) continue;
        use(*a.texture->buffer(), true);
        keep(a.texture->buffer());
    }
}

bool CommandBuffer::append(CommandBuffer& other) {
    if (status_ > kEnqueued || other.status_ > kEnqueued) {
        return fail("append after commit");
    }
    if (!other.error_.empty()) {
        return fail(other.error_);
    }
    closePass();
    other.closePass();
    appendStream(stream_, other.stream_);
    other.stream_ = pm4::Stream{};
    uses_.insert(uses_.end(), other.uses_.begin(), other.uses_.end());
    kept_.merge(other.kept_);
    keptAny_.merge(other.keptAny_);
    other.uses_.clear();
    other.kept_.clear();
    other.keptAny_.clear();
    counts_.passes += other.counts_.passes;
    counts_.draws += other.counts_.draws;
    counts_.dispatches += other.counts_.dispatches;
    counts_.copies += other.counts_.copies;
    counts_.clears += other.counts_.clears;
    counts_.gmemPasses += other.counts_.gmemPasses;
    counts_.binnedPasses += other.counts_.binnedPasses;
    counts_.tiles += other.counts_.tiles;
    counts_.clearsDropped += other.counts_.clearsDropped;
    counts_.drawsDropped += other.counts_.drawsDropped;
    quads_.insert(quads_.end(), other.quads_.begin(), other.quads_.end());
    other.quads_.clear();
    covered_.insert(covered_.end(), other.covered_.begin(), other.covered_.end());
    other.covered_.clear();
    other.counts_ = Counts{};
    return true;
}

void CommandBuffer::placeDraw(const Program& program, const RenderPass& pass, const Draw& d, const Bindings& vsBindings, uint32_t writes, bool alone,
                              size_t at, size_t sysAt) {
    constexpr uint64_t kWorthPixels = 128 * 128;
    constexpr size_t kChecked = 8;
    if (!a6xx::dropCovered.load() || pass.color0 == nullptr || pass.depth != nullptr || pass.stencil != nullptr) return;
    uint32_t area[4];
    if (!render::drawArea(pass, d, area)) return;
    render::Quad quad;
    uint32_t inside[4];
    const auto pixels = [](const uint32_t a[4]) { return uint64_t(a[2] - a[0] + 1) * (a[3] - a[1] + 1); };
    if (alone && !open_->placed.empty() && pixels(area) >= kWorthPixels && render::opaqueQuad(program, pass, d, vsBindings, &quad) && render::quadInside(quad, area, inside) &&
        pixels(inside) >= kWorthPixels) {
        const auto hide = [](pm4::Stream& stream, size_t where) {
            if (where == ~size_t(0)) return;
            const pm4::Header h = pm4::decode(stream.words()[where]);
            stream.put(where, pm4::type7(pm4::kNop, h.count));
        };
        bool used = false;
        size_t kept = 0;
        for (auto& p : open_->placed) {
            if (p.quad.matrix != nullptr && !p.around) {
                render::quadAround(p.quad, p.area, p.area);
                p.around = true;
            }
            if (p.area[0] >= inside[0] && p.area[1] >= inside[1] && p.area[2] <= inside[2] && p.area[3] <= inside[3]) {
                hide(open_->gmem ? open_->bodies : stream_, p.at);
                if (open_->dual) hide(open_->sysStream, p.sysAt);
                counts_.drawsDropped++;
                counts_.pixelsDropped += pixels(p.area);
                if (p.quad.matrix != nullptr && covered_.size() < kChecked) covered_.push_back({p.quad, {p.whole[0], p.whole[1], p.whole[2], p.whole[3]}, {inside[0], inside[1], inside[2], inside[3]}, false});
                used = true;
                continue;
            }
            open_->placed[kept++] = p;
        }
        open_->placed.resize(kept);
        if (used && covered_.size() < kChecked) covered_.push_back({quad, {area[0], area[1], area[2], area[3]}, {inside[0], inside[1], inside[2], inside[3]}, true});
    }
    if ((writes & ~1u) != 0 || at == ~size_t(0) || (open_->dual && sysAt == ~size_t(0)) || !render::onlyColours(program, d)) return;
    OpenPass::Placed p;
    p.at = at, p.sysAt = sysAt;
    for (uint32_t i = 0; i < 4; i++) p.area[i] = p.whole[i] = area[i];
    if (!render::quadOf(program, pass, d, vsBindings, &p.quad)) p.quad = render::Quad{};
    open_->placed.push_back(p);
}

void CommandBuffer::dropDraws() {
    open_->placed.clear();
    if (open_->gmem) {
        open_->bodies.clear();
        open_->bodyRegs.clear();
    } else {
        stream_.trim(open_->drawsAt);
        open_->regs.clear();
    }
    if (open_->dual) {
        open_->sysStream.trim(open_->sysDrawsAt);
        open_->regs.clear();
    }
    open_->staticKey.clear();
    open_->preloaded[0] = open_->preloaded[1] = 0;
    open_->fetchDescriptors.clear();
    open_->lastFetched = false;
    counts_.drawsDropped += open_->draws;
    open_->draws = open_->fetches = open_->blends = 0;
}

void CommandBuffer::checkQuads() {
    static std::atomic<uint64_t> dropped{0}, told{0}, pixels{0};
    for (const render::Quad& quad : quads_) {
        if (render::quadCovers(quad)) continue;
        if (a6xx::dropCovered.exchange(false)) {
            fprintf(stderr, "hakios-metal: a quad's vertices changed between its draw and the commit: covered draws are kept from here on\n");
        }
        break;
    }
    quads_.clear();
    for (const Covered& c : covered_) {
        uint32_t now[4];
        const bool same = c.above ? render::quadInside(c.quad, c.area, now) && now[0] <= c.inside[0] && now[1] <= c.inside[1] && now[2] >= c.inside[2] && now[3] >= c.inside[3]
                                  : (render::quadAround(c.quad, c.area, now), now[0] >= c.inside[0] && now[1] >= c.inside[1] && now[2] <= c.inside[2] && now[3] <= c.inside[3]);
        if (same) continue;
        if (a6xx::dropCovered.exchange(false)) {
            fprintf(stderr, "hakios-metal: a quad's vertices changed between its draw and the commit: covered draws are kept from here on\n");
        }
        break;
    }
    covered_.clear();
    if (counts_.drawsDropped == 0) return;
    const uint64_t total = dropped += counts_.drawsDropped, area = pixels += counts_.pixelsDropped;
    uint64_t next = told.load();
    if ((next == 0 || total >= next) && told.compare_exchange_strong(next, total + 10000)) {
        fprintf(stderr, "hakios-metal: %llu draws left out under an opaque one, %llu million pixels of those over a part of the target\n",
                static_cast<unsigned long long>(total), static_cast<unsigned long long>(area / 1000000));
    }
}

void CommandBuffer::closePass() {
    if (open_ == nullptr) {
        return;
    }
    const uint32_t weight = gmemWeight(open_->draws, open_->fetches);
    const bool a640 = a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId;
    uint32_t keptBytes = 0, discardedBytes = 0;
    for (uint32_t i = 0; a640 && i < kMaxColorOutputs; i++) {
        const render::Attachment a = render::attachmentOf(open_->pass, i);
        if (a.texture == nullptr || (((open_->written | open_->read) >> i) & 1) == 0) continue;
        const StoreAction sa = i == 0 ? open_->pass.store : open_->pass.more[i - 1].store;
        (sa == StoreAction::kDontCare && !open_->goesOn && !open_->continued ? discardedBytes : keptBytes) += a.texture->info().bytesPerPixel;
    }
    const bool discards = a640 && open_->missed == 0 && discardedBytes != 0 && discardedBytes >= keptBytes;
    uint32_t gmemClearsDropped = 0;
    if (open_->gmem && open_->clears != 0 && !(gmemOff_ & kGmemEveryAttachment)) {
        if (open_->replacedColor0 && (open_->clears & 1u) != 0) {
            open_->clears &= ~1u;
            gmemClearsDropped++;
        }
        if (!open_->goesOn && !open_->continued) {
            const uint32_t active = open_->written | open_->read | open_->missed;
            for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                if (!((open_->clears >> i) & 1) || ((active >> i) & 1)) continue;
                const StoreAction sa = i == 0 ? open_->pass.store : open_->pass.more[i - 1].store;
                if (sa != StoreAction::kDontCare) continue;
                const Texture* t = render::attachmentOf(open_->pass, i).texture;
                bool shared = open_->pass.depth == t || open_->pass.stencil == t;
                for (uint32_t j = 0; j < kMaxColorOutputs && !shared; j++) {
                    if (j == i) continue;
                    const render::Attachment o = render::attachmentOf(open_->pass, j);
                    const StoreAction osa = j == 0 ? open_->pass.store : open_->pass.more[j - 1].store;
                    if (o.texture == t && (((active >> j) & 1) || osa != StoreAction::kDontCare)) shared = true;
                }
                if (!shared) {
                    open_->clears &= ~(1u << i);
                    gmemClearsDropped++;
                }
            }
        }
    }
    const bool a640Retile = a640 && gmemRetile_;
    render::GmemPlan plan = open_->plan;
    const auto [W, H] = render::windowOf(open_->pass);
    bool retiled = false;
    if (open_->gmem) {
        const uint32_t touched = (gmemOff_ & kGmemEveryAttachment) ? ~0u : (open_->written | open_->read | open_->clears);
        const bool shared = !(gmemOff_ & kGmemNoShare) && render::gmemShare(&plan, touched);
        if (open_->area[0] <= open_->area[2] && open_->area[1] <= open_->area[3] && !(gmemOff_ & kGmemWholeArea) && open_->clears == 0) {
            render::gmemTiles(&plan, open_->area);
        } else if (shared) {
            const uint32_t whole[4] = {0, 0, W - 1, H - 1};
            render::gmemTiles(&plan, whole);
        }
        if (a640Retile) {
            const uint32_t before = plan.tiles();
            if (shared && touched != 0) {
                render::GmemPlan packed;
                if (render::gmemPlan(open_->pass, &packed, nullptr, touched) &&
                    render::gmemTiles(&packed, plan.area) && packed.tiles() < plan.tiles())
                    plan = packed;
            }
            render::gmemRetile(&plan);
            retiled = plan.tiles() < before;
        }
    }
    const bool fullscreenFits = a640 && open_->missed == 0 && open_->gmem &&
                                uint64_t(W) * H >= 1920u * 1080u && plan.tiles() <= 24 &&
                                (open_->draws > 2 || (open_->draws >= 2 && open_->blends >= 1));
    if (open_->kind != 0) queue_.noteDraws(open_->kind, open_->ordinal, weight);
    if (open_->kind != 0 && (open_->gmem || a640)) queue_.noteTouched(open_->kind, open_->ordinal, open_->written | open_->read | open_->clears | open_->missed);
    const bool enoughDraws = weight >= gmemMinDraws_ && (!a640 || open_->draws > 2);
    const bool gmemWorth = enoughDraws || discards || fullscreenFits;
    PassTime* timing = activePassTime();
    if (timing != nullptr) {
        for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
            if (render::attachmentOf(open_->pass, i).texture != nullptr) timing->attached |= 1u << i;
        }
        timing->touched = uint8_t(open_->written | open_->read);
        timing->fetch = uint8_t(open_->read);
    }
    const uint64_t areaPixels = uint64_t(plan.area[2] + 1 - plan.area[0]) * (plan.area[3] + 1 - plan.area[1]);
    const bool fullArea = areaPixels * 4 >= uint64_t(W) * H * 3 && areaPixels >= 1920u * 1080u;
    const bool largeColorTrial = open_->compareLargeColorPass && fullArea && plan.tiles() >= 12 && gmemWorth &&
        ((open_->read | open_->written | open_->clears) & ~1u) == 0;
    bool sysmemFetch = false, measuredFetch = false;
    if (open_->dual || (open_->gmem && (open_->canSwitchFetchToSysmem || open_->compareLargeColorPass))) {
        const bool fetchCandidate = enoughDraws && open_->canSwitchFetchToSysmem && (open_->read & ~1u) != 0 &&
            fullArea &&
            plan.tiles() >= 32 && (plan.tiles() >= 60 || uint64_t(open_->draws) * plan.tiles() >= 1500);
        const bool discardTrial = !enoughDraws && discards && plan.tiles() >= 32 &&
            (open_->read != 0 || plan.tiles() >= 48);
        const bool manyBinsTrial = open_->canSwitchFetchToSysmem && fullArea &&
            ((plan.tiles() >= 60 && (enoughDraws || discards)) ||
             (enoughDraws && (open_->read & ~1u) != 0 && plan.tiles() >= 48));
        sysmemFetch = fetchCandidate && a6xx::a640FetchSysmem.load();
        if ((fetchCandidate || discardTrial || manyBinsTrial || largeColorTrial) &&
            !sysmemFetch && timing != nullptr && a6xx::a640FetchAuto.load()) {
            uint64_t key = open_->kind ^ 0x4136343046455443ull;
            const auto mix = [&key](uint32_t value) { key = (key ^ value) * 0x100000001b3ull; };
            mix(open_->ordinal);
            const auto width = [](uint32_t v) { uint32_t n = 0; for (; v != 0; v >>= 1) n++; return n; };
            mix(std::min<uint32_t>(width(open_->draws), 6));
            mix(plan.binW);
            mix(plan.binH);
            mix((open_->options.gmemBinning || gmemBinning_) && queue_.binningOk());
            mix(open_->written);
            mix(open_->read);
            for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
                const auto attachment = render::attachmentOf(open_->pass, i);
                if (attachment.texture != nullptr)
                    mix(uint32_t(attachment.load) | (uint32_t(attachment.store) << 8));
            }
            timing->tuneKey = key | 1;
            fetchTuning_ = true;
            measuredFetch = true;
            sysmemFetch = !queue_.preferGmem(timing->tuneKey, true);
        }
    }
    if (open_->kind != 0 && a640)
        queue_.noteRecording(open_->kind, open_->ordinal, gmemMinDraws_, open_->draws, weight, discards || fullscreenFits,
                             open_->read != 0, measuredFetch && gmemWorth && !open_->goesOn ? timing->tuneKey : 0);
    if (open_->dual) {
        const size_t base = stream_.size();
        if (gmemWorth && !sysmemFetch) {
            appendStream(stream_, open_->headGmem);
            moveClearBlits(2, base);
        } else {
            appendStream(stream_, open_->sysStream);
            moveClearBlits(1, base);
            open_->gmem = false;
            if (timing != nullptr) {
                if (sysmemFetch) {
                    timing->sysmemWhy = (largeColorTrial ? "A640 large pass auto: " :
                                        measuredFetch ? "A640 fullscreen fetch auto: " : "A640 fullscreen fetch: ") +
                                       std::to_string(open_->draws) +
                                       " draws x " + std::to_string(plan.tiles()) + " GMEM bins";
                } else {
                    timing->sysmemWhy = std::to_string(open_->draws) + " draws" +
                        (open_->fetches ? " (" + std::to_string(open_->fetches) + " fetching, weighing " + std::to_string(weight) + ")" : "") +
                        (a640 && open_->draws <= 2 ? ", A640 tile overhead guard (at most 2 draws)" :
                            ", fewer than metal_gmem_draws=" + std::to_string(gmemMinDraws_));
                }
            }
        }
        open_->dual = false;
    }
    if (open_->gmem && open_->bodies.size() != 0) {
        counts_.clearsDropped += gmemClearsDropped;
        std::string why;
        const pm4::Words& w = open_->bodies.words();
        const bool inside = render::alignUp(plan.area[3] + 1, a6xx::deviceProfile().gmemAlignH) <= H;
        uint32_t load = 0, store = 0;
        for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
            const Texture* t = i == 0 ? open_->pass.color0 : open_->pass.more[i - 1].texture;
            const bool every = (gmemOff_ & kGmemEveryAttachment) != 0;
            const bool cleared = (open_->clears >> i) & 1;
            if (t == nullptr || (!every && !cleared && (((open_->written | open_->read) >> i) & 1) == 0)) continue;
            const LoadAction la = i == 0 ? (open_->replacedColor0 ? LoadAction::kDontCare : open_->pass.load) : open_->pass.more[i - 1].load;
            const StoreAction sa = i == 0 ? open_->pass.store : open_->pass.more[i - 1].store;
            const bool discarded = a6xx::deviceProfile().chipId == a6xx::kA640Profile.chipId &&
                                   sa == StoreAction::kDontCare && !open_->goesOn;
            if (!cleared && (every || !(la == LoadAction::kDontCare && (inside || discarded)))) load |= 1u << i;
            if ((every || cleared || ((open_->written >> i) & 1)) && (sa != StoreAction::kDontCare || open_->goesOn)) store |= 1u << i;
        }
        uint64_t vsc = 0;
        if ((open_->options.gmemBinning || gmemBinning_) && queue_.binningOk() && plan.x0 == 0 && plan.y0 == 0) {
            std::shared_ptr<Buffer> v = queue_.vscBuffer(&why);
            if (v == nullptr) {
                retirePass();
                fail(std::string("no memory for the visibility streams: ") + why);
                return;
            }
            use(*v, true);
            keep(v);
            vsc = v->gpuAddress();
        }
        pm4::Stream tiles;
        const bool conditionalBlits = gmemConditionalBlits_ && !(gmemOff_ & kGmemEveryAttachment);
        const auto* areas = a640Retile && !(gmemOff_ & kGmemEveryAttachment) ? open_->attachmentArea : nullptr;
        const Texture* color = open_->pass.color0;
        const Texture* aux = open_->pass.more[0].texture;
        render::GmemPlan strips[2];
        uint32_t colorOnly = 0;
        Piece secondTable;
        const bool canSplit = areas != nullptr && a6xx::a640SplitAux.load() && !gmemOff_ &&
                              open_->options.gmemBinningStage == 0 && open_->options.viewportScissor &&
                              open_->read == 3 && ((open_->written | open_->clears) & ~3u) == 0 &&
                              color->buffer() != aux->buffer() && !color->compressed() && !aux->compressed() &&
                              plan.area[2] == W - 1 && plan.area[3] == H - 1;
        const bool split = canSplit && !(open_->clears & 2) &&
                           render::gmemSplitAux(plan, areas[1], vsc != 0, strips, &colorOnly) &&
                           piece(render::kTableBytes, &secondTable, &why);
        render::GmemPlan prefix;
        const uint32_t touchedAll = open_->written | open_->read | open_->clears;
        const bool insideW = render::alignUp(plan.area[2] + 1, a6xx::deviceProfile().gmemAlignW) <= W;
        bool drawSplitOk = areas != nullptr && a6xx::a640SplitAux.load() && !gmemOff_ && !split &&
                           open_->options.gmemBinningStage == 0 && open_->options.viewportScissor &&
                           !open_->colorBufferRead && vsc != 0 && open_->options.gmemLoad && !color->compressed() &&
                           (touchedAll & ~1u) != 0 && plan.x0 == 0 && plan.y0 == 0 && plan.area[0] == 0 &&
                           plan.area[1] == 0 && fullArea && insideW && inside;
        for (uint32_t i = 1; drawSplitOk && i < kMaxColorOutputs; i++) {
            const Texture* t = open_->pass.more[i - 1].texture;
            if (t != nullptr && ((touchedAll >> i) & 1)) drawSplitOk = !t->compressed() && t->buffer() != color->buffer();
        }
        drawSplitOk = drawSplitOk && render::gmemPlan(open_->pass, &prefix, nullptr, 1) &&
                      render::gmemTiles(&prefix, plan.area) && prefix.tiles() < plan.tiles();
        const auto worth = [&](uint32_t draws) {
            return draws >= 16 && open_->draws >= 24 &&
                   uint64_t(draws) * (plan.tiles() - prefix.tiles()) * 4 >= uint64_t(open_->draws) * plan.tiles();
        };
        const bool head = drawSplitOk && open_->prefixWords != 0 && worth(open_->prefixDraws);
        const bool tail = drawSplitOk && open_->suffixWords > open_->prefixWords && open_->suffixWords < w.size() &&
                          worth(open_->draws - open_->suffixDraws);
        const size_t cuts[4] = {0, head ? open_->prefixWords : 0, tail ? open_->suffixWords : w.size(), w.size()};
        const size_t fetchEnd = open_->fetchDescriptors.size();
        const size_t fetchCuts[4] = {0, head ? open_->prefixFetchDescriptors : 0, tail ? open_->suffixFetchDescriptors : fetchEnd, fetchEnd};
        Piece segmentIb[3], segmentTable[3];
        bool splitDraws = head || tail;
        for (uint32_t k = 0; splitDraws && k < 3; k++) {
            if (cuts[k + 1] == cuts[k]) continue;
            splitDraws = piece((cuts[k + 1] - cuts[k]) * sizeof(uint32_t), &segmentIb[k], &why) &&
                         (k == (head ? 0u : 1u) || piece(render::kTableBytes, &segmentTable[k], &why));
            if (splitDraws) std::memcpy(segmentIb[k].contents(), w.data() + cuts[k], (cuts[k + 1] - cuts[k]) * sizeof(uint32_t));
        }
        const size_t firstWords = w.size();
        Piece ib;
        if (!splitDraws && !piece(firstWords * sizeof(uint32_t), &ib, &why)) {
            retirePass();
            fail(std::string("no memory for a GMEM pass's draws: ") + why);
            return;
        }
        if (!splitDraws) std::memcpy(ib.contents(), w.data(), firstWords * sizeof(uint32_t));
        auto relocate = [&](const render::GmemPlan& layout, const Piece& body, size_t from, size_t count, size_t fetchBegin, size_t fetchEnd) {
            for (size_t i = fetchBegin; i < fetchEnd; i++) {
                const auto& fetch = open_->fetchDescriptors[i];
                render::gmemFetchAddress(reinterpret_cast<uint32_t*>(fetch.words), layout, fetch.attachment);
            }
            if (std::equal(std::begin(layout.base), std::end(layout.base), std::begin(open_->plan.base))) return;
            auto* words = reinterpret_cast<uint32_t*>(body.contents());
            for (size_t i = 0; i < count;) {
                const auto packet = pm4::decode(w[from + i]);
                if (packet.kind == pm4::Header::kRegisters) {
                    for (uint32_t a = 0; a < kMaxColorOutputs; a++) {
                        if (layout.base[a] == open_->plan.base[a]) continue;
                        const uint32_t reg = a6xx::regRbMrt(a6xx::REG_A6XX_RB_MRT_BASE_GMEM, a);
                        if (reg >= packet.reg && reg - packet.reg < packet.count)
                            words[i + 1 + reg - packet.reg] = layout.base[a];
                    }
                }
                i += 1 + packet.count;
            }
        };
        if (!splitDraws && retiled) relocate(plan, ib, 0, w.size(), 0, fetchEnd);
        bool conditional;
        uint32_t tileCount = plan.tiles();
        if (split) {
            memset(secondTable.contents() + render::kTableBlitFlushAt, 0, sizeof(uint32_t));
            const uint32_t firstMask = colorOnly == 0 ? 1u : 3u;
            const uint32_t secondMask = colorOnly == 1 ? 1u : 3u;
            conditional = render::encodeGmem(tiles, open_->pass, strips[0], ib.gpuAddress(), uint32_t(w.size()),
                                              open_->table, open_->options, load & firstMask, store & firstMask, true,
                                              open_->clears, open_->clearWords, vsc, conditionalBlits, areas, true);
            render::encodeGmem(tiles, open_->pass, strips[1], ib.gpuAddress(), uint32_t(w.size()),
                               secondTable.gpuAddress(), open_->options, load & secondMask, store & secondMask, true,
                               open_->clears, open_->clearWords, 0, false, areas);
            tileCount = strips[0].tiles() + strips[1].tiles();
            retiled = true;
        } else if (splitDraws) {
            conditional = false;
            tileCount = 0;
            bool first = true;
            for (uint32_t k = 0; k < 3; k++) {
                if (cuts[k + 1] == cuts[k]) continue;
                const render::GmemPlan& layout = k == 1 ? plan : prefix;
                const uint32_t count = uint32_t(cuts[k + 1] - cuts[k]);
                relocate(layout, segmentIb[k], cuts[k], count, fetchCuts[k], fetchCuts[k + 1]);
                uint64_t segment = open_->table;
                if (!first) {
                    memset(segmentTable[k].contents() + render::kTableTimestampsAt, 0, render::kTableZeroedBytes);
                    segment = segmentTable[k].gpuAddress();
                    render::event(tiles, a6xx::CACHE_INVALIDATE);
                }
                const uint32_t segmentLoad = k == 0 ? load & 1 : k == 1 ? (head ? load | 1 : load) : 1;
                const uint32_t segmentStore = k == 0 ? 1 : k == 1 ? (tail ? store | 1 : store) : store & 1;
                const uint32_t segmentClears = k == 0 ? open_->clears & 1 : k == 1 ? (head ? open_->clears & ~1u : open_->clears) : 0;
                const bool segmentFetch = k == 1 || fetchCuts[k + 1] != fetchCuts[k];
                conditional |= render::encodeGmem(tiles, open_->pass, layout, segmentIb[k].gpuAddress(), count, segment,
                                                  open_->options, segmentLoad, segmentStore, segmentFetch, segmentClears,
                                                  open_->clearWords, vsc, conditionalBlits, areas);
                tileCount += layout.tiles();
                first = false;
            }
            retiled = true;
        } else {
            conditional = render::encodeGmem(tiles, open_->pass, plan, ib.gpuAddress(), uint32_t(w.size()),
                                              open_->table, open_->options, load, store, open_->read != 0,
                                              open_->clears, open_->clearWords, vsc, conditionalBlits, areas);
        }
        if (open_->drawStates) {
            const uint32_t none[3] = {a6xx::setDrawState0(0, a6xx::CP_SET_DRAW_STATE__0_DISABLE_ALL_GROUPS, 0), 0, 0};
            tiles.packet(a6xx::CP_SET_DRAW_STATE, none, 3);
        }
        appendStream(stream_, tiles);
        counts_.gmemPasses++;
        if (vsc != 0) counts_.binnedPasses++;
        counts_.tiles += tileCount;
        if (timing != nullptr) {
            timing->tiles = tileCount;
            timing->load = open_->options.gmemLoad ? uint8_t(load) : 0;
            timing->clear = uint8_t(open_->clears);
            timing->store = uint8_t(store);
            timing->binW = uint16_t(plan.binW);
            timing->binH = uint16_t(plan.binH);
            timing->binned = vsc != 0 && open_->options.gmemBinningStage == 0;
            timing->conditionalBlits = conditional;
            timing->retiled = retiled;
        }
    }
    dropDiscardedClears();
    pm4::Stream tail;
    render::encodeEnd(tail, open_->pass, open_->table, open_->options);
    appendStream(stream_, tail);
    stampEnd();
    retirePass();
}

void CommandBuffer::noteClearBlits(const RenderPass& pass, const pm4::Stream& s, size_t from, uint32_t skip, uint8_t where) {
    uint8_t order[kMaxColorOutputs];
    uint32_t n = 0;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const render::Attachment a = render::attachmentOf(pass, i);
        if (a.texture != nullptr && a.load == LoadAction::kClear && !((skip >> i) & 1)) order[n++] = uint8_t(i);
    }
    const pm4::Words& w = s.words();
    uint32_t k = 0;
    for (size_t i = from; i < w.size() && k < n;) {
        const pm4::Header h = pm4::decode(w[i]);
        if (h.kind == pm4::Header::kBad) return;
        if (h.kind == pm4::Header::kCommand && h.opcode == a6xx::CP_BLIT && h.count == 1)
            open_->clearBlits.push_back({where, order[k++], i});
        i += 1 + h.count;
    }
}

void CommandBuffer::moveClearBlits(uint8_t from, size_t base) {
    auto& blits = open_->clearBlits;
    size_t kept = 0;
    for (auto& b : blits) {
        if (b.where == from) {
            b.where = 0;
            b.at += base + 1;
        } else if (b.where != 0) {
            continue;
        }
        blits[kept++] = b;
    }
    blits.resize(kept);
}

void CommandBuffer::dropDiscardedClears() {
    if (open_->clearBlits.empty()) return;
    const uint32_t touched = open_->written | open_->read | open_->missed;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < kMaxColorOutputs; i++) {
        const render::Attachment a = render::attachmentOf(open_->pass, i);
        const StoreAction sa = i == 0 ? open_->pass.store : open_->pass.more[i - 1].store;
        const bool replaced = i == 0 && open_->replacedColor0;
        if (a.texture != nullptr && !replaced &&
            (open_->goesOn || open_->continued || ((touched >> i) & 1) || sa != StoreAction::kDontCare))
            kept |= 1u << i;
    }
    for (const auto& b : open_->clearBlits) {
        if (b.where != 0 || ((kept >> b.attachment) & 1)) continue;
        const Texture* t = render::attachmentOf(open_->pass, b.attachment).texture;
        bool shared = open_->pass.depth == t || open_->pass.stencil == t;
        for (uint32_t j = 0; j < kMaxColorOutputs; j++) {
            if (((kept >> j) & 1) && render::attachmentOf(open_->pass, j).texture == t) shared = true;
        }
        const pm4::Words& w = stream_.words();
        if (shared || b.at + 1 >= w.size() || w[b.at] != pm4::type7(a6xx::CP_BLIT, 1)) continue;
        stream_.put(b.at, pm4::type7(pm4::kNop, 1));
        counts_.clearsDropped++;
    }
}

std::unique_ptr<CommandBuffer::OpenPass> CommandBuffer::takePass() {
    if (sparePass_ != nullptr) return std::move(sparePass_);
    {
        std::lock_guard<std::mutex> g(queue_.poolLock_);
        if (!queue_.sparePasses_.empty()) {
            auto p = std::move(queue_.sparePasses_.back());
            queue_.sparePasses_.pop_back();
            return p;
        }
    }
    return std::make_unique<OpenPass>();
}

void CommandBuffer::retirePass() {
    if (open_ == nullptr) return;
    OpenPass& p = *open_;
    pm4::Stream bodies = std::move(p.bodies), sys = std::move(p.sysStream), head = std::move(p.headGmem);
    RegShadow regs = std::move(p.regs), bodyRegs = std::move(p.bodyRegs);
    std::vector<uint8_t> key = std::move(p.staticKey);
    auto fetchDescriptors = std::move(p.fetchDescriptors);
    auto placed = std::move(p.placed);
    p = OpenPass{};
    placed.clear();
    p.placed = std::move(placed);
    bodies.clear();
    sys.clear();
    head.clear();
    regs.clear();
    bodyRegs.clear();
    key.clear();
    fetchDescriptors.clear();
    p.fetchDescriptors = std::move(fetchDescriptors);
    p.bodies = std::move(bodies);
    p.sysStream = std::move(sys);
    p.headGmem = std::move(head);
    p.regs = std::move(regs);
    p.bodyRegs = std::move(bodyRegs);
    p.staticKey = std::move(key);
    sparePass_ = std::move(open_);
}

bool CommandBuffer::clear(const RenderPass& pass, const render::Options& options) {
    if (status_ > kEnqueued) {
        return fail("clear after commit");
    }
    std::string why;
    Piece table;
    if (!piece(render::kTableBytes, &table, &why)) {
        return fail(std::string("no memory for the pass's table: ") + why);
    }
    pm4::Stream added;
    if (!render::encodeClear(added, pass, table.gpuAddress(), table.contents(), &why, options)) {
        return refuseWork(why);
    }
    if (added.size() == 0) return true;
    closePass();
    counts_.clears++;
    {
        const Texture* first = pass.color0 != nullptr ? pass.color0 : pass.depth;
        stampStart(kPassClear, first ? first->width() : 0, first ? first->height() : 0);
    }
    appendStream(stream_, added);
    stampEnd();
    useAttachments(pass);
    return true;
}

}
