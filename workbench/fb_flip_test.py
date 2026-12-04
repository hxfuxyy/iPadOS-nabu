#!/usr/bin/env python3
"""Compile production DPU discovery/transaction and surface ownership with fake MMIO/GPU."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from gpu_present_test import STUBS

ROOT = Path(__file__).resolve().parents[1]

def run(code):
    with tempfile.TemporaryDirectory() as tmp:
        src, binary = Path(tmp)/'flip.cpp', Path(tmp)/'flip'
        src.write_text(code)
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-function', '-Wno-unused-parameter',
                        '-I', str(ROOT/'drivers/board'), str(src), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

class FlipTest(unittest.TestCase):
    def test_vsync_cadence(self):
        framebuffer = (ROOT/'drivers/iokit/MiniIOMobileFramebuffer.cpp').read_text()
        start = framebuffer.index('void\nIOMobileFramebufferUserClient::armVSync')
        arm = framebuffer[start:framebuffer.index('\n/*', start)]
        run(r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
constexpr uint64_t NSEC_PER_SEC = 1000000000;
constexpr unsigned THREAD_CALL_DELAY_SYS_CRITICAL = 1, THREAD_CALL_DELAY_LEEWAY = 2;
static uint64_t now, scheduled;
static unsigned hz = 120, scanReads, flags;
static struct { bool ok = true; uint64_t period = 8333333; } gPanel;
static uint64_t mach_absolute_time() { return now; }
static unsigned refreshHz() { return hz; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *time) { *time = ns; }
static uint64_t vsyncPeriod120() { return (NSEC_PER_SEC + 119) / 120; }
static uint64_t usToAbs(uint64_t us) { return us * 1000; }
static void scanObserve() { scanReads++; }
static uint64_t scanNextStart(uint64_t after) {
    return (after + gPanel.period - 1) / gPanel.period * gPanel.period;
}
static void thread_call_enter_delayed(void *, uint64_t deadline) {
    flags = 0;
    scheduled = deadline;
}
static void thread_call_enter_delayed_with_leeway(void *, void *, uint64_t deadline, uint64_t leeway, unsigned mode) {
    assert(leeway == 0);
    scheduled = deadline;
    flags = mode;
}
struct IOMobileFramebufferUserClient {
    uint64_t fVSyncTime = 0;
    void *fVSyncCall = nullptr;
    void armVSync();
};
''' + arm + r'''
int main() {
    IOMobileFramebufferUserClient client;
    const uint64_t tick = 8333334;
    now = 50'000'000;
    const uint64_t origin = now;
    client.armVSync();
    assert(scheduled == origin + tick);
    assert(flags == (THREAD_CALL_DELAY_SYS_CRITICAL | THREAD_CALL_DELAY_LEEWAY) && scanReads == 0);
    now = origin + tick + 500'000;
    client.armVSync();
    assert(scheduled == origin + 2 * tick);
    now = origin + 5 * tick + 1;  // several deadlines elapsed; keep the original phase
    client.armVSync();
    assert(scheduled == origin + 6 * tick && scanReads == 0);

    hz = 60;
    client.fVSyncTime = 0;
    now = 0;
    client.armVSync();
    assert(scheduled == gPanel.period && scanReads == 1 && flags == 0);
    now = scheduled;
    client.armVSync();
    assert(scheduled == 3 * gPanel.period && scanReads == 2);
    puts("VSync: 120 Hz deadlines stay on phase independently of scanout; 60 Hz retains the panel stride PASS");
}
''')

    def test_stage1_walk(self):
        run(r'''
#include <cassert>
#include <cstdio>
#include "dpu_smmu_walk.h"
static uint64_t table[4][512];
static bool read(uint64_t slot, uint64_t *pte) {
    if (slot < 0x1000 || slot >= 0x5000) return false;
    *pte = table[(slot>>12)-1][(slot&4095)/8];
    return true;
}
int main() {
    constexpr uint64_t attr=DPU_PTE_AF|DPU_PTE_USER;
    dpu_walk hit;
    table[0][2]=0x80000000|attr|1;
    table[0][3]=0x2000|3;
    table[1][2]=0x160000000ull|attr|1;
    table[1][3]=0x3000|3;
    table[2][1]=0x1a0000000ull|attr|3;
    assert(dpu_walk_s1(0x9c000000,25,1,0xfe00000000001000ull,0,read,&hit)==DPU_WALK_OK);
    assert(hit.level==1 && hit.size==0x40000000 && hit.pa==0x9c000000 && hit.user);
    assert(dpu_walk_s1(0xc0404321,25,1,0x1000,0,read,&hit)==DPU_WALK_OK);
    assert(hit.level==2 && hit.size==0x200000 && hit.pa==0x160004321ull);
    assert(dpu_walk_s1(0xc0601abc,25,1,0x1000,0,read,&hit)==DPU_WALK_OK);
    assert(hit.level==3 && hit.size==0x1000 && hit.pa==0x1a0000abcull);
    assert(dpu_walk_s1(0xc0601abc,25,0,0x1000,0,read,&hit)==DPU_WALK_BAD); // PA width
    assert(dpu_walk_s1(0xc0602000,25,1,0x1000,0,read,&hit)==DPU_WALK_HOLE && hit.slot==0x3010);
    table[3][123]=0x1000|3|(1ull<<61);
    assert(dpu_walk_s1((123ull<<39)|0xc0601abc,16,5,0x4000,0,read,&hit)==DPU_WALK_OK);
    assert(hit.pa==0x1a0000abcull && !hit.user); // APTable restricts EL0
    assert(dpu_walk_s1((123ull<<39)|0xc0601abc,25,5,0x1000,0,read,&hit)==DPU_WALK_BAD);
    assert(dpu_walk_s1(0xffffff8080000123ull,0x80190019,5,0,0x1000,read,&hit)==DPU_WALK_OK);
    assert(hit.pa==0x80000123);
    assert(dpu_walk_s1(0xffffff8080000123ull,0x80990019,5,0,0x1000,read,&hit)==DPU_WALK_BAD);
    assert(dpu_walk_s1(0x80000000,25|(1u<<14),5,0x1000,0,read,&hit)==DPU_WALK_BAD);
    assert(dpu_walk_s1(0x80000000,25,5,0x5000,0,read,&hit)==DPU_WALK_UNREADABLE);
    table[3][123]=0x80000000|attr|1;
    assert(dpu_walk_s1(123ull<<39,16,5,0x4000,0,read,&hit)==DPU_WALK_BAD); // L0 block
    puts("SMMU: 39/48-bit, TTBR1, 1 GiB/2 MiB/4 KiB, holes and descriptor guards PASS");
}
''')

    def test_registers(self):
        impl = (ROOT/'drivers/board/dpu_flip_impl.h').read_text()
        impl = impl.replace('__asm__ volatile ("dsb sy" ::: "memory");', '')
        adreno = (ROOT/'drivers/board/adreno.c').read_text()
        clocks = adreno[adreno.index('static bool\ndisplay_registers_start('):
                        adreno.index('\nbool\nhakios_display_scan_start(')]
        run(r'''
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#include "smmu.h"
#include "dpu_flip.h"
#include "cache.h"
using vm_offset_t = uintptr_t;
static uint32_t regs[0x70000/4], smmu[0x83000/4];
constexpr uintptr_t tablePA=0xc8000000, PAGE_SIZE=4096, PAGE_MASK=PAGE_SIZE-1;
constexpr unsigned VM_WIMG_DEFAULT=0, VM_PROT_READ=1, VM_PROT_WRITE=2;
constexpr unsigned KMA_KOBJECT=1, KMA_ZERO=2, KMA_DATA=4, VM_KERN_MEMORY_IOKIT=0, KERN_SUCCESS=0;
constexpr unsigned kernel_map=0;
alignas(PAGE_SIZE) static uint64_t tables[4][PAGE_SIZE/8];
static unsigned tableAllocs, writableMaps, mapArg, tlbiWrites, syncWrites;
static uintptr_t io_map(uint64_t page, unsigned, unsigned, unsigned prot, bool) {
    assert(page >= tablePA && page < tablePA+sizeof(tables));
    if (prot & VM_PROT_WRITE) writableMaps++;
    return reinterpret_cast<uintptr_t>(tables[(page-tablePA)/PAGE_SIZE]);
}
static void ml_io_unmap(uintptr_t, unsigned) {}
static int kmem_alloc(int, uintptr_t *page, unsigned, unsigned, unsigned) {
    *page=reinterpret_cast<uintptr_t>(tables[1+tableAllocs++]); return KERN_SUCCESS;
}
static uint64_t kvtophys(uintptr_t page) { return tablePA+page-reinterpret_cast<uintptr_t>(tables); }
static void kmem_free(int, uintptr_t, unsigned) { assert(false); }
static void PE_parse_boot_argn(const char *, uint32_t *value, unsigned) { *value=mapArg; }
static std::vector<std::pair<uint32_t,uint32_t>> writes;
struct Block { uint32_t phys, size; uintptr_t base; } gcc={0x100000,0x200000,0}, dispcc={0xaf00000,0x4000,0};
constexpr unsigned DISPCC_MDSS_CORE_GDSCR=0x3000, DISPCC_MDSS_AHB_CBCR=0x2080;
constexpr unsigned GCC_DISP_AHB_CBCR=0xb00c, GDSC_POWER_ON=1u<<31, CBCR_OFF=1u<<31, CBCR_ENABLE=1;
struct hakios_board {
    const char *name="nabu", *soc="sm8150";
    struct { unsigned intf=0xae6b800, mdss=0xae00000; } display;
    struct { unsigned gcc=0x100000, dispcc=0xaf00000; } clocks;
    struct { unsigned apps=0x15000000; } smmu;
} board; // no display-scan feature or scan startup in the DPU path
static const hakios_board *hakios_board() { return &board; }
static bool display_layout_known() { return board.clocks.dispcc != 0; }
static std::string logLines;
static void hakios_tl(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logLines += buf;
}
static uint32_t gccClock=CBCR_ENABLE, mdssPower=GDSC_POWER_ON, mdssClock=0;
static bool clockWritesWork;
static uintptr_t unmappable;
static uintptr_t ml_io_map(uintptr_t p, unsigned) { return p == unmappable ? 0 : p; }
static void need(Block *b) { if (!b->base) b->base=ml_io_map(b->phys,b->size); }
static void sleep_ms(unsigned) {}
static uint32_t rd(uintptr_t a) {
    if(a==gcc.base+GCC_DISP_AHB_CBCR) return gccClock;
    if(a==dispcc.base+DISPCC_MDSS_CORE_GDSCR) return mdssPower;
    if(a==dispcc.base+DISPCC_MDSS_AHB_CBCR) return mdssClock;
    if(a>=0xae00000 && a<0xae70000) return regs[(a-0xae00000)/4];
    assert(a>=0x15000000 && a<0x15083000); return smmu[(a-0x15000000)/4];
}
static void wr(uintptr_t a, uint32_t v) {
    if(a==gcc.base+GCC_DISP_AHB_CBCR) { if(clockWritesWork) gccClock=v; return; }
    if(a==dispcc.base+DISPCC_MDSS_AHB_CBCR) { if(clockWritesWork) mdssClock=v&~CBCR_OFF; return; }
    if (a==0x15082000+SMMU_CB_TLBIALL) { tlbiWrites++; return; }
    if (a==0x15082000+SMMU_CB_TLBSYNC) { syncWrites++; return; }
    assert(a>=0xae00000 && a<0xae70000);
    writes.emplace_back(a-0xae00000,v); regs[(a-0xae00000)/4]=v;
}
static uint32_t &r(unsigned a) { return regs[a/4]; }
''' + clocks + impl + r'''
static void refused(const char *reason) {
    logLines.clear();
    flip_tried=flip_known=false;
    flip_mdss=flip_smmu=gcc.base=dispcc.base=0;
    flip_probe();
    assert(logLines.find(reason)!=std::string::npos);
    assert(logLines.find("MDSS version")==std::string::npos);
    const auto first=logLines;
    assert(!hakios_display_flip_prepare() && logLines==first && writes.empty());
}
int main() {
    uint32_t out=0;
    assert(dpu_flush(0)==1 && dpu_flush(3)==(1u<<18));
    assert(dpu_flush(4)==(1u<<11) && dpu_flush(6)==(1u<<24) && !dpu_flush(8));
    assert(dpu_address(0x80000000,3200,&out) && out==0x80000c80);
    assert(!dpu_address(0x100000000ull,0,&out));
    assert(!dpu_address(0xfffff000,0,&out));
    assert(!dpu_address(0x80000001,0,&out));
    assert(!dpu_address(0x80000000,DPU_FRAME_BYTES,&out));
    assert(dpu_retired(0xffffffff,0) && !dpu_retired(0xffffffff,0xffffffff));
    assert(!dpu_retired(10,9));
    uint32_t smr[2]={0x84200800,0}, s2cr[2]={1u<<16,0};
    assert((dpu_stream(0,smr,s2cr,2)==DPU_SMMU_BYPASS));
    s2cr[0]=0; assert(!(dpu_stream(0,smr,s2cr,2)==DPU_SMMU_BYPASS));
    s2cr[0]=2u<<16; assert(!(dpu_stream(0,smr,s2cr,2)==DPU_SMMU_BYPASS));
    s2cr[0]=1u<<16; smr[1]=smr[0]; s2cr[1]=s2cr[0];
    assert(!(dpu_stream(0,smr,s2cr,2)==DPU_SMMU_BYPASS));
    smr[0]=smr[1]=0; assert((dpu_stream(0,smr,s2cr,2)==DPU_SMMU_BYPASS));
    assert(dpu_stream(1u<<10,smr,s2cr,2)==DPU_SMMU_UNKNOWN);
    assert(dpu_stream(1,smr,s2cr,2)==DPU_SMMU_UNKNOWN);
    board.name="other"; refused("unsupported board (name other, SoC sm8150"); board.name="nabu";
    board.display.intf=0xae6c000; refused("unexpected board INTF1 (0xae6c000, expected 0xae6b800"); board.display.intf=0xae6b800;
    board.clocks.dispcc=0; refused("missing display layout"); board.clocks.dispcc=dispcc.phys;
    unmappable=gcc.phys; refused("GCC map failed (phys 0x100000");
    unmappable=dispcc.phys; refused("DISPCC map failed (phys 0xaf00000");
    unmappable=0;
    gccClock=0; refused("GCC DISP AHB enable failed (CBCR +0xb00c = 0)"); gccClock=CBCR_ENABLE;
    mdssPower=0; refused("MDSS power off (GDSCR +0x3000 = 0)"); mdssPower=GDSC_POWER_ON;
    mdssClock=CBCR_OFF; refused("MDSS AHB clock off after enable (CBCR +0x2080 = 0x80000000)");
    clockWritesWork=true;
    unmappable=board.display.mdss; refused("MDSS 0xae00000/0x70000 mapped 0");
    unmappable=board.smmu.apps; refused("apps SMMU 0x15000000/0x1000 mapped 0");
    unmappable=0; flip_tried=false; logLines.clear();
    gccClock=0; mdssClock=CBCR_OFF;
    r(0)=0x50000000;
    smmu[SMMU_IDR0/4]=(1u<<27)|1; smmu[SMMU_SMR(0)/4]=0x84200800; smmu[SMMU_S2CR(0)/4]=1u<<16;
    // Two half-width DMA pipes, one CTL, two mixers; second address is +3200.
    r(dpu_ctl(0))=1u<<18; r(dpu_ctl(0)+4)=1u<<21;
    r(dpu_ctl(0)+DPU_CTL_INTF_ACTIVE)=6;
    for(unsigned p=4;p<=5;p++) {
        unsigned s=dpu_sspp[p];
        r(s+DPU_ADDR(0))=DPU_BOOT_FB+(p-4)*3200;
        r(s+DPU_SRC_SIZE)=r(s+DPU_OUT_SIZE)=2560u<<16|800;
        r(s+DPU_IMG_SIZE)=2560u<<16|1600;
        r(s+DPU_STRIDE)=6400; r(s+DPU_FORMAT)=0x236ff;
        r(0x45000+(p-4)*0x1000+4)=2560u<<16|800;
    }
    for(unsigned i=0;i<2;i++) { r(DPU_INTF(i))=1; r(DPU_INTF(i)+8)=100u<<16; r(DPU_INTF(i)+0xc)=300000; }
    assert(hakios_display_flip_prepare() && writes.empty());
    assert(logLines.find("discovery accepted")!=std::string::npos);
    assert(gccClock==CBCR_ENABLE && mdssClock==CBCR_ENABLE);
    logLines.clear();
    mdssPower=0;
    assert(!hakios_display_flip_prepare() && logLines.find("MDSS registers inaccessible")!=std::string::npos);
    const auto lostPower=logLines;
    assert(!hakios_display_flip_prepare() && logLines==lostPower);
    mdssPower=GDSC_POWER_ON;
    assert(hakios_display_flip_queue(0x80000000));
    assert(writes.size()==3);
    assert(writes[0].first==0x25014 && writes[0].second==0x80000000);
    assert(writes[1].first==0x27014 && writes[1].second==0x80000c80);
    assert(writes[2].first==0x2018 && writes[2].second==((1u<<11)|(1u<<12)));
    assert(!hakios_display_flip_done());
    assert(!hakios_display_flip_queue(DPU_BOOT_FB)); // outstanding flush
    r(0x2018)=0; assert(!hakios_display_flip_done());
    r(DPU_INTF(0)+DPU_FRAME_COUNT)=1; assert(!hakios_display_flip_done()); // both links required (one frame each after the latch)
    r(DPU_INTF(1)+DPU_FRAME_COUNT)=1; assert(hakios_display_flip_done());

    assert(hakios_display_flip_queue(DPU_BOOT_FB)); // restore uses identical delta/flush
    r(0x2018)=0;
    writes.clear(); smmu[SMMU_S2CR(0)/4]=0;
    assert(!hakios_display_flip_queue(0x81000000) && writes.empty());
    logLines.clear();
    assert(!hakios_display_flip_prepare() && logLines.find("SMMU configuration changed")!=std::string::npos);
    assert(logLines.find("s2cr 0 (type 0 translate")!=std::string::npos);
    const auto lostBypass=logLines;
    assert(!hakios_display_flip_prepare() && logLines==lostBypass);
    smmu[SMMU_S2CR(0)/4]=1u<<16;
    r(dpu_ctl(0)+DPU_CTL_INTF_ACTIVE)=2;
    assert(!hakios_display_flip_queue(0x81000000) && writes.empty()); // snapshot drift
    r(dpu_ctl(0)+DPU_CTL_INTF_ACTIVE)=6;
    r(dpu_ctl(1))=1u<<18; assert(!flip_discover() && writes.empty()); // separate CTL rejected
    r(dpu_ctl(1))=0; r(dpu_sspp[4]+DPU_OP_MODE)=1;
    logLines.clear();
    assert(!flip_discover()); // UBWC
    assert(logLines.find("DPU 5.0=1 CTL=1 mixer=1 SSPP=0 INTF=1")!=std::string::npos);
    // Recreate the captured SSPP0/1 + LM0/1 firmware setup and translated CB2.
    r(dpu_ctl(0))=0x1000005; r(dpu_ctl(0)+4)=0x1000028;
    for (unsigned p=0; p<2; p++) {
        unsigned s=dpu_sspp[p];
        r(s+DPU_ADDR(0))=DPU_BOOT_FB;
        r(s+DPU_SRC_XY)=r(s+DPU_OUT_XY)=p*800;
        r(s+DPU_SRC_SIZE)=r(s+DPU_OUT_SIZE)=2560u<<16|800;
        r(s+DPU_OP_MODE)=0x80000000; r(s+DPU_STRIDE)=6400;
        r(s+DPU_FORMAT)=0x237ff; r(s+DPU_UNPACK)=0x03020001;
    }
    smmu[SMMU_IDR0/4]=0x4c017e5e; smmu[SMMU_IDR1/4]=0x60000038;
    smmu[SMMU_S2CR(0)/4]=2;
    smmu[(0x1000+SMMU_CBAR(2))/4]=SMMU_CBAR_STAGE_1;
    smmu[(0x1000+SMMU_CBA2R(2))/4]=1;
    auto *cb = smmu+0x82000/4;
    cb[SMMU_CB_SCTLR/4]=1; cb[SMMU_CB_TCR/4]=SMMU_TCR_39_BITS; cb[SMMU_CB_TCR2/4]=SMMU_TCR2;
    cb[SMMU_CB_TTBR0/4]=tablePA; cb[SMMU_CB_MAIR0/4]=0xff;
    tables[0][DPU_BOOT_FB>>30]=0x80000000 | DPU_PTE_AF | DPU_PTE_USER | 1;
    const uint64_t pool=0xc0000000, poolSize=DPU_FRAME_BYTES+PAGE_SIZE;
    hakios_display_flip_pool_add(pool,poolSize);
    assert(!flip_discover() && !writableMaps && !tlbiWrites);
    assert(logLines.find("nabu split signature LM0/LM1 stage 5")!=std::string::npos);
    assert(logLines.find("boot IOVA 0x9c000000 -> PA 0x9c000000 size 0x40000000")!=std::string::npos);

    // A read-only check accepts an existing identity block.
    tables[0][pool>>30]=pool | DPU_PTE_AF | DPU_PTE_USER | 1;
    assert(flip_discover() && !writableMaps && !tlbiWrites);
    assert(!hakios_display_flip_queue(0xd0000000) && writes.empty());
    assert(hakios_display_flip_queue(pool) && writes.size()==3);
    r(0x2018)=0; assert(hakios_display_flip_queue(DPU_BOOT_FB));
    r(0x2018)=0; writes.clear();

    // A nonzero invalid descriptor is occupied. Nothing may be written.
    mapArg=1; tables[0][pool>>30]=2;
    assert(!flip_discover() && tables[0][pool>>30]==2 && !writableMaps && !tlbiWrites);
    tables[0][pool>>30]=0;
    assert(flip_discover() && tableAllocs==2 && writableMaps==426 && tlbiWrites==1 && syncWrites==1);
    assert(tables[0][DPU_BOOT_FB>>30]==(0x80000000 | DPU_PTE_AF | DPU_PTE_USER | 1));
    assert(logLines.find("CB2 map complete")!=std::string::npos);
    cb[SMMU_CB_TCR/4] ^= 1;
    assert(!hakios_display_flip_queue(pool) && writes.empty());
    puts("DPU: bypass, split latch, CB2 identity gate, map conflicts/install/sync and drift PASS");
}
''')

    def test_gpu_writer_exclusion(self):
        board = (ROOT/'drivers/iokit/BoardGPU.cpp').read_text()
        start = board.index('\tfor (uint32_t waited = 0; waited < GPU_SHOWN_WAIT_MS * 10; waited++)')
        wait = board[start:board.index('\tif (gGPUFairMs != 0 && fYields', start)]
        start = board.index('\tfor (uint32_t i = 0; i < request->nr_bos; i++) {\n\t\tstruct gpu_buffer *b =')
        end = board.index('\n\t}\n', start) + len('\n\t}\n')
        guard = board[start:end]
        self.assertGreater(start, board.index('(void)gpuWait(fLastFence, gGPUFairMs);'))
        stubs = STUBS.replace('volatile uint32_t shownReading = 0;',
                              'volatile uint32_t shownReading = 0, scanoutReading = 0;')
        run(stubs + r'''
constexpr unsigned GPU_SHOWN_WAIT_MS=30, MSM_SUBMIT_BO_READ=1, MSM_SUBMIT_BO_WRITE=2;
constexpr int kIOReturnBusy=99;
static struct { unsigned shownWaits=0; } gGPUStat;
struct gpu_buffer { MiniIOSurface *surface; } bo;
static gpu_buffer *buffer(unsigned) { return &bo; }
static MiniIOSurface *gPresentSurface;
static void presentRetire() {}
struct Req { unsigned nr_bos=1; } requestData;
struct BO { unsigned handle=0, flags=0; } bosData;
static int submitFake() {
    auto *request=&requestData; auto *bos=&bosData;
    int ret=0;
    IOLockLock(gGPULock);
''' + wait + guard + r'''
    submissions++;
    IOLockUnlock(gGPULock);
out:
    return ret;
}
int main() {
    MiniIOSurface a; bo.surface=&a; assert(!gGPUReported);
    a.scanoutReading=1; bosData.flags=MSM_SUBMIT_BO_WRITE;
    assert(submitFake()==kIOReturnBusy && !submissions && !lockDepth);
    bosData.flags=0; // unknown access flags conservatively mean write
    assert(submitFake()==kIOReturnBusy && !submissions);
    bosData.flags=MSM_SUBMIT_BO_READ;
    assert(!submitFake() && submissions==1);
    bosData.flags=MSM_SUBMIT_BO_WRITE;
    unsigned polls=0;
    onDelay=[&] { if(++polls==3) a.scanoutReading=0; };
    assert(!submitFake() && polls==3 && submissions==2 && !lockDepth);
    onDelay={};
    a.scanoutReading=1; a.shownReading=1; gPresentSurface=&a;
    assert(submitFake()==kIOReturnBusy && submissions==2); // GPU-copy reader exemption cannot exempt DPU
    puts("GPU: actual reader wait and final writer guard refuse DPU writes after timeout PASS");
}
''')

    def test_rotation(self):
        stubs = STUBS.replace('volatile uint32_t shownReading = 0;\n    bool flipPoolBacked = false;',
                              'volatile uint32_t shownReading = 0, scanoutReading = 0; bool flipPoolBacked = true;')
        stubs = stubs.replace('*n = 4096; return 0x10000000 + off;',
                              '*n = 6400ull*2560; return 0x10000000 + off;')
        code = (ROOT/'drivers/iokit/DPUFlipPresent.h').read_text()
        run(stubs + r'''
static unsigned queues, retired, drains;
static uint32_t gFBFlip;
static uint32_t leftFrame, rightFrame, flushFrame;
static bool flushConsumed;
static bool routeOK=true, queueOK=true, doneOK=true, producerOK=true, waitOK=true;
constexpr unsigned THREAD_CALL_DELAY_SYS_CRITICAL = 1, THREAD_CALL_DELAY_LEEWAY = 2;
static void thread_call_enter_delayed_with_leeway(thread_call_t call, void *, uint64_t deadline, uint64_t, unsigned) {
    thread_call_enter_delayed(call, deadline);
}
static void presentDrain() { drains++; }
static bool MiniIOSurfaceDrawn(MiniIOSurface *, unsigned) { return producerOK; }
static bool gpuWait(unsigned, unsigned) { return waitOK; }
extern "C" bool hakios_display_flip_prepare() { return routeOK; }
extern "C" bool hakios_display_flip_queue(uint64_t) { if(!queueOK) return false; queues++; return true; }
extern "C" bool hakios_display_flip_done() { if(doneOK) retired++; return doneOK; }
extern "C" bool hakios_display_flip_latched(uint32_t frames[2]) {
    if (!flushConsumed) return false;
    frames[0] = frames[1] = flushFrame;
    return true;
}
extern "C" bool hakios_display_flip_retired(const uint32_t frames[2]) {
    return leftFrame > frames[0] && rightFrame > frames[1];
}
''' + code + r'''
int main() {
    MiniIOSurface a,b,c,ordinary;
    ordinary.flipPoolBacked=false; // even a physically contiguous segment must come from the pool
    auto panel=reinterpret_cast<const uint8_t *>(1);
    auto legacy = [panel](MiniIOSurface *surface) { return HakiosFBFlipPresent(surface, panel, false); };
    assert(!legacy(&a) && !queues);
    gFBFlip=1;
    assert(!legacy(&ordinary) && !queues && !drains);
    waitOK=false; // producer changed after the first MiniIOSurfaceDrawn check
    assert(!legacy(&a) && !queues && a.refs==1 && !a.scanoutReading);
    waitOK=true;
    assert(legacy(&a));   // queued, waited for at the next swap (pipelined)
    assert(a.refs==2 && a.scanoutReading==1 && gFlipPending==&a && !gFlipFront);
    assert(!a.shownReading && !submissions); // no GPU copy
    assert(legacy(&b));   // a retired: front; b pending
    assert(a.refs==2 && gFlipFront==&a && b.refs==2 && gFlipPending==&b);
    assert(legacy(&c));   // b front, a released
    assert(a.refs==1 && !a.scanoutReading && b.refs==2 && c.refs==2 && gFlipPending==&c);
    assert(legacy(&c));   // c retired: front, b released; repeated front, no double hold
    assert(b.refs==1 && !b.scanoutReading && c.refs==2 && gFlipFront==&c && !gFlipPending);
    const auto beforeCopy=queues;
    assert(!legacy(&ordinary) && queues==beforeCopy+1); // restore only
    assert(c.refs==1 && !c.scanoutReading && !gFlipFront);
    assert(legacy(&c));
    producerOK=false;
    assert(!legacy(&a)); // restore before fallback
    assert(c.refs==1 && !c.scanoutReading && !gFlipFront && !gFlipPending);
    producerOK=true;
    assert(legacy(&a));
    doneOK=false;
    assert(legacy(&b)); // a's latch timed out: handled, cannot copy, b not taken
    assert(gFlipFailed && a.refs==2 && a.scanoutReading && b.refs==1);
    assert(!HakiosFBFlipDrain()); // no unsafe release on repeated timeout
    assert(a.refs==2);
    doneOK=true;
    assert(HakiosFBFlipDrain());
    assert(a.refs==1 && b.refs==1 && !a.scanoutReading && !b.scanoutReading);
    assert(!legacy(&a)); // failed session remains disabled
    assert(!lockDepth && !submissions);
    puts("flip: three-buffer rotation, repeat, producer refusal, restore, timeout quarantine PASS");

    gFlipFailed = false;
    auto flip = [panel](MiniIOSurface *surface) { return HakiosFBFlipPresent(surface, panel, true); };
    const auto start = HakiosFBFlipLatchCount();
    assert(flip(&a));
    assert(gFlipCall->scheduled && gFlipPending == &a);
    flipPoll(nullptr, nullptr);
    assert(HakiosFBFlipLatchCount() == start && !gFlipFront);

    flushConsumed = true; flushFrame = leftFrame = rightFrame = 1;
    flipPoll(nullptr, nullptr);
    assert(gFlipFront == &a && !gFlipPending);
    assert(flip(&b));  // another address can queue in this refresh
    flushFrame = leftFrame = rightFrame = 2;
    flipPoll(nullptr, nullptr);
    assert(gFlipFront == &b && gFlipPrevious == &a && a.scanoutReading);
    assert(flip(&c));  // the new queue must preserve the prior latch's frame token
    flushConsumed = false;
    leftFrame = 3;
    flipPoll(nullptr, nullptr);
    assert(a.scanoutReading && b.scanoutReading && c.scanoutReading);
    rightFrame = 3;
    flushConsumed = true; flushFrame = 3;
    flipPoll(nullptr, nullptr);
    assert(!a.scanoutReading && b.scanoutReading && c.scanoutReading);
    assert(gFlipFront == &c && gFlipPrevious == &b && !gFlipPending);
    assert(HakiosFBFlipLatchCount() == start + 3);

    doneOK = false;
    assert(!HakiosFBFlipDrain() && b.scanoutReading && c.scanoutReading);
    doneOK = true;
    assert(HakiosFBFlipDrain() && !b.scanoutReading && !c.scanoutReading);
    puts("flip: 120 Hz latching overlaps retirement; both links and restore still gate readers PASS");
}
''')

    def test_pool_exhaustion(self):
        surface = (ROOT/'drivers/iokit/MiniIOSurface.cpp').read_text()
        start = surface.index('static unsigned\nsurfaceMemoryReclaim')
        reclaim = surface[start:surface.index('/* Memory for a surface:', start)]
        pool = surface[surface.index('#define FLIP_POOL'):surface.index('/*\n * A surface is gone:')]
        run(r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
using vm_size_t = size_t;
using IOByteCount = size_t;
constexpr unsigned kIOMemoryMapperNone=0;
static unsigned registered;
static void hakios_display_flip_pool_add(uint64_t pa, uint64_t bytes) {
    assert(pa && bytes > 6400*2560 && !(bytes & 4095));
    registered++;
}
constexpr unsigned PAGE_SIZE=4096, SURFACE_KEEP_FROM=4u<<20, SURFACE_KEPT=4;
constexpr int kernel_task=0, kIODirectionInOut=1, kIOMemoryKernelUserShared=2, kIOMemoryPhysicallyContiguous=4;
static unsigned contiguousCalls, ordinaryCalls, logs, locks, gSurfacesGivenAgain;
static unsigned failedOrdinaryCalls;
static int lock, *gSurfaceKeptLock=&lock;
static bool gSurfaceClear=true;
static void IOLockLock(int *) { assert(locks++==0); }
static void IOLockUnlock(int *) { assert(--locks==0); }
static void PE_parse_boot_argn(const char *, uint32_t *arg, unsigned) { *arg=1; }
static void IOLog(const char *, ...) { logs++; }
static void surfaceMemoryWriteBack(const void *, vm_size_t) { assert(!locks); }
struct IOBufferMemoryDescriptor {
    std::vector<uint8_t> bytes;
    unsigned refs=1;
    explicit IOBufferMemoryDescriptor(vm_size_t size) : bytes(size) {}
    unsigned getRetainCount() const { return refs; }
    void retain() { refs++; }
    void release() { if (!--refs) { assert(!locks); delete this; } }
    vm_size_t getCapacity() const { return bytes.size(); }
    void *getBytesNoCopy() { return bytes.data(); }
    uint64_t getPhysicalSegment(uint64_t offset, IOByteCount *length, unsigned) {
        *length=bytes.size()-offset; return 0xc0000000+offset;
    }
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(int, int options, vm_size_t bytes, uint64_t) {
        assert(options & kIOMemoryPhysicallyContiguous);
        contiguousCalls++;
        return new IOBufferMemoryDescriptor(bytes);
    }
    static IOBufferMemoryDescriptor *inTaskWithOptions(int, int options, vm_size_t bytes, unsigned) {
        assert(!(options & kIOMemoryPhysicallyContiguous));
        ordinaryCalls++;
        if (failedOrdinaryCalls) {
            failedOrdinaryCalls--;
            return nullptr;
        }
        return new IOBufferMemoryDescriptor(bytes);
    }
};
static struct { IOBufferMemoryDescriptor *memory; bool clear, busy; } gSurfaceKept[SURFACE_KEPT];
''' + reclaim + pool + r'''
int main() {
    constexpr vm_size_t bytes=PAGE_SIZE+6400*2560;
    flipPoolStart();
    assert(contiguousCalls==5 && registered==5 && logs==1);
    IOBufferMemoryDescriptor *loans[FLIP_POOL];
    bool backed=false;
    for (auto &loan : loans) {
        loan=surfaceMemory(bytes,true,backed);
        assert(loan && backed);
    }
    auto *ordinary=surfaceMemory(bytes,true,backed);
    assert(ordinary && !backed && ordinaryCalls==1 && contiguousCalls==5 && logs==1);
    gSurfaceKept[0]={ordinary,true,false};
    assert(surfaceMemory(bytes,true,backed)==ordinary && !backed && ordinaryCalls==1);
    ordinary->release();

    auto *clearing = new IOBufferMemoryDescriptor(4096);
    gSurfaceKept[0]={new IOBufferMemoryDescriptor(4096),true,false};
    gSurfaceKept[1]={clearing,false,true};
    failedOrdinaryCalls=1;
    ordinary=surfaceMemory(bytes,false,backed);
    assert(ordinary && !backed && ordinaryCalls==3 && logs==2);
    assert(!gSurfaceKept[0].memory && gSurfaceKept[1].memory==clearing);
    ordinary->release();
    failedOrdinaryCalls=1;
    assert(!surfaceMemory(bytes,false,backed) && ordinaryCalls==4 && logs==2);
    assert(gSurfaceKept[1].memory==clearing);
    gSurfaceKept[1]={nullptr,false,false};
    clearing->release();

    loans[0]->bytes.back()=42;
    loans[0]->retain(); // an outstanding reference still owns this storage
    IOLockLock(gSurfaceKeptLock);
    assert(flipPoolReturn(loans[0]));
    IOLockUnlock(gSurfaceKeptLock);
    ordinary=surfaceMemory(bytes,true,backed);
    assert(!backed && ordinaryCalls==5 && contiguousCalls==5 && logs==2);
    ordinary->release();
    loans[0]->release();
    assert(surfaceMemory(bytes,true,backed)==loans[0] && backed && loans[0]->bytes.back()==0);
    IOLockLock(gSurfaceKeptLock);
    for (auto *loan : loans) assert(flipPoolReturn(loan));
    IOLockUnlock(gSurfaceKeptLock);
    for (auto *entry : gFlipPool) entry->release();
}
''')

if __name__ == '__main__':
    unittest.main()
