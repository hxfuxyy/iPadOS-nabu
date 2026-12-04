/* BoardGPU.cpp only. gGPULock protects scanout ownership against submit().
 * The framebuffer serializes these operations; no completion worker can
 * release the front on idle: it remains fetched until a replacement retires. */
extern "C" bool hakios_display_flip_prepare(void);
extern "C" bool hakios_display_flip_queue(uint64_t);
extern "C" bool hakios_display_flip_done(void);
extern "C" bool hakios_display_flip_latched(uint32_t frames[2]);
extern "C" bool hakios_display_flip_retired(const uint32_t frames[2]);
static MiniIOSurface *gFlipFront, *gFlipPending, *gFlipPrevious;
static uint32_t gFlipLatchFrames[2];
static thread_call_t gFlipCall;
static uint64_t gFlipDeadline, gFlipLatched;
static bool gFlipFailed;
static bool gFlipRestoring;
static unsigned gFlipDecisions;
enum { kFlipCostLatch, kFlipCostProducer, kFlipCostClean, kFlipCostProgram, kFlipCostRestore, kFlipCostCount };
static uint64_t gFlipCost[kFlipCostCount];
static uint32_t gFlipCleans, gFlipRestores;

static void flipSay(unsigned bit, const char *why)
{
    if (!(gFlipDecisions & (1u << bit))) {
        gFlipDecisions |= 1u << bit;
        hakios_tl("fb_flip: %s\n", why);
    }
}

static void flipHold(MiniIOSurface *s)
{
    s->retain();
    OSIncrementAtomic((volatile SInt32 *)&s->scanoutReading);
}
static void flipDrop(MiniIOSurface *&s)
{
    if (!s) return;
    OSDecrementAtomic((volatile SInt32 *)&s->scanoutReading);
    s->release(); s = NULL;
}

/* At 120 Hz, accept the next address after the CTL consumes the flush.
 * Keep the previous front pinned until both links have advanced separately. */
static void flipAdvance(void)
{
    if (!gFlipCall || gFlipRestoring) return;
    if (gFlipPrevious && hakios_display_flip_retired(gFlipLatchFrames)) flipDrop(gFlipPrevious);
    uint32_t frames[2];
    if (gFlipPending && hakios_display_flip_latched(frames) && !gFlipPrevious) {
        gFlipLatchFrames[0] = frames[0];
        gFlipLatchFrames[1] = frames[1];
        gFlipPrevious = gFlipFront;
        gFlipFront = gFlipPending;
        gFlipPending = NULL;
        gFlipLatched++;
        if (gFlipPrevious && hakios_display_flip_retired(gFlipLatchFrames)) flipDrop(gFlipPrevious);
    }
}

static void flipPoll(thread_call_param_t, thread_call_param_t)
{
    IOLockLock(gGPULock);
    flipAdvance();
    if (!gFlipRestoring && (gFlipPending || gFlipPrevious) && mach_absolute_time() < gFlipDeadline) {
        uint64_t next;
        clock_interval_to_deadline(500, NSEC_PER_USEC, &next);
        thread_call_enter_delayed_with_leeway(gFlipCall, NULL, next, 0,
            THREAD_CALL_DELAY_SYS_CRITICAL | THREAD_CALL_DELAY_LEEWAY);
    }
    IOLockUnlock(gGPULock);
}

extern "C" uint64_t HakiosFBFlipLatchCount(void)
{
    if (gFBFlip != 1 || !gGPULock) return 0;
    IOLockLock(gGPULock);
    uint64_t count = gFlipLatched;
    IOLockUnlock(gGPULock);
    return count;
}
/* Lock dropped during polling so the GPU and its waiters can make progress.
 * No address/surface may change while a latch is uncertain. */
static bool flipWait(void)
{
    uint64_t began = mach_absolute_time(), ns;
    do {
        if (hakios_display_flip_done()) return true;
        IOLockUnlock(gGPULock);
        delay_for_interval(200, NSEC_PER_USEC);
        IOLockLock(gGPULock);
        absolutetime_to_nanoseconds(mach_absolute_time()-began, &ns);
    } while (ns < 100ull * NSEC_PER_MSEC);
    return false;
}

static bool flipWaitForLatch(void)
{
    uint64_t deadline;
    clock_interval_to_deadline(100, NSEC_PER_MSEC, &deadline);
    do {
        flipAdvance();
        if (!gFlipPending) return true;
        IOLockUnlock(gGPULock);
        delay_for_interval(100, NSEC_PER_USEC);
        IOLockLock(gGPULock);
    } while (mach_absolute_time() < deadline);
    return false;
}
/* With the GPU lock. Never fall through to a copy after an uncertain latch.
 * Keep all possible scanout readers held until boot scanout is proven. */
static bool flipRestore(void)
{
    if (!gFlipFront && !gFlipPending && !gFlipPrevious) return true;
    if (!gFlipRestoring) {
        /* Finish any pending transaction before submitting the restore. */
        if (gFlipPending && !flipWait()) return false;
        if (!hakios_display_flip_queue(0x9c000000)) return false;
        gFlipRestoring = true;
    }
    if (!flipWait()) {
        gFlipFailed = true;
        flipSay(7, "restore not retired; surfaces pinned, frame dropped, no copy");
        return false;
    }
    flipDrop(gFlipPending); flipDrop(gFlipFront); flipDrop(gFlipPrevious);
    gFlipRestoring = false;
    flipSay(6, "UEFI scanout restored and retired; copy fallback safe");
    return true;
}
extern "C" void HakiosFBFlipCosts(uint64_t cost[5], uint32_t counts[2])
{
    if (!gGPULock) { bzero(cost, 5 * sizeof(uint64_t)); counts[0] = counts[1] = 0; return; }
    IOLockLock(gGPULock);
    memcpy(cost, gFlipCost, sizeof(gFlipCost));
    counts[0] = gFlipCleans; counts[1] = gFlipRestores;
    bzero(gFlipCost, sizeof(gFlipCost));
    gFlipCleans = gFlipRestores = 0;
    IOLockUnlock(gGPULock);
}

