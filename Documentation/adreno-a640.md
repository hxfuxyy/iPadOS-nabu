# Adreno 640 on Nabu: command processor bring-up

The user-supplied tablet log `runs/g5-cp-pass.log` (kernel commit `6bdfcfc2`)
establishes steps 1–21: GMU/HFI, GX power, authenticated ZAP, ME_INIT and
`A640 CP PASS` for 64 NOP/write/fence retirements, followed by iPadOS reaching
SpringBoard. The changes below were tested on the host only; no device was accessed.

## Next device-test stages

Use the current Nabu panel-sized screen configuration (1600×2560, stride 6400).
Keep the authenticated ZAP route; omit `adreno_zap=0`. Boot arguments below are
additions to the normal iPadOS command line. Do not combine `gpu=1` with an
`adreno=` argument unless deliberately selecting manual diagnostic startup.

| Stage | Boot arguments | Expected evidence |
| --- | --- | --- |
| A: Darwin handoff, software renderer | `gpu=1 metal=0 gpu_log=1` | Existing `A640 CP PASS`, then `THE GPU STAYS ON for the system to draw with: the service HakiosGPU`; service opens and reports chip `0x06040001`, GMEM 1048576/base `0x100000`, macrotile 0. No teardown before system boot. |
| B: GPU presenter, software renderer | `gpu=1 metal=0 gpu_present=1 fb_double=0` | First four eligible copies print `A640 present queued: fence N, GPU source 0`; queued does not mean retired. Check screen for correct pixels, tearing and sustained swap times. |
| C: native Metal, CPU presenter | `gpu=1 metal=1 gpu_present=0 metal_gmem=0 metal_gmem_binning=0 metal_fps=1 gpu_log=1` | Rebuilt HakiosMetal prints `chip 0x6040001 profile A640, sysmem only (GMEM/binning disabled)`; backboardd creates pipelines/submits frames without unsupported-chip refusal, GPU timeout, SMMU fault or process crash. Validate compute, triangle, texture/blend/depth with the probe before CoreAnimation. |
| D: combined | `gpu=1 metal=1 gpu_present=1 fb_double=0 metal_gmem=0 metal_gmem_binning=0 metal_fps=1 gpu_log=1 fb_hz=120` | Both profile and asynchronous-present queue logs; visually correct SpringBoard/glass; measure animation FPS and frame times. 100+ FPS is a target, not a host-test result. `fb_hz` advertises refresh; it does not change the physical panel timing. |

`gpu=1` now keeps authenticated A640 on after step 21, initializes the existing
buffer/IOVA/fence allocator and publishes the same HakiosGPU service/user client as
A660. Manual `adreno=21 ... adreno_keep=1` also works. Failed steps and the explicit
no-ZAP experiment cannot publish A640. Its runtime fence/timing reads use step 21's
uncached scratch view; its unverified A660 clock-measurement mux is never used.
A660's register selections and default boot behavior are retained.

There was no GPU presenter on A660: its presenter still uses the CPU. The new
`gpu_present=1` path is A640-only and off by default. It uses the A6xx 2D `CP_BLIT`
engine, with equal source/destination rectangles, explicit CCU flush/wait and the
normal unique submission fence. It maps scanout `0x9c000000` into the GPU SMMU,
verifies the console really points there, retains four reusable source mappings,
and keeps the source protected by `shownReading` until the copy completes.
Only full-panel, single-plane BGRA, non-client-memory surfaces qualify; scaling,
overlays, software dimming, double buffering and other layouts keep the CPU path.
Allocation/mapping failure also falls back. A submitted copy that times out stops
the GPU before CPU fallback, keeping source/command memory retained against late DMA.
This first version writes the live scanout buffer and does not synchronize the blit
to vblank: hardware testing must check tearing. It is not direct scanout/page flipping.

## One hardware plane: compose wallpaper and UI in Metal

The M7 log used multi-layer swaps, so the asynchronous presenter's single-layer
check rejected them. The old per-layer blits overwrote wallpaper with the UI;
CP_BLIT copies and does not implement source-over blending. Choose option A:
CoreAnimation should flatten the scene with its existing Metal renderer, then
submit one full-panel surface to the asynchronous copy path. A new GPU draw
compositor (B) would duplicate CA's work; CPU overlays (C) still read/write scanout.

