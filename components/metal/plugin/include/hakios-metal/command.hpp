#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "hakios-metal/compute.hpp"
#include "hakios-metal/render.hpp"
#include "hakios-metal/gpu.hpp"
#include "hakios-metal/pm4.hpp"

namespace hakios::metal {

class CommandQueue;
class Texture;

class Buffer {
public:
    Buffer(std::unique_ptr<Bo> bo, uint64_t length) : bo_(std::move(bo)), length_(length) {}
    uint64_t length() const { return length_; }
    void* contents() const { return bo_->cpu(); }
    uint64_t gpuAddress() const { return bo_->gpuAddress(); }
    const Bo& bo() const { return *bo_; }

private:
    std::unique_ptr<Bo> bo_;
    uint64_t length_;
};

std::shared_ptr<Buffer> newBuffer(Gpu& gpu, uint64_t length, std::string* why);
std::shared_ptr<Buffer> bufferAt(uint64_t address, uint64_t* offset);
std::shared_ptr<Buffer> surfaceBuffer(Gpu& gpu, uint32_t surfaceId, SurfaceInfo* info, std::string* why);
void forgetSurfaceBuffer(const Gpu* gpu, const std::shared_ptr<Buffer>& b);

class CommandBuffer : public std::enable_shared_from_this<CommandBuffer> {
public:
    enum Status { kNotEnqueued, kEnqueued, kCommitted, kScheduled, kCompleted, kError };

    Status status() const { return status_.load(); }
    const std::string& error() const { return error_; }

    void addCompletedHandler(std::function<void(CommandBuffer&)> handler);
    void enqueue();
    void commit();
    void waitUntilCompleted();
    int64_t gpuNanoseconds() const { return completedAt_ - committedAt_; }

