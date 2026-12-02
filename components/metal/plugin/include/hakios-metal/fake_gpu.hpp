#pragma once
#include "device_profile.hpp"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "hakios-metal/a6xx.hpp"
#include "hakios-metal/gpu.hpp"

namespace hakios::metal {

class FakeGpu : public Transport {
public:
    struct ConstLoad {
        uint32_t dstOffVec4, units;
        bool direct;
        std::vector<uint32_t> words;
    };
    struct Dispatch {
        uint32_t groups[3] = {0, 0, 0};
        uint32_t local[3] = {0, 0, 0};
        uint64_t program = 0;
        uint32_t instrlen = 0, constlen = 0, ibos = 0;
        std::vector<ConstLoad> consts;
        uint32_t textureCount = 0, samplerCount = 0;
        uint64_t iboTable = 0, texConstTable = 0, texSampTable = 0;
        std::vector<a6xx::TexConst> ibo;
        std::vector<a6xx::TexConst> tex;
        std::vector<a6xx::TexSamp> samp;
    };
    struct Draw {
        uint32_t primType = 0, sourceSelect = 0, visCull = 0;
        uint32_t numInstances = 0, numIndices = 0;
        bool indexed = false;
        uint32_t indexSize = 0, maxIndices = 0;
        uint64_t indexBase = 0;
        uint64_t vsProgram = 0, fsProgram = 0;
        uint32_t vsInstrlen = 0, fsInstrlen = 0;
        uint32_t vsConstlen = 0, fsConstlen = 0;
        std::vector<ConstLoad> vsConsts, fsConsts;
        uint32_t mrtFormat = 0, mrtSwap = 0, mrtTileMode = 0, mrtPitch = 0, mrtArrayPitch = 0;
        uint64_t mrtBase = 0;
        uint64_t mrtBases[8] = {};
        uint32_t mrtFormats[8] = {};
        uint32_t spFsMrtReg = 0;
        uint32_t renderComponents = 0, fsRenderComponents = 0;
        uint32_t mrtCount = 0;
        uint32_t samples = 1;
        uint32_t mrtControl = 0, mrtBlendControl = 0;
        uint32_t fsTextureCount = 0, fsSamplerCount = 0;
        uint64_t fsTexConst = 0;
        uint32_t vsTextureCount = 0, vsSamplerCount = 0;
        uint64_t vsTexConst = 0;
        uint32_t prefetchCount = 0, prefetchCmd[4] = {};
        uint32_t depthCntl = 0;
        uint32_t vsUbos = 0, fsUbos = 0;
        uint32_t gfxIbos = 0;
        uint64_t depthBase = 0;
        uint32_t windowScissor[4] = {};
        uint32_t screenScissor[4] = {}, viewportScissor[4] = {};
        float viewport[6] = {};
        uint32_t vertexIdRegid = 0;
        uint32_t vfdFetchCount = 0, vfdDecodeCount = 0;
        uint32_t vertexIndexOffset = 0;
        uint32_t positionLoc = 0, strideInVpc = 0, vsOutCount = 0;
        uint32_t numNonPosVar = 0;
        uint32_t spFsOutputReg0 = 0;
        bool ccuFlushed = false, cacheFlushed = false;
    };
    struct Stats {
        uint32_t submits = 0;
        uint32_t packets = 0;
        uint32_t faults = 0;
        uint32_t recoveries = 0;
        std::string lastFault;
        uint64_t wordsCopied = 0;
        uint32_t dispatches = 0;
        Dispatch lastDispatch;
        uint32_t draws = 0;
        Draw lastDraw;
        uint32_t programPreloads = 0;
        uint32_t drawStateRuns = 0, invisibleDraws = 0;
        uint32_t passes = 0;
        uint32_t fills = 0;
        uint32_t copies = 0;
        uint32_t tiledFills = 0;
        uint32_t tiles = 0;
        uint32_t ubwcCopies = 0;
        uint32_t ubwcReads = 0;
        uint32_t ubwcFills = 0;
        uint32_t ubwcLoads = 0, ubwcStores = 0;
        uint32_t ubwcDraws = 0;
        uint32_t ubwcSamples = 0;
        uint32_t tileLoads = 0, tileStores = 0;
        uint32_t tileClears = 0;
        uint32_t binningPasses = 0, binnedDraws = 0, binData = 0;
        uint32_t binningFetchBarriersSkipped = 0, tileFetchBarriers = 0;
        uint64_t storedPixels = 0;
    };

    explicit FakeGpu(bool async = false, uint32_t delayUs = 0, bool recovers = true);
    ~FakeGpu() override;

    int call(uint32_t request, void* data, size_t size) override;
    void* map(uint32_t handle, uint64_t size) override;
    void unmap(uint32_t handle, void* address) override;
    int64_t nowNs() override;

    Stats stats();
    void setVscCoverage(uint32_t mask);
    void setInvisibleEvery(uint32_t n);
    uint32_t liveBuffers();
    void addSurface(uint32_t id, uint32_t width, uint32_t height, uint32_t rowBytes, uint32_t pixelFormat, uint32_t offset = 0, uint32_t planes = 1,
                    bool client = false);
    std::vector<uint8_t> surfaceBytes(uint32_t id);
    std::vector<uint8_t> memory(uint64_t iova, uint64_t length);
    void writeSurface(uint32_t id, uint64_t at, const void* bytes, uint64_t length);
    void dirtyNextBuffers(uint32_t n);
    void pause();
    void resume();