`fb_single=1` (default) publishes `IOMFBNumLayers` as an OSDictionary containing
OSNumbers `MaxNumLayers=1` and `FullFrameRequired=1`, plus the OSBoolean
`IOMFBRGBMultiPlaneSupportKey=false`, before the display service registers.
This is traced from the local iPadOS 27.2 / 24B119 QuartzCore binary:
`AppleDisplay` setup at `0x1844e89d4` reads the dictionary, compares MaxNumLayers
with 1 and clears its multilayer capability when it is at most 1; it then reads
FullFrameRequired. At `0x1844e8cf0` it reads the separate RGB multiplane boolean.
With the dictionary absent, the multilayer flag defaults on. This is a capability
property, not an invented layer-count selector: IOMobileFramebuffer's
`kern_DisplayCapabilitiesGet` at `0x22d2ccc6c` calls selector 14 for a four-byte
bitmask. The four-slot swap ABI and fallback remain intact.

The CPU fallback now treats each subsequent BGRA layer as premultiplied source-over
whether or not a YUV layer was drawn; previously only YUV enabled blending.
Opaque formats continue to copy. Source-over uses rounded division by 255,
including destination alpha. Existing producer waits, reader protection and the
GPU-to-CPU scanout drain remain in place.

For the next owner-run boot, rebuild the kernel with these changes and keep the
working HakiosMetal bundle. Use the command line below with `fb_single=1`.
Expect `gpu_present_stats: swap layers=1 mask=0x1 fb_single=1`, asynchronous
`A640 present queued` messages, warm GPU frames with zero CPU sources, and
wallpaper visible through translucent UI. Layer-count diagnostics log each
observed count only once (so startup cannot hide later multilayer swaps).
A sustained `layers=2` or greater means flattening was not fully honored; those
frames still take the correct CPU blend path. Use `fb_single=0` to compare the
previous capability advertisement, and `gpu_present=0` for a CPU baseline.
The capability read is verified from the binary; visual output and 100+ fps
remain unmeasured until that boot. `fb_hz=120` advertises 120 Hz without changing
the physical panel timing.

Host regression `workbench/gpu_present_test.py` also exercises production CPU
row writers with wallpaper, transparent/translucent/opaque UI and repainting,
plus exhaustive alpha/channel pairs against scalar source-over. It checks the
CA property contract and retains the asynchronous ownership tests.

## Asynchronous presenter and frame cost

The presenter now returns after submission. One blit may own scanout at a time;
only the next scanout writer drains its fence, with `gGPULock` dropped between
polls. A 1 ms completion worker retires the source even if swaps stop. The source
is retained, its `shownReading` count stays incremented, and the cached mapping
and command page cannot be evicted/rewritten before retirement. A 2 s deadline
stops the GPU before releasing ownership on a hang. CPU composition drains the
same pending copy before writing any layer, bars or back buffer to scanout.

For a single full-screen layer with no scaling, overlays, recording, software
dimming or double buffering, `show()` skips the CPU producer-fence wait.
`HakiosGPUUserClient::submit()` publishes `surface->drawn` after queuing the
producer IB under `gGPULock`. `hakios_gpu_submit()` appends all IBs to one ring
and emits the unique cache-flush fence before ringing its write pointer; there
is no second ring or preemption. The present IB therefore follows the producer.
Its own invalidate/idle sequence also orders the 2D pipeline. GPU reuse of the
source follows the blit on that same ring and need not wait on the CPU for the
presenter's reader count; CPU readers retain the existing protection.

The surface's last GPU-write submission also records the shared seed.
A matching nonzero producer fence/seed skips the 16,384,000-byte CPU cache clean;
a CPU write lock changes the seed, so CPU-produced pixels still get cleaned.
The 4 KiB command page is always cleaned. The existing wait for a fresh producer
submission (when a swap names a surface whose `drawn` has not advanced) remains:
queuing before the producer has actually submitted would display an old frame.

For a future tablet run, add to the normal command line:

```text
gpu=1 metal=1 fb_single=1 gpu_present=1 gpu_present_stats=1 metal_gmem=0 metal_gmem_binning=0 metal_fps=1 fb_hz=120 fb_double=0 fb_diff=0 fb_beat=0 rec_secs=0
```

