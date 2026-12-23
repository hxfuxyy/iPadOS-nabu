/* SPDX-License-Identifier: MIT */
#pragma once
#include "device_profile.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "hakios-metal/compute.hpp"
#include "hakios-metal/kernel.hpp"
#include "hakios-metal/pm4.hpp"

namespace hakios::metal {

class Texture;
struct FormatInfo;

enum StageKind : uint8_t { kStageVertex = 0, kStageFragment = 1 };

constexpr uint32_t kMaxStageInputs = 34;
constexpr uint32_t kMaxStageOutputs = 32;
constexpr uint32_t kMaxColorOutputs = 8;
constexpr uint32_t kIjCount = 7;

struct StageInput {
    uint8_t slot;
    uint8_t regid;
    uint8_t compmask;
    uint8_t inloc;
    uint8_t sysval;
    uint8_t bary;
    uint8_t flat;
    uint8_t half;
};
struct StageOutput {
    uint8_t slot;
    uint8_t regid;
    uint8_t half;
    uint8_t pad;
};

constexpr uint32_t kMaxSamplerPrefetch = 4;
struct SamplerPrefetch {
    uint8_t src, sampId, texId, dst, wrmask, half;
    uint8_t cmd;
    uint8_t bindless;
};

struct Stage {
    Kernel k;
    uint8_t kind;
    uint8_t pad0[3];

    StageInput inputs[kMaxStageInputs];
    uint32_t numInputs;
    StageOutput outputs[kMaxStageOutputs];
    uint32_t numOutputs;

    uint32_t numAttributes;
    uint32_t vertexIdRegid;
    uint32_t instanceIdRegid;
    uint32_t positionRegid;
    uint32_t pointSizeRegid;
    uint8_t clipMask, cullMask, writesLayer, writesViewport;

