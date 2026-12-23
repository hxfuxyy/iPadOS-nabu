#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOSubMemoryDescriptor.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <mach/mach_time.h>
#include <mach/vm_param.h>
extern "C" void flush_dcache64(addr64_t addr, unsigned count, int phys);
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/vnode.h>

#include "MiniIOSurface.h"
#include <vm/vm_kern_xnu.h>
extern "C" unsigned int vm_page_free_count, vm_page_wire_count;

extern "C" void hakios_tl(const char * format, ...) __printflike(1, 2);

extern "C" {
/* bsd/dev/board/adreno.c ("the GPU kept on"; declared in bsd/sys/board/input.h, which is not seen from here) */
bool hakios_gpu_ready(void);
bool hakios_gpu_parameter(uint32_t which, uint64_t * value);
uint64_t hakios_gpu_address(uint64_t size);
void hakios_gpu_address_free(uint64_t address, uint64_t size);
void hakios_gpu_space(uint64_t * used, uint32_t * live, uint64_t * largest, unsigned * holes, unsigned * most,
    uint64_t * lost, uint32_t * refused);
extern uint32_t gpu_va;
bool hakios_gpu_map(uint64_t address, uint64_t phys, bool read_only);
void hakios_gpu_mapped(void);
void hakios_gpu_unmap(uint64_t address, uint64_t size);
void hakios_gpu_to_memory(void * start, uint64_t size);
uint32_t hakios_gpu_submit(const uint64_t * addresses, const uint32_t * words, uint32_t count);
uint32_t hakios_gpu_submit_as(const uint64_t * addresses, const uint32_t * words, uint32_t count, uint32_t tag);
void hakios_gpu_worked_by(uint32_t tag, uint64_t * microseconds, uint32_t * submissions, uint64_t * queued_us, uint32_t * queued_most_us);
uint64_t hakios_gpu_dcvs_deadline(void);
uint64_t hakios_gpu_dcvs_idle(void);
void hakios_gpu_dcvs_park_dark(void);
extern uint32_t gpu_log;
bool hakios_gpu_done(uint32_t fence);
uint32_t hakios_gpu_last(void);
void hakios_gpu_worked(uint64_t * microseconds, uint32_t * submissions, uint32_t by[7]);
void hakios_gpu_report(const char * why);
bool hakios_gpu_recover(void);
void hakios_gpu_stop(void);

void HakiosGPUStart(void);
void HakiosGPUStop(void);
void HakiosGPUArmIdle(uint64_t deadline);
void HakiosGPUWakeIdle(void);
void MiniIOMobileFramebufferShow(const uint8_t * pixels, uint32_t width, uint32_t height, uint32_t rowBytes);
}

/* Linux's include/uapi/drm/msm_drm.h and drm.h: the requests' numbers and structures. */
enum {
	kDrmGemClose            = 0x09,
	kMsmGetParam            = 0x40,
	kMsmSetParam            = 0x41,
	kMsmGemNew              = 0x42,
	kMsmGemInfo             = 0x43,
	kMsmGemCpuPrep          = 0x44,
	kMsmGemCpuFini          = 0x45,
	kMsmGemSubmit           = 0x46,
	kMsmWaitFence           = 0x47,
	kMsmGemMadvise          = 0x48,
	kMsmSubmitQueueNew      = 0x4a,
	kMsmSubmitQueueClose    = 0x4b,
	kMsmSubmitQueueQuery    = 0x4c,
	kHakiosUserMemory      = 0x7b,
	kHakiosHost            = 0x7c,
	kHakiosGPUWorked       = 0x7d,
	kHakiosSurface         = 0x7e,
	kHakiosShow            = 0x7f,
};

struct msm_timespec {
	int64_t seconds, nanoseconds;
};
struct msm_param {
	uint32_t pipe, param;
	uint64_t value;
	uint32_t len, pad;
};
struct msm_gem_new {
	uint64_t size;
	uint32_t flags, handle;
};
struct msm_gem_info {
	uint32_t handle, info;
	uint64_t value;
	uint32_t len, pad;
};
struct msm_gem_cpu_prep {
	uint32_t handle, op;
	struct msm_timespec timeout;
};
struct msm_gem_submit_cmd {
	uint32_t type, submit_idx, submit_offset, size, pad, nr_relocs;
	uint64_t relocs;
};
struct msm_gem_submit_bo {
	uint32_t flags, handle;
	uint64_t presumed;
};
struct msm_gem_submit {
	uint32_t flags, fence, nr_bos, nr_cmds;
	uint64_t bos, cmds;
	int32_t fence_fd;
	uint32_t queueid;
	uint64_t in_syncobjs, out_syncobjs;
	uint32_t nr_in_syncobjs, nr_out_syncobjs, syncobj_stride, pad;
};
struct msm_wait_fence {
	uint32_t fence, flags;
	struct msm_timespec timeout;
	uint32_t queueid;
};
struct msm_gem_madvise {
	uint32_t handle, madv, retained;
};
struct msm_submitqueue {
	uint32_t flags, prio, id;
};
struct msm_submitqueue_query {
	uint64_t data;
	uint32_t id, param, len, pad;
};
struct drm_gem_close {
	uint32_t handle, pad;
};
struct hakios_user_memory {
	uint64_t address, size;
	uint32_t handle;
	uint32_t flags;
};
/*
 * kHakiosHost: `bytes` of the caller's memory from `address` (both 4 KB aligned) as a buffer: the pages are wired and entered
 * into the GPU's address space for as long as the buffer is there, and pushed out of the cache before every submission that
 * names the buffer (the memory is the program's ordinary, cached memory). Back: the buffer.
 */
struct hakios_host {
	uint64_t address;
	uint64_t bytes;
	uint32_t handle;
	uint32_t flags;
};
#define GPU_BUFFER_HOST         0x40000000u

struct hakios_surface {
	uint32_t surface;
	uint32_t handle;
	uint64_t size;
	uint32_t offset, rowBytes;
	uint32_t width, height, pixelFormat, planes;
};
struct hakios_show {
	uint64_t pixels;
	uint32_t width, height, rowBytes, pad;
};
/*
 * kHakiosGPUWorked: the GPU-side time of a measurement. bsd/dev/board/adreno.c times every
 * submission off CP_ALWAYS_ON_COUNTER (19.2 ticks a microsecond). Reading resets the counters
 * (hakios_gpu_worked(): "since this was last asked"): read once to zero them, do the work, read
 * again. Two readers at once each get part of it, and the kernel's five-second report in submit()
 * shares the same counters, so its lines show gaps while this is used.
 */
struct hakios_worked {
	uint64_t microseconds;
	uint32_t submissions;
	uint32_t by[7];
};

#define kHakiosDescribe        0xffffffffu

#define MSM_INFO_GET_OFFSET     0
#define MSM_INFO_GET_IOVA       1
#define MSM_INFO_SET_NAME       2
#define MSM_INFO_SET_IOVA       4
#define MSM_INFO_GET_FLAGS      5
#define MSM_BO_GPU_READONLY     0x00000002
#define MSM_PREP_NOSYNC         0x04
#define MSM_SUBMIT_CMD_BUF      1
#define MSM_SUBMIT_FENCE_FD_OUT 0x20000000

#define MSM_SUBMIT_BO_READ      0x0001
#define MSM_SUBMIT_BO_WRITE     0x0002
#define GPU_BUFFERS             8192
#define GPU_BUFFER_MAX          (256u << 20)
#define GPU_SUBMIT_CMDS         128
#define GPU_IB_WORDS_MOST       0xfffffu
#define GPU_SUBMIT_BOS          8192
#define GPU_SHOWN_WAIT_MS       30
#define GPU_SUBMIT_BO_TRACK     0x8000u

#define GPU_PATIENCE_MS         5000
#define GPU_ASK_AGAIN_US        50
#define GPU_ASK_AGAIN_SLOW_US   150
#define GPU_WAIT_FAST_US        500
#define GPU_PUSH_AGAIN_MS       16

static IOLock * gGPULock;
static thread_call_t gGPUIdleCall;
static thread_call_t gGPUStockCall;
static void gpuStock(thread_call_param_t, thread_call_param_t);

/* Called with gGPULock held, including from the delayed worker. */
void
HakiosGPUArmIdle(uint64_t deadline)
{
	if (gGPUIdleCall != NULL && deadline != 0) {
		thread_call_enter_delayed(gGPUIdleCall, deadline);
	}
}

void
HakiosGPUWakeIdle(void)
{
	thread_call_t call = __atomic_load_n(&gGPUIdleCall, __ATOMIC_ACQUIRE);

	if (call != NULL) {
		thread_call_enter(call);
	}
}

static void
gpuIdle(thread_call_param_t, thread_call_param_t)
{
	IOLockLock(gGPULock);
	HakiosGPUArmIdle(hakios_gpu_dcvs_idle());
	IOLockUnlock(gGPULock);
}

extern "C" void
hakios_gpu_park_for_sleep(void)
{
	if (gGPULock == NULL) {
		return;
	}
	IOLockLock(gGPULock);
	hakios_gpu_dcvs_park_dark();
	IOLockUnlock(gGPULock);
}

static bool gGPUReported;
static bool gGPUCached;                         /* boot-arg gpu_cached=1 */
/*
 * boot-arg gpu_fair_ms=N: the GPU has one ring and no preemption, so a program that hands it frame after frame (the wallpaper's
 * 40-55 ms ones, widgets) has the window server's frames wait behind all of them. Every program but backboardd and
 * SpringBoard then submits only once every other such program's submission is done, the window server's last one is done
 * too while it draws, and at most one of theirs has gone since the window server's last, or N milliseconds have gone by:
 * at most one of them is ahead of the window server's next. (0: off.) An app (not its extensions) only waits for its
 * own submission kGPUAppAhead before this one: a game's frame is several of them.
 */
static uint32_t gGPUFairMs = 16;
static constexpr uint32_t kGPUBgBurst = 2;
static constexpr uint32_t kGPUAppAhead = 4;
static constexpr uint32_t kGPUPosterGapMs = 66;
static uint64_t gGPUPosterLast;
#define GPU_UI_ACTIVE_MS        100
#define GPU_TAGS                32
static struct {
	int pid;
	uint32_t users;
	bool ui;
	char name[20];
} gGPUTag[GPU_TAGS];
static uint32_t gGPUBgLast;
static uint32_t gGPUUiFence;
static uint32_t gGPUBgSinceUi;
static uint64_t gGPUUiLast;

extern "C" uint64_t
hakios_gpu_ui_last(void)
{
	return __atomic_load_n(&gGPUUiLast, __ATOMIC_RELAXED);
}
extern "C" void hakios_cputop_start(void);
static TUNABLE(uint32_t, gGPUClientSnapshot, "gpu_client_snapshot", 1);
static bool gGPUSaidSetIova;

/* What the last seconds' submissions were and cost here, for the log. */
static struct {
	uint64_t since, flushing, waiting, taking;
	uint64_t flushed;
	uint32_t submissions, commands, buffers, surfaces, waits, over;
	uint32_t made, given_again, stocked;
	uint64_t making;
	uint32_t shownWaits;
	uint32_t olderPending[3];
	uint32_t uiSubmits, uiBehindBg, bgSubmits, bgHeld, uiOlder[3], posterSubmits, posterHeld;
	uint32_t bgAdmissionHeld, bgAdmissionTimeout, appSubmits, appHeld;
	uint64_t appHolding, bgHolding, posterHolding;
} gGPUStat;

/* Wait for the 3D core to be done with submission `fence`; with the lock held, which is let go of while waiting. */
static bool
gpuWait(uint32_t fence, uint64_t milliseconds)
{
	if (hakios_gpu_done(fence)) {
		return true;
	}
	uint64_t began = mach_absolute_time(), patience, fastWindow;

	nanoseconds_to_absolutetime(milliseconds * NSEC_PER_MSEC, &patience);
	nanoseconds_to_absolutetime(GPU_WAIT_FAST_US * NSEC_PER_USEC, &fastWindow);
	if (patience != 0 && !gGPUReported) {
		IOLockUnlock(gGPULock);
		for (;;) {
			uint64_t elapsed = mach_absolute_time() - began;
			delay_for_interval(elapsed < fastWindow ? GPU_ASK_AGAIN_US : GPU_ASK_AGAIN_SLOW_US, NSEC_PER_USEC);
			if (hakios_gpu_done(fence)) {
				IOLockLock(gGPULock);
				gGPUStat.waits++;
				gGPUStat.waiting += mach_absolute_time() - began;
				return true;
			}
			if (mach_absolute_time() - began >= patience || __atomic_load_n(&gGPUReported, __ATOMIC_RELAXED)) {
				break;
			}
		}
		IOLockLock(gGPULock);
		if (hakios_gpu_done(fence)) {
			gGPUStat.waits++;
			gGPUStat.waiting += mach_absolute_time() - began;
			return true;
		}
	}
	/*
	 * A wait of a second or more that came to nothing: the core has stopped answering. What it
	 * and its SMMU context say is put down, and then, with boot-arg gpu_recover=1, the core is
	 * reset and started again, which gives up the submission that hung and leaves later ones
	 * the core's own. Without that -- or if it does not work -- nothing is waited for again in
	 * this run: a GPU that may yet write memory of ours is given nothing more. Either way this
	 * wait has failed, and says so: the submission did not finish.
	 */
	if (milliseconds >= 1000 && !gGPUReported) {
		hakios_gpu_report("no answer");
		gGPUReported = !hakios_gpu_recover();
	}
	return false;
}

static bool
gpuBackgroundAdmission(void)
{
	uint64_t deadline = 0, budget;
	uint32_t previous = 0;
	bool held = false;

	nanoseconds_to_absolutetime(NSEC_PER_SEC, &budget);
	while (gGPUBgLast != 0 && !hakios_gpu_done(gGPUBgLast)) {
		if (previous != gGPUBgLast) {
			previous = gGPUBgLast;
			deadline = mach_absolute_time() + budget;
		}
		if (gGPUReported || mach_absolute_time() >= deadline) {
			gGPUStat.bgAdmissionTimeout++;
			return false;
		}
		if (!held) {
			gGPUStat.bgAdmissionHeld++;
			held = true;
		}
		(void)gpuWait(gGPUBgLast, gGPUFairMs);
	}
	return !gGPUReported;
}