Use `gpu_present=0` for the CPU baseline; optionally add `touch_lat=1` and
`gpu_log=1` briefly to correlate frame/submission timing. If other clients keep
the ring deep, compare `gpu_fair_ms=1` separately: it throttles non-backboardd
clients between submissions, with a bounded 1 ms wait. The presenter statistics
split average microseconds into `drain`, `prepare`, `clean`, `submit`, and count
CPU sources. Warm GPU frames should have zero CPU sources and only a 4 KiB clean.
The expected CPU preparation/submission cost is sub-millisecond (roughly
0.1–1 ms as a budget, **not measured hardware performance**), versus the logged
16,026 us driver time plus 6,664 us producer wait. The driver summary includes
submission and previous-blit drain; the separate presenter counters distinguish
those. First mapping is more expensive (4000 source PTEs). A queued producer,
previous-blit backpressure, ring saturation, fresh-submission waits, CPU fallback,
recording and serial logging can still dominate. At 120 fps the blit alone reads
and writes about 3.93 GB/s; asynchronous submission does not remove that traffic
or guarantee 100+ fps. `fb_hz=120` does not program physical panel timing.

Other swap-path costs remain visible in the existing logs: the unchanged stale
surface check can sleep up to 33 ms awaiting a new producer submission; recording
reads source pixels on the CPU; software scaling/dimming and `fb_diff` read/write
full frames. `MiniIOSurfaceClearKept()` runs after `show()` and can zero/write back
large recycled allocations, competing for bandwidth without appearing in the
reported "in the driver" time. Surface allocation/free costs have their own
`MiniIOSurfaceCost()` report. Per-frame `touch_lat`/`gpu_log` output can add serial
console cost, so disable those for the final throughput measurement.

An experimental direct-scanout path is available with `fb_flip=1` (off by
default). It discovers the firmware's pipes/mixers/CTL, accepts only a single
video CTL and linear full-panel BGRA with proven display-SMMU bypass or CB2 pool identity mappings, and pins
contiguous IOSurface buffers through replacement retirement. It restores the
boot scanout before copy fallback. See [display-flip.md](display-flip.md) for
register writes, refusal conditions, offline validation and remaining hardware
checks. The normal A640 copy remains the default and can tear.

New host regression: `python3 workbench/gpu_present_test.py` compiles the actual
BoardGPU presenter code with fake fences, memory and clock. It verifies immediate
return, source retention, command-page protection, next-writer waits without the
GPU lock, idle retirement, CPU/GPU clean selection, timeout stop, failed submission
and unsupported-surface fallback. It is also included in `workbench/run.sh`.

The native plugin selects A640 before allocating a queue or creating compiler threads.
Mesa 25.0.7's base+gen2 facts supply no LPAC/cubic, 64 instruction preload units,
8192 fibers/SP, two CCUs/SPs and 32-KiB shared memory. It selects the actual chip for
both ir3 and FDL, includes A640 identity in compiled-stage cache keys, changes the
five differing static registers, and suppresses the gen4 compute control copies.
GMEM is 1 MiB at `0x100000`, but tiled rendering/binning remain forcibly disabled
even if requested. The pinned Mesa tile limit remains 1008 rows (the earlier plan's
1024 was from a different revision). Cubic filtering is explicitly refused.
The native CA plugin already names the actual chip and keeps tile shaders disabled;
the older `components/metal/src` Gallium plugin is not part of this build.

Host validation:

- `make -C components/metal/plugin test CXXFLAGS=-O0`: 294 tests, zero failures;
  the separate `--a640` process passes its runtime profile test. Includes a full
  16,384,000-byte presenter copy with guards, PM4 parity/format checks, private
  spill sizing, 64-unit preload, absent LPAC duplicates, static state, cubic refusal,
  GMEM refusal and immutable profile selection. No shader execution is emulated.
- `workbench/run.sh`: Adreno's seven SCM/MDT/SQE/stream-ownership scenarios pass
  under host sanitizers, as do tools, board and boot-argument checks. The full run
  exits 1 because the unrelated APFS compression test cannot bind Python 3.14's
  multiprocessing forkserver socket in this sandbox (`PermissionError: EPERM`).
  AArch64/QEMU runs were skipped because the required tools are absent.