static bool flipRestoreTimed(void)
{
    if (!gFlipFront && !gFlipPending && !gFlipPrevious) return true;
    uint64_t began = mach_absolute_time();
    bool ok = flipRestore();
    gFlipCost[kFlipCostRestore] += mach_absolute_time() - began;
    gFlipRestores++;
    return ok;
}

extern "C" bool HakiosFBFlipDrain(void)
{
    if (!gGPULock) return true;
    IOLockLock(gGPULock);
    bool ok = flipRestoreTimed();
    IOLockUnlock(gGPULock);
    return ok;
}

/* True means the frame was handled (or deliberately dropped on a fault).
 * False permits the existing copy path, after restoring the UEFI address. */
extern "C" bool HakiosFBFlipPresent(MiniIOSurface *s, const uint8_t *panel, bool pipeline)
{
    if (gFBFlip != 1) { flipSay(0, "disabled (fb_flip=0); copy path"); return false; }
    if (!gGPULock) { flipSay(1, "no GPU synchronization; copy fallback"); return false; }
    if (!s->flipPoolBacked) return !HakiosFBFlipDrain();
    bool eligible = !s->client && s->info.width == 1600 && s->info.height == 2560 &&
        s->info.bytesPerRow == 6400 && s->info.pixelFormat == 0x42475241 && s->info.planeCount <= 1 &&
        s->info.offset <= s->info.allocSize && 6400ull*2560 <= s->info.allocSize-s->info.offset &&
        ml_vtophys((vm_offset_t)panel) == 0x9c000000;
    IOByteCount length = 0;
    uint64_t pa = eligible ? s->memory->getPhysicalSegment(PAGE_SIZE+s->info.offset,&length,kIOMemoryMapperNone) : 0;
    eligible = eligible && pa && !(pa & 63) && length >= 6400ull*2560 && pa <= 0xffffffffull-(6400ull*2560-1);
    /* MiniIOSurfaceDrawn's legacy !ready success is insufficient for scanout;
     * under the lock below require a live GPU and recheck the latest fence. */
    bool drawn = eligible && MiniIOSurfaceDrawn(s, 500);
    IOLockLock(gGPULock);
    bool handled = false, queued = false;
    uint64_t step = 0;
    if (gFlipFailed || !eligible || !drawn || !hakios_gpu_ready() || gGPUReported) {
        flipSay(2, "ineligible memory/producer or failed flip; copy fallback after restore");
        handled = !flipRestoreTimed();
        goto out;
    }
    if (!hakios_display_flip_prepare()) {
        flipSay(3, "firmware route or display SMMU not supported; copy fallback");
        handled = !flipRestoreTimed(); goto out;
    }
    presentDrain(); /* complete any older GPU copy before first direct scanout */
    if (pipeline && !gFlipCall) gFlipCall = thread_call_allocate(flipPoll, NULL);
    step = mach_absolute_time();
    if (gFlipPending) {
        if (!(gFlipCall ? flipWaitForLatch() : flipWait())) {
            gFlipFailed = true;
            flipSay(8, "latch timeout; retaining scanout buffers until restore retires");
            (void)flipRestoreTimed();
            handled = true; goto out;
        }
        if (!gFlipCall) {
            flipDrop(gFlipFront);
            gFlipFront = gFlipPending; gFlipPending = NULL;
            gFlipLatched++;
        }
    }
    gFlipCost[kFlipCostLatch] += mach_absolute_time() - step;
    if (s == gFlipFront) { handled = true; goto out; }
    /* Acquire writer exclusion BEFORE waiting. gpuWait drops the lock, but
     * submit() must now refuse writes to this surface, including on timeout. */
    flipHold(s);
    step = mach_absolute_time();
    if ((s->drawn && !gpuWait(s->drawn,500)) || !hakios_gpu_ready() || gGPUReported) {
        flipDrop(s);
        flipSay(4, "producer fence did not retire; no address written");
        handled = !flipRestoreTimed(); goto out;
    }
    gFlipCost[kFlipCostProducer] += mach_absolute_time() - step;
    step = mach_absolute_time();
    if (!s->drawn || s->drawnSeed != s->shared()->seed) {
        hakios_gpu_to_memory(s->pixels(),6400ull*2560);
        gFlipCleans++;
        gFlipCost[kFlipCostClean] += mach_absolute_time() - step;
        step = mach_absolute_time();
    }
    queued = hakios_display_flip_queue(pa);
    gFlipCost[kFlipCostProgram] += mach_absolute_time() - step;
    if (!queued) {
        flipDrop(s);
        flipSay(5, "address/flush preflight refused; no address written");
        handled = !flipRestoreTimed(); goto out;
    }
    gFlipPending = s;
    if (gFlipCall) {
        clock_interval_to_deadline(100, NSEC_PER_MSEC, &gFlipDeadline);
        thread_call_enter(gFlipCall);
    }
    flipSay(9, gFlipCall ? "direct scanout active; polling latch and reader retirement separately" :
        "direct scanout active; waiting for retirement at the next swap");
    handled = true;
out:
    IOLockUnlock(gGPULock);
    return handled;
}
