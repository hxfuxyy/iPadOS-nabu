#!/usr/bin/env python3
"""Host-test BoardGPU's actual presenter with fake memory, fences and clock.

No kernel assembly, hardware access or device transport. The source slice keeps
this harness testing the production lifetime/timeout code, not a second model.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
STUBS = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
#include <functional>
#include <cstdio>
#define __unused
#define TUNABLE(type, name, arg, initial) type name = initial
using IOByteCount = uint64_t;
using addr64_t = uint64_t;
using vm_offset_t = uintptr_t;
using thread_call_param_t = void *;
constexpr uint64_t NSEC_PER_MSEC = 1000000, NSEC_PER_SEC = 1000000000;
constexpr uint64_t NSEC_PER_USEC = 1000;
constexpr unsigned kMillisecondScale = 1000000, PAGE_SIZE = 4096;
constexpr int kIOMemoryMapperNone = 0, kIODirectionInOut = 0, kernel_task = 0;
constexpr unsigned GPU_ASK_AGAIN_US = 200;
using SInt32 = int32_t;
static int lockDepth;
static int gpuLock;
static int *gGPULock = &gpuLock;
static bool gGPUReported;
static uint64_t now, sourceCleaned, commandCleaned;
static uint32_t lastFence, doneFence;
static unsigned stops, submissions;
static bool refuseSubmit;
static std::function<void()> onDelay;
static void IOLockLock(int *) { assert(lockDepth++ == 0); }
static void IOLockUnlock(int *) { assert(--lockDepth == 0); }
static void OSIncrementAtomic(volatile SInt32 *p) { ++*p; }
static void OSDecrementAtomic(volatile SInt32 *p) { --*p; }
static uint64_t mach_absolute_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t a, uint64_t *b) { *b = a; }
static void clock_interval_to_deadline(unsigned n, unsigned scale, uint64_t *d) { *d = now + n * scale; }
static void delay_for_interval(unsigned n, unsigned scale) {
    assert(!lockDepth); now += uint64_t(n) * scale; if (onDelay) onDelay();
}
struct Call { void (*fn)(void *, void *); bool scheduled = false; };
using thread_call_t = Call *;
static thread_call_t thread_call_allocate(void (*fn)(void *, void *), void *) { return new Call{fn}; }
static void thread_call_enter(thread_call_t c) { c->scheduled = true; }
static void thread_call_enter_delayed(thread_call_t c, uint64_t) { c->scheduled = true; }
static bool hakios_gpu_ready() { return true; }
static bool hakios_gpu_parameter(unsigned, uint64_t *v) { *v = 0x06040001; return true; }
static uint64_t hakios_gpu_address(uint64_t n) { static uint64_t a = 0x100000; a += n; return a; }
static void hakios_gpu_address_free(uint64_t, uint64_t) {}
static bool hakios_gpu_map(uint64_t, uint64_t, bool) { return true; }
static void hakios_gpu_unmap(uint64_t, uint64_t) {}
static void hakios_gpu_mapped() {}
static void hakios_gpu_report(const char *) {}
static void hakios_gpu_stop() { assert(lockDepth); stops++; }
static bool hakios_gpu_done(uint32_t f) { assert(lockDepth); return int32_t(doneFence - f) >= 0; }
static void hakios_tl(const char *, ...) {}
[[maybe_unused]] static void IOLog(const char *, ...) {}
static uint64_t ml_vtophys(vm_offset_t) { return 0x9c000000; }
static uint64_t round_page_64(uint64_t n) { return (n + 4095) & ~4095ull; }
static void hakios_gpu_to_memory(void *, uint64_t n) {
    if (n == 6400ull * 2560) sourceCleaned += n; else commandCleaned += n;
}
static uint32_t hakios_gpu_submit(const uint64_t *, const uint32_t *, uint32_t) {
    assert(lockDepth); submissions++; return refuseSubmit ? 0 : ++lastFence;
}
struct IOMemoryDescriptor {
    int refs = 1;
    void retain() { refs++; }
    void release() { assert(refs > 0); refs--; }
    addr64_t getPhysicalSegment(uint64_t off, IOByteCount *n, int) { *n = 4096; return 0x10000000 + off; }
};
struct IOBufferMemoryDescriptor : IOMemoryDescriptor {
    uint8_t data[4096];
    static IOBufferMemoryDescriptor *inTaskWithOptions(int, int, unsigned, unsigned) { return new IOBufferMemoryDescriptor; }
    void *getBytesNoCopy() { return data; }
};
struct MiniIOSurface {
    IOMemoryDescriptor *memory = new IOMemoryDescriptor, *client = nullptr;
    struct { uint64_t width = 1600, height = 2560, bytesPerRow = 6400, pixelFormat = 0x42475241,
        planeCount = 0, offset = 0, allocSize = 6400ull * 2560; } info;
    struct Shared { uint32_t seed = 3; } sh;
    uint32_t drawn = 10, drawnSeed = 3;
    volatile uint32_t shownReading = 0;
    int refs = 1;
    void retain() { refs++; }
    void release() { assert(refs > 0); refs--; }
    Shared *shared() { return &sh; }
    void *pixels() { return this; }
};
'''
TESTS = r'''
int main() {
    MiniIOSurface a, b;
    const uint8_t *panel = reinterpret_cast<const uint8_t *>(1);
    gGPUPresent = 1;
    gPresentStats = 1;
    lastFence = doneFence = 10;
    assert(HakiosGPUPresent(&a, panel));
    assert(a.refs == 2 && a.shownReading == 1 && gPresentSurface == &a);
    assert(submissions == 1 && sourceCleaned == 0 && commandCleaned == 4096);
    assert(now == 0 && !lockDepth); // returned with blit still pending
    auto *cmd = static_cast<IOBufferMemoryDescriptor *>(gPresentCommands.memory);
    uint8_t saved[4096]; memcpy(saved, cmd->data, 4096);
    unsigned polls = 0;
    onDelay = [&] {
        assert(a.refs == 2 && a.shownReading == 1);
        assert(memcmp(saved, cmd->data, 4096) == 0);
        if (++polls == 3) doneFence = lastFence;
    };
    assert(HakiosGPUPresent(&b, panel));
    assert(polls == 3 && a.refs == 1 && !a.shownReading);
    assert(b.refs == 2 && b.shownReading == 1 && submissions == 2);
    onDelay = {};
    doneFence = lastFence;
    presentCompleted(nullptr, nullptr);
    presentCompleted(nullptr, nullptr); // no double release
    assert(b.refs == 1 && !b.shownReading && !gPresentSurface);
    b.sh.seed++; // CPU writes after the last GPU submission
    assert(HakiosGPUPresent(&b, panel));
    assert(sourceCleaned == 6400ull * 2560);
    polls = 0;
    onDelay = [&] {
        assert(b.refs == 2 && b.shownReading == 1);
        if (++polls == 2) doneFence = lastFence;
    };
    HakiosGPUPresentDrain(); // CPU fallback transition waits for ownership
    assert(polls == 2);
    onDelay = {};
    assert(b.refs == 1 && !b.shownReading && !gPresentSurface);
    a.drawn = 0; // never written by GPU
    assert(HakiosGPUPresent(&a, panel));
    assert(sourceCleaned == 2 * 6400ull * 2560);
    presentCompleted(nullptr, nullptr); // last frame, no following swap
    assert(a.refs == 2 && !stops && gPresentCall->scheduled);
    now += 2000ull * NSEC_PER_MSEC;
    presentCompleted(nullptr, nullptr);
    assert(stops == 1 && gGPUReported && a.refs == 1 && !a.shownReading);
    assert(!HakiosGPUPresent(&a, panel));
    gGPUReported = false; refuseSubmit = true;
    assert(!HakiosGPUPresent(&a, panel));
    assert(stops == 2 && a.refs == 1 && !a.shownReading && !gPresentSurface);
    gGPUReported = false; refuseSubmit = false;
    a.info.width = 800;
    unsigned before = submissions;
    assert(!HakiosGPUPresent(&a, panel) && submissions == before);
    assert(!lockDepth);
    puts("async presenter: retention, reuse, CPU clean, idle timeout, ring failure, fallback PASS");
}
'''


class PresenterTest(unittest.TestCase):
    def test_actual_presenter(self):
        board = (ROOT / 'drivers/iokit/BoardGPU.cpp').read_text()
        start = board.index('/* gpu_present=1:')
        end = board.index('/*\n * With two rings:', start)
        code = board[start:end].replace('#include <machine/machine_routines.h>', '')
        with tempfile.TemporaryDirectory() as tmp:
            src, binary = Path(tmp) / 'present.cpp', Path(tmp) / 'present-test'
            src.write_text(STUBS + code + TESTS)
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-parameter', '-I', str(ROOT / 'drivers/iokit'),
                            str(src), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


class FramebufferTest(unittest.TestCase):
    def test_alpha_rows(self):
        fb = (ROOT / 'drivers/iokit/MiniIOMobileFramebuffer.cpp').read_text()
        math = fb[fb.index('static inline uint32_t\nblend('):fb.index('/*\n * The rows of one layer')]
        rows = fb[fb.index('struct RowJob {'):fb.index('/*\n * Share `share`')]
        declaration, method = rows.split('void\nIOMobileFramebuffer::drawRows', 1)
        stub = r"""
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
struct IOMobileFramebuffer {
    struct { unsigned numerator = 0, y = 0, bottom = 1; } fFit;
    uint8_t *fBase = nullptr, *fBackBuffer = nullptr;
    unsigned fPanelHeight = 1, fRowBytes = 16, fScanLate = 0;
    bool fDiff = false;
    uint64_t fDiffPixels = 0;
    unsigned fDiffLeft = 0, fDiffRight = 0, fDiffTop = 0, fDiffBottom = 0;
    uint32_t columns[4] = {0, 1, 2, 3}, *fColumn = columns;
    uint16_t weights[4] = {}, *fColumnWeight = weights;
    bool scanWaitRows(int, int, uint64_t) { return true; }
    bool scanInTime(int, uint64_t) { return true; }
    void drawRows(const RowJob *, int32_t, int32_t, uint32_t *);
};
"""
        tests = r"""