- `kernel/syntax-check.sh` against the assembled XNU tree and DriverKit headers:
  `adreno.c`, `BoardGPU.cpp`, `MiniIOMobileFramebuffer.cpp` all compile.
- `make ... out/ios/libhakios-metal.a MESA= IOS_ARCH=arm64e` with the workspace
  toolchain/SDK succeeds; the objects are Mach-O arm64e. This archive has no AIR/ir3
  compiler and is only a cross-compilation check, not a device-ready Metal build.
- The normal `darwin/userland/metal.sh` was retried with the environment in
  `tools-local/denv.sh` and `OBJ=/tmp/a640-metal-build`. It stops fetching the
  absent Mesa 25.0.7 archive: sandbox DNS resolution fails (curl exit 6).
  The host Mesa builder fails for the same reason. The compiler/FDL-enabled core,
  Mesa tests and complete HakiosMetal bundle could therefore not be built.

Profile values were checked against the [pinned Mesa 25.0.7 source](https://raw.githubusercontent.com/chaotic-cx/mesa-mirror/mesa-25.0.7/src/freedreno/common/freedreno_devices.py).
No kernel image was linked, no image was installed and no device was accessed.

## Existing diagnostic startup

Boot **`adreno=19 adreno_skip=0x1800` first**, then 20 and 21 with the same mask
and ZAP enabled (omit `adreno_zap=0`).
For the full default test:

```text
adreno=21 adreno_skip=0x1800
```

The mask skips optional TrustZone diagnostics 11/12; step 19 performs the required PAS
signature/authentication itself. Default step 21 repeats 64 times. For a longer run that
also crosses the 8192-dword ring boundary, use:

```text
adreno=21 adreno_skip=0x1800 adreno_repeat=1024 adreno_pause=0
```

`adreno_repeat` accepts 1–4096. Repeat successful runs across cold boots: success in one
powered session does not establish cold-start reliability. The existing pause/fine/watch
arguments work; A640 shuts down after the watch unless authenticated step 21 completed with `adreno_keep=1`. `gpu=1` uses the automatic skip
mask (10–12), with no pause or watch, and keeps the GPU for Darwin.

Stage private files from `firmware/nabu/fw/` into `/fw/` in the small image:
`a640_gmu.bin`, `a630_sqe.fw`, `a640_zap.mdt` and every loadable `a640_zap.bNN` named by
its MDT program headers. The inspected image has three headers; entry 2 is relocatable
at ELF address `0x5000`, file/memory size `0x7b0`, rounded PAS span `0x1000`.
Entries 0/1 are metadata/hashes, not payload; `.b00` and `.b01` are not copied into GPU
reserved memory. `.elf` is not used. The loader checks each payload file's exact length,
bounds, overlaps, relocation and BSS before taking ownership. The DTS ZAP reservation is
`0x98f15000/0x2000`, `no-map`; PAS ID is 13. The firmware stays gitignored and private.

Step 19 probes SCM itself even with 11/12 skipped. The normal SMC64 trace is:

| Purpose | fn | x1 (arginfo) | x2, x3, x4 |
|---|---|---|---|
| Detect SMC64 | `0xc2000601` | `1` | `0x02000601, 0, 0` |
| PAS availability (four calls) | `0x42000601` | `1` | `0x02000201`, `0x02000202`, `0x02000205`, `0x02000206` respectively; x3/x4 zero |
| INIT_IMAGE | `0x42000201` | `0x82` | `0xd, metadata_PA, 0` |
| MEM_SETUP (relocatable) | `0x42000202` | `3` | `0xd, 0x98f15000, 0x1000` for the supplied MDT |
| AUTH_AND_RESET | `0x42000205` | `1` | `0xd, 0, 0` |
| Teardown only, after this kernel initialized PAS | `0x42000206` | `1` | `0xd, 0, 0` |

The convention probe must return x0=0/x1=1. If it does not, the driver tries
`0x82000601` (FAST SMC32), then uses `0x02000601` for queries and `0x020002NN`
for PAS if SMC32 succeeds. Both probes failing prints `SCM legacy/unknown
convention (Linux legacy fallback)` and FAILS; this ARM64 loader does not issue
legacy buffer-protocol calls. INFO_IS_CALL_AVAIL is service **6**, not `0x42000101`
(which denotes BOOT service 1). Availability must return x0=0/x1=1 for the three
load functions; shutdown availability is diagnostic. The selected convention is
printed as `A640 SCM convention SMC64` or `SMC32`.

Expect `A640 PAS_SHUTDOWN skipped: no ZAP loaded by this kernel` before INIT_IMAGE.
Metadata logs its physical address, byte length, contiguous allocation and cache
flush to PoC. It comes from kernel-owned RAM, not the GPU no-map carveout; physical
continuity and SMC32 addressability are checked. Cache flushing cannot establish
hypervisor sharing permission: a successful INIT_IMAGE is the evidence that TZ
accepted this buffer. The reserved payload mapping is write-combining, with a
system barrier before AUTH_AND_RESET; no cached alias is created by the loader.
The ELF base `0x5000` relocates to `0x98f15000`, within the `0x2000` reservation.

Every physical SMC prints `SMC before fn=... x1=... x2=... x3=... x4=... x5=...
x6=... x7=... IRQ=enabled` and `SMC after fn=... x0=... x1=... x2=... x3=...
x6=... elapsed_us=...`. Successful PAS calls require x0=0/x1=0; x2/x3 are logged
without imposing invented expected values. Each logical call also prints
`TrustZone returns ..., answer ..., total_us=...`.

INTERRUPTED (x0=1) resumes with fn=1, the original arguments and returned x6 token.
Raw busy (-12, before errno remapping) retries the active request after 30 ms, at
most 20 retries. WAITQ_SLEEP (x0=2) supplies queue x1 and call context x2. Bring-up
polls `0xc2002403` (GET_WQ_CTX) for a matching wake-one/wake-all event, then issues
`0x42002402` (WAITQ_RESUME), arginfo=1, x2=call context. It never blindly reissues
PAS after WAITQ_SLEEP. Unsupported events/errors fail closed. All nested calls
share a 256-instruction / 2-second budget; failure logs `SCM FAILED` and suppresses
further PAS teardown on an unresolved context. IRQ state is restored afterward.
**This bounds returned continuations/retries, not a nonreturning SMC instruction.**
If firmware never returns, only the `SMC before` line can print; software on that
thread cannot enforce a deadline inside EL3/hypervisor execution.

After authentication expect `TRUSTZONE HAS AUTHENTICATED AND STARTED THE A640 ZAP
SHADER` and step 19 `done`; step 20 should again print `THE 3D CORE TAKES COMMANDS`.
Step 21 uses ring `CP_SET_SECURE_MODE(0)` with the authenticated ZAP, then checks
the write/fence retirements. The known no-ZAP register write is not used on this route.

Transport behavior follows [Linux qcom_scm-smc.c](https://github.com/torvalds/linux/blob/master/drivers/firmware/qcom/qcom_scm-smc.c),
convention probing follows [qcom_scm.c](https://github.com/torvalds/linux/blob/master/drivers/firmware/qcom/qcom_scm.c),
and relocation follows [qcom_mdt_load](https://github.com/torvalds/linux/blob/v6.12/drivers/soc/qcom/mdt_loader.c).

Every executed step prints `adreno: step N: ...` before its accesses, and finishes with
`adreno: step N (description): done` or `FAILED; the steps after it are not attempted`.
A trap/hypervisor reset can prevent the completion line: the last announcement/access then identifies the boundary.

| N | What success establishes / logs | Failure evidence |
|---|---|---|
| 1 | GCC GPU clock/vote values and command-db `gfx.lvl`, `cx.lvl`, `mx.lvl` addresses/levels | Missing resource is logged; this read-only survey does not fail on absence (17 does) |
| 2 | Word at QFPROM + `0x4130`, bits 31:29; bin 0/1, active count and maximum; both default to 257 MHz | Unsupported bin stops; no gaming/raw-byte fuse accesses |
| 3 | GCC register clock responds; reads SM8150 GPUCC including clamp at `0x1508` | Register clock stays off; no SC7280 hub/CB/SMMU-vote accesses |
| 4 | `CX is on` (or stays on after stale-state cleanup) | Hardware-owned collapse switch, CX timeout, or unexpectedly live GX |
| 5 | GPLL vote at `0x52004`, GMU source configured for 200 MHz and branch checks pass | RCG update/branch timeout; explicitly says debug mux is unverified and measurement skipped |
| 6 | GMU registers, moving always-on counter and GBIF values | Counter does not advance; no invented cx_misc address is read |
| 7 | RSC state, program and TCS status read at GMU + `0x23000` | CX/clock prerequisite failure; this is a survey |
| 8 | SMMU IDs, page/context counts, initial stream table and CB kinds | Calculated register window differs from DTS `0x10000`; stops before more reads |
| 9 | Reads context 0 SCTLR/TTBR/TCR/fault state | Layout or CX prerequisite failure; this does not claim context ownership |
| 10 | Two DTCM words round-trip and originals restored; `TAKES WHAT IS WRITTEN` | Memory does not hold the words |
| 11 | Optional TrustZone/PAS capability survey | Call return/answer printed; optional for this milestone |
| 12 | Optional profile zap-header signature acceptance | Header shape or TrustZone rejection; optional for this milestone |
| 13 | Profile GMU file/framing; cache backing at `0x4000+0x3c000`, `0x44000+0x3c000`, dummy/log/HFI; logs SID 5 / mask `0x400`, selected match and exclusive context, checked SMMU readback | Bad/truncated block, allocation/layout failure, overlapping GMU match, no exclusive context or refused SMMU writes |
| 14 | TCM readback, external block copies; `THE GMU'S FIRMWARE IS LOADED` and core/power/HFI versions | Unmapped block or TCM mismatch |
| 15 | A640 RSC/PDC/TCS programming/readback, boot version/mask/expected result; `THE GMU'S FIRMWARE RUNS` | Sequencer/TCS mismatch, wake failure, SMMU fault or boot-result timeout; post-mortem excludes A660 private state address |
| 16 | HFI status bit 0, version; `THE GMU'S MESSAGE QUEUES ARE UP` | Queue-ready timeout or SMMU fault; readiness alone is not a message ACK |
| 17 | Accepts speed/BW tables, core-fw-start, start, frequency vote; OOB power grant and GX status, core registers; `THE 3D CORE HAS POWER AND ANSWERS` | Missing ARC rail/level, unchecked fuse, HFI rejection/timeout, absent GX grant or power/clock-off bits, SMMU fault |

| 18 | A630 SQE version accepted, ring/SQE/scratch mapped; GPU SID 0 mask `0x401` gets an exclusive match/context 0, preserving the running GMU | Old/truncated SQE, ambiguous stream overlap/shared context, SMMU write rejection/fault |
| 19 | `TRUSTZONE HAS AUTHENTICATED AND STARTED THE A640 ZAP SHADER` | Invalid MDT/split file, unavailable SCM/PAS, failed INIT_IMAGE, MEM_SETUP or AUTH_AND_RESET; no presumed authentication |
| 20 | A640 HWCG, a630 protect, UCHE/GBIF/UBWC values, SQE/ring readback; ME_INIT drains; `THE 3D CORE TAKES COMMANDS` | Register mismatch, SQE fault, SMMU refusal, ring/idle timeout |
| 21 | Leaves secure mode; each `A640 retire n/64` reports matching write and fence, equal RPTR/WPTR; `A640 CP PASS: 64 NOP + memory write + fence retirements; scratch guards intact` | Stale/missing fence, wrong write, guard corruption, SMMU fault or stalled ring |

Full success includes `adreno: step 21 (the 3D core's first commands): done`, followed by
watch lines and orderly teardown. Each fence starts cleared; its sequence must match the
current submission. A drained ring alone does not pass. There is no rendered frame yet.

Step 20 uses A640 HWCG with GMU CGC `0x20202`, SP clock gated during table programming,
and a630's 32 protection entries (`CP_PROTECT_CNTL=0xb`, final infinite range).
GMEM is `0x100000–0x1fffff`, GBIF QoS stays 3, FIFO is `0x00180000`, pool 128;
RB/TPL1/SP/UCHE/RBBM NC values are `0x14/0x4/0x4/0x400000/0` (HBB 15).
It does not program LPAC, expanded APRIV or A660 chicken/dualQ settings. SQE validation
follows Linux's version check after skipping the file's first dword: version >= `0x190`,
or patched low nibble `0xa` with patch nibble >= 1. The supplied SQE passes this host check.
The ring retains disabled hardware RPTR writeback; MMIO RPTR is checked instead.

For reference, the core sequence and SQE check follow
[Linux v6.12 a6xx_gpu.c](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_gpu.c),
and tables follow [the A640 catalog](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_catalog.c).

If PAS authentication fails, the log names the stage, SCM return and PAS answer, says
`authentication NOT confirmed`, and step 19 ends FAILED. Nothing automatically bypasses
that failure. An explicit, separate no-ZAP experiment is:

```text
adreno=21 adreno_skip=0x1800 adreno_zap=0
```

This skips all PAS operations in step 19; step 21 writes `RBBM_SECVID_TRUST_CNTL=0`
instead of issuing `CP_SET_SECURE_MODE`. It can trap/reset on a tablet whose secure world
requires ZAP; the announcement before the write identifies that boundary. A successful
no-ZAP run proves only that route, not PAS authentication. In
[Linux v6.12's secure-mode branch](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_gpu.c#L1068),
a successful ZAP load uses `CP_SET_SECURE_MODE(0)`; only absent ZAP (`-ENODEV`) uses
`RBBM_SECVID_TRUST_CNTL=0`. Other load/authentication errors stop Linux initialization.

Host coverage is in [adreno_test.c](../workbench/adreno_test.c): malformed/truncated MDT,
multiple segments, relocation, fixed images, BSS, overlap/overflow/carveout bounds, SQE
version boundaries, and stream ownership including the observed GMU in match 0.
It runs via [workbench/run.sh](../workbench/run.sh), alongside board/MDT checks. Host tests
cannot establish TrustZone permissions or actual CP/fence execution.

The supplied block firmware was inspected locally: length 37680, core `0x20000105`, power
`0x20000012`, HFI `0x20000001`; DTCM blocks at `0x40000` and `0x43fe0`, external data at
`0x4000` and `0x57000`, no allocation request records. The core version selects exact
`0xbabeface` completion (`<= 0x20010004`), rather than the later `(result & 0x1ff) == 0x100`.
That old success cookie must not be treated as the later firmware's error bits.

Remaining verification and limitations:

- The command database at `0x85f20000/0x20000` is from upstream, not the dump. Confirm against
  IMEM discovery at `0x0c3f000c`. ARC addresses/index arrays and MX dependencies are read at runtime.
  The GMU CX vote uses MIN_SVS (48), also specified by upstream SM8150 at 200 MHz; its
  actual index and dependency still require runtime confirmation.
- The HFI bandwidth table deliberately uses [Linux v6.12's A640 reference values](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_hfi.c#L328):
  DDR addresses `{0x50000,0x5003c,0x5000c}`, wait 1, one all-`0x40000000` off row;
  CNOC `{0x50034,0x5007c,0x5004c}`, wait 1, off `{0x40000000,0,0x40000000}`,
  on `{0x60000001,0x20000001,0x60000001}`. These are **UNVERIFIED on Nabu**;
  the DTS KB/s bus indices cannot be inserted directly. There is no bandwidth scaling yet.
- RSC/PDC programs, register offsets and TCS resources `{0x30010,0x30000,0x30090}` follow
  [Linux's sequence](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L499);
  resource `0x30090` and derived RSC base `0x02c8d000` need confirmation on Nabu.
- SM8150 GPLL vote, clock offsets/source selection follow upstream clock drivers. Debug mux values
  are unknown, so 200 MHz GMU and 257 MHz GX are requested values, not measured frequencies.
- The supplied tablet run demonstrated GMU SID 5 at match 0/context 1. Step 18 therefore selects
  another free/exact GPU match instead of overwriting match 0. Secure SIDs and GMU SID 4 stay
  untouched; overlapping masks or another stream sharing context 0 stop core initialization.
- The supplied g5 log establishes authenticated ZAP/core startup and CP retirements.
  The new handoff, 2D presenter and native Metal stages still require tablet validation.
