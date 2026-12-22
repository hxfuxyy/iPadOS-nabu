#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace hakios::metal {

enum Request : uint32_t {
    kGemClose = 0x09,
    kGetParam = 0x40,
    kGemNew = 0x42,
    kGemInfo = 0x43,
    kGemCpuPrep = 0x44,
    kGemCpuFini = 0x45,
    kGemSubmit = 0x46,
    kWaitFence = 0x47,
    kSubmitQueueNew = 0x4a,
    kSubmitQueueClose = 0x4b,
    kHakiosSurface = 0x7e,
};

struct MsmTimespec { int64_t seconds, nanoseconds; };
struct MsmParam { uint32_t pipe, param; uint64_t value; uint32_t len, pad; };
struct MsmGemNew { uint64_t size; uint32_t flags, handle; };
struct MsmGemInfo { uint32_t handle, info; uint64_t value; uint32_t len, pad; };
struct MsmGemCpuPrep { uint32_t handle, op; MsmTimespec timeout; };
struct MsmGemCpuFini { uint32_t handle; };
struct MsmSubmitCmd { uint32_t type, submit_idx, submit_offset, size, pad, nr_relocs; uint64_t relocs; };
struct MsmSubmitBo { uint32_t flags, handle; uint64_t presumed; };
struct MsmGemSubmit {
    uint32_t flags, fence, nr_bos, nr_cmds;
    uint64_t bos, cmds;
    int32_t fence_fd;
    uint32_t queueid;
    uint64_t in_syncobjs, out_syncobjs;
    uint32_t nr_in_syncobjs, nr_out_syncobjs, syncobj_stride, pad;
};
struct MsmWaitFence { uint32_t fence, flags; MsmTimespec timeout; uint32_t queueid; };
struct MsmSubmitQueue { uint32_t flags, prio, id; };
struct DrmGemClose { uint32_t handle, pad; };
struct HakiosSurface { uint32_t surface, handle; uint64_t size; uint32_t offset, rowBytes, width, height, pixelFormat, planes; };
constexpr uint32_t kHakiosDescribe = 0xffffffffu;

static_assert(sizeof(MsmParam) == 24 && sizeof(MsmGemNew) == 16 && sizeof(MsmGemInfo) == 24, "msm_drm.h layout");
static_assert(sizeof(MsmSubmitCmd) == 32 && sizeof(MsmSubmitBo) == 16 && sizeof(MsmGemSubmit) == 72, "msm_drm.h layout");
static_assert(sizeof(MsmWaitFence) == 32, "msm_drm.h layout");
static_assert(sizeof(HakiosSurface) == 40, "hakios.gpu.cpp layout");

struct SurfaceInfo {
    uint64_t size = 0;
    uint32_t offset = 0, rowBytes = 0, width = 0, height = 0, pixelFormat = 0, planes = 0;
};

enum : uint32_t {
    kPipe3D = 1,
    kParamGpuId = 1,
    kParamGmemSize = 2,
    kParamChipId = 3,
    kParamMaxFreq = 4,
    kParamTimestamp = 5,
    kParamGmemBase = 6,
    kParamPriorities = 7,
    kParamPpPgtable = 8,
    kParamFaults = 9,
    kParamSuspends = 10,
    kParamHighestBankBit = 0x10,
    kParamRaytracing = 0x11,
    kParamUbwcSwizzle = 0x12,
    kParamMacrotileMode = 0x13,
    kInfoGetOffset = 0,
    kInfoGetIova = 1,
    kBoGpuReadOnly = 0x2,
    kBoWriteCombined = 0x00020000,
    kSubmitBoRead = 0x1,
    kSubmitBoWrite = 0x2,
    kSubmitCmdBuf = 1,
};

class Transport {
public:
    virtual ~Transport() = default;
    virtual int call(uint32_t request, void* data, size_t size) = 0;
    virtual void* map(uint32_t handle, uint64_t size) = 0;
    virtual void unmap(uint32_t handle, void* address) = 0;
    virtual int64_t nowNs() = 0;
};

std::unique_ptr<Transport> openKernelGpu(std::string* why);

class Gpu;

class Bo {
public:
    ~Bo();
    Bo(const Bo&) = delete;
    Bo& operator=(const Bo&) = delete;

    uint32_t handle() const { return handle_; }
    uint64_t size() const { return size_; }
    uint64_t gpuAddress() const { return iova_; }
    void* cpu() const { return cpu_; }

private:
    friend class Gpu;
    Bo(Gpu& gpu, uint32_t handle, uint64_t size, uint64_t iova, void* cpu, uint32_t flags = 0)
        : gpu_(gpu), handle_(handle), size_(size), iova_(iova), cpu_(cpu), flags_(flags) {}
    Gpu& gpu_;
    uint32_t handle_;
    uint64_t size_;
    uint64_t iova_;
    void* cpu_;
    uint32_t flags_ = 0;
    bool owned_ = true;
    bool counted_ = false;
    bool poolable_ = false;
};

struct BoUse {
    const Bo* bo;
    bool write;
};

void forgetSurfaceBuffers(const class Gpu* gpu);

class Gpu {
public:
    explicit Gpu(std::unique_ptr<Transport> transport) : t_(std::move(transport)) {}
    ~Gpu();

    class QueueHold {
    public:
        explicit QueueHold(Gpu& gpu);
        ~QueueHold();
        QueueHold(const QueueHold&) = delete;
        QueueHold& operator=(const QueueHold&) = delete;

    private:
        Gpu& gpu_;
    };

    int param(uint32_t which, uint64_t* value);
    uint32_t chipId();
    uint64_t faults();

    void setPoolEnabled(bool on) { poolEnabled_ = on; }
    bool poolEnabled() const { return poolEnabled_; }

    std::unique_ptr<Bo> newBo(uint64_t size, uint32_t flags, int* error, bool zero = true, bool* reused = nullptr);
    uint64_t allocatedBytes() const { return allocated_.load(std::memory_order_relaxed); }
    std::unique_ptr<Bo> surfaceBo(uint32_t surfaceId, SurfaceInfo* info, int* error);
    void disown(std::unique_ptr<Bo> bo);
    void disown(Bo& bo);

    int newQueue(uint32_t priority, uint32_t* id);
    void closeQueue(uint32_t id);

    int submit(uint32_t queue, const Bo& commands, uint32_t offsetBytes, uint32_t words, const std::vector<BoUse>& uses,
               uint32_t* fence);
    int submit(uint32_t queue, const Bo& commands, const std::vector<std::pair<uint32_t, uint32_t>>& runs, const std::vector<BoUse>& uses,
               uint32_t* fence);
    static constexpr size_t kMaxSubmitCmds = 128;

    int wait(uint32_t queue, uint32_t fence, int64_t timeoutNs);

    int cpuPrep(const Bo& bo, uint32_t op, int64_t timeoutNs);
    void cpuFini(const Bo& bo);

    Transport& transport() { return *t_; }

private:
    friend class Bo;
    struct PooledBo {
        uint32_t handle;
        uint32_t flags;
        uint64_t size;
        uint64_t iova;
        void* cpu;
    };
    std::mutex queuesLock_;
    std::condition_variable queuesGone_;
    uint32_t queues_ = 0;
    std::atomic<uint64_t> allocated_{0};
    std::mutex poolLock_;
    std::vector<PooledBo> pool_;
    uint64_t poolBytes_ = 0;
    bool poolEnabled_ = false;
    bool closing_ = false;
    void release(Bo& bo);
    std::unique_ptr<Transport> t_;
};

}