/* gpu_present=1: Nabu's full-panel linear copy. One outstanding scanout writer;
 * its source, mapping and command page stay protected until the fence retires.
 * Never take a display lock here. Cache four mappings, not 4000 PTEs/frame. */
#include "AdrenoPresent.h"
#include <machine/machine_routines.h>
static TUNABLE(uint32_t, gGPUPresent, "gpu_present", 0);
/* fb_flip=1: SM8150 full-panel contiguous BGRA page flips after firmware
 * route/bypass checks; 0 (default): existing copy path. A refused flip tries
 * the A640 copy even without gpu_present=1. See Documentation/display-flip.md. */
static TUNABLE(uint32_t, gFBFlip, "fb_flip", 0);
extern "C" void hakios_display_flip_pool_settle(void);
extern "C" void hakios_display_flip_pool_lose(IOMemoryDescriptor * memory);
static struct PresentMapping {
    IOMemoryDescriptor *memory;
    uint64_t address, size;
} gPresentSources[4], gPresentCommands;
static uint64_t gPresentPanel;
static unsigned gPresentNext;
static MiniIOSurface *gPresentSurface;
static uint32_t gPresentFence;
static uint64_t gPresentBegan;
static thread_call_t gPresentCall;
/* gpu_present_stats=1: every five seconds, average microseconds in previous-blit
 * drain, mapping/command preparation, cache clean and ring submission; CPU-source count. */
static TUNABLE(uint32_t, gPresentStats, "gpu_present_stats", 0);

/* With gGPULock held. Retirement also runs without another swap, so the last
 * displayed surface cannot stay pinned forever. Stop before releasing anything
 * on timeout: recovery must never allow delayed writes into CPU fallback. */
static void
presentRetire(void)
{
    if (!gPresentSurface) return;
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time() - gPresentBegan, &ns);
    if (!hakios_gpu_done(gPresentFence)) {
        if (ns < 2000ull * NSEC_PER_MSEC) return;
        hakios_gpu_report("A640 asynchronous presenter timeout");
        gGPUReported = true;
        hakios_gpu_stop();
        hakios_tl("HakiosGPU: presenter stopped; CPU fallback\n");
    }
    if (gPresentSurface->flipPoolBacked && !gGPUReported) {
        for (auto &m : gPresentSources) {
            if (m.memory != gPresentSurface->memory) continue;
            hakios_gpu_unmap(m.address, m.size);
            hakios_gpu_address_free(m.address, m.size);
            m.memory->release();
            bzero(&m, sizeof(m));
        }
    }
    OSDecrementAtomic((volatile SInt32 *)&gPresentSurface->shownReading);
    gPresentSurface->release();
    gPresentSurface = NULL;
    gPresentFence = 0;
    hakios_display_flip_pool_settle();
}

static void
presentCompleted(thread_call_param_t unused0 __unused, thread_call_param_t unused1 __unused)
{
    IOLockLock(gGPULock);
    presentRetire();
    if (gPresentSurface) {
        uint64_t deadline;
        clock_interval_to_deadline(1, kMillisecondScale, &deadline);
        thread_call_enter_delayed(gPresentCall, deadline);
    }
    IOLockUnlock(gGPULock);
}

/* Only a following scanout writer waits. Drop the GPU lock between polls so
 * Metal submissions and fence waits keep progressing. Same 2 s deadline as the
 * completion worker, measured from submission, not from the following swap. */
static void
presentDrain(void)
{
    while (gPresentSurface) {
        presentRetire();
        if (!gPresentSurface) break;
        IOLockUnlock(gGPULock);
        delay_for_interval(GPU_ASK_AGAIN_US, NSEC_PER_USEC);
        IOLockLock(gGPULock);
    }
}

extern "C" void
HakiosGPUPresentDrain(void)
{
    if (!gGPULock) return;
    IOLockLock(gGPULock);
    presentDrain();
    IOLockUnlock(gGPULock);
}

static bool
presentMap(PresentMapping *m, IOMemoryDescriptor *memory, uint64_t offset, uint64_t size)
{
    m->address = hakios_gpu_address(size);
    if (!m->address) return false;
    bool ok = true;
    for (uint64_t i = 0; i < size && ok;) {
        IOByteCount length = 0;
        addr64_t phys = memory->getPhysicalSegment(offset + i, &length, kIOMemoryMapperNone);
        if (!phys || (phys & 4095) || length < 4096) {
            ok = false;
            break;
        }
        uint64_t run = MIN((uint64_t)length & ~4095ull, size - i);
        for (uint64_t p = 0; p < run && ok; p += 4096)
            ok = hakios_gpu_map(m->address + i + p, phys + p, false);
        i += run;
    }
    if (!ok) {
        hakios_gpu_unmap(m->address, size);
        hakios_gpu_address_free(m->address, size);
        m->address = 0;
        return false;
    }
    hakios_gpu_mapped();
    memory->retain();
    m->memory = memory;
    m->size = size;
    return true;
}

extern "C" bool
HakiosGPUPresent(MiniIOSurface *s, const uint8_t *panel)
{
    const uint64_t bytes = 6400ull * 2560;
    uint64_t chip = 0;
    if ((!gGPUPresent && gFBFlip != 1) || !gGPULock || s->client || s->info.width != 1600 || s->info.height != 2560 ||
        s->info.bytesPerRow != 6400 || s->info.pixelFormat != 0x42475241 || s->info.planeCount > 1  ||
        (s->info.offset & 63) || s->info.offset > s->info.allocSize || bytes > s->info.allocSize - s->info.offset ||
        ml_vtophys((vm_offset_t)panel) != 0x9c000000) {
        static int told;
        if (told++ < 4) {
            hakios_tl("HakiosGPU: present declined (gpu_present %u): lock %d client %d %ux%u rows %u format %#x planes %u offset %#llx alloc %#llx "
                "panel pa %#llx\n", (unsigned)gGPUPresent, gGPULock != NULL, s->client != NULL, (unsigned)s->info.width, (unsigned)s->info.height,
                (unsigned)s->info.bytesPerRow, (unsigned)s->info.pixelFormat, (unsigned)s->info.planeCount,
                (unsigned long long)s->info.offset, (unsigned long long)s->info.allocSize,
                (unsigned long long)ml_vtophys((vm_offset_t)panel));
        }
        return false;
    }
    IOLockLock(gGPULock);
    uint64_t began = mach_absolute_time(), drained, prepared, cleaned, submitted;
    bool ok = false;
    const char *why = NULL;
    presentDrain();
    drained = mach_absolute_time();
    if (!gPresentCall) gPresentCall = thread_call_allocate(presentCompleted, NULL);
    if (!gPresentCall) { why = "no completion worker"; goto out; }
    if (!hakios_gpu_ready() || gGPUReported || !hakios_gpu_parameter(3, &chip) || (uint32_t)chip != 0x06040001) {
        why = !hakios_gpu_ready() ? "the GPU is not ready" : gGPUReported ? "the GPU reported a fault" : "not the A640"; goto out;
    }
    if (!gPresentPanel) {
        uint64_t address = hakios_gpu_address(bytes);
        if (!address) { why = "no GPU address for the panel"; goto out; }
        bool mapped = true;
        for (uint64_t i = 0; i < bytes && mapped; i += 4096)
            mapped = hakios_gpu_map(address + i, 0x9c000000 + i, false);
        if (!mapped) {
            hakios_gpu_unmap(address, bytes); hakios_gpu_address_free(address, bytes); why = "the panel not mapped"; goto out;
        }
        hakios_gpu_mapped(); gPresentPanel = address;
    }
    if (!gPresentCommands.memory) {
        auto *m = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionInOut, 4096, 4096);
        if (!m) { why = "no command page"; goto out; }
        bool mapped = presentMap(&gPresentCommands, m, 0, 4096);
        m->release();
        if (!mapped) { why = "the command page not mapped"; goto out; }
    }
    {
        PresentMapping *source = NULL;
        for (auto &m : gPresentSources) if (m.memory == s->memory) source = &m;
        if (!source) {
            source = &gPresentSources[gPresentNext++ % 4];
            if (source->memory) {
                hakios_gpu_unmap(source->address, source->size);
                hakios_gpu_address_free(source->address, source->size);
                source->memory->release(); bzero(source, sizeof(*source));
                hakios_display_flip_pool_settle();
            }
            if (!presentMap(source, s->memory, PAGE_SIZE, round_page_64(s->info.allocSize))) { why = "the surface not mapped"; goto out; }
        }
        auto *memory = (IOBufferMemoryDescriptor *)gPresentCommands.memory;
        uint8_t *cpu = (uint8_t *)memory->getBytesNoCopy();
        AdrenoPresentCommands commands;
        if (!commands.copy(source->address + s->info.offset, gPresentPanel, gPresentCommands.address + 2048, 1600, 2560, 6400)) { why = "no blit commands"; goto out; }
        bzero(cpu, 4096); memcpy(cpu, commands.words, commands.count * 4);
        prepared = mach_absolute_time();

        bool gpuWritten = s->drawn != 0 && s->drawnSeed == s->shared()->seed;
        if (!gpuWritten) hakios_gpu_to_memory(s->pixels(), bytes);
        hakios_gpu_to_memory(cpu, 4096);
        cleaned = mach_absolute_time();
        uint64_t address = gPresentCommands.address;
        s->retain();
        OSIncrementAtomic((volatile SInt32 *)&s->shownReading);
        uint32_t fence = hakios_gpu_submit(&address, &commands.count, 1);
        submitted = mach_absolute_time();
        ok = fence != 0;
        if (!ok) {
            OSDecrementAtomic((volatile SInt32 *)&s->shownReading);
            s->release();
            hakios_gpu_report("A640 presenter ring full");
            gGPUReported = true;
            hakios_gpu_stop();
        } else {
            gPresentSurface = s;
            gPresentFence = fence;
            gPresentBegan = submitted;
            thread_call_enter(gPresentCall);
            static unsigned said;
            if (said++ < 4) hakios_tl("HakiosGPU: A640 present queued: fence %u, GPU source %d\n", fence, gpuWritten);
        }
        if (gPresentStats) {
            static uint64_t since, wait, prepare, clean, submit;
            static uint32_t frames, cpuSources;
            if (!since) since = began;
            wait += drained - began; prepare += prepared - drained;
            clean += cleaned - prepared; submit += submitted - cleaned;
            frames++; cpuSources += !gpuWritten;
            uint64_t ns;
            absolutetime_to_nanoseconds(submitted - since, &ns);
            if (ns >= 5ull * NSEC_PER_SEC) {
                uint64_t w, p, c, q;
                absolutetime_to_nanoseconds(wait, &w); absolutetime_to_nanoseconds(prepare, &p);
                absolutetime_to_nanoseconds(clean, &c); absolutetime_to_nanoseconds(submit, &q);
                hakios_tl("HakiosGPU: present %u frames: average us drain %llu prepare %llu clean %llu submit %llu; CPU sources %u\n",
                    frames, w / frames / 1000, p / frames / 1000, c / frames / 1000, q / frames / 1000, cpuSources);
                since = submitted; wait = prepare = clean = submit = 0; frames = cpuSources = 0;
            }
        }
    }
out:
    if (!ok && why != NULL) {
        static int toldWhy;
        if (toldWhy++ < 4) hakios_tl("HakiosGPU: present not done: %s\n", why);
    }
    IOLockUnlock(gGPULock);
    return ok;
}

/*
 * With two rings: every one of `fences` (0s left out) done, in `milliseconds` together -- as gpuWait, of which this is
 * one call a fence, each with what is left of the time.
 */
static bool
gpuWaitList(const uint32_t * fences, unsigned count, uint64_t milliseconds)
{
	uint64_t began = mach_absolute_time(), ns, used;

	for (unsigned i = 0; i < count; i++) {
		if (fences[i] == 0) {
			continue;
		}
		absolutetime_to_nanoseconds(mach_absolute_time() - began, &ns);
		used = ns / NSEC_PER_MSEC;
		if (!gpuWait(fences[i], used < milliseconds ? milliseconds - used : 0)) {
			return false;
		}
	}
	return true;
}

/* All the GPU has been given: its last submission. With the lock held. */
static bool
gpuWaitAll(uint64_t milliseconds)
{
	return gpuWait(hakios_gpu_last(), milliseconds);
}

bool
MiniIOSurfaceDrawn(MiniIOSurface * surface, uint64_t milliseconds)
{
	uint32_t fence = surface->drawn;
	bool done = true;

	if (fence != 0 && gGPULock != NULL) {
		IOLockLock(gGPULock);
		done = !hakios_gpu_ready() || gpuWait(fence, milliseconds);
		IOLockUnlock(gGPULock);
	}
	return done;
}

#include "DPUFlipPresent.h"

/*
 * Boot-arg touch_lat=1: a line for every wait of a program's for the GPU that took a millisecond or
 * more ("tl: f KIND US at US"), for telling apart what holds a frame up (tools/frames.py).
 */
static TUNABLE(uint32_t, gWaitLines, "touch_lat", 0);

static void
slowWait(const char * kind, uint64_t began)
{
	uint64_t now = mach_absolute_time(), ns, at;

	if (!gWaitLines) {
		return;
	}
	absolutetime_to_nanoseconds(now - began, &ns);
	if (ns >= NSEC_PER_MSEC) {
		absolutetime_to_nanoseconds(now, &at);
		hakios_tl("tl: f %s %llu at %llu\n", kind, ns / 1000, at / 1000);
	}
}