int main() {
    // Compare all alpha/channel pairs with scalar source-over /255, including
    // opaque destination alpha (which must remain 255 after blending).
    for (unsigned a = 0; a < 256; a++) {
        for (unsigned d = 0; d < 256; d++) {
            unsigned c = a / 2;
            uint32_t src = a << 24 | c << 16 | c << 8 | c;
            uint32_t dst = 0xff000000 | d << 16 | d << 8 | d;
            unsigned expected = c + (d * (255 - a) + 127) / 255;
            assert(over(src, dst) == (0xff000000 | expected << 16 | expected << 8 | expected));
        }
    }
    IOMobileFramebuffer fb;
    uint32_t panel[6] = {0x12345678, 0, 0, 0, 0, 0x87654321};
    uint32_t wallpaper[4] = {0xff204060, 0xff204060, 0xff204060, 0xff204060};
    uint32_t ui[4] = {0, 0x80402010, 0xff887766, 0};
    uint32_t scratch[4] = {};
    fb.fBase = reinterpret_cast<uint8_t *>(panel + 1);
    RowJob job = {};
    job.stride = 16; job.sw = 4; job.sh = 1;
    job.px1 = job.cx1 = 4; job.py1 = 1;
    for (unsigned path = 0; path < 3; path++) {
        // Actual unscaled, nearest and filtered row writers, through two frames:
        // translucent UI over wallpaper, then UI removed (no ghosting).
        job.unscaled = path == 0;
        job.filter = path == 2;
        job.pixels = reinterpret_cast<uint8_t *>(wallpaper); job.over = false;
        fb.drawRows(&job, 0, 1, scratch);
        job.pixels = reinterpret_cast<uint8_t *>(ui); job.over = true;
        fb.drawRows(&job, 0, 1, scratch);
        assert(panel[1] == 0xff204060); // transparent UI shows wallpaper
        assert(panel[2] == 0xff504040); // premultiplied half-alpha UI
        assert(panel[3] == 0xff887766); // opaque UI replaces wallpaper
        assert(panel[4] == 0xff204060);
        job.pixels = reinterpret_cast<uint8_t *>(wallpaper); job.over = false;
        fb.drawRows(&job, 0, 1, scratch);
        assert(memcmp(panel + 1, wallpaper, sizeof(wallpaper)) == 0);
        assert(panel[0] == 0x12345678 && panel[5] == 0x87654321);
    }
    // A scaled overlay also interpolates alpha: the middle sample is halfway
    // between transparent and half-alpha, then blended over the wallpaper.
    uint32_t scaled[4] = {0, 0, 0x80402010, 0x80402010};
    memcpy(panel + 1, wallpaper, sizeof(wallpaper));
    job.pixels = reinterpret_cast<uint8_t *>(scaled);
    job.stride = 8; job.sw = 2; job.sh = 2;
    job.py0 = -1; job.py1 = 2; job.over = true;
    job.unscaled = false; job.filter = true;
    fb.columns[0] = fb.columns[1] = 0;
    fb.columns[2] = fb.columns[3] = 1;
    fb.drawRows(&job, 0, 1, scratch);
    for (unsigned x = 1; x <= 4; x++) assert(panel[x] == 0xff384050);
    puts("framebuffer: wallpaper/UI alpha, opaque/transparent, repaint, row paths PASS");
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src, binary = Path(tmp) / 'rows.cpp', Path(tmp) / 'rows-test'
            src.write_text('#include <cstdint>\n' + math + declaration + stub +
                           'void\nIOMobileFramebuffer::drawRows' + method + tests)
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            str(src), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_display_contract(self):
        fb = (ROOT / 'drivers/iokit/MiniIOMobileFramebuffer.cpp').read_text()
        # Guard the CA-facing ABI, distinct from the four-slot swap wire ABI.
        self.assertIn('setNumber(planes, "MaxNumLayers", 1)', fb)
        self.assertIn('setNumber(planes, "FullFrameRequired", 1)', fb)
        self.assertIn('setProperty("IOMFBNumLayers", planes)', fb)
        self.assertIn('setProperty("IOMFBRGBMultiPlaneSupportKey", kOSBooleanFalse)', fb)
        self.assertIn('gSingleLayer, "fb_single", 1', fb)
        self.assertIn('#define SWAP_LAYERS             4', fb)
        self.assertIn("job.over = fOver && s->info.pixelFormat == FOURCC('B', 'G', 'R', 'A')", fb)
        self.assertIn('if (!gpuFrame) drawLayer(s, src, dst);\n\t\t\t/* Every subsequent', fb)
        self.assertIn('including without video. */\n\t\t\tfOver = true;', fb)


if __name__ == '__main__':
    unittest.main()