    bool copy(const Buffer& from, uint64_t fromOffset, const Buffer& to, uint64_t toOffset, uint64_t length);
    bool fill(const Buffer& buffer, uint64_t offset, uint64_t length, uint8_t value);
    bool dispatch(const Kernel& kernel, const uint32_t groups[3], const uint32_t* local, const std::vector<Binding>& buffers,
                  const uint32_t* immediates = nullptr, const compute::Options& options = compute::Options{});
    bool dispatch(const Kernel& kernel, const uint32_t groups[3], const uint32_t* local, const Bindings& bindings,
                  const uint32_t* immediates = nullptr, const compute::Options& options = compute::Options{});
    bool dispatchIndirect(const Kernel& kernel, const Buffer& args, uint64_t offset, const uint32_t* local, const Bindings& bindings,
                          const uint32_t* immediates = nullptr, const compute::Options& options = compute::Options{});
    bool draw(const Program& program, const RenderPass& pass, const Draw& draw, const Bindings& vsBindings, const Bindings& fsBindings,
              const render::Options& options = render::Options{});
    bool clear(const RenderPass& pass, const render::Options& options = render::Options{});
    bool blit(const Texture& src, uint32_t srcLevel, render::BlitRect s, const Texture& dst, uint32_t dstLevel, render::BlitRect d, bool linear,
              const render::Options& options = render::Options{});
    bool freshen(const Bindings& b, const render::Options& options = {});
private:
    bool blitInto(const Texture& src, uint32_t srcLevel, render::BlitRect s, const Texture& dst, uint32_t dstLevel, render::BlitRect d, bool linear,
                  const render::Options& options);
public:
    bool generateMipmaps(const Texture& texture, const render::Options& options = render::Options{});
    void refuse(const std::string& why) { fail(why); }
    void keep(const std::shared_ptr<const Buffer>& b) { kept_.insert(b); }
    void keepAlive(const std::shared_ptr<const void>& p) { keptAny_.insert(p); }
    bool append(CommandBuffer& other);
    void setSkipRefused(bool on) { skipRefused_ = on; }
    uint32_t skipped() const { return skipped_; }
    const std::string& lastSkipped() const { return lastSkipped_; }
    bool refuseWork(const std::string& why);
    struct Counts { uint32_t passes = 0, draws = 0, dispatches = 0, copies = 0, clears = 0, gmemPasses = 0, tiles = 0, binnedPasses = 0, clearsDropped = 0, drawsDropped = 0; uint64_t pixelsDropped = 0; };
    const Counts& counts() const { return counts_; }
    enum PassKind : uint32_t { kPassDraw = 0, kPassCopy = 1, kPassClear = 2, kPassDispatch = 3 };
    struct PassTime {
        PassKind kind;
        uint32_t width, height, draws;
        double us;
        uint32_t tiles = 0;
        uint64_t tuneKey = 0;
        uint8_t attached = 0, touched = 0, fetch = 0, load = 0, clear = 0, store = 0;
        uint16_t binW = 0, binH = 0;
        bool binned = false, conditionalBlits = false, retiled = false;
        std::string sysmemWhy;
    };
    static constexpr uint32_t kMaxProfiled = 64;
    void setProfile(bool on) { profile_ = on; }
    struct DrawTime { std::string name; double us; uint32_t pass = 0, area[4] = {}; int32_t slot = -1; bool inBin = false; };
    static constexpr uint32_t kMaxProfiledDraws = 512;
    void setProfileDraws(bool on) { profileDraws_ = on; }
    std::vector<DrawTime> drawTimes() const;
    void setGmem(bool on) { gmem_ = on; }
    enum : uint32_t { kGmemWholeArea = 1, kGmemEveryAttachment = 2, kGmemFetchBarrier = 4, kGmemFetchNoBarrier = 64, kGmemOrderAll = 128,
                      kGmemFetchWeight = 512, kGmemHeavyBarrier = 1024, kGmemNoShare = 8192, kGmemSysmemUnordered = 16384,
                      kGmemAlwaysDual = 32768, kGmemNoLikely = 65536 };
    void setGmemOff(uint32_t bits) { gmemOff_ = bits; }
    void setGmemTuned(bool on) { tuning_ = on; }
    void setGmemMinDraws(uint32_t draws) { gmemMinDraws_ = draws; }
    static constexpr uint32_t kFetchWeight = 8;
    uint32_t gmemWeight(uint32_t draws, uint32_t fetches) const {
        if ((gmemOff_ & kGmemFetchWeight) || fetches == 0) return draws;
        return draws + kFetchWeight * fetches;
    }
    void setGmemBinning(bool on) { gmemBinning_ = on; }
    void setGmemCost(bool conditionalBlits, bool retile) {
        gmemConditionalBlits_ = conditionalBlits;
        gmemRetile_ = retile;
    }
    void setNullFsTextures(bool on) { nullFsTextures_ = on; }
    const std::string& gmemRefusal() const { return gmemWhy_; }
    size_t streamWords() const { return stream_.words().size(); }
    size_t streamCapacity() const { return stream_.capacity(); }
    size_t passStreamCapacity() const {
        const auto* p = open_ ? open_.get() : sparePass_.get();
        return p ? p->bodies.capacity() + p->sysStream.capacity() : 0;
    }
    std::vector<PassTime> passTimes() const;
    size_t passTimeCount() const { return profiled_.size(); }
    double passMicroseconds(size_t i) const;
    const PassTime* passInfo(size_t i) const { return i < profiled_.size() ? &profiled_[i] : nullptr; }
    const char* passSysmemWhy(size_t i) const { return i < profiled_.size() ? profiled_[i].sysmemWhy.c_str() : ""; }

private:
    friend class CommandQueue;
    explicit CommandBuffer(CommandQueue& queue) : queue_(queue) {}
public:
    ~CommandBuffer();
private:
    bool fail(const std::string& why);
    bool skipRefused_ = false;
    Counts counts_;
    bool profile_ = false;
    bool tuning_ = false;
    bool profileDraws_ = false;
    std::vector<DrawTime> drawsProfiled_;
    uint32_t timedDraws_ = 0;
    std::shared_ptr<Buffer> drawStamps_;
    void drawStamp(uint32_t slot, pm4::Stream* into = nullptr);
    bool gmem_ = true;
    uint32_t gmemOff_ = 0;
    uint32_t gmemMinDraws_ = 0;
    bool gmemBinning_ = false;
    bool gmemConditionalBlits_ = false, gmemRetile_ = false;
    bool nullFsTextures_ = false;
    uint32_t gmemClears_ = 0, gmemClearWords_[kMaxColorOutputs][4] = {};
    std::string gmemWhy_;
    std::unordered_map<uint64_t, uint32_t> ordinals_;
    std::vector<PassTime> profiled_;
    std::shared_ptr<Buffer> profileStamps_;
    bool passStamped_ = false, fetchTuning_ = false;
    PassTime* activePassTime() { return passStamped_ ? &profiled_.back() : nullptr; }
    void stamp(uint32_t slot);
    void stampStart(PassKind kind, uint32_t width, uint32_t height, bool fetchTrial = false);
    void stampEnd();
    uint32_t skipped_ = 0;
    std::string lastSkipped_;
    bool dispatchAny(const Kernel& kernel, const uint32_t* groups, const Buffer* args, uint64_t offset, const uint32_t* local, const Bindings& bindings,
                     const uint32_t* immediates, const compute::Options& options);
    void finish(Status s, bool notify = true);
    void notifyDone();
    void detachQueue() { queueDetached_ = true; }
    void use(const Buffer& b, bool write) { uses_.push_back(BoUse{&b.bo(), write}); }
public:
    class RegShadow {
    public:
        bool hold(uint32_t reg, uint32_t value) {
            if (2 * (used_ + 1) > slots_.size()) grow();
            const uint32_t key = now_ << 18 | reg;
            const size_t mask = slots_.size() - 1;
            for (size_t i = place(reg) & mask;; i = (i + 1) & mask) {
                Slot& s = slots_[i];
                if (s.key == key) {
                    const bool same = s.value == value;
                    s.value = value;
                    return same;
                }
                if (s.key >> 18 != now_) {
                    s = Slot{key, value};
                    used_++;
                    return false;
                }
            }
        }
        void clear() {
            used_ = 0;
            if (++now_ < 1u << 14) return;
            std::fill(slots_.begin(), slots_.end(), Slot{});
            now_ = 1;
        }
    private:
        struct Slot { uint32_t key = 0, value = 0; };
        static size_t place(uint32_t reg) { return (reg >> 6) * 2654435761u >> 20 << 6 | (reg & 63); }
        void grow() {
            const std::vector<Slot> old = std::move(slots_);
            slots_.assign(std::max<size_t>(2048, old.size() * 2), Slot{});
            used_ = 0;
            for (const Slot& s : old) {
                if (s.key >> 18 == now_) hold(s.key & 0x3ffff, s.value);
            }
        }
        std::vector<Slot> slots_;
        uint32_t now_ = 1;
        size_t used_ = 0;
    };

private:
    struct OpenPass {
        RenderPass pass;
        render::Options options;
        uint64_t table;
        RegShadow regs;
        std::vector<uint8_t> staticKey;
        bool gmem = false;
        render::GmemPlan plan;
        pm4::Stream bodies;
        RegShadow bodyRegs;
        struct FetchDescriptor { uint8_t* words; uint32_t attachment; };
        std::vector<FetchDescriptor> fetchDescriptors;
        uint32_t prefixDraws = 0;
        size_t prefixWords = 0, prefixFetchDescriptors = 0;
        uint32_t suffixDraws = 0;
        size_t suffixWords = 0, suffixFetchDescriptors = 0;
        size_t drawsAt = 0, sysDrawsAt = 0;
        bool sideEffects = false;
        bool colorBufferRead = false;
        uint32_t attachmentArea[kMaxColorOutputs][4] = {};
        uint32_t area[4] = {~0u, ~0u, 0, 0};
        uint32_t written = 0, read = 0;
        bool goesOn = false;
        bool dual = false;
        bool canSwitchFetchToSysmem = false;
        bool compareLargeColorPass = false;
        pm4::Stream sysStream, headGmem;
        uint32_t clears = 0;
        uint32_t clearWords[kMaxColorOutputs][4] = {};
        uint64_t kind = 0;
        uint32_t ordinal = 0, draws = 0;
        uint32_t fetches = 0;
        uint32_t blends = 0;
        uint32_t missed = 0;
        bool lastFetched = false;
        uint64_t preloaded[2] = {};
        bool drawStates = false;
        bool continued = false;
        bool replacedColor0 = false;
        struct ClearBlit { uint8_t where; uint8_t attachment; size_t at; };
        std::vector<ClearBlit> clearBlits;
        struct Placed { render::Quad quad; uint32_t area[4], whole[4]; size_t at, sysAt; bool around = false; };
        std::vector<Placed> placed;
    };
    void noteClearBlits(const RenderPass& pass, const pm4::Stream& s, size_t from, uint32_t skip, uint8_t where);
    void moveClearBlits(uint8_t from, size_t base);
    void dropDiscardedClears();
    void closePass();
    std::unique_ptr<OpenPass> takePass();
    void retirePass();
    std::unique_ptr<OpenPass> sparePass_;
    void useAttachments(const RenderPass& pass);
    void dropDraws();
    void placeDraw(const Program& program, const RenderPass& pass, const Draw& d, const Bindings& vsBindings, uint32_t writes, bool alone, size_t at, size_t sysAt);
    void checkQuads();
    std::vector<render::Quad> quads_;
    struct Covered { render::Quad quad; uint32_t area[4], inside[4]; bool above; };
    std::vector<Covered> covered_;
    std::unique_ptr<OpenPass> open_;
    struct Piece {
        std::shared_ptr<Buffer> buffer;
        uint64_t offset = 0;
        uint64_t gpuAddress() const { return buffer->gpuAddress() + offset; }
        uint8_t* contents() const { return static_cast<uint8_t*>(buffer->contents()) + offset; }
    };
    bool piece(uint64_t bytes, Piece* out, std::string* why);
    std::shared_ptr<Buffer> slab_;
    uint64_t slabUsed_ = 0;
    std::vector<std::shared_ptr<Buffer>> slabs_;
    struct Uploaded {
        uint32_t numWords;
        uint64_t sampleHash;
        uint64_t gpuAddress;
    };
    uint64_t programAddress(const Kernel& k, std::string* why);
    std::unordered_multimap<const uint32_t*, Uploaded> uploaded_;

