#!/usr/bin/env python3
"""Host-test BoardGPU's made-ahead worker, kept-buffer trim and memory line.

The production functions are sliced out of drivers/iokit/BoardGPU.cpp and run
against a fake client, lock and memory. The fake lock asserts the rules the
device hang of 2026-12-04 was about: gGPULock is never taken twice, memory is
never made, prepared or released with it held, and a client that is gone
(unlisted) is never touched.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
STUBS = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstddef>
using thread_call_param_t = void *;
using IOLock = int;
using boolean_t = int;
constexpr uint64_t NSEC_PER_SEC = 1000000000;
constexpr uint64_t PAGE_SIZE = 16384;
static int lockDepth, tryRefused;
static IOLock lockWord;
static IOLock *gGPULock = &lockWord;
static void IOLockLock(IOLock *) { assert(lockDepth++ == 0); }
static void IOLockUnlock(IOLock *) { assert(--lockDepth == 0); }
static bool IOLockTryLock(IOLock *) { if (tryRefused) return false; IOLockLock(gGPULock); return true; }
static uint64_t now = 1000ull * NSEC_PER_SEC;
static uint64_t mach_absolute_time() { return now; }
static void nanoseconds_to_absolutetime(uint64_t n, uint64_t *a) { *a = n; }
static bool ready = true, gGPUReported, tight;
static bool hakios_gpu_ready() { assert(lockDepth); return ready; }
static bool hakios_memory_tight() { return tight; }
static unsigned int availPages = (2200ull << 20) / PAGE_SIZE;
static uint32_t idleThresh = (453ull << 20) / PAGE_SIZE;
static uint32_t critThresh = (201ull << 20) / PAGE_SIZE;
static uint32_t reaperThresh = (1006ull << 20) / PAGE_SIZE;
static boolean_t memstat_reaper_enabled = 1;
extern "C" unsigned int memorystatus_available_pages;
unsigned int memorystatus_available_pages;
extern "C" uint32_t memorystatus_get_idle_exit_page_shortage_threshold(void) { return idleThresh; }
extern "C" uint32_t memorystatus_get_critical_page_shortage_threshold(void) { return critThresh; }
extern "C" uint32_t memorystatus_get_reaper_page_shortage_threshold(void) { return reaperThresh; }
static unsigned made, released, liveMemory;
struct IOMemoryDescriptor {
    virtual ~IOMemoryDescriptor() {}
    void release() { assert(!lockDepth); released++; liveMemory--; delete this; }
};
struct IOBufferMemoryDescriptor : IOMemoryDescriptor {};
static IOBufferMemoryDescriptor *gpuMemory(uint64_t) {
    assert(!lockDepth); made++; liveMemory++; return new IOBufferMemoryDescriptor;
}
#define GPU_CLIENTS 96
#define GPU_TRIM_BATCH 32
#define GPU_KEPT_SECONDS 30
#define GPU_KEPT_SOFT_SECONDS 10
#define GPU_KEPT_BYTES (160ull << 20)
#define GPU_KEPT_SOFT_BYTES (64ull << 20)
#define GPU_KEPT_FLOOR_BYTES (32ull << 20)
#define GPU_KEPT_SOFT_FLOOR (16ull << 20)
#define GPU_KEPT_BG_BYTES (16ull << 20)
#define GPU_PRESSURE_SOFT_MB 512ull
#define GPU_PRESSURE_IDLE_MB 384ull
#define GPU_PRESSURE_CRIT_MB 128ull
#define GPU_STOCK_SLOTS 4
#define GPU_TAGS 32
static struct { int pid; uint32_t users; bool ui; char name[20]; } gGPUTag[GPU_TAGS];
struct Kept { IOMemoryDescriptor *memory; uint64_t since; uint64_t size; };
class HakiosGPUUserClient {
public:
    uint32_t fSerial = 0, fTag = 1, wanted = 0;
    bool fYields = false;
    uint64_t fBufferBytes = 0, fKeptBytes = 0;
    Kept kept[100] = {};
    bool wantsStock(uint64_t, uint32_t) { assert(lockDepth); return wanted != 0; }
    bool stockKeep(IOMemoryDescriptor *m, uint64_t size, uint32_t) {
        assert(lockDepth);
        if (!wanted) return false;
        for (auto &k : kept) if (!k.memory) { k.memory = m; k.since = now; k.size = size; fKeptBytes += size; wanted--; return true; }
        return false;
    }
    uint64_t keptCap(uint32_t pressure) const {
        if (pressure >= 2) return 0;
        if (fYields) return pressure != 0 ? 0 : GPU_KEPT_BG_BYTES;
        return pressure != 0 ? GPU_KEPT_SOFT_BYTES : GPU_KEPT_BYTES;
    }
    uint64_t keptFloor(uint32_t pressure) const {
        if (fYields || pressure >= 2) return 0;
        return pressure != 0 ? GPU_KEPT_SOFT_FLOOR : GPU_KEPT_FLOOR_BYTES;
    }
    uint32_t trimKept(bool all, uint64_t at, uint64_t old, uint32_t pressure, IOMemoryDescriptor **out, uint32_t room) {
        assert(lockDepth);
        uint32_t n = 0;
        if (all || pressure >= 2) {
            for (auto &k : kept)
                if (k.memory && n < room) { out[n++] = k.memory; k.memory = nullptr; fKeptBytes -= k.size; }
            return n;
        }
        const uint64_t cap = keptCap(pressure);
        const uint64_t floor = keptFloor(pressure);
        for (auto &k : kept)
            if (k.memory && fKeptBytes > floor && n < room && at - k.since > old) { out[n++] = k.memory; k.memory = nullptr; fKeptBytes -= k.size; }
        while (fKeptBytes > cap && n < room) {
            Kept *oldest = nullptr;
            for (auto &k : kept)
                if (k.memory && (!oldest || k.since < oldest->since)) oldest = &k;
            if (!oldest) break;
            out[n++] = oldest->memory; oldest->memory = nullptr; fKeptBytes -= oldest->size;
        }
        return n;
    }
    uint64_t keptBytes() const { assert(lockDepth); return fKeptBytes; }
    uint64_t bufferBytes() const { assert(lockDepth); return fBufferBytes; }
    uint32_t tag() const { return fTag; }
    uint32_t serial() const { return fSerial; }
};
static HakiosGPUUserClient *gGPUClients[GPU_CLIENTS];
static struct {
    struct { uint32_t serial, flags; uint64_t size; } slots[GPU_STOCK_SLOTS];
    uint32_t count;
    bool queued;
} gGPUStock;
'''
TESTS = r'''
static IOMemoryDescriptor *fresh() { made++; liveMemory++; return new IOBufferMemoryDescriptor; }
static void pushStock(uint32_t serial, uint32_t flags, uint64_t size) {
    gGPUStock.slots[0] = {serial, flags, size};
    gGPUStock.count = 1;
    gGPUStock.queued = true;
}
int main() {
    memorystatus_available_pages = availPages;
    HakiosGPUUserClient a, b;
    a.fSerial = 7; b.fSerial = 8; b.fTag = 2; b.fYields = true;
    strcpy(gGPUTag[1].name, "backboardd"); strcpy(gGPUTag[2].name, "Preferences");
    gGPUClients[3] = &a; gGPUClients[10] = &b;

    pushStock(7, 0, 1 << 20); a.wanted = 1;
    gpuStock(nullptr, nullptr);
    assert(!gGPUStock.queued && made == 1 && a.kept[0].memory && !lockDepth);

    pushStock(7, 0, 1 << 20); a.wanted = 0;
    gpuStock(nullptr, nullptr);
    assert(made == 1 && !lockDepth);

    pushStock(99, 0, 1 << 20);
    gpuStock(nullptr, nullptr);
    assert(made == 1 && !gGPUStock.queued);

    pushStock(7, 0, 1 << 20); a.wanted = 1; tight = true;
    gpuStock(nullptr, nullptr);
    assert(made == 1); tight = false;

    pushStock(7, 0, 1 << 20); a.wanted = 1; memorystatus_available_pages = (1300ull << 20) / PAGE_SIZE;
    gpuStock(nullptr, nullptr);
    assert(made == 1); memorystatus_available_pages = availPages;

    pushStock(7, 0, 1 << 20); a.wanted = 1; ready = false;
    gpuStock(nullptr, nullptr);
    assert(made == 1); ready = true;

    for (int i = 1; i < 70; i++) { a.kept[i] = {fresh(), now - uint64_t(70 - i) * NSEC_PER_SEC / 10, 2ull << 20}; a.fKeptBytes += 2ull << 20; }
    for (int i = 0; i < 5; i++) { b.kept[i] = {fresh(), now - 40 * NSEC_PER_SEC, 2ull << 20}; b.fKeptBytes += 2ull << 20; }
    unsigned before = released;
    hakios_gpu_trim_kept(false);
    assert(released == before + 5 && !lockDepth);
    for (auto &k : b.kept) assert(!k.memory);
    assert(a.kept[0].memory);

    for (int i = 0; i < 4; i++) { b.kept[i] = {fresh(), now, 2ull << 20}; b.fKeptBytes += 2ull << 20; }
    memorystatus_available_pages = (1300ull << 20) / PAGE_SIZE;
    assert(gpuMemoryPressure() == 1);
    hakios_gpu_trim_kept(false);
    assert(!lockDepth);
    for (auto &k : b.kept) assert(!k.memory);
    assert(a.fKeptBytes <= GPU_KEPT_SOFT_BYTES && a.fKeptBytes > 0);
    memorystatus_available_pages = availPages;

    hakios_gpu_trim_kept(true);
    assert(a.fKeptBytes == 0 && !lockDepth);
    for (auto &k : a.kept) assert(!k.memory);

    b.kept[0] = {fresh(), 0, 4096}; b.fKeptBytes = 4096;
    gGPUClients[10] = nullptr;
    hakios_gpu_trim_kept(true);
    assert(b.kept[0].memory);
    b.kept[0].memory->release(); b.kept[0].memory = nullptr;
    assert(liveMemory == 0);

    char line[200];
    a.fBufferBytes = 300ull << 20;
    hakios_gpu_kept_line(line, sizeof(line));
    assert(strstr(line, "GPU buffers 300 MB") && strstr(line, "backboardd 300/0") && !lockDepth);
    tryRefused = 1;
    hakios_gpu_kept_line(line, sizeof(line));
    assert(strcmp(line, "GPU buffers: busy") == 0 && !lockDepth);
    puts("gpu kept: made ahead without the lock, pressure-aware trim, gone clients skipped, trim batches released unlocked, memory line non-blocking PASS");
}
'''


class KeptTest(unittest.TestCase):
    def test_actual_worker_and_trim(self):
        board = (ROOT / 'drivers/iokit/BoardGPU.cpp').read_text()
        pstart = board.index('static uint32_t\ngpuMemoryPressure(void)\n{')
        pend = board.index('\n}\n', pstart) + 3
        start = board.index('static HakiosGPUUserClient *\ngpuClient(')
        end = board.index('\n}\n', board.index('hakios_gpu_kept_line(char * buf')) + 3
        code = board[pstart:pend] + '\n' + board[start:end]
        with tempfile.TemporaryDirectory() as tmp:
            src, binary = Path(tmp) / 'kept.cpp', Path(tmp) / 'kept-test'
            src.write_text(STUBS + code + TESTS)
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            '-Wno-format', str(src), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_lock_rules_in_source(self):
        board = (ROOT / 'drivers/iokit/BoardGPU.cpp').read_text()
        stock = board[board.index('gpuStock(thread_call_param_t, thread_call_param_t)\n{'):]
        stock = stock[:stock.index('\n}\n')]
        self.assertLess(stock.index('IOLockUnlock(gGPULock);'), stock.index('gpuMemory(size)'))
        self.assertNotIn('retain()', stock)
        self.assertIn('THREAD_CALL_PRIORITY_USER', board)
        self.assertNotIn('THREAD_CALL_PRIORITY_LOW', board)
        self.assertNotIn('thread_call_cancel_wait(gGPUStockCall', board)
        close = board[board.index('HakiosGPUUserClient::clientClose(void)\n{'):]
        self.assertLess(close.index('listed(false)'), close.index('gpuWaitAll'))
        loader = (ROOT / 'arch/arm64/kernel/loader_return.c').read_text()
        self.assertNotIn('hakios_memory_trim_soon', loader)
        surface = (ROOT / 'drivers/iokit/MiniIOSurface.cpp').read_text()
        self.assertNotIn('hakios_memory_trim_soon', surface)
        self.assertNotIn('hakios_gpu', surface)


if __name__ == '__main__':
    unittest.main()