    static constexpr uint64_t kChipId = 0x06030500;
    static constexpr uint64_t kSpeedBin = 0x75;
    static constexpr uint64_t kMaxFrequencyHz = 550000000;

private:
    struct UboDescriptor {
        uint64_t base;
        uint32_t vec4s;
    };
    struct Buffer {
        uint64_t iova;
        std::vector<uint8_t> bytes;
    };
    struct Job {
        uint32_t fence;
        uint64_t address;
        uint32_t words;
    };
    struct CsState {
        bool programLoaded = false;
        uint64_t programFrom = 0;
        uint32_t programUnits = 0;
        bool ibosLoaded = false;
        uint64_t ibosFrom = 0;
        uint32_t iboUnits = 0;
        std::vector<UboDescriptor> ubos;
        bool sampLoaded = false;
        uint64_t sampFrom = 0;
        uint32_t sampUnits = 0;
        bool texLoaded = false;
        uint64_t texFrom = 0;
        uint32_t texUnits = 0;
        std::vector<ConstLoad> consts;
    };

    struct StageLoads {
        bool programLoaded = false;
        uint64_t programFrom = 0;
        uint32_t programUnits = 0;
        std::vector<ConstLoad> consts;
        bool sampLoaded = false, texLoaded = false;
        uint64_t sampFrom = 0, texFrom = 0;
        uint32_t sampUnits = 0, texUnits = 0;
        std::vector<UboDescriptor> ubos;
    };

    uint8_t* at(uint64_t iova, uint64_t length);
    void run(const Job& job);
    bool execute(uint64_t address, uint32_t words, int depth);
    bool loadState(uint32_t opcode, const uint32_t* p, uint32_t count);
    bool execCs(const uint32_t* p, uint32_t count, bool indirect = false);
    bool execDraw(const uint32_t* p, uint32_t count);
    bool setDrawState(const uint32_t* p, uint32_t count);
    bool runDrawState();
    bool execBlit(const uint32_t* p, uint32_t count);
    bool checkStageProgram(const char* what, const StageLoads& xs, uint32_t instrlenReg, uint32_t objStartReg, uint32_t hlsqCntl, uint32_t spConfig,
                           uint32_t* instrlen, uint64_t* program, uint32_t* constlen);
    bool check2d(const uint32_t* d, const char* what, uint32_t i, bool sampled);
    bool checkIboDescriptors(uint64_t table, uint32_t nibo);
    bool checkSampler(const uint32_t* d, uint32_t i);
    uint32_t reg(uint32_t r) const;
    uint64_t reg64(uint32_t r) const;
    void fault(const std::string& why);
    void hung();
    void worker();

    std::mutex lock_;
    std::condition_variable changed_;
    std::map<uint32_t, Buffer> buffers_;
    struct Surface {
        uint32_t width, height, rowBytes, pixelFormat, offset, planes;
        bool client;
        std::vector<uint8_t> bytes;
        uint32_t handle = 0;
    };
    std::map<uint32_t, Surface> surfaces_;
    std::map<uint32_t, uint32_t> bufferSurface_;
    std::set<uint32_t> queues_;
    uint32_t submitted_ = 0, completed_ = 0;
    std::set<uint32_t> hungFences_;
    bool wedged_ = false;
    std::deque<Job> jobs_;
    std::map<uint32_t, uint32_t> regs_;
    std::set<uint32_t> written_;
    CsState cs_;
    StageLoads vs_, fs_;
    bool gfxIbosLoaded_ = false;
    uint64_t gfxIbosFrom_ = 0;
    uint32_t gfxIboUnits_ = 0;
    bool passBegun_ = false, ccuCntlWritten_ = false, ccuCntlAfterWfi_ = false, lastWasWfi_ = false;
    bool inTile_ = false;
    struct Ubwc {
        uint64_t flags = 0;
        uint32_t flagPitch = 0, flagLayer = 0;
        uint64_t pitch = 0;
        bool written = false;
    };
    std::map<uint64_t, Ubwc> ubwc_;
    Ubwc* ubwcImage(uint64_t base, uint64_t flags, uint32_t flagPitch, uint32_t flagLayer, uint64_t pitch, const std::string& who);
    bool linearOverUbwc(uint64_t base, const std::string& who);
    static void ubwcCode(uint64_t base, uint64_t at, uint8_t* p, uint64_t n);
    uint32_t dirtyNext_ = 0;
    bool execCopy(uint32_t fmt, uint32_t bpp, uint32_t ifmt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, uint64_t base, uint64_t pitch, bool tiled,
                  Ubwc* image);
    uint32_t binQueued_ = 0;
    bool binning_ = false;
    uint32_t vscCoverage_ = ~0u;
    struct DrawGroup {
        uint64_t address = 0;
        uint32_t words = 0, flags = 0;
        bool pending = false;
    };
    DrawGroup groups_[32];
    bool inGroup_ = false;
    uint32_t invisibleEvery_ = 0, tileDraws_ = 0;
    bool vscPredicate_ = false;
    std::vector<uint8_t> gmem_ = std::vector<uint8_t>(a6xx::deviceProfile().gmemBytes);
    bool tileState(uint32_t* binW, uint32_t* binH, uint32_t win[4]);
    bool eventBlit();
    uint64_t alwaysOn_ = 0;
    uint32_t drawsInSubmission_ = 0, drawsWithoutCcuFlush_ = 0, drawsWithoutCacheFlush_ = 0, drawsWithoutDepthFlush_ = 0;
    uint64_t samples_ = 0;
    uint32_t nextHandle_ = 1, nextQueue_ = 1;
    uint64_t nextIova_ = 0x100000000ull;
    Stats stats_;
    bool async_, paused_ = false, quit_ = false, recovers_;
    uint32_t delayUs_;
    std::thread thread_;
};

}