    CommandQueue& queue_;
    std::atomic<Status> status_{kNotEnqueued};
    std::string error_;
    pm4::Stream stream_;
    pm4::Stream drawBody_, drawBodySys_;
    std::vector<uint8_t> drawStaticKey_;
    std::vector<BoUse> uses_;
    std::unordered_set<std::shared_ptr<const Buffer>> kept_;
    std::unordered_set<std::shared_ptr<const void>> keptAny_;
    std::vector<std::function<void(CommandBuffer&)>> handlers_;
    std::mutex lock_;
    std::condition_variable done_;
    bool finished_ = false;
    bool queueDetached_ = false;
    uint32_t fence_ = 0;
    uint64_t faultsAtCommit_ = 0;
    std::unique_ptr<Bo> commands_;
    int64_t committedAt_ = 0, completedAt_ = 0;
};

class CommandQueue : public std::enable_shared_from_this<CommandQueue> {
public:
    static std::shared_ptr<CommandQueue> make(Gpu& gpu, std::string* why);
    ~CommandQueue();

    std::shared_ptr<CommandBuffer> commandBuffer();
    Gpu& gpu() { return gpu_; }
    size_t idleCommandBuffers();
    std::shared_ptr<Texture> nullTexture(std::string* why);
    std::shared_ptr<Buffer> privateMemory(uint32_t bytes, bool perWave, PrivateMemory* out, std::string* why);
    std::shared_ptr<Buffer> vscBuffer(std::string* why);
    std::shared_ptr<Buffer> programBuffer(const Kernel& k, std::string* why);
    std::shared_ptr<Buffer> takeSlab(uint64_t bytes, std::string* why);
    void giveSlabs(std::vector<std::shared_ptr<Buffer>>* slabs);
    std::shared_ptr<Buffer> takeBuffer(uint64_t bytes, std::string* why);
    void giveBuffer(std::shared_ptr<Buffer> b);
    bool binningOk() const { return !vscOverflowed_.load(); }
    void checkVsc();
    bool preferGmem(uint64_t key, bool fetchTrial = false);
    void tuned(uint64_t key, bool gmem, double us);
    uint32_t lastDraws(uint64_t kind, uint32_t ordinal);
    uint32_t peakDraws(uint64_t kind, uint32_t ordinal);
    void noteDraws(uint64_t kind, uint32_t ordinal, uint32_t draws);
    static constexpr uint32_t kStablePasses = 4;
    static constexpr uint32_t kRetrialPasses = 32;
    int recordingMode(uint64_t kind, uint32_t ordinal, uint32_t bar, bool fetchTrial = false);
    void noteRecording(uint64_t kind, uint32_t ordinal, uint32_t bar, uint32_t draws, uint32_t weight, bool discards = false,
                       bool fetching = false, uint64_t fetchKey = 0);
    static constexpr uint32_t kLikelyTimes = 16;
    uint32_t likelyTouched(uint64_t kind, uint32_t ordinal);
    void noteTouched(uint64_t kind, uint32_t ordinal, uint32_t touched);

private:
    friend class CommandBuffer;
    CommandQueue(Gpu& gpu, uint32_t id) : hold_(gpu), gpu_(gpu), id_(id) {}
    void submit(std::shared_ptr<CommandBuffer> cb);
    void waiter();
    std::unique_ptr<Bo> takeCommandBo(size_t bytes, int* error);

