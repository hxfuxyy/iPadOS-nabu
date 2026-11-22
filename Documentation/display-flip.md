# Experimental Nabu DPU page flip

`fb_flip=1` enables an experimental direct scanout path for the existing
1600×2560, BGRA, stride-6400, single full-panel swap. `fb_flip=0` is the default.
There is no GPU copy for accepted flips. A refused flip tries the existing A640
copy even if `gpu_present` was not set; CPU composition remains the last fallback
for unsupported layers, scaling, recording, dimming or an unavailable GPU.

The tablet discovery log shows SSPP0/1 and LM0/1 on CTL0, with INTF1/2
active and MDP fetches translated through apps-SMMU CB2. The CB2 walker and
identity mapping path have been checked on the host. Panel timing is unchanged.

## Sources and address conventions

Register definitions refer to Linux v6.12:

- [dpu_hw_sspp.c](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_sspp.c): source geometry, addresses, stride, format and unpack; address setup.
- [dpu_hw_ctl.c](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_ctl.c): layer routing, SSPP flush bits and flush trigger.
- [dpu_hw_intf.c](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_intf.c): video timing engine, frame/line counters and status.
- [SM8150 catalogue](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_5_0_sm8150.h): DPU 5.0 block layout.
- [arm-smmu.h](https://github.com/torvalds/linux/blob/v6.12/drivers/iommu/arm/arm-smmu/arm-smmu.h): SMR/S2CR and global control semantics.

These are offline source references; no network fetch was made. Block bases and
SID/mask were cross-checked against the existing host's saved Nabu Android tree
(`the tablet’s local vendor device tree`, `mdss_mdp` and `apps_smmu`).
The repository's [soc.dtsi](../devices/nabu/soc.dtsi) supplies INTF1, the
display clocks, MDSS and the apps SMMU base. Nabu uses dual-DSI video scanout
and omits the `display-scan` feature. Flip discovery checks the display clocks
directly. Its INTF reads are independent of the framebuffer's `fb_scan` copy
scheduler.

Linux catalogue offsets are relative to MDP at `0x0ae01000`. This implementation
uses MDSS at `0x0ae00000`, so its block offsets include that extra `0x1000`:

| Block | MDSS-relative offsets |
| --- | --- |
| VIG0..3 | `0x5000, 0x7000, 0x9000, 0xb000` |
| DMA0..3 | `0x25000, 0x27000, 0x29000, 0x2b000` |
| CTL0..5 | `0x2000 + 0x200*n` |
| LM0..5 | `0x45000 + 0x1000*n` |
| INTF1, INTF2 | `0x6b800, 0x6c000` |

`display_probe=1` runs DPU discovery at boot. Otherwise it runs on the first
eligible `fb_flip=1` present. A failed discovery logs the board, clock, mapping
or register check and is cached for the boot. The probe logs all eight SSPPs
(SRC0..3, source/image/output geometry,
XY, stride, format, unpack, op mode, security), six CTLs (TOP, FLUSH, INTF_ACTIVE and all
mixer route/extension registers), mixer sizes, both DSI interfaces (timing,
status and frame/line counters), and apps-SMMU global IDs/control plus overlapping
MDP SMRs/S2CRs. Discovery reads the SMMU unless `fb_flip_map=1` authorizes
installing missing mappings. Existing display clock setup can enable GCC DISP
AHB and DISPCC MDSS AHB.

## Eligibility and memory

The Nabu DT assigns the display apps-SMMU stream group `SID=0x800, mask=0x420`:
`0x800, 0x820, 0xc00, 0xc20`, through apps SMMU at `0x15000000`. This is separate
from the GPU SMMU at `0x02ca0000`; a GPU IOVA cannot be used as a DPU address.

All four SIDs must resolve to bypass or share the same stage-1 CB2 route.
Discovery logs the CB2 registers and walks the firmware's 4 KiB tables through
read-only normal-memory mappings. CB2 qualifies when every reserved pool
range is identity-mapped and readable. Queueing rechecks the stream and context
registers and bounds translated flip addresses to a checked pool buffer. This
assumes the firmware leaves the tables in place during scanout.

`fb_flip_map=1` permits identity entries for missing pool ranges, with read-only
device access and memory attributes from the boot mapping. Preflight refuses
conflicting descriptors. Installation writes only zero slots, logs each
descriptor and uses CB2 TLBIALL and TLBSYNC before rechecking the pool. Published
entries and their wired tables live for the boot, including earlier successful
writes if installation later fails. A failed install or sync leaves copy fallback
active.

With `fb_flip=1`, IOSurface reserves up to five full-panel BGRA buffers at startup with
`kIOMemoryPhysicallyContiguous | kIOMemoryKernelUserShared`, `kernel_task`, with a
32-bit physical mask. Each buffer includes the shared-state page and the pixels.
Full-panel requests that cannot borrow from the pool use ordinary allocation
and the copy path. The presenter requires a pool loan and checks the actual
**unmapped physical segment**, length, alignment, offset and 32-bit end address.
Wrapped client memory is refused. CoreAnimation supplies its normal rotating
surfaces.

Discovery accepts one or two rect0 pipes, one or two mixers,
**one CTL shared by the split halves** with INTF_ACTIVE exactly INTF1+INTF2,
both video interfaces enabled, DPU 5.0,
linear 32-bit RGB and the existing full-panel stride/geometry. It preserves the
firmware's raw channel unpack and mixer state, matching the bytes used by the
old boot-buffer copy. Mixers normally use the base stage. The captured nabu
split signature also permits LM0/1 route selectors of 5, with both SSPPs
using image size zero and op mode `0x80000000`. UBWC/YUV, secure, rotated, scaled, extension/multirect,
DMA2/3 routing, independent CTLs, extra layers and unknown layouts fall back.
The visible source windows must cover both panel halves. Every transaction
rechecks a snapshot of routing, source configuration, mixer size and INTF timing,
plus the expected current source addresses and an idle flush register.

## Exact register writes

For each active pipe `p`, write **only**:

1. `MDSS + sspp[p] + 0x014` (`SSPP_SRC0_ADDR`) = physical address of the surface's
   pixel start plus the firmware's original displacement from `0x9c000000`.
   Displacements accepted are 0 or 3200 bytes (800 pixels); source XY is retained.
   All pipe shadows are populated before any flush. Other address planes,
   stride, format, scaling, routing and timing remain untouched.
2. After `dsb sy`, write `MDSS + active_ctl + 0x018` (`CTL_FLUSH`) with the OR of
   the active SSPP bits: VIG0/1/2/3 = 0/1/2/18; DMA0/1/2/3 = 11/12/24/25.
   DMA2/3 bits are tested helpers, but their routing is currently refused.
   A second `dsb sy` completes the store. Only one CTL is supported so both
   halves share the same flush/latch. There is no `CTL_START` in video mode.

The restore writes exactly the same registers and flush mask, with
`0x9c000000 + displacement` as the address. There are no interrupt-enable,
interrupt-clear, format, stride, mixer, timing or address-high writes in a flip or restore.
Addresses extending above 32 bits are refused, never truncated.

These writes depend on the firmware layout and display SMMU checks above.
Hardware must
confirm that this CTL consumes the address shadows at the video boundary and
that FLUSH readback clears as expected.

## Producer exclusion and retirement

The presenter first uses `MiniIOSurfaceDrawn`, then takes the GPU lock, retains
and marks the pending surface with a strict `scanoutReading` count, and rechecks
the latest producer fence with `gpuWait`. This closes the gap where a newer
producer could have been submitted during the first wait. A GPU fault/not-ready
result is refused. CPU-written surfaces are cleaned before DPU submission.

GPU submission waits for DPU readers and **returns busy** if they persist; its
legacy 30 ms reader timeout cannot allow a write into scanout. This strict check
is immediately before ring submission, after any fairness wait that dropped the
GPU lock. The front remains retained/excluded during idle and repeated swaps.
After a flush is observed consumed, both INTF frame counters must cross two
boundaries before releasing the previous front. Unsigned counter arithmetic
handles wrap. This conservative retirement adds roughly two refresh periods;
it is not an optimized 120-fps interrupt-driven presenter.

A 100 ms latch timeout disables further new flips. Both possibly fetched buffers
remain retained and excluded until the transaction and a subsequent boot-buffer
restore are confirmed retired. An unconfirmed restore drops swaps and forbids
copy fallback; there is no unsafe timeout release. Normal composition fallback
and display-power callbacks restore/drain before proceeding. The framebuffer
serializes flip/restore operations with its existing display mutex.

## Host validation and remaining device checks

`python3 workbench/fb_flip_test.py` compiles the production register/discovery
code with fake MMIO and the production lifetime code with fake GPU fences.
It covers split addresses, all flush bit mappings, 32-bit bounds, bypass versus
translation/fault/duplicate matches, CB2 mapping and sync, 39/48-bit stage-1 walks,
unsupported topology/UBWC, flush consumption,
both-link retirement, counter wrap, restore, three-buffer rotation, repeated
fronts, producer refusal, latch timeout and retained-buffer quarantine. It also
checks startup diagnostic values and suppression, silent pool exhaustion and
restore before copying an ordinary surface. It
executes the GPU submit reader-wait loop and final write guard, confirming
that timeout and the GPU-copy reader exemption cannot bypass a DPU reader.
`workbench/run.sh` includes this test. Existing GPU-copy, framebuffer alpha,
sleep/wake display-link and boot-argument tests remain applicable.

Before treating flips as working on hardware, inspect `display_probe=1` output
and the once-only `fb_flip:` decisions. Confirm active CTL/mixer/pipe identity,
source format/window and physical fetch addresses, display SMMU translations, both
counters advancing, FLUSH consumption at vblank, absence of SMMU faults/tearing,
rotation through at least three surfaces, unsupported-swap restore, idle reuse,
sleep/wake and shutdown/return to firmware. None of those device checks was run
for this change.