    uint32_t totalIn;
    uint32_t fragCoordRegid;
    uint8_t fragcoordCompmask;
    uint8_t pad1[3];
    uint32_t ijRegid[kIjCount];
    uint32_t faceRegid;
    uint32_t sampleIdRegid, sampleMaskInRegid;
    uint32_t colorRegid[kMaxColorOutputs];
    uint8_t colorHalf[kMaxColorOutputs];
    uint32_t numColorOutputs;
    uint32_t depthRegid, sampleMaskRegid, stencilRefRegid;
    uint8_t writesPos, writesSmask, writesStencilref, dualSrcBlend, hasKill, perSamp, readsPrimid, fbRead;
    uint8_t needPixlod, needFullQuad;
    uint8_t pad2[2];
    uint32_t numSamplerPrefetch;
    SamplerPrefetch prefetch[kMaxSamplerPrefetch];
    uint8_t prefetchEndOfQuad;
    uint8_t pad3[3];
};

struct Linkage {
    struct Var { uint8_t slot, regid, compmask, loc; } var[kMaxStageOutputs];
    uint32_t cnt;
    uint32_t maxLoc;
    uint32_t varmask[4];
    uint32_t positionLoc;
    uint32_t interpMode[8];
    uint32_t psReplMode[8];
    uint32_t mrtComponents;
    uint32_t psizeLoc = 0xff;
};

enum class VertexFormat : uint32_t {
    kInvalid = 0,
    kUChar2 = 1,
    kUChar3 = 2,
    kUChar4 = 3,
    kChar2 = 4,
    kChar3 = 5,
    kChar4 = 6,
    kUChar2Normalized = 7,
    kUChar3Normalized = 8,
    kUChar4Normalized = 9,
    kChar2Normalized = 10,
    kChar3Normalized = 11,
    kChar4Normalized = 12,
    kUShort2 = 13,
    kUShort3 = 14,
    kUShort4 = 15,
    kShort2 = 16,
    kShort3 = 17,
    kShort4 = 18,
    kUShort2Normalized = 19,
    kUShort3Normalized = 20,
    kUShort4Normalized = 21,
    kShort2Normalized = 22,
    kShort3Normalized = 23,
    kShort4Normalized = 24,
    kHalf2 = 25,
    kHalf3 = 26,
    kHalf4 = 27,
    kFloat = 28,
    kFloat2 = 29,
    kFloat3 = 30,
    kFloat4 = 31,
    kInt = 32,
    kInt2 = 33,
    kInt3 = 34,
    kInt4 = 35,
    kUInt = 36,
    kUInt2 = 37,
    kUInt3 = 38,
    kUInt4 = 39,
    kUChar4Normalized_BGRA = 42,
    kUChar = 45,
    kChar = 46,
    kUCharNormalized = 47,
    kCharNormalized = 48,
    kUShort = 49,
    kShort = 50,
    kUShortNormalized = 51,
    kShortNormalized = 52,
    kHalf = 53,
};
enum class VertexStep : uint32_t { kConstant = 0, kPerVertex = 1, kPerInstance = 2 };

constexpr uint32_t kMaxVertexAttributes = 31;
constexpr uint32_t kMaxVertexBuffers = 31;
constexpr uint32_t kMaxVertexTextureSlots = 16;

struct VertexAttribute {
    VertexFormat format = VertexFormat::kInvalid;
    uint32_t offset = 0;
    uint32_t bufferIndex = 0;
};
struct VertexLayout {
    uint32_t stride = 0;
    VertexStep step = VertexStep::kPerVertex;
    uint32_t stepRate = 1;
};
struct VertexDescriptor {
    VertexAttribute attributes[kMaxVertexAttributes];
    VertexLayout layouts[kMaxVertexBuffers];
};

struct ColorBlend {
    bool enabled = false;
    uint32_t rgbOp = 0, alphaOp = 0;
    uint32_t srcRgb = 1, dstRgb = 0, srcAlpha = 1, dstAlpha = 0;
    uint32_t writeMask = 0xf;
};

struct Program {
    Stage vs;
    Stage fs;
    Linkage link;
    const char* name;
    VertexDescriptor vertexDescriptor{};
    ColorBlend blend{};
    ColorBlend moreBlend[kMaxColorOutputs - 1]{};
    uint32_t fsIboBase = 0;
    uint32_t samples = 1;
    uint8_t ssboWrites = 3;
};

namespace render {

bool link(const Stage& vs, const Stage& fs, Linkage* out, std::string* why);

}

enum class LoadAction : uint32_t { kDontCare = 0, kLoad = 1, kClear = 2 };
enum class StoreAction : uint32_t { kDontCare = 0, kStore = 1 };
enum class Primitive : uint32_t { kPoint = 0, kLine = 1, kLineStrip = 2, kTriangle = 3, kTriangleStrip = 4 };

struct Viewport { double x, y, width, height, znear, zfar; };
struct Scissor { uint32_t x, y, width, height; };

struct ColorAttachment {
    const Texture* texture = nullptr;
    uint32_t level = 0;
    LoadAction load = LoadAction::kLoad;
    StoreAction store = StoreAction::kStore;
    double clearColor[4] = {0, 0, 0, 0};
    uint32_t slice = 0;
};

struct RenderPass {
    const Texture* color0 = nullptr;
    uint32_t level = 0;
    uint32_t slice = 0;
    LoadAction load = LoadAction::kLoad;
    StoreAction store = StoreAction::kStore;
    double clearColor[4] = {0, 0, 0, 0};
    ColorAttachment more[kMaxColorOutputs - 1];
    const Texture* depth = nullptr;
    uint32_t depthLevel = 0;
    uint32_t depthSlice = 0;
    LoadAction depthLoad = LoadAction::kDontCare;
    StoreAction depthStore = StoreAction::kDontCare;
    double clearDepth = 1.0;
    const Texture* stencil = nullptr;
    LoadAction stencilLoad = LoadAction::kDontCare;
    StoreAction stencilStore = StoreAction::kDontCare;
    uint32_t clearStencil = 0;
};

struct DepthState {
    uint32_t compare = 7;
    bool write = false;
};

struct StencilFace {
    uint32_t compare = 7, stencilFail = 0, depthFail = 0, pass = 0;
    uint32_t readMask = 0xff, writeMask = 0xff;
};
struct StencilState {
    bool enabled = false;
    StencilFace front, back;
    uint32_t frontReference = 0, backReference = 0;
};

struct Draw {
    Primitive primitive = Primitive::kTriangle;
    uint32_t cullMode = 0;
    uint32_t winding = 0;
    uint32_t vertexStart = 0;
    uint32_t vertexCount = 0;
    uint32_t instanceCount = 1;
    const Buffer* indexBuffer = nullptr;
    uint64_t indexOffset = 0;
    uint32_t indexType = 0;
    int32_t baseVertex = 0;
    uint32_t baseInstance = 0;
    const Buffer* indirect = nullptr;
    uint64_t indirectOffset = 0;
    Viewport viewport{};
    Scissor scissor{};
    float blendColor[4] = {0, 0, 0, 0};
    DepthState depth{};
    StencilState stencil{};
    const Buffer* visibility = nullptr;
    uint32_t visibilityMode = 0;
    uint64_t visibilityOffset = 0;
    bool visibilityReset = false;
};

namespace render {

uint32_t halfBitsOf(float f);

constexpr uint32_t kTableBytes = 8192;
constexpr uint32_t kTableTimestampsAt = 0;
constexpr uint32_t kTableClearFlushAt = 12;
constexpr uint32_t kClearFlushValue = 4;
constexpr uint32_t kTableDepthFlushAt = 16;
constexpr uint32_t kDepthFlushValue = 5;
constexpr uint32_t kTableDepthClearFlushAt = 20;
constexpr uint32_t kDepthClearFlushValue = 6;
constexpr uint32_t kTableDepthClearDepthFlushAt = 24;
constexpr uint32_t kDepthClearDepthFlushValue = 7;
constexpr uint32_t kTableMoreClearFlushAt = 28;
constexpr uint32_t kTableFbReadFlushAt = 56;
constexpr uint32_t kFbReadFlushValue = 8;
constexpr uint32_t kTableStencilClearFlushAt = 64;
constexpr uint32_t kStencilClearFlushValue = 9;
constexpr uint32_t kTableStencilClearDepthFlushAt = 68;
constexpr uint32_t kStencilClearDepthFlushValue = 10;
constexpr uint32_t kTableBlitFlushAt = 72;
constexpr uint32_t kBlitFlushValue = 11;
constexpr uint32_t kTableBinFlushAt = 76;
constexpr uint32_t kBinFlushValue = 12;
constexpr uint32_t kTableZeroedBytes = 96;
static_assert(kTableMoreClearFlushAt + 4 * (kMaxColorOutputs - 1) <= kTableZeroedBytes, "the Clears' words are zeroed");
constexpr uint32_t kTableVisibilityAt = 96;
constexpr uint32_t kVisibilityEndAt = 16;
static_assert(kTableVisibilityAt >= kTableZeroedBytes && kTableVisibilityAt + 32 <= 128, "the snapshots lie between the zeroed words and the border colour");
constexpr uint32_t kTableBorderColorAt = 128;
constexpr uint32_t kTableHoleAt = 512;
constexpr uint32_t kTableGroupsAt = 640;
constexpr uint32_t kTableVsAt = 1024;
constexpr uint32_t kTableFsAt = 4096;
static_assert(kTableBorderColorAt % 128 == 0 && kTableBorderColorAt + 3 * 128 <= kTableHoleAt && kTableHoleAt + 64 <= kTableVsAt &&
              kTableFsAt + 4096 <= kTableBytes, "the table's parts fit");

struct Options {
    bool batchStart = true;
    bool ccuCntl = true;
    bool ccuConcurrentResolve = false;
    bool passBegin = true;
    bool binControlLrzFeedback = false;
    bool marker = true;
    bool zsNone = true;
    bool mrt = true;
    bool msaaOff = true;
    bool renderCntl = true;
    bool renderCntlZero = false;
    bool lrzOff = true;
    bool programConfig = true;
    bool programVs = true;
    bool programFs = true;
    bool programPreload = true;
    uint8_t stagePreload = 0;
    bool drawStateGroups = false;
    bool fsTextures = true;
    bool vsTextures = true;
    bool vfd = true;
    bool vpc = true;
    bool fsInputs = true;
    bool fsOutputs = true;
    bool rast = true;
    bool viewportScissor = true;
    bool blendZsa = true;
    bool visCullUse = false;
    bool tailCcuFlush = true;
    bool fbReadBarrier = true;
    bool fbReadOrdered = true;
    bool fbReadOrderAll = false;
    bool fbReadOrderedSysmem = true;
    bool fbReadBarrierLight = true;
    bool tailDepthFlush = true;
    bool tailLrzFlush = true;
    bool tailCacheFlush = true;
    bool tailRbDone = false;
    bool tailTimestampBit = false;
    bool dedupRegs = true;
    bool gmem = true;
    bool gmemBinning = false;
    uint8_t gmemBinningStage = 0;
    bool gmemBinningTrace = false;
    bool gmemTileWfi = true;
    bool gmemLoad = true;
    uint8_t rotate2d = 0;
};
static_assert(alignof(Options) == 1, "render::Options holds bools and bytes only: no padding for the join's memcmp to read");

struct GmemPlan {
    uint32_t base[kMaxColorOutputs] = {}, room[kMaxColorOutputs] = {}, bpp[kMaxColorOutputs] = {};
    uint32_t unplanned = 0;
    uint32_t area[4] = {}, x0 = 0, y0 = 0;
    uint32_t binW = 0, binH = 0, cols = 0, rows = 0;
    uint32_t tiles() const { return cols * rows; }
};
bool gmemPlan(const RenderPass& pass, GmemPlan* plan, std::string* why, uint32_t likely = ~0u);
uint32_t gmemNeeds(const Program& program, const RenderPass& pass);
bool gmemTiles(GmemPlan* plan, const uint32_t area[4]);
bool gmemShare(GmemPlan* plan, uint32_t touched);
bool drawArea(const RenderPass& pass, const Draw& draw, uint32_t area[4]);

struct Quad {
    const uint8_t* matrix = nullptr;
    const uint8_t* vertices = nullptr;
    const uint8_t* indices = nullptr;
    uint64_t vertexBytes = 0;
    uint32_t stride = 0, indexSize = 0, width = 0, height = 0;
    int64_t firstVertex = 0;
    Viewport viewport{};
};
bool quadCovers(const Quad& quad);
constexpr uint32_t kMaxBoundVertices = 6;
bool quadOf(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, Quad* quad);
bool opaqueQuad(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, Quad* quad);
bool quadInside(const Quad& quad, const uint32_t area[4], uint32_t inside[4]);
void quadAround(const Quad& quad, const uint32_t area[4], uint32_t around[4]);
bool replacesTarget(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, Quad* quad);
bool onlyColours(const Program& program, const Draw& draw);
uint64_t tuneKeyOf(const RenderPass& pass);
uint32_t drawnAttachments(const Program& program, const RenderPass& pass);
bool gmemDrawOk(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, const Bindings& fsBindings, std::string* why);
bool encodeGmem(pm4::Stream& stream, const RenderPass& pass, const GmemPlan& plan, uint64_t bodies, uint32_t bodyWords, uint64_t table, const Options& o,
                uint32_t load, uint32_t store, bool fetch, uint32_t clear = 0, const uint32_t (*clearWords)[4] = nullptr,
                uint64_t vsc = 0, bool conditionalBlits = false, const uint32_t (*attachmentArea)[4] = nullptr,
                bool clipBottom = false);
constexpr uint64_t kVscSizesBytes = 0x1000;
constexpr uint64_t kVscOverflowAt = 0x7f0;
constexpr uint64_t kVscTraceAt = 0x800;
inline uint64_t vscBytes() { const auto& p = a6xx::deviceProfile(); return uint64_t(p.numVscPipes) * (p.vscDrawPitch + p.vscPrimPitch) + kVscSizesBytes; }
bool gmemClearWords(const FormatInfo& f, const double rgba[4], uint32_t out[4]);

bool encode(pm4::Stream& stream, const Program& program, const RenderPass& pass, const Draw& draw,
            const Bindings& vsBindings, const Bindings& fsBindings, uint64_t vsProgram, uint64_t fsProgram,
            uint64_t table, uint8_t* tableCpu, std::string* why, const Options& options = Options{});

bool encodeBegin(pm4::Stream& stream, const RenderPass& pass, uint64_t table, uint8_t* tableCpu, std::string* why,
                 const Options& options = Options{}, uint32_t skipClears = 0);
bool encodeInPass(pm4::Stream& stream, const Program& program, const RenderPass& pass, const Draw& draw,
                  const Bindings& vsBindings, const Bindings& fsBindings, uint64_t vsProgram, uint64_t fsProgram,
                  uint64_t table, uint8_t* tableCpu, std::string* why, const Options& options = Options{}, const GmemPlan* gmem = nullptr,
                  bool afterFetch = false);
void encodeEnd(pm4::Stream& stream, const RenderPass& pass, uint64_t table, const Options& options = Options{});

bool encodeClear(pm4::Stream& stream, const RenderPass& pass, uint64_t table, uint8_t* tableCpu, std::string* why,
                 const Options& options = Options{});

struct BlitRect {
    uint32_t x = 0, y = 0, w = 0, h = 0;
};

bool encodeBlit(pm4::Stream& stream, const Texture& src, uint32_t srcLevel, BlitRect s, const Texture& dst, uint32_t dstLevel, BlitRect d, bool linear,
                uint64_t table, uint8_t* tableCpu, std::string* why, const Options& o = Options{});

void encodeBytes(pm4::Stream& stream, uint64_t from, uint64_t to, uint64_t length, uint64_t table, uint8_t* tableCpu, const Options& o = Options{});

}

}