    Gpu::QueueHold hold_;
    Gpu& gpu_;
    std::shared_ptr<Texture> null_;
    std::shared_ptr<Buffer> vsc_;
    std::mutex poolLock_;
    std::unordered_map<uint64_t, std::vector<std::shared_ptr<Buffer>>> freeBuffers_;
    uint64_t freeBytes_ = 0;
    struct Resident { std::vector<uint32_t> words; std::shared_ptr<Buffer> buffer; };
    std::unordered_multimap<const uint32_t*, Resident> resident_;
    uint64_t residentBytes_ = 0;
    std::atomic<bool> vscOverflowed_{false};
    std::vector<std::shared_ptr<Buffer>> private_[2];
    uint32_t privatePerFiber_[2] = {0, 0};
    uint32_t id_;
    std::mutex submitLock_;
    std::mutex lock_;
    struct Tune {
        double us[2] = {0, 0}; uint32_t runs[2] = {0, 0}; uint32_t passes = 0;
        bool nextFetchGmem() const;
    };
    std::unordered_map<uint64_t, Tune> tune_;
    std::unordered_map<uint64_t, uint32_t> lastDraws_;
    struct Peak { uint32_t draws = 0, below = 0; };
    struct Recording { uint32_t bar = 0, cls = 0, streak = 0; int mode = -1; uint64_t fetchKey = 0; };
    std::unordered_map<uint64_t, Recording> recordings_;
    std::unordered_map<uint64_t, Peak> peakDraws_;
    struct Touched { uint32_t times = 0; uint32_t at[kMaxColorOutputs] = {}; };
    std::unordered_map<uint64_t, Touched> touched_;
    std::condition_variable changed_;
    std::deque<std::shared_ptr<CommandBuffer>> inFlight_;
    std::vector<std::unique_ptr<Bo>> idle_;
    std::vector<std::unique_ptr<CommandBuffer::OpenPass>> sparePasses_;
    std::vector<pm4::Words> spareStreams_;
    bool quit_ = false;
    std::thread thread_;
};

}