/* How long from now a time of msm's is, in milliseconds; 0: now or past. */
static uint64_t
millisecondsUntil(const struct msm_timespec * when)
{
	uint64_t now;
	int64_t left, end;

	absolutetime_to_nanoseconds(mach_continuous_time(), &now);

	if (__builtin_mul_overflow(when->seconds, (int64_t) NSEC_PER_SEC, &end) || __builtin_add_overflow(end, when->nanoseconds, &end)) {
		return when->seconds > 0 && when->nanoseconds >= 0 ? GPU_PATIENCE_MS : 0;
	}
	if (end <= 0) {
		return 0;
	}
	left = end - (int64_t) now;
	if (left <= 0) {
		return 0;
	}
	return (uint64_t) left / NSEC_PER_MSEC > GPU_PATIENCE_MS ? GPU_PATIENCE_MS : (uint64_t) left / NSEC_PER_MSEC;
}

/*
 * A wait that was to end at a time that had passed when it was asked for, and the GPU was not
 * done: whoever asked goes on as if it were (a picture is shown half drawn). That is what comes
 * of a caller whose clock is not this one, so the first few are told.
 */
static void
waitOver(const struct msm_timespec * when, uint32_t fence)
{
	static uint32_t told;
	uint64_t now;

	gGPUStat.over++;
	if (told < 4) {
		told++;
		absolutetime_to_nanoseconds(mach_continuous_time(), &now);
		IOLog("HakiosGPU: a wait for submission %u, which is not done, until %lld.%09lld s, asked for at %llu.%09llu s: "
		    "over before it began\n", fence, when->seconds, when->nanoseconds, now / NSEC_PER_SEC, now % NSEC_PER_SEC);
	}
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

class HakiosGPU : public IOService
{
	OSDeclareDefaultStructors(HakiosGPU);

public:
	virtual bool start(IOService * provider) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(HakiosGPU, IOService);

bool
HakiosGPU::start(IOService * provider)
{
	if (!IOService::start(provider)) {
		return false;
	}
	setProperty(kIOUserClientClassKey, "HakiosGPUUserClient");
	setName("HakiosGPU");
	registerService();
	return true;
}

void
HakiosGPUStart(void)
{
	IOService * provider = IOService::getPlatform();
	HakiosGPU * gpu;
	uint32_t cached = 0;

	gGPUCached = PE_parse_boot_argn("gpu_cached", &cached, sizeof(cached)) && cached != 0;
	(void)PE_parse_boot_argn("gpu_fair_ms", &gGPUFairMs, sizeof(gGPUFairMs));
	hakios_cputop_start();                         /* (boot-arg cputop=S: who the CPUs work for; bsd/dev/board/cputop.c) */
	gGPUFairMs = MIN(gGPUFairMs, 500u);
	gGPULock = IOLockAlloc();
	const uint64_t idleDeadline = hakios_gpu_dcvs_deadline();
	if (idleDeadline != 0) __atomic_store_n(&gGPUIdleCall, thread_call_allocate(gpuIdle, NULL), __ATOMIC_RELEASE);
	gGPUStockCall = thread_call_allocate_with_priority(gpuStock, NULL, THREAD_CALL_PRIORITY_USER);
	gpu = OSTypeAlloc(HakiosGPU);
	if (gpu == NULL || provider == NULL || !gpu->init() || !gpu->attach(provider)) {
		OSSafeReleaseNULL(gpu);
		IOLog("HakiosGPU: cannot create the service\n");
		return;
	}
	if (!gpu->start(provider)) {
		gpu->detach(provider);
		IOLog("HakiosGPU: the service did not start\n");
	}
	gpu->release();
	IOLockLock(gGPULock);
	HakiosGPUArmIdle(hakios_gpu_dcvs_deadline());
	IOLockUnlock(gGPULock);
}

/* The run is ending (board/adreno.c): nobody is in the middle of anything when the GPU goes. */
void
HakiosGPUStop(void)
{
	IOLockLock(gGPULock);
	if (gGPUIdleCall != NULL) thread_call_cancel(gGPUIdleCall);
	if (gGPUStockCall != NULL) thread_call_cancel(gGPUStockCall);
	hakios_gpu_stop();
	IOLockUnlock(gGPULock);
}

/* * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * * */

struct gpu_buffer {
	IOMemoryDescriptor *            memory;
	uint8_t *                       kernel;
	MiniIOSurface *                 surface;
	bool                            client;
	uint64_t                        address;
	uint64_t                        size;
	uint32_t                        flags;
	uint32_t                        seed;
	uint64_t                        pushed;
	bool                            seen;
	uint32_t                        fence;
	uint64_t                        flushSize;
	IOMemoryMap *                   map;
};

/*
 * A buffer freed while the GPU still uses it: its memory and GPU mapping are kept until the
 * submission completes, without waiting. (Waiting here cost the window server about 5 ms a frame.)
 */
struct gpu_left {
	IOMemoryDescriptor *            memory;
	IOMemoryMap *                   map;
	MiniIOSurface *                 surface;
	bool                            client;
	uint64_t                        address, size;
	uint32_t                        fence, flags;
};
#define GPU_LEFT                512

/*
 * A freed client buffer is kept, memory and GPU mapping, for the next one of the same size and
 * kind. CoreAnimation makes a new blur texture every frame (6 MB for Search) and frees them later
 * in batches; making each afresh took 2 to 3.5 ms of the window server's frame. A kept buffer is
 * reused uncleared (it was the same program's, as with Mesa's own cache). At most GPU_KEPT_BYTES
 * are kept, oldest evicted first, none longer than GPU_KEPT_SECONDS. Search: window server frames
 * in 6.8 ms instead of 9.3-10 (median).
 */
struct gpu_kept {
	IOMemoryDescriptor *            memory;
	uint8_t *                       kernel;
	uint64_t                        address, size, since;
	uint32_t                        flags;
};
#define GPU_KEPT                2048
#define GPU_KEPT_BYTES          (160ull << 20)
#define GPU_KEPT_SOFT_BYTES     (64ull << 20)
#define GPU_KEPT_FLOOR_BYTES    (32ull << 20)
#define GPU_KEPT_SOFT_FLOOR     (16ull << 20)
#define GPU_KEPT_BG_BYTES       (16ull << 20)
#define GPU_KEPT_BG_ALL_BYTES   (32ull << 20)
#define GPU_KEPT_SECONDS        30
#define GPU_KEPT_SOFT_SECONDS   10
#define GPU_PRESSURE_SOFT_MB    512ull
#define GPU_PRESSURE_IDLE_MB    384ull
#define GPU_PRESSURE_CRIT_MB    128ull
#define GPU_KEEP_FROM           (4u << 10)
#define GPU_KEEP_MAX            (64ull << 20)
#define GPU_STOCK_FROM          (64u << 10)
#define GPU_STOCK_SLOTS         4
#define GPU_CLIENTS             96
#define GPU_TRIM_BATCH          32
static TUNABLE(uint32_t, gGPUKeep, "gpu_keep", 1);      /* boot-arg gpu_keep=0 (a test): none kept; gpu_keep=2: kept ones cleared when given again */

static bool
gpuAppBinary(void)
{
	char path[MAXPATHLEN];
	int length = sizeof(path);
	vnode_t vp = proc_getexecutablevnode(current_proc());
	bool app = false;

	if (vp == NULLVP) {
		return false;
	}
	if (vn_getpath(vp, path, &length) == 0) {
		char * slash = strrchr(path, '/');

		if (slash != NULL && slash - path > 4) {
			app = strncmp(slash - 4, ".app", 4) == 0 && strnstr(path, "/System/Library/", sizeof(path)) == NULL;
		}
	}
	vnode_put(vp);
	return app;
}

class HakiosGPUUserClient : public IOUserClient
{
	OSDeclareDefaultStructors(HakiosGPUUserClient);

	task_t                  fTask;
	struct gpu_buffer *     fBuffers;
	uint32_t                fNextQueue;
	uint32_t                fNextBuffer;
	uint32_t                fBufferCount;
	uint64_t                fBufferBytes;
	uint32_t                fSubmits;
	uint32_t                fStrangers;
	bool                    fYields;
	bool                    fPoster;
	bool                    fIcon;
	bool                    fApp;
	uint32_t                fAppFence[kGPUAppAhead];
	uint32_t                fAppNext;
	uint32_t                fTag;
	struct gpu_left *       fLeft;
	uint32_t                fLeftCount;
	struct gpu_kept *       fKept;
	uint64_t                fKeptBytes;
	uint64_t                fLastExpire;
	uint32_t                fSerial;

	struct gpu_buffer * buffer(uint32_t handle);
	struct gpu_buffer * newBuffer(IOMemoryDescriptor * memory, uint64_t from, uint64_t size, uint32_t flags, uint32_t * handle,
	    uint64_t shift = 0, uint64_t length = 0);
	void freeBuffer(struct gpu_buffer * b);
	bool keep(IOMemoryDescriptor * memory, uint8_t * kernel, uint64_t address, uint64_t size, uint32_t flags);
	IOReturn hostBuffer(struct hakios_host * request);
	IOReturn userBuffer(struct hakios_user_memory * request);
	void dropKept(struct gpu_kept * k);
	IOMemoryDescriptor * takeKept(struct gpu_kept * k);
	struct gpu_kept * keptFor(uint64_t size, uint32_t flags);
	void askStock(uint64_t size, uint32_t flags);
	void listed(bool in);
	void reap(void);
	IOReturn gemNew(struct msm_gem_new * request);
	IOReturn surfaceBuffer(struct hakios_surface * request);
	IOReturn clientSurfaceBuffer(MiniIOSurface * s, struct hakios_surface * request, uint64_t began);
	IOReturn gemInfo(struct msm_gem_info * request);
	IOReturn submit(struct msm_gem_submit * request);
	IOReturn show(const struct hakios_show * request);

public:
	bool wantsStock(uint64_t size, uint32_t flags);
	bool stockKeep(IOMemoryDescriptor * memory, uint64_t size, uint32_t flags);
	uint64_t keptCap(uint32_t pressure) const;
	uint64_t keptFloor(uint32_t pressure) const;
	uint32_t trimKept(bool all, uint64_t now, uint64_t old, uint32_t pressure, IOMemoryDescriptor ** out, uint32_t room);
	uint64_t keptBytes(void) const { return fKeptBytes; }
	uint64_t bufferBytes(void) const { return fBufferBytes; }
	uint32_t tag(void) const { return fTag; }
	uint32_t serial(void) const { return fSerial; }
	virtual bool initWithTask(task_t owningTask, void * securityID, UInt32 type, OSDictionary * properties) APPLE_KEXT_OVERRIDE;
	virtual bool start(IOService * provider) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clientMemoryForType(UInt32 type, IOOptionBits * options, IOMemoryDescriptor ** memory) APPLE_KEXT_OVERRIDE;
	virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments * args,
	    IOExternalMethodDispatch * dispatch, OSObject * target, void * reference) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(HakiosGPUUserClient, IOUserClient);

extern "C" bool hakios_memory_tight(void);
extern "C" unsigned int memorystatus_available_pages;
extern "C" uint32_t memorystatus_get_idle_exit_page_shortage_threshold(void);
extern "C" uint32_t memorystatus_get_critical_page_shortage_threshold(void);
extern "C" uint32_t memorystatus_get_reaper_page_shortage_threshold(void);
extern "C" boolean_t memstat_reaper_enabled;

static uint32_t
gpuMemoryPressure(void)
{
	if (hakios_memory_tight()) {
		return 2;
	}
	const uint32_t avail = memorystatus_available_pages;
	const uint32_t crit = memorystatus_get_critical_page_shortage_threshold();

	if (crit != 0 && avail < crit + (uint32_t)((GPU_PRESSURE_CRIT_MB << 20) / PAGE_SIZE)) {
		return 2;
	}
	const uint32_t idle = memorystatus_get_idle_exit_page_shortage_threshold();
	uint32_t soft = idle + (uint32_t)((GPU_PRESSURE_IDLE_MB << 20) / PAGE_SIZE);

	if (memstat_reaper_enabled) {
		const uint32_t reaper = memorystatus_get_reaper_page_shortage_threshold() +
		    (uint32_t)((GPU_PRESSURE_SOFT_MB << 20) / PAGE_SIZE);

		if (reaper > soft) {
			soft = reaper;
		}
	}
	return idle != 0 && avail < soft ? 1 : 0;
}
static HakiosGPUUserClient * gGPUClients[GPU_CLIENTS];
static uint64_t gGPUKeptBg;
static uint32_t gGPUSerial;
static struct {
	struct {
		uint32_t serial, flags;
		uint64_t size;
	} slots[GPU_STOCK_SLOTS];
	uint32_t count;
	bool queued;
} gGPUStock;

bool
HakiosGPUUserClient::initWithTask(task_t owningTask, void * securityID, UInt32 type, OSDictionary * properties)
{
	if (!IOUserClient::initWithTask(owningTask, securityID, type, properties)) {
		return false;
	}
	fTask = owningTask;
	return true;
}

bool
HakiosGPUUserClient::start(IOService * provider)
{
	if (!hakios_gpu_ready() || !IOUserClient::start(provider)) {
		return false;
	}
	fBuffers = IONewZero(struct gpu_buffer, GPU_BUFFERS);
	fLeft = IONewZero(struct gpu_left, GPU_LEFT);
	fKept = IONewZero(struct gpu_kept, GPU_KEPT);
	{
		char name[32] = "";
		int pid = proc_selfpid();

		proc_name(pid, name, sizeof(name));
		fYields = strcmp(name, "backboardd") != 0 && strcmp(name, "SpringBoard") != 0;
		fPoster = strnstr(name, "Poster", sizeof(name)) != NULL;
		fIcon = strcmp(name, "iconservicesagent") == 0;
		fApp = fYields && gpuAppBinary();
		IOLockLock(gGPULock);
		fTag = GPU_TAGS - 1;
		for (uint32_t i = 1; i < GPU_TAGS - 1; i++) {
			if (gGPUTag[i].users != 0 && gGPUTag[i].pid == pid) {
				fTag = i;
				break;
			}
			if (gGPUTag[i].users == 0 && fTag == GPU_TAGS - 1) {
				fTag = i;
			}
		}
		if (fTag != GPU_TAGS - 1 && gGPUTag[fTag].users == 0) {
			gGPUTag[fTag].pid = pid;
			gGPUTag[fTag].ui = !fYields;
			strlcpy(gGPUTag[fTag].name, name, sizeof(gGPUTag[fTag].name));
		}
		if (fTag == GPU_TAGS - 1) {
			strlcpy(gGPUTag[fTag].name, "others", sizeof(gGPUTag[fTag].name));
		}
		gGPUTag[fTag].users++;
		if (++gGPUSerial == 0) {
			gGPUSerial = 1;
		}
		fSerial = gGPUSerial;
		listed(true);
		IOLockUnlock(gGPULock);
	}
	return fBuffers != NULL && fLeft != NULL && fKept != NULL;
}

void
HakiosGPUUserClient::listed(bool in)
{
	for (uint32_t i = 0; i < GPU_CLIENTS; i++) {
		if (gGPUClients[i] == this) {
			gGPUClients[i] = in ? this : NULL;
			return;
		}
	}
	for (uint32_t i = 0; in && i < GPU_CLIENTS; i++) {
		if (gGPUClients[i] == NULL) {
			gGPUClients[i] = this;
			return;
		}
	}
}

/*
 * With the lock held, and the GPU done with everything it has been given (`idle`). If it is
 * not -- it has stopped answering -- the buffer's memory stays the GPU's for good: it may yet be
 * written, and must not be somebody else's by then.
 */
void
HakiosGPUUserClient::freeBuffer(struct gpu_buffer * slot)
{
	struct gpu_buffer saved = *slot;
	struct gpu_buffer * b = &saved;

	slot->memory = NULL;
	slot->surface = NULL;
	slot->map = NULL;
	slot->client = false;
	fBufferCount--;
	fBufferBytes -= b->size;

	bool busy = hakios_gpu_ready() && b->fence != 0 && !hakios_gpu_done(b->fence);

	if (busy && fLeftCount == GPU_LEFT) {
		busy = !gpuWait(b->fence, 1000);
	}
	if (busy && fLeftCount < GPU_LEFT) {
		struct gpu_left * left = &fLeft[fLeftCount++];

		left->memory = b->memory;
		left->map = b->map;
		left->surface = b->surface;
		left->client = b->client;
		left->address = b->address;
		left->size = b->size;
		left->fence = b->fence;
		left->flags = b->flags;
	} else {
		if (busy) {
			static uint32_t said;

			if (b->surface == NULL) {
				b->memory->retain();
			} else {
				b->surface->memory->retain();
				hakios_display_flip_pool_lose(b->surface->memory);
			}
			if (said++ < 8) {
				IOLog("HakiosGPU: the GPU is not done with what it was given: a buffer of %llu bytes stays its own\n", b->size);
			}
		} else if (b->surface == NULL && !b->client && hakios_gpu_ready() &&
		    keep(b->memory, b->kernel, b->address, b->size, b->flags)) {
			b->memory = NULL;
		} else if (hakios_gpu_ready()) {
			hakios_gpu_unmap(b->address, b->size);
			hakios_gpu_address_free(b->address, b->size);
		}
		if (b->map != NULL) {
			b->map->release();
		}
		if (b->memory != NULL) {
			b->memory->release();
		}
		if (b->surface != NULL) {
			MiniIOSurfaceDrop(b->surface);
			hakios_display_flip_pool_settle();
		}
	}
}

/* The buffers that were given back early and that the GPU is done with now: freed. With the lock held. */
void
HakiosGPUUserClient::reap(void)
{
	for (uint32_t i = 0; i < fLeftCount;) {
		struct gpu_left * left = &fLeft[i];

		if (hakios_gpu_ready() && !hakios_gpu_done(left->fence)) {
			i++;
			continue;
		}
		if (left->surface == NULL && !left->client && hakios_gpu_ready() &&
		    keep(left->memory, NULL, left->address, left->size, left->flags)) {
			left->memory = NULL;
		} else if (hakios_gpu_ready()) {
			hakios_gpu_unmap(left->address, left->size);
			hakios_gpu_address_free(left->address, left->size);
		}
		if (left->map != NULL) {
			left->map->release();
		}
		if (left->memory != NULL) {
			left->memory->release();
		}
		if (left->surface != NULL) {
			MiniIOSurfaceDrop(left->surface);
			hakios_display_flip_pool_settle();
		}
		*left = fLeft[--fLeftCount];
	}
}

IOReturn
HakiosGPUUserClient::clientClose(void)
{
	if (gGPULock != NULL) {
		IOLockLock(gGPULock);
		listed(false);
		IOLockUnlock(gGPULock);
	}
	if (fBuffers != NULL) {
		IOLockLock(gGPULock);

		if (hakios_gpu_ready()) {
			gpuWaitAll(1000);
		}
		for (uint32_t i = 0; i < GPU_BUFFERS; i++) {
			if (fBuffers[i].memory != NULL) {
				freeBuffer(&fBuffers[i]);
			}
		}
		reap();
		for (uint32_t i = 0; fKept != NULL && i < GPU_KEPT; i++) {
			dropKept(&fKept[i]);
		}
		if (fLeftCount != 0) {
			IOLog("HakiosGPU: the GPU is not done with %u buffers of a program that is gone: they stay its own\n", fLeftCount);
		}
		IOLockUnlock(gGPULock);
	}
	if (!isInactive()) {
		terminate();
	}
	return kIOReturnSuccess;
}

void
HakiosGPUUserClient::free(void)
{
	if (gGPULock != NULL) {
		IOLockLock(gGPULock);
		listed(false);
		IOLockUnlock(gGPULock);
	}
	if (fTag != 0) {
		IOLockLock(gGPULock);
		gGPUTag[fTag].users--;
		IOLockUnlock(gGPULock);
		fTag = 0;
	}
	if (fKept != NULL) {
		IODelete(fKept, struct gpu_kept, GPU_KEPT);
		fKept = NULL;
	}
	if (fLeft != NULL) {
		IODelete(fLeft, struct gpu_left, GPU_LEFT);
		fLeft = NULL;
	}
	if (fBuffers != NULL) {
		IODelete(fBuffers, struct gpu_buffer, GPU_BUFFERS);
		fBuffers = NULL;
	}
	IOUserClient::free();
}

struct gpu_buffer *
HakiosGPUUserClient::buffer(uint32_t handle)
{
	if (handle == 0 || handle > GPU_BUFFERS || fBuffers[handle - 1].memory == NULL) {
		if (handle != 0 && fStrangers++ < 16) {
			IOLog("HakiosGPU: buffer %u is asked for and is not there\n", handle);
		}
		return NULL;
	}
	return &fBuffers[handle - 1];
}

/*
 * A handle and addresses of the GPU's for `size` bytes of a memory descriptor, from byte `from`
 * of it on (wired memory; both in whole pages). With the lock held; NULL: there is no room.
 */
struct gpu_buffer *
HakiosGPUUserClient::newBuffer(IOMemoryDescriptor * memory, uint64_t from, uint64_t size, uint32_t flags, uint32_t * handle,
    uint64_t shift, uint64_t length)
{
	struct gpu_buffer * b = NULL;
	bool mapped = true;

	for (uint32_t n = 0; n < GPU_BUFFERS; n++) {
		uint32_t i = (fNextBuffer + n) % GPU_BUFFERS;

		if (fBuffers[i].memory == NULL) {
			b = &fBuffers[i];
			*handle = i + 1;
			fNextBuffer = i + 1;
			break;
		}
	}
	if (b == NULL || (b->address = hakios_gpu_address(size)) == 0) {
		IOLog("HakiosGPU: no %s left for a buffer of %llu bytes\n", b ? "addresses" : "handles", size);
		return NULL;
	}
	if (shift != 0 || length != 0) {
		for (uint64_t offset = 0; offset < size && mapped;) {
			IOByteCount got = 0;
			if (shift == 0 && offset < length) {
				addr64_t phys = memory->getPhysicalSegment(from + offset, &got, kIOMemoryMapperNone);
				uint64_t avail = MIN(size - offset, length - offset) & ~4095ull;
				uint64_t run = MIN((uint64_t) got & ~4095ull, avail);

				if (phys != 0 && (phys & 4095) == 0 && run >= 4096) {
					for (uint64_t p = 0; p < run && mapped; p += 4096) {
						mapped = hakios_gpu_map(b->address + offset + p, phys + p, flags & MSM_BO_GPU_READONLY);
					}
					offset += run;
					continue;
				}
			}
			uint64_t at = offset > shift ? offset - shift : 0;

			if (length != 0 && at >= length) {
				at = length - 1;
			}
			addr64_t phys = memory->getPhysicalSegment(from + at, &got, kIOMemoryMapperNone) & ~(addr64_t) 4095;
			mapped = phys != 0 && hakios_gpu_map(b->address + offset, phys, flags & MSM_BO_GPU_READONLY);
			offset += 4096;
		}
	} else {
		for (uint64_t offset = 0; offset < size && mapped;) {
			IOByteCount got = 0;
			addr64_t phys = memory->getPhysicalSegment(from + offset, &got, kIOMemoryMapperNone);

			if (phys == 0 || got < 4096) {
				mapped = false;
				break;
			}
			uint64_t run = MIN((uint64_t) got & ~4095ull, size - offset);
			for (uint64_t p = 0; p < run && mapped; p += 4096) {
				mapped = hakios_gpu_map(b->address + offset + p, phys + p, flags & MSM_BO_GPU_READONLY);
			}
			offset += run;
		}
	}
	hakios_gpu_mapped();
	if (!mapped) {
		hakios_gpu_unmap(b->address, size);
		hakios_gpu_address_free(b->address, size);
		IOLog("HakiosGPU: a buffer of %llu bytes cannot be entered into the GPU's address space\n", size);
		return NULL;
	}
	b->size = size;
	b->flags = flags;
	b->seed = 0;
	b->pushed = 0;
	b->seen = false;
	b->fence = 0;
	b->flushSize = 0;
	b->surface = NULL;
	b->map = NULL;
	b->client = false;
	fBufferCount++;
	fBufferBytes += size;
	return b;
}

IOMemoryDescriptor *
HakiosGPUUserClient::takeKept(struct gpu_kept * k)
{
	IOMemoryDescriptor * memory = k->memory;

	if (memory == NULL) {
		return NULL;
	}
	if (hakios_gpu_ready()) {
		hakios_gpu_unmap(k->address, k->size);
		hakios_gpu_address_free(k->address, k->size);
	}
	k->memory = NULL;
	fKeptBytes -= k->size;
	if (fYields) {
		gGPUKeptBg -= k->size;
	}
	return memory;
}

void
HakiosGPUUserClient::dropKept(struct gpu_kept * k)
{
	IOMemoryDescriptor * memory = takeKept(k);

	if (memory != NULL) {
		memory->release();
	}
}

uint64_t
HakiosGPUUserClient::keptCap(uint32_t pressure) const
{
	if (pressure >= 2) {
		return 0;
	}
	if (fYields) {
		return pressure != 0 ? 0 : GPU_KEPT_BG_BYTES;
	}
	return pressure != 0 ? GPU_KEPT_SOFT_BYTES : GPU_KEPT_BYTES;
}

uint64_t
HakiosGPUUserClient::keptFloor(uint32_t pressure) const
{
	if (fYields || pressure >= 2) {
		return 0;
	}
	return pressure != 0 ? GPU_KEPT_SOFT_FLOOR : GPU_KEPT_FLOOR_BYTES;
}

uint32_t
HakiosGPUUserClient::trimKept(bool all, uint64_t now, uint64_t old, uint32_t pressure, IOMemoryDescriptor ** out, uint32_t room)
{
	uint32_t n = 0;

	if (fKept == NULL) {
		return 0;
	}
	if (all || pressure >= 2) {
		for (uint32_t i = 0; i < GPU_KEPT && n < room; i++) {
			if (fKept[i].memory != NULL) {
				out[n++] = takeKept(&fKept[i]);
			}
		}
		return n;
	}
	const uint64_t cap = keptCap(pressure);
	const uint64_t floor = keptFloor(pressure);

	for (uint32_t i = 0; i < GPU_KEPT && fKeptBytes > floor && n < room; i++) {
		if (fKept[i].memory != NULL && now - fKept[i].since > old) {
			out[n++] = takeKept(&fKept[i]);
		}
	}
	while (fKeptBytes > cap && n < room) {
		struct gpu_kept * oldest = NULL;

		for (uint32_t i = 0; i < GPU_KEPT; i++) {
			if (fKept[i].memory != NULL && (oldest == NULL || fKept[i].since < oldest->since)) {
				oldest = &fKept[i];
			}
		}
		if (oldest == NULL) {
			break;
		}
		out[n++] = takeKept(oldest);
	}
	return n;
}

struct gpu_kept *
HakiosGPUUserClient::keptFor(uint64_t size, uint32_t flags)
{
	struct gpu_kept * found = NULL;

	for (uint32_t i = 0; fKept != NULL && i < GPU_KEPT; i++) {
		struct gpu_kept * k = &fKept[i];

		if (k->memory != NULL && k->size >= size && k->size <= size + (size >> 1) && k->flags == flags &&
		    (found == NULL || k->size < found->size || (k->size == found->size && k->since > found->since))) {
			found = k;
		}
	}
	return found;
}

/* With the lock held, the GPU done with the buffer: kept if it is worth it (those kept longest make way). */
bool
HakiosGPUUserClient::keep(IOMemoryDescriptor * memory, uint8_t * kernel, uint64_t address, uint64_t size, uint32_t flags)
{
	if (flags & GPU_BUFFER_HOST) {
		return false;
	}
	struct gpu_kept * place = NULL;
	const uint32_t pressure = gpuMemoryPressure();
	const uint64_t cap = keptCap(pressure);

	if (gGPUKeep == 0 || fKept == NULL || cap == 0 || size < GPU_KEEP_FROM || size > MIN(cap, GPU_KEEP_MAX) || memory == NULL ||
	    (kernel == NULL && OSDynamicCast(IOBufferMemoryDescriptor, memory) == NULL)) {
		return false;
	}
	if (fYields && gGPUKeptBg - fKeptBytes + size > GPU_KEPT_BG_ALL_BYTES) {
		return false;
	}
	for (;;) {
		struct gpu_kept * oldest = NULL;

		place = NULL;
		for (uint32_t i = 0; i < GPU_KEPT; i++) {
			if (fKept[i].memory == NULL) {
				place = place != NULL ? place : &fKept[i];
			} else if (oldest == NULL || fKept[i].since < oldest->since) {
				oldest = &fKept[i];
			}
		}
		if (place != NULL && fKeptBytes + size <= cap && (!fYields || gGPUKeptBg + size <= GPU_KEPT_BG_ALL_BYTES)) {
			break;
		}
		if (oldest == NULL) {
			return false;
		}
		dropKept(oldest);
	}
	place->memory = memory;
	place->kernel = kernel != NULL ? kernel : (uint8_t *) OSDynamicCast(IOBufferMemoryDescriptor, memory)->getBytesNoCopy();
	place->address = address;
	place->size = size;
	place->flags = flags;
	place->since = mach_absolute_time();
	fKeptBytes += size;
	if (fYields) {
		gGPUKeptBg += size;
	}
	return true;
}

static IOBufferMemoryDescriptor *
gpuMemory(uint64_t size)
{
	IOBufferMemoryDescriptor * memory = IOBufferMemoryDescriptor::inTaskWithOptions(NULL, kIODirectionInOut | kIOMemoryPageable |
	    (gGPUCached ? 0 : kIOMapWriteCombineCache), (vm_size_t) size, PAGE_SIZE);

	if (memory != NULL && memory->prepare() != kIOReturnSuccess) {
		memory->release();
		memory = NULL;
	}
	if (memory != NULL) {
		for (uint64_t offset = 0; offset < size;) {
			IOByteCount length = 0;
			addr64_t phys = memory->getPhysicalSegment(offset, &length, kIOMemoryMapperNone);

			if (phys == 0 || length == 0) {
				break;
			}
			length = MIN(length, size - offset);
			flush_dcache64(phys, (unsigned) length, TRUE);
			offset += length;
		}
		hakios_gpu_to_memory(NULL, 0);
	}
	return memory;
}

bool
HakiosGPUUserClient::wantsStock(uint64_t size, uint32_t flags)
{
	const uint32_t pressure = gpuMemoryPressure();

	return !fYields && pressure == 0 && gGPUKeep != 0 && fKept != NULL && size >= GPU_STOCK_FROM && size <= GPU_KEEP_MAX &&
	       !(flags & GPU_BUFFER_HOST) && fKeptBytes + size <= keptCap(pressure) && keptFor(size, flags) == NULL;
}

void
HakiosGPUUserClient::askStock(uint64_t size, uint32_t flags)
{
	if (gGPUStockCall == NULL || fSerial == 0 || !wantsStock(size, flags)) {
		return;
	}
	for (uint32_t i = 0; i < gGPUStock.count; i++) {
		if (gGPUStock.slots[i].serial == fSerial && gGPUStock.slots[i].flags == flags &&
		    gGPUStock.slots[i].size >= size && gGPUStock.slots[i].size <= size + (size >> 1)) {
			return;
		}
	}
	if (gGPUStock.count < GPU_STOCK_SLOTS) {
		gGPUStock.slots[gGPUStock.count].serial = fSerial;
		gGPUStock.slots[gGPUStock.count].flags = flags;
		gGPUStock.slots[gGPUStock.count].size = size;
		gGPUStock.count++;
	} else {
		gGPUStock.slots[GPU_STOCK_SLOTS - 1].serial = fSerial;
		gGPUStock.slots[GPU_STOCK_SLOTS - 1].flags = flags;
		gGPUStock.slots[GPU_STOCK_SLOTS - 1].size = size;
	}
	if (!gGPUStock.queued) {
		gGPUStock.queued = true;
		thread_call_enter(gGPUStockCall);
	}
}

bool
HakiosGPUUserClient::stockKeep(IOMemoryDescriptor * memory, uint64_t size, uint32_t flags)
{
	if (!wantsStock(size, flags) || !hakios_gpu_ready() || gGPUReported) {
		return false;
	}
	uint64_t address = hakios_gpu_address(size);
	bool mapped = address != 0;

	for (uint64_t offset = 0; mapped && offset < size;) {
		IOByteCount got = 0;
		addr64_t phys = memory->getPhysicalSegment(offset, &got, kIOMemoryMapperNone);

		if (phys == 0 || got < 4096) {
			mapped = false;
			break;
		}
		uint64_t run = MIN((uint64_t) got & ~4095ull, size - offset);
		for (uint64_t p = 0; p < run && mapped; p += 4096) {
			mapped = hakios_gpu_map(address + offset + p, phys + p, flags & MSM_BO_GPU_READONLY);
		}
		offset += run;
	}
	if (address == 0) {
		return false;
	}
	hakios_gpu_mapped();
	if (mapped && keep(memory, NULL, address, size, flags)) {
		gGPUStat.stocked++;
		return true;
	}
	hakios_gpu_unmap(address, size);
	hakios_gpu_address_free(address, size);
	return false;
}

static HakiosGPUUserClient *
gpuClient(uint32_t serial)
{
	for (uint32_t i = 0; serial != 0 && i < GPU_CLIENTS; i++) {
		if (gGPUClients[i] != NULL && gGPUClients[i]->serial() == serial) {
			return gGPUClients[i];
		}
	}
	return NULL;
}

static void
gpuStock(thread_call_param_t, thread_call_param_t)
{
	for (;;) {
		IOLockLock(gGPULock);
		if (gGPUStock.count == 0) {
			gGPUStock.queued = false;
			IOLockUnlock(gGPULock);
			return;
		}
		const uint32_t serial = gGPUStock.slots[0].serial, flags = gGPUStock.slots[0].flags;
		const uint64_t size = gGPUStock.slots[0].size;
		for (uint32_t i = 1; i < gGPUStock.count; i++) {
			gGPUStock.slots[i - 1] = gGPUStock.slots[i];
		}
		gGPUStock.count--;
		HakiosGPUUserClient * client = gpuClient(serial);
		const bool want = client != NULL && client->wantsStock(size, flags) && hakios_gpu_ready() && !gGPUReported;
		IOLockUnlock(gGPULock);
		if (!want || gpuMemoryPressure() != 0) {
			continue;
		}
		IOBufferMemoryDescriptor * memory = gpuMemory(size);

		if (memory == NULL) {
			continue;
		}
		IOLockLock(gGPULock);
		client = gpuClient(serial);
		const bool kept = client != NULL && client->stockKeep(memory, size, flags);
		IOLockUnlock(gGPULock);
		if (!kept) {
			memory->release();
		}
	}
}

extern "C" void
hakios_gpu_trim_kept(bool all)
{
	uint64_t now = mach_absolute_time(), old;
	const uint32_t pressure = all ? 2 : gpuMemoryPressure();

	if (gGPULock == NULL) {
		return;
	}
	nanoseconds_to_absolutetime((pressure != 0 ? GPU_KEPT_SOFT_SECONDS : GPU_KEPT_SECONDS) * NSEC_PER_SEC, &old);
	for (uint32_t i = 0; i < GPU_CLIENTS; i++) {
		IOMemoryDescriptor * out[GPU_TRIM_BATCH];
		uint32_t n;

		do {
			n = 0;
			IOLockLock(gGPULock);
			if (gGPUClients[i] != NULL) {
				n = gGPUClients[i]->trimKept(all, now, old, pressure, out, GPU_TRIM_BATCH);
			}
			IOLockUnlock(gGPULock);
			for (uint32_t j = 0; j < n; j++) {
				out[j]->release();
			}
		} while (n == GPU_TRIM_BATCH);
	}
}

extern "C" void
hakios_gpu_kept_line(char * buf, size_t len)
{
	struct { uint64_t bytes, kept; uint32_t tag; } top[3] = {};
	uint64_t kept = 0, held = 0;

	buf[0] = 0;
	if (gGPULock == NULL) {
		return;
	}
	if (!IOLockTryLock(gGPULock)) {
		snprintf(buf, len, "GPU buffers: busy");
		return;
	}
	for (uint32_t i = 0; i < GPU_CLIENTS; i++) {
		HakiosGPUUserClient * c = gGPUClients[i];

		if (c == NULL) {
			continue;
		}
		uint64_t bytes = c->bufferBytes() + c->keptBytes();

		kept += c->keptBytes();
		held += c->bufferBytes();
		for (uint32_t t = 0; t < 3; t++) {
			if (bytes > top[t].bytes) {
				for (uint32_t m = 2; m > t; m--) {
					top[m] = top[m - 1];
				}
				top[t].bytes = bytes;
				top[t].kept = c->keptBytes();
				top[t].tag = c->tag();
				break;
			}
		}
	}
	snprintf(buf, len, "GPU buffers %llu MB, kept %llu MB; most: %s %llu/%llu, %s %llu/%llu, %s %llu/%llu MB",
	    held >> 20, kept >> 20,
	    top[0].bytes ? gGPUTag[top[0].tag].name : "-", top[0].bytes >> 20, top[0].kept >> 20,
	    top[1].bytes ? gGPUTag[top[1].tag].name : "-", top[1].bytes >> 20, top[1].kept >> 20,
	    top[2].bytes ? gGPUTag[top[2].tag].name : "-", top[2].bytes >> 20, top[2].kept >> 20);
	IOLockUnlock(gGPULock);
}

IOReturn
HakiosGPUUserClient::gemNew(struct msm_gem_new * request)
{
	uint64_t size = round_page_64(request->size), began = mach_absolute_time();
	struct gpu_buffer * b;
	IOBufferMemoryDescriptor * memory;

	if (size == 0 || size > GPU_BUFFER_MAX) {
		return kIOReturnBadArgument;
	}

	IOLockLock(gGPULock);
	reap();
	struct gpu_kept * found = NULL;
	IOMemoryDescriptor * expired[GPU_TRIM_BATCH];
	uint32_t expiredCount = 0;
	uint64_t old, expireInterval;

	const uint32_t pressure = gpuMemoryPressure();

	nanoseconds_to_absolutetime((pressure != 0 ? 1 : 5) * NSEC_PER_SEC, &expireInterval);
	if (fKept != NULL && began - fLastExpire >= expireInterval) {
		fLastExpire = began;
		nanoseconds_to_absolutetime((pressure != 0 ? GPU_KEPT_SOFT_SECONDS : GPU_KEPT_SECONDS) * NSEC_PER_SEC, &old);
		expiredCount = trimKept(pressure >= 2, began, old, pressure, expired, GPU_TRIM_BATCH);
	}
	found = keptFor(size, request->flags);
	for (uint32_t n = 0; found != NULL && n < GPU_BUFFERS; n++) {
		uint32_t h = (fNextBuffer + n) % GPU_BUFFERS;

		if (fBuffers[h].memory == NULL) {
			b = &fBuffers[h];
			bzero(b, sizeof(*b));
			b->memory = found->memory;
			b->kernel = found->kernel;
			b->address = found->address;
			b->size = found->size;
			b->flags = found->flags;
			fNextBuffer = h + 1;
			fBufferCount++;
			fBufferBytes += found->size;
			request->handle = h + 1;
			found->memory = NULL;
			fKeptBytes -= found->size;
			if (fYields) {
				gGPUKeptBg -= found->size;
			}
			gGPUStat.given_again++;
			askStock(size, request->flags);
			IOLockUnlock(gGPULock);
			for (uint32_t i = 0; i < expiredCount; i++) {
				expired[i]->release();
			}
			if (gGPUKeep == 2 && b->kernel != NULL) {
				bzero(b->kernel, (size_t) b->size);
			}
			return kIOReturnSuccess;
		}
	}
	IOLockUnlock(gGPULock);
	for (uint32_t i = 0; i < expiredCount; i++) {
		expired[i]->release();
	}

	memory = gpuMemory(size);
	if (memory == NULL) {
		static uint32_t asked;
		if (asked++ < 6) {
			vm_offset_t probe = 0;
			kern_return_t kr = kmem_alloc(kernel_map, &probe, (vm_size_t) size, (kma_flags_t)(KMA_DATA_SHARED | KMA_ZERO), VM_KERN_MEMORY_IOKIT);
			IOLog("HakiosGPU: kmem_alloc of the same %llu bytes: %d; free pages %u, wired %u\n", size, kr, vm_page_free_count,
			    vm_page_wire_count);
			if (kr == KERN_SUCCESS) {
				kmem_free(kernel_map, probe, (vm_size_t) size);
			}
		}
		IOLog("HakiosGPU: no memory for a buffer of %llu bytes (%u buffers, %llu MB with this client)\n", size, fBufferCount,
		    fBufferBytes >> 20);
		return kIOReturnNoMemory;
	}
	IOLockLock(gGPULock);
	b = newBuffer(memory, 0, size, request->flags, &request->handle);
	if (b != NULL) {
		b->memory = memory;
		b->kernel = NULL;               /* (no kernel mapping is kept: gpu_cached=1 and gpu_keep=2 have nothing to clear) */
		gGPUStat.made++;
		gGPUStat.making += mach_absolute_time() - began;
		askStock(size, request->flags);
	}
	IOLockUnlock(gGPULock);
	if (b == NULL) {
		memory->release();
		return kIOReturnNoMemory;
	}
	return kIOReturnSuccess;
}

IOReturn
HakiosGPUUserClient::hostBuffer(struct hakios_host * request)
{
	const uint64_t start = trunc_page_64(request->address), end = round_page_64(request->address + request->bytes);
	const uint64_t from = request->address - start, size = (request->bytes + 4095) & ~4095ull;
	struct gpu_buffer * b;
	IOMemoryDescriptor * memory;
	IOReturn ret;

	if (request->bytes == 0 || (request->address & 4095) != 0 || size > GPU_BUFFER_MAX || end <= start) {
		return kIOReturnBadArgument;
	}
	memory = IOMemoryDescriptor::withAddressRange(start, end - start, kIODirectionInOut, fTask);
	if (memory == NULL) {
		return kIOReturnNoMemory;
	}
	if ((ret = memory->prepare()) != kIOReturnSuccess) {
		memory->release();
		return ret;
	}
	IOMemoryMap * map = memory->map(kIOMapAnywhere);
	if (map == NULL) {
		memory->complete();
		memory->release();
		return kIOReturnVMError;
	}
	IOLockLock(gGPULock);
	b = newBuffer(memory, from, size, GPU_BUFFER_HOST | (request->flags & MSM_BO_GPU_READONLY), &request->handle);
	if (b != NULL) {
		b->memory = memory;
		b->map = map;
		b->kernel = (uint8_t *) map->getVirtualAddress() + from;
		b->flushSize = request->bytes;
		b->seen = true;
	}
	IOLockUnlock(gGPULock);
	if (b == NULL) {
		map->release();
		memory->complete();
		memory->release();
		return kIOReturnNoMemory;
	}
	return kIOReturnSuccess;
}

/*
 * The memory of an IOSurface as a buffer: its pixels, from the page after the surface's shared
 * state on (MiniIOSurface.h). The surface is held for as long as the buffer is there. A surface
 * that is a buffer of this client's already is that buffer again, as with Linux's handles: so
 * the client must not be giving that buffer back at the same moment (freedreno asks under the
 * lock it gives buffers back under). Asked only to describe (kHakiosDescribe), no buffer is made.
 */
IOReturn
HakiosGPUUserClient::surfaceBuffer(struct hakios_surface * request)
{
	MiniIOSurface * s = MiniIOSurfaceCopy(request->surface);
	struct gpu_buffer * b = NULL;
	IOMemoryDescriptor * memory;
	uint64_t size, began = mach_absolute_time();

	if (s == NULL) {
		return kIOReturnNotFound;
	}
	if (s->client != NULL) {
		return clientSurfaceBuffer(s, request, began);
	}
	size = round_page_64(s->info.allocSize);
	memory = IOSubMemoryDescriptor::withSubRange(s->memory, PAGE_SIZE, size, kIODirectionInOut);
	if (memory == NULL || size == 0 || size > GPU_BUFFER_MAX) {
		OSSafeReleaseNULL(memory);
		MiniIOSurfaceDrop(s);
		return kIOReturnNoMemory;
	}

	uint64_t mapped = round_page_64(size + 4 * (uint64_t)s->info.bytesPerRow) + PAGE_SIZE;

	request->size = mapped;
	request->offset = s->info.offset;
	request->rowBytes = s->info.bytesPerRow;
	request->width = s->info.width;
	request->height = s->info.height;
	request->pixelFormat = s->info.pixelFormat;
	request->planes = s->info.planeCount;
	if (request->handle == kHakiosDescribe) {
		request->handle = 0;
		memory->release();
		MiniIOSurfaceDrop(s);
		return kIOReturnSuccess;
	}

	IOLockLock(gGPULock);
	for (uint32_t i = 0; i < GPU_BUFFERS; i++) {
		if (fBuffers[i].memory != NULL && fBuffers[i].surface == s) {
			b = &fBuffers[i];
			request->handle = i + 1;
			break;
		}
	}
	if (b != NULL) {
		memory->release();
		MiniIOSurfaceDrop(s);
	} else if ((b = newBuffer(s->memory, PAGE_SIZE, mapped, 0, &request->handle, 0, size)) != NULL) {
		b->memory = memory;
		b->kernel = s->kbase + PAGE_SIZE;
		b->flushSize = size;
		b->surface = s;
		gGPUStat.surfaces++;
	}
	gGPUStat.taking += mach_absolute_time() - began;
	IOLockUnlock(gGPULock);
	if (b == NULL) {
		memory->release();
		MiniIOSurfaceDrop(s);
		return kIOReturnNoMemory;
	}
	return kIOReturnSuccess;
}

/*
 * A surface made around a program's own memory (IOSurfaceAddress): its pages are already wired
 * (MiniIOSurface's prepare()), so they are mapped as they are. The buffer starts on the page of the
 * first byte, and the extra offset goes back to the program. The row pitch is the program's
 * (rowBytes in the description). iconservicesagent and SpringBoard pass every icon this way;
 * refused, the home screen stayed black.
 */
IOReturn
HakiosGPUUserClient::clientSurfaceBuffer(MiniIOSurface * s, struct hakios_surface * request, uint64_t began)
{
	struct gpu_buffer * b = NULL;
	uint64_t length = s->info.allocSize, shift = s->clientAddress & 4095, size;

	size = round_page_64(shift + length) + PAGE_SIZE;
	if (length == 0 || size > GPU_BUFFER_MAX) {
		MiniIOSurfaceDrop(s);
		return kIOReturnNoMemory;
	}
	request->size = size;
	request->offset = (uint32_t) (s->info.offset + shift);
	if (gGPUClientSnapshot && s->kpixels != NULL) {
		request->size = round_page_64(length + 4 * (uint64_t) s->info.bytesPerRow) + PAGE_SIZE;
		request->offset = (uint32_t) s->info.offset;
	}
	request->rowBytes = s->info.bytesPerRow;
	request->width = s->info.width;
	request->height = s->info.height;
	request->pixelFormat = s->info.pixelFormat;
	request->planes = s->info.planeCount;
	if (request->handle == kHakiosDescribe) {
		request->handle = 0;
		MiniIOSurfaceDrop(s);
		return kIOReturnSuccess;
	}

	IOBufferMemoryDescriptor * unusedCopy = NULL;
	IOLockLock(gGPULock);
	for (uint32_t i = 0; i < GPU_BUFFERS; i++) {
		if (fBuffers[i].memory != NULL && fBuffers[i].surface == s) {
			b = &fBuffers[i];
			request->handle = i + 1;
			break;
		}
	}
	if (b != NULL) {
		MiniIOSurfaceDrop(s);
	} else if (gGPUClientSnapshot && s->snapshot != NULL) {
		IOBufferMemoryDescriptor * copy = s->snapshot;

		if (s->shared()->seed != s->snapshotSeed) {
			memcpy(copy->getBytesNoCopy(), s->kpixels, (size_t) length);
			s->snapshotSeed = s->shared()->seed;
		}
		uint64_t mapped = copy->getLength();

		request->size = mapped;
		request->offset = (uint32_t) s->info.offset;
		if ((b = newBuffer(copy, 0, mapped, 0, &request->handle)) != NULL) {
			copy->retain();
			b->memory = copy;
			b->kernel = (uint8_t *) copy->getBytesNoCopy();
			b->surface = s;
			b->seed = s->snapshotSeed;
			gGPUStat.surfaces++;
		}
	} else if (gGPUClientSnapshot && s->kpixels != NULL) {
		/*
		 * (boot-arg gpu_client_snapshot, default 1) The pixels as they are now, copied into memory of the GPU's
		 * own, rather than the program's pages themselves: iconservicesagent hands the window server an icon
		 * made around its own memory and then draws the next picture -- a label -- into that same memory, and the
		 * icons on the home screen had the labels of other icons in their lower part. The
		 * window server takes such a surface when it has been drawn; what it is to show is what was there then.
		 */
		IOLockUnlock(gGPULock);
		IOBufferMemoryDescriptor * copy = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
		    kIODirectionInOut | kIOMemoryKernelUserShared | (gGPUCached ? 0 : kIOMapWriteCombineCache),
		    (vm_size_t) round_page_64(length + 4 * (uint64_t) s->info.bytesPerRow) + PAGE_SIZE, PAGE_SIZE);

		if (copy != NULL) {
			memcpy(copy->getBytesNoCopy(), s->kpixels, (size_t) length);
		}
		IOLockLock(gGPULock);
		for (uint32_t i = 0; i < GPU_BUFFERS; i++) {
			if (fBuffers[i].memory != NULL && fBuffers[i].surface == s) {
				b = &fBuffers[i];
				request->handle = i + 1;
				break;
			}
		}
		if (b != NULL) {
			unusedCopy = copy;
			MiniIOSurfaceDrop(s);
		} else if (copy != NULL) {
			uint64_t mapped = copy->getLength();

			request->size = mapped;
			request->offset = (uint32_t) s->info.offset;
			if ((b = newBuffer(copy, 0, mapped, 0, &request->handle)) != NULL) {
				b->memory = copy;
				b->kernel = (uint8_t *) copy->getBytesNoCopy();
				b->surface = s;
				gGPUStat.surfaces++;
			} else {
				unusedCopy = copy;
			}
		}
	} else if ((b = newBuffer(s->client, 0, size, 0, &request->handle, shift, length)) != NULL) {
		s->client->retain();
		b->memory = s->client;
		b->kernel = s->kpixels;
		b->flushSize = length;
		b->surface = s;
		gGPUStat.surfaces++;
	}
	gGPUStat.taking += mach_absolute_time() - began;
	IOLockUnlock(gGPULock);
	if (unusedCopy != NULL) {
		unusedCopy->release();
	}
	if (b == NULL) {
		MiniIOSurfaceDrop(s);
		return kIOReturnNoMemory;
	}
	return kIOReturnSuccess;
}

/*
 * Pages of the client's own as a buffer, as Linux's userptr: wired for as long as the buffer is there,
 * entered into the GPU's address space, and seen by the kernel through a mapping of its own (for the
 * cache: they are ordinary memory, pushed out of this processor's cache at every submission that
 * names them). Vulkan's VK_EXT_external_memory_host over it (Turnip, components/metal/tools/mesa/darwin-drm): Metal's
 * no-copy buffers, CoreAnimation's backing stores.
 */
IOReturn
HakiosGPUUserClient::userBuffer(struct hakios_user_memory * request)
{
	IOMemoryDescriptor * memory = NULL;
	struct gpu_buffer * b;
	uint64_t began = mach_absolute_time();

	if ((request->address & PAGE_MASK) || (request->size & PAGE_MASK) || request->size == 0 ||
	    request->size > GPU_BUFFER_MAX) {
		static uint32_t said;

		if (said++ < 8) {
			IOLog("HakiosGPU: pages at %#llx (%llu bytes) of the client's: not whole pages of %u bytes\n",
			    request->address, request->size, (unsigned) PAGE_SIZE);
		}
		return kIOReturnBadArgument;
	}

	IOReturn prepared = kIOReturnNoMemory;
	for (int pass = 0; pass < 2 && prepared != kIOReturnSuccess; pass++) {
		memory = IOMemoryDescriptor::withAddressRange(request->address, request->size,
		    pass == 0 ? kIODirectionInOut : kIODirectionOut, fTask);
		if (memory == NULL) {
			IOLog("HakiosGPU: pages at %#llx (%llu bytes) of the client's: no descriptor\n", request->address, request->size);
			return kIOReturnNoMemory;
		}
		prepared = memory->prepare();
		if (prepared != kIOReturnSuccess) {
			memory->release();
			memory = NULL;
		} else if (pass == 1) {
			request->flags |= MSM_BO_GPU_READONLY;
		}
	}
	if (memory == NULL) {
		static uint32_t said;

		if (said++ < 8) {
			IOLog("HakiosGPU: pages at %#llx (%llu bytes) of the client's cannot be wired: %#x\n",
			    request->address, request->size, prepared);
		}
		return kIOReturnVMError;
	}
	IOLockLock(gGPULock);
	b = newBuffer(memory, 0, request->size, request->flags, &request->handle);
	if (b != NULL) {
		b->memory = memory;
		b->kernel = NULL;
		b->client = true;
		b->seen = true;
		gGPUStat.surfaces++;
	}
	gGPUStat.taking += mach_absolute_time() - began;
	IOLockUnlock(gGPULock);
	if (b == NULL) {
		static uint32_t said;

		if (said++ < 8) {
			IOLog("HakiosGPU: pages at %#llx (%llu bytes) of the client's: no room for them in the GPU\n",
			    request->address, request->size);
		}
		memory->complete();
		memory->release();
		return kIOReturnNoMemory;
	}
	return kIOReturnSuccess;
}

IOReturn
HakiosGPUUserClient::gemInfo(struct msm_gem_info * request)
{
	struct gpu_buffer * b;
	IOReturn ret = kIOReturnSuccess;

	IOLockLock(gGPULock);
	b = buffer(request->handle);
	if (b == NULL) {
		ret = kIOReturnBadArgument;
	} else if (request->info == MSM_INFO_GET_OFFSET) {
		request->value = (uint64_t) request->handle << 32;
	} else if (request->info == MSM_INFO_GET_IOVA) {
		request->value = b->address;
	} else if (request->info == MSM_INFO_SET_IOVA) {
		if (!gGPUSaidSetIova) {
			gGPUSaidSetIova = true;
			IOLog("HakiosGPU: a program asked to place buffer %u at %#llx itself: refused. There is one "
			    "page table here for every client, so addresses are the kernel's to give and "
			    "MSM_INFO_GET_IOVA is how to learn them\n", request->handle, request->value);
		}
		ret = kIOReturnUnsupported;
	} else if (request->info == MSM_INFO_GET_FLAGS) {
		request->value = b->flags;
	} else if (request->info != MSM_INFO_SET_NAME) {
		ret = kIOReturnUnsupported;
	}
	IOLockUnlock(gGPULock);
	return ret;
}

IOReturn
HakiosGPUUserClient::submit(struct msm_gem_submit * request)
{
	struct msm_gem_submit_bo stackBos[160];
	struct msm_gem_submit_cmd stackCmds[8];
	struct msm_gem_submit_bo * bos = NULL;
	struct msm_gem_submit_cmd * cmds = NULL;
	uint64_t addresses[GPU_SUBMIT_CMDS];
	uint32_t words[GPU_SUBMIT_CMDS], count = 0;
	uint64_t began, nanos, again;
	IOReturn ret = kIOReturnBadArgument;
	bool scanoutBusy = false;

	if (request->nr_cmds == 0 || request->nr_cmds > GPU_SUBMIT_CMDS || request->nr_bos == 0 || request->nr_bos > GPU_SUBMIT_BOS) {
		IOLog("HakiosGPU: a submission of %u command buffers in %u buffers: not taken\n", request->nr_cmds, request->nr_bos);
		return kIOReturnBadArgument;
	}
	bos = request->nr_bos <= 160 ? stackBos : IONew(struct msm_gem_submit_bo, request->nr_bos);
	cmds = request->nr_cmds <= 8 ? stackCmds : IONew(struct msm_gem_submit_cmd, request->nr_cmds);
	if (bos == NULL || cmds == NULL) {
		ret = kIOReturnNoMemory;
		goto out;
	}
	if (copyin((user_addr_t) request->bos, bos, request->nr_bos * sizeof(*bos)) != 0 ||
	    copyin((user_addr_t) request->cmds, cmds, request->nr_cmds * sizeof(*cmds)) != 0) {
		ret = kIOReturnVMError;
		goto out;
	}
	IOLockLock(gGPULock);
	if (gGPUFairMs != 0 && fPoster) {
		uint64_t held = mach_absolute_time(), gap, active, now;
		bool waited = false;

		nanoseconds_to_absolutetime(kGPUPosterGapMs * NSEC_PER_MSEC, &gap);
		nanoseconds_to_absolutetime(GPU_UI_ACTIVE_MS * NSEC_PER_MSEC, &active);
		while (!gGPUReported && gGPUPosterLast != 0 && (now = mach_absolute_time()) - gGPUPosterLast < gap &&
		    now - held < gap && gGPUUiLast != 0 && now - gGPUUiLast < active) {
			IOLockUnlock(gGPULock);
			delay_for_interval(GPU_ASK_AGAIN_US * 20, NSEC_PER_USEC);
			IOLockLock(gGPULock);
			waited = true;
		}
		if (waited) {
			gGPUStat.posterHeld++;
			gGPUStat.posterHolding += mach_absolute_time() - held;
		}
	}
	if (gGPUFairMs != 0 && fApp) {
		const uint32_t behind = fAppFence[fAppNext];

		if (behind != 0 && !gGPUReported && !hakios_gpu_done(behind)) {
			uint64_t held = mach_absolute_time();

			(void)gpuWait(behind, 500);
			gGPUStat.appHeld++;
			gGPUStat.appHolding += mach_absolute_time() - held;
		}
	} else if (gGPUFairMs != 0 && fYields && !fIcon) {
		uint64_t held = mach_absolute_time(), budget, active, now;
		bool waited = false;

		nanoseconds_to_absolutetime(gGPUFairMs * NSEC_PER_MSEC, &budget);
		nanoseconds_to_absolutetime(GPU_UI_ACTIVE_MS * NSEC_PER_MSEC, &active);
		while (!gGPUReported && (now = mach_absolute_time()) - held < budget) {
			uint64_t left;

			absolutetime_to_nanoseconds(budget - (now - held), &left);
			if (gGPUBgLast != 0 && !hakios_gpu_done(gGPUBgLast)) {
				(void)gpuWait(gGPUBgLast, left / NSEC_PER_MSEC + 1);
			} else if (gGPUUiFence != 0 && gGPUUiLast != 0 && now - gGPUUiLast < active &&
			    (int32_t)(gGPUUiFence - hakios_gpu_last()) <= 0 && !hakios_gpu_done(gGPUUiFence)) {
				(void)gpuWait(gGPUUiFence, left / NSEC_PER_MSEC + 1);
			} else if (gGPUBgSinceUi >= kGPUBgBurst && gGPUUiLast != 0 && now - gGPUUiLast < active) {
				IOLockUnlock(gGPULock);
				delay_for_interval(GPU_ASK_AGAIN_US * 2, NSEC_PER_USEC);
				IOLockLock(gGPULock);
			} else {
				break;
			}
			waited = true;
		}
		if (waited) {
			gGPUStat.bgHeld++;
			gGPUStat.bgHolding += mach_absolute_time() - held;
		}
	} else if (gGPUFairMs != 0 && fIcon) {
		uint64_t active, now = mach_absolute_time();

		nanoseconds_to_absolutetime(GPU_UI_ACTIVE_MS * NSEC_PER_MSEC, &active);
		if (!gGPUReported && gGPUUiFence != 0 && gGPUUiLast != 0 && now - gGPUUiLast < active &&
		    (int32_t)(gGPUUiFence - hakios_gpu_last()) <= 0 && !hakios_gpu_done(gGPUUiFence)) {
			(void)gpuWait(gGPUUiFence, gGPUFairMs);
			gGPUStat.bgHeld++;
			gGPUStat.bgHolding += mach_absolute_time() - now;
		}
	}

	for (uint32_t waited = 0;; waited++) {
		if (gGPUFairMs != 0 && fYields && !fApp && !gpuBackgroundAdmission()) {
			IOLockUnlock(gGPULock);
			ret = kIOReturnTimeout;
			goto out;
		}
		presentRetire();
		flipAdvance();
		bool reading = false;

		for (uint32_t i = 0; i < request->nr_bos && !reading; i++) {
			struct gpu_buffer * b = buffer(bos[i].handle);
			uint32_t flags = bos[i].flags;

			reading = b != NULL && b->surface != NULL && (b->surface->scanoutReading || b->surface->shownReading > (b->surface == gPresentSurface ? 1u : 0u)) &&
			    ((flags & MSM_SUBMIT_BO_WRITE) != 0 || (flags & (MSM_SUBMIT_BO_READ | MSM_SUBMIT_BO_WRITE)) == 0);
		}
		if (!reading) {
			scanoutBusy = false;
			break;
		}
		scanoutBusy = true;
		if (waited >= GPU_SHOWN_WAIT_MS * 10) {
			break;
		}
		if (waited == 0) {
			gGPUStat.shownWaits++;
		}
		IOLockUnlock(gGPULock);
		delay_for_interval(100, NSEC_PER_USEC);
		IOLockLock(gGPULock);
	}
	/*
	 * The GPU reads memory and writes memory. What this processor's cache holds of an IOSurface
	 * (somebody has written it, or has read it, as the display's driver does, and the GPU is to
	 * draw into it again) goes out of the cache now: when the surface is said to have changed
	 * (its seed: who writes one is to lock it, and so does a program that has had the GPU draw
	 * into one: userland/src/eagl.c), and in any case once in a few milliseconds, which is once
	 * a frame and not once a submission: not everybody who draws into a surface says so (an
	 * application drawing a picture that is on the screen meanwhile). A surface this program
	 * has mapped, every time. The buffers made here need none of that, unless they are
	 * ordinary memory (gpu_cached=1).
	 */
	began = mach_absolute_time();
	nanoseconds_to_absolutetime(GPU_PUSH_AGAIN_MS * NSEC_PER_MSEC, &again);
	for (uint32_t i = 0; i < request->nr_bos; i++) {
		struct gpu_buffer * b = buffer(bos[i].handle);

		if (b == NULL || (bos[i].flags & GPU_SUBMIT_BO_TRACK)) {
			continue;
		}
		if (b->surface != NULL) {
			MiniIOSurface * s = b->surface;
			uint32_t seed = s->shared()->seed;

			if (s->snapshot != NULL && b->memory == s->snapshot) {
				if (seed == s->snapshotSeed) {
					continue;
				}
				memcpy(s->snapshot->getBytesNoCopy(), s->kpixels, (size_t) s->info.allocSize);
				s->snapshotSeed = seed;
				b->seed = seed;
				b->pushed = began;
			} else if (seed == b->seed && (!b->seen || (b->pushed != 0 && !(bos[i].flags & MSM_SUBMIT_BO_WRITE))) &&
			    (b->size >= (4ull << 20) || seed > 1 || began - b->pushed < again || (s->drawn != 0 && s->drawnSeed == seed))) {
				continue;
			} else if (s->flipPoolBacked && b->pushed != 0) {
				continue;
			} else {
				b->seed = seed;
				b->pushed = began;
			}
		} else if (b->client) {
			for (uint64_t offset = 0; offset < b->size;) {
				IOByteCount length = 0;
				addr64_t phys = b->memory->getPhysicalSegment(offset, &length, kIOMemoryMapperNone);

				if (phys == 0 || length == 0) {
					break;
				}
				length = MIN(length, b->size - offset);
				flush_dcache64(phys, (unsigned) length, TRUE);
				offset += length;
			}
			gGPUStat.flushed += b->size;
			continue;
		} else if (!(b->flags & GPU_BUFFER_HOST) && (!b->seen || !gGPUCached)) {
			continue;
		}
		if (b->kernel == NULL) {
			continue;
		}
		hakios_gpu_to_memory(b->kernel, b->flushSize ? b->flushSize : b->size);
		gGPUStat.flushed += b->flushSize ? b->flushSize : b->size;
	}
	hakios_gpu_to_memory(NULL, 0);
	gGPUStat.flushing += mach_absolute_time() - began;
	gGPUStat.buffers += request->nr_bos;
	for (uint32_t i = 0; i < request->nr_cmds; i++) {
		struct gpu_buffer * b = cmds[i].submit_idx < request->nr_bos ? buffer(bos[cmds[i].submit_idx].handle) : NULL;

		if (cmds[i].type != MSM_SUBMIT_CMD_BUF) {
			continue;
		}
		if (b == NULL || cmds[i].nr_relocs != 0 || (cmds[i].size & 3) || (cmds[i].submit_offset & 3) ||
		    (uint64_t) cmds[i].submit_offset + cmds[i].size > b->size || cmds[i].size / 4 > GPU_IB_WORDS_MOST) {
			IOLog("HakiosGPU: command buffer %u of a submission: buffer %u, offset %u, %u bytes, %u relocations: not taken\n",
			    i, cmds[i].submit_idx, cmds[i].submit_offset, cmds[i].size, cmds[i].nr_relocs);
			IOLockUnlock(gGPULock);
			goto out;
		}
		addresses[count] = b->address + cmds[i].submit_offset;
		words[count++] = cmds[i].size / 4;
	}
	if (count == 0) {
		IOLog("HakiosGPU: a submission of %u command buffers, none of them for this GPU: not taken\n", request->nr_cmds);
		IOLockUnlock(gGPULock);
		goto out;
	}
	if (scanoutBusy) {
		for (uint32_t i = 0; i < request->nr_bos; i++) {
			struct gpu_buffer *b = buffer(bos[i].handle);
			uint32_t flags = bos[i].flags;
			if (b && b->surface && b->surface->scanoutReading &&
				((flags & MSM_SUBMIT_BO_WRITE) || !(flags & (MSM_SUBMIT_BO_READ | MSM_SUBMIT_BO_WRITE)))) {
				IOLockUnlock(gGPULock);
				ret = kIOReturnBusy;
				goto out;
			}
		}
	}
	uint32_t last, pending;
	last = hakios_gpu_last();
	pending = last == 0 || hakios_gpu_done(last) ? 0 :
	    (last != 1 && !hakios_gpu_done(last - 1) ? 2 : 1);
	bool bgAhead;
	bgAhead = gGPUBgLast != 0 && !hakios_gpu_done(gGPUBgLast);
	request->fence = hakios_gpu_submit_as(addresses, words, count, fTag);
	if (request->fence != 0) gGPUStat.olderPending[pending]++;
	/*
	 * The ring is full and the core is not reading it: it has stopped. With gpu_recover=1 it is
	 * reset and given this submission again -- after a reset the ring is empty, so there is
	 * room for it. (A wait of a second or more notices a stopped core first, as a rule; this is
	 * for a program that submits without waiting.)
	 */
	if (request->fence == 0 && !gGPUReported) {
		hakios_gpu_report("the ring is full");
		gGPUReported = !hakios_gpu_recover();
		if (!gGPUReported) {
			request->fence = hakios_gpu_submit_as(addresses, words, count, fTag);
		}
	}
	if (request->fence != 0 && fApp) {
		fAppFence[fAppNext] = request->fence;
		fAppNext = (fAppNext + 1) % kGPUAppAhead;
		gGPUStat.appSubmits++;
	} else if (request->fence != 0 && fYields) {
		if (!fIcon) {
			gGPUBgLast = request->fence;
			gGPUBgSinceUi++;
		}
		gGPUStat.bgSubmits++;
		if (fPoster) {
			gGPUPosterLast = mach_absolute_time();
			gGPUStat.posterSubmits++;
		}
	} else if (request->fence != 0) {
		__atomic_store_n(&gGPUUiLast, mach_absolute_time(), __ATOMIC_RELAXED);
		gGPUUiFence = request->fence;
		gGPUBgSinceUi = 0;
		gGPUStat.uiSubmits++;
		gGPUStat.uiBehindBg += bgAhead;
		gGPUStat.uiOlder[pending]++;
	}
	if (gpu_log && request->fence != 0) {
		uint32_t big = 0, all_words = 0;
		uint64_t ns;

		for (uint32_t i = 0; i < request->nr_bos; i++) {
			struct gpu_buffer * b = buffer(bos[i].handle);

			big += b != NULL && b->size >= (4u << 20);
		}
		for (uint32_t i = 0; i < count; i++) {
			all_words += words[i];
		}
		absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
		hakios_tl("tl: Q %u at %llu: %u buffers, %u big, %u words\n", request->fence, ns / 1000, request->nr_bos, big, all_words);
	}
	if (request->flags & MSM_SUBMIT_FENCE_FD_OUT) {
		request->fence_fd = -1;
	}

	for (uint32_t i = 0; request->fence != 0 && i < request->nr_bos; i++) {
		struct gpu_buffer * b = buffer(bos[i].handle);
		uint32_t flags = bos[i].flags;

		if (b != NULL) {
			b->fence = request->fence;
			if (b->surface != NULL && ((flags & (MSM_SUBMIT_BO_WRITE | GPU_SUBMIT_BO_TRACK)) != 0 ||
			    (flags & (MSM_SUBMIT_BO_READ | MSM_SUBMIT_BO_WRITE)) == 0)) {
				b->surface->drawnSeed = b->surface->shared()->seed;
				b->surface->drawn = request->fence;
			}
		}
	}
	reap();
	if (fSubmits++ < 4) {
		IOLog("HakiosGPU: submission %u: %u command buffers, the first at %#llx, %u words\n", request->fence, count,
		    count != 0 ? addresses[0] : 0ull, count != 0 ? words[0] : 0u);
	}

	gGPUStat.submissions++;
	gGPUStat.commands += count;
	if (gGPUStat.since == 0) {
		gGPUStat.since = began;
	}
	absolutetime_to_nanoseconds(mach_absolute_time() - gGPUStat.since, &nanos);
	if (nanos >= 30 * NSEC_PER_SEC) {
		uint64_t flushing, waiting, taking, worked;
		uint32_t timed, by[7];

		absolutetime_to_nanoseconds(gGPUStat.flushing, &flushing);
		absolutetime_to_nanoseconds(gGPUStat.waiting, &waiting);
		absolutetime_to_nanoseconds(gGPUStat.taking, &taking);
		hakios_gpu_worked(&worked, &timed, by);
		uint64_t making;

		absolutetime_to_nanoseconds(gGPUStat.making, &making);
		hakios_tl("HakiosGPU: buffers: %u made in %llu us each, %u kept ones given again, %u made ahead (%llu MB kept)\n",
		    gGPUStat.made, gGPUStat.made ? making / NSEC_PER_USEC / gGPUStat.made : 0, gGPUStat.given_again, gGPUStat.stocked,
		    fKeptBytes >> 20);
		hakios_tl("HakiosGPU: %u submissions in %llu ms: %u command buffers and %u buffers named, %llu KB out of the cache "
		    "in %llu us a submission; the GPU worked %llu us on each of %u (%u under 0.1 ms, %u under 0.25, %u under 0.5, "
		    "%u under 1, %u under 2, %u under 4, %u longer; %llu ms in all); %u waits of %llu us, %u over before they "
		    "began; %u IOSurfaces taken as buffers in %llu us each; %u buffers, %llu MB; %u submissions waited for the display's "
		    "copy of a surface they draw into\n",
		    gGPUStat.submissions, nanos / NSEC_PER_MSEC, gGPUStat.commands, gGPUStat.buffers,
		    (gGPUStat.flushed >> 10) / gGPUStat.submissions, flushing / NSEC_PER_USEC / gGPUStat.submissions,
		    timed ? worked / timed : 0, timed, by[0], by[1], by[2], by[3], by[4], by[5], by[6], worked / 1000,
		    gGPUStat.waits, gGPUStat.waits ? waiting / NSEC_PER_USEC / gGPUStat.waits : 0, gGPUStat.over,
		    gGPUStat.surfaces, gGPUStat.surfaces ? taking / NSEC_PER_USEC / gGPUStat.surfaces : 0, fBufferCount,
		    fBufferBytes >> 20, gGPUStat.shownWaits);
		hakios_tl("HakiosGPU: submissions with 0/1/2+ older fences pending at submit: %u/%u/%u\n",
		    gGPUStat.olderPending[0], gGPUStat.olderPending[1], gGPUStat.olderPending[2]);
		{
			uint64_t held;

			absolutetime_to_nanoseconds(gGPUStat.bgHolding, &held);
			hakios_tl("HakiosGPU: window server: %u submissions, 0/1/2+ older pending %u/%u/%u, %u behind other programs' work; "
			    "others: %u submissions, %u held (gpu_fair_ms=%u, burst=%u) %llu us each\n",
			    gGPUStat.uiSubmits, gGPUStat.uiOlder[0], gGPUStat.uiOlder[1], gGPUStat.uiOlder[2], gGPUStat.uiBehindBg,
			    gGPUStat.bgSubmits, gGPUStat.bgHeld, gGPUFairMs, kGPUBgBurst,
			    gGPUStat.bgHeld ? held / NSEC_PER_USEC / gGPUStat.bgHeld : 0);
			if (gGPUStat.appSubmits != 0) {
				absolutetime_to_nanoseconds(gGPUStat.appHolding, &held);
				hakios_tl("HakiosGPU: apps: %u submissions, %u held for their own %u before, %llu us each\n",
				    gGPUStat.appSubmits, gGPUStat.appHeld, kGPUAppAhead,
				    gGPUStat.appHeld ? held / NSEC_PER_USEC / gGPUStat.appHeld : 0);
			}
			if (gGPUStat.bgAdmissionHeld || gGPUStat.bgAdmissionTimeout) {
				hakios_tl("HakiosGPU: background admission: %u held for prior fence, %u timed out\n",
				    gGPUStat.bgAdmissionHeld, gGPUStat.bgAdmissionTimeout);
			}
			if (gGPUStat.posterSubmits != 0 || gGPUStat.posterHeld != 0) {
				absolutetime_to_nanoseconds(gGPUStat.posterHolding, &held);
				hakios_tl("HakiosGPU: wallpaper: %u submissions, %u held to one per %u ms while the window server draws, "
				    "%llu us each\n", gGPUStat.posterSubmits, gGPUStat.posterHeld, kGPUPosterGapMs,
				    gGPUStat.posterHeld ? held / NSEC_PER_USEC / gGPUStat.posterHeld : 0);
			}
		}
		{
			char line[768];
			size_t at = 0;

			at += snprintf(line, sizeof(line), "HakiosGPU: GPU time by program (ms, submissions, queued avg/most us):");
			for (uint32_t t = 0; t < GPU_TAGS; t++) {
				uint64_t us, queued;
				uint32_t n, most;

				hakios_gpu_worked_by(t, &us, &n, &queued, &most);
				if (n == 0 || at >= sizeof(line) - 1) {
					continue;
				}
				at += snprintf(line + at, sizeof(line) - at, " %s%s %llu/%u/%llu/%u", t == 0 ? "kernel" : gGPUTag[t].name,
				    t != 0 && gGPUTag[t].ui ? "*" : "", us / 1000, n, queued, most);
			}
			hakios_tl("%s\n", line);
		}
		if (gpu_va != 0) {
			uint64_t used, largest, lost;
			uint32_t live, refused;
			unsigned holes, most;

			hakios_gpu_space(&used, &live, &largest, &holes, &most, &lost, &refused);
			IOLog("HakiosGPU: addresses: %llu MB in %u buffers, longest run free %llu MB, %u holes "
			    "(%u at most, of 1024), %llu KB lost, %u allocations refused\n", used >> 20, live,
			    largest >> 20, holes, most, lost >> 10, refused);
		}
		bzero(&gGPUStat, sizeof(gGPUStat));
	}
	IOLockUnlock(gGPULock);
	ret = request->fence != 0 ? kIOReturnSuccess : kIOReturnTimeout;
out:
	if (bos != NULL && bos != stackBos) {
		IODelete(bos, struct msm_gem_submit_bo, request->nr_bos);
	}
	if (cmds != NULL && cmds != stackCmds) {
		IODelete(cmds, struct msm_gem_submit_cmd, request->nr_cmds);
	}
	return ret;
}

/* Pixels of the caller's (32 bits each, blue first) copied to the panel: for a test to show what it has drawn. */
IOReturn
HakiosGPUUserClient::show(const struct hakios_show * request)
{
	uint64_t size = (uint64_t) request->rowBytes * request->height;
	uint8_t * pixels;
	IOReturn ret = kIOReturnSuccess;

	if (request->width == 0 || request->width > 4096 || request->height == 0 || request->height > 4096 ||
	    request->rowBytes < 4 * request->width) {
		return kIOReturnBadArgument;
	}

	if (size > GPU_BUFFER_MAX) {
		return kIOReturnBadArgument;
	}
	pixels = (uint8_t *) IOMallocData(size);
	if (pixels == NULL) {
		return kIOReturnNoMemory;
	}
	if (copyin((user_addr_t) request->pixels, pixels, size) != 0) {
		ret = kIOReturnVMError;
	} else {
		MiniIOMobileFramebufferShow(pixels, request->width, request->height, request->rowBytes);
	}
	IOFreeData(pixels, size);
	return ret;
}

IOReturn
HakiosGPUUserClient::clientMemoryForType(UInt32 type, IOOptionBits * options, IOMemoryDescriptor ** memory)
{
	struct gpu_buffer * b;
	IOReturn ret = kIOReturnBadArgument;

	IOLockLock(gGPULock);
	b = buffer(type);
	if (b != NULL) {
		b->memory->retain();
		b->seen = true;
		*memory = b->memory;
		*options = 0;
		ret = kIOReturnSuccess;
	}
	IOLockUnlock(gGPULock);
	return ret;
}

IOReturn
HakiosGPUUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments * args,
    IOExternalMethodDispatch * dispatch, OSObject * target, void * reference)
{
	union {
		struct msm_param param;
		struct msm_gem_new gemNew;
		struct msm_gem_info gemInfo;
		struct msm_gem_cpu_prep cpuPrep;
		struct msm_gem_submit submit;
		struct msm_wait_fence waitFence;
		struct msm_gem_madvise madvise;
		struct msm_submitqueue queue;
		struct msm_submitqueue_query query;
		struct drm_gem_close close;
		struct hakios_surface surface;
		struct hakios_host host;
		struct hakios_user_memory user;
		struct hakios_show show;
		struct hakios_worked worked;
	} r;
	size_t size = args->structureInputSize;
	struct gpu_buffer * b;
	IOReturn ret = kIOReturnSuccess;
	uint64_t zero = 0, patience, waitBegan;

	if (args->structureInput == NULL || size > sizeof(r) || fBuffers == NULL) {
		return kIOReturnBadArgument;
	}
	if (!hakios_gpu_ready() && selector != kHakiosShow) {
		return kIOReturnNotReady;
	}
	bzero(&r, sizeof(r));
	memcpy(&r, args->structureInput, size);

	switch (selector) {
	case kMsmGetParam:
		ret = hakios_gpu_parameter(r.param.param, &r.param.value) ? kIOReturnSuccess : kIOReturnBadArgument;
		break;
	case kMsmSetParam:
	case kMsmGemCpuFini:
	case kMsmSubmitQueueClose:
		break;
	case kMsmGemNew:
		ret = gemNew(&r.gemNew);
		break;
	case kMsmGemInfo:
		ret = gemInfo(&r.gemInfo);
		break;
	case kMsmGemCpuPrep:

		waitBegan = mach_absolute_time();
		IOLockLock(gGPULock);
		patience = (r.cpuPrep.op & MSM_PREP_NOSYNC) ? 0 : millisecondsUntil(&r.cpuPrep.timeout);
		{
			struct gpu_buffer * b = buffer(r.cpuPrep.handle);
			uint32_t fence = b != NULL ? b->fence : hakios_gpu_last();
			bool done;

			if (b != NULL && b->surface != NULL && (int32_t)(b->surface->drawn - fence) > 0) {
				fence = b->surface->drawn;
			}
			done = gpuWait(fence, patience);
			if (!done) {
				ret = kIOReturnBusy;
				if (patience == 0 && !(r.cpuPrep.op & MSM_PREP_NOSYNC)) {
					waitOver(&r.cpuPrep.timeout, fence);
				}
			}
		}
		IOLockUnlock(gGPULock);
		slowWait("cpu-prep", waitBegan);
		break;
	case kMsmGemSubmit:
		ret = submit(&r.submit);
		break;
	case kMsmWaitFence:
		waitBegan = mach_absolute_time();
		IOLockLock(gGPULock);

		if ((int32_t)(r.waitFence.fence - hakios_gpu_last()) > 0) {
			IOLockUnlock(gGPULock);
			ret = kIOReturnBadArgument;
			break;
		}
		patience = millisecondsUntil(&r.waitFence.timeout);
		if (!gpuWait(r.waitFence.fence, patience)) {
			ret = kIOReturnTimeout;
			if (patience == 0) {
				waitOver(&r.waitFence.timeout, r.waitFence.fence);
			}
		}
		IOLockUnlock(gGPULock);
		slowWait("fence", waitBegan);
		break;
	case kMsmGemMadvise:
		r.madvise.retained = 1;
		break;
	case kMsmSubmitQueueNew:
		r.queue.id = ++fNextQueue;
		break;
	case kMsmSubmitQueueQuery:
		if (r.query.data != 0 && r.query.len >= sizeof(zero)) {
			copyout(&zero, (user_addr_t) r.query.data, sizeof(zero));
		}
		break;
	case kDrmGemClose:
		IOLockLock(gGPULock);
		b = buffer(r.close.handle);
		if (b == NULL) {
			ret = kIOReturnBadArgument;
		} else {
			freeBuffer(b);
			reap();
		}
		IOLockUnlock(gGPULock);
		break;
	case kHakiosGPUWorked:

		IOLockLock(gGPULock);
		hakios_gpu_worked(&r.worked.microseconds, &r.worked.submissions, r.worked.by);
		IOLockUnlock(gGPULock);
		break;
	case kHakiosSurface: {
		static uint32_t said;
		uint32_t asked = r.surface.handle;

		ret = surfaceBuffer(&r.surface);

		if (said < 40 && (ret != kIOReturnSuccess || said < 12)) {
			said++;
			IOLog("HakiosGPU: surface %u%s for pid %d: %#x (%ux%u '%c%c%c%c', %u a row, offset %u, %llu bytes)\n",
			    r.surface.surface, asked == kHakiosDescribe ? " described" : "", proc_selfpid(), ret, r.surface.width,
			    r.surface.height, (char) (r.surface.pixelFormat >> 24), (char) (r.surface.pixelFormat >> 16),
			    (char) (r.surface.pixelFormat >> 8), (char) r.surface.pixelFormat, r.surface.rowBytes,
			    r.surface.offset, r.surface.size);
		}
		break;
	}
	case kHakiosShow:
		ret = show(&r.show);
		break;
	case kHakiosHost:
		ret = hostBuffer(&r.host);
		break;
	case kHakiosUserMemory:
		ret = userBuffer(&r.user);
		break;
	default:
		IOLog("HakiosGPU: request %#x (%zu bytes) is not known here\n", selector, size);
		ret = kIOReturnUnsupported;
		break;
	}
	if (ret == kIOReturnSuccess && args->structureOutput != NULL) {
		if (args->structureOutputSize > size) {
			args->structureOutputSize = (uint32_t) size;
		}
		memcpy(args->structureOutput, &r, args->structureOutputSize);
	}
	return ret;
}
