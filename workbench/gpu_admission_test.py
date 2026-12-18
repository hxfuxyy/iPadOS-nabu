#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'drivers/iokit/BoardGPU.cpp').read_text()
start = source.index('static bool\ngpuBackgroundAdmission(void)')
end = source.index('\n}', start) + 2
stubs = r'''
#include <cassert>
#include <cstdint>
#include <functional>
constexpr uint64_t NSEC_PER_SEC = 1000000000;
static uint64_t now;
static uint32_t gGPUBgLast, completed, gGPUFairMs = 16, waits;
static bool gGPUReported;
static struct { uint32_t bgAdmissionHeld, bgAdmissionTimeout; } gGPUStat;
static std::function<void()> afterWait;
static uint64_t mach_absolute_time() { return now; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *out) { *out = ns; }
static bool hakios_gpu_done(uint32_t fence) { return int32_t(completed - fence) >= 0; }
static bool gpuWait(uint32_t fence, uint64_t ms) {
    ++waits;
    now += ms * 1000000;
    if (afterWait) afterWait();
    return hakios_gpu_done(fence);
}
'''
tests = r'''
int main() {
    assert(gpuBackgroundAdmission() && waits == 0);
    gGPUBgLast = 10;
    afterWait = [] {
        if (waits == 2) { completed = 10; gGPUBgLast = 11; }
        if (waits == 4) completed = 11;
    };
    assert(gpuBackgroundAdmission());
    assert(waits == 4 && gGPUStat.bgAdmissionHeld == 1 && gGPUStat.bgAdmissionTimeout == 0);
    assert(gpuBackgroundAdmission() && waits == 4);
    gGPUBgLast = 12;
    afterWait = nullptr;
    const uint64_t began = now;
    assert(!gpuBackgroundAdmission());
    assert(now - began >= NSEC_PER_SEC && now - began < NSEC_PER_SEC + 16000000);
    assert(gGPUStat.bgAdmissionHeld == 2 && gGPUStat.bgAdmissionTimeout == 1);
    const uint64_t advancing = now;
    afterWait = [] {
        if (waits % 20 == 0) { completed = gGPUBgLast; ++gGPUBgLast; }
        if (gGPUBgLast == 17) completed = 17;
    };
    assert(gpuBackgroundAdmission() && now - advancing > NSEC_PER_SEC);
    assert(gGPUStat.bgAdmissionTimeout == 1);
    gGPUReported = true;
    ++gGPUBgLast;
    const uint32_t prior = waits;
    assert(!gpuBackgroundAdmission() && waits == prior);
    completed = gGPUBgLast;
    assert(!gpuBackgroundAdmission() && waits == prior);
}
'''
with tempfile.TemporaryDirectory() as directory:
    cpp = Path(directory) / 'admission.cpp'
    binary = Path(directory) / 'admission'
    cpp.write_text(stubs + source[start:end] + tests)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('GPU background admission checks passed')
