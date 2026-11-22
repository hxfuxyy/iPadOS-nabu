#!/usr/bin/env python3
"""Exercise the production display-link callback across dark/wake, offline."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / 'drivers/iokit/MiniIOMobileFramebuffer.cpp').read_text()
start = source.index('void\nIOMobileFramebufferUserClient::vsync(void)')
method = source[start:source.index('\n}\n', start) + 3]
stubs = r'''
#include <cassert>
#include <cstdint>
#include <cstddef>
using OSAsyncReference64 = uint64_t[8];
using io_user_reference_t = uint64_t;
using IOReturn = unsigned;
constexpr unsigned kFBNotifyVSync=5, kMillisecondScale=1000000;
constexpr unsigned kIOReturnSuccess=0, kIOUserNotifyOptionCanDrop=0;
constexpr uint64_t NSEC_PER_MSEC=1000000, NSEC_PER_USEC=1000;
static bool dark, gTouchLat, enabled=true;
static bool hakios_sleep_key_enabled() { return enabled; }
static unsigned sends, schedules, locks, rate=60;
static uint64_t sentInterval, sentVSync;
static unsigned refreshHz() { return rate; }
static uint64_t vsyncPeriod120() { return 8333334; }
static uint64_t clockNow=123456789, deadline;
static bool hakios_display_dark() { return enabled && dark; }
static void IOLockLock(int*) { ++locks; }
static void IOLockUnlock(int*) { assert(locks); --locks; }
static void clock_interval_to_deadline(unsigned n,unsigned scale,uint64_t *out) { *out=clockNow+uint64_t(n)*scale; }
static void thread_call_enter_delayed(void*,uint64_t d) { ++schedules; deadline=d; }
static void setAsyncReference64(uint64_t*,void*,uint64_t,uint64_t,void*) {}
static IOReturn sendAsyncResult64WithOptions(uint64_t*,unsigned,uint64_t *args,unsigned,unsigned) {
 ++sends;
 sentVSync=args[0] | (args[1] << 32);
 sentInterval=args[4] | (args[5] << 32);
 assert(locks==(enabled && rate==60 ? 1u : 0u));
 return kIOReturnSuccess;
}
static void absolutetime_to_nanoseconds(uint64_t a,uint64_t *b) { *b=a; }
static uint64_t mach_absolute_time() { return clockNow; }
static uint64_t micros(uint64_t a) { return a/1000; }
static void hakios_tl(const char*,...) {}
struct Owner { int *fDisplayLock=nullptr; };
struct IOMobileFramebufferUserClient {
 Owner *fOwner; int *fLock=nullptr; void *fVSyncCall=nullptr, *fTask=nullptr;
 bool fClosed=false, fVSyncRunning=true, fVSyncPaused=false;
 uint64_t fVSyncTime=clockNow, fVSyncCount=0;
 uint64_t fCallbacks[8]={}, fRefcons[8]={}; void *fPorts[8]={};
 void vsync();
 void armVSync() { thread_call_enter_delayed(fVSyncCall, fVSyncTime+16666666); }
};
'''
main = r'''
int main() {
 Owner owner;
 IOMobileFramebufferUserClient c; c.fOwner=&owner;
 c.fCallbacks[5]=1; c.fPorts[5]=&owner;
 c.vsync(); assert(sends==1 && schedules==1 && c.fVSyncCount==1 && !locks);
 dark=true;
 for (int i=0;i<5;++i) {
  c.vsync(); assert(sends==1 && c.fVSyncCount==1 && !locks);
  assert(deadline==clockNow+100000000 && c.fVSyncRunning);
  clockNow=deadline;
 }
 dark=false;
 c.vsync(); assert(sends==2 && c.fVSyncCount==2 && !locks);
 c.fClosed=true;
 unsigned before=schedules;
 c.vsync(); assert(sends==2 && schedules==before && !c.fVSyncRunning && !locks);
 enabled=false; dark=true; c.fClosed=false;
 c.vsync(); assert(sends==3 && !locks); // gate off preserves original notifications
 assert(sentInterval==3);

 rate=120; enabled=true; dark=false;
 IOMobileFramebufferUserClient fast; fast.fOwner=&owner;
 fast.fCallbacks[5]=1; fast.fPorts[5]=&owner;
 fast.vsync(); assert(sends==4 && !locks && sentInterval==vsyncPeriod120());
 dark=true;
 fast.vsync(); assert(sends==4 && !locks);
 dark=false; clockNow=deadline;
 fast.vsync(); assert(sends==4 && !locks && !fast.fVSyncPaused);
 fast.fVSyncTime=clockNow;
 fast.vsync(); assert(sends==5 && !locks && sentInterval==vsyncPeriod120());
 fast.fVSyncTime=clockNow;
 clockNow+=3*vsyncPeriod120()+1000;
 fast.vsync(); assert(sends==6 && clockNow-sentVSync==1000);
}
'''
with tempfile.TemporaryDirectory(prefix='.sleepwake-vsync-', dir=root) as work:
    cpp = Path(work) / 'test.cpp'
    cpp.write_text(stubs + method + main)
    binary = Path(work) / 'test'
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    str(cpp), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('IOMFB display-link: lit / dark / wake / close passed')
