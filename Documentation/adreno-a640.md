# Adreno 640 on Nabu

The Xiaomi Pad 5's Adreno 640 is started by the kernel driver (`drivers/board/adreno.c`) and published to
iPadOS through the `HakiosGPU` IOKit service (`BoardGPU.cpp`). The Metal plug-in in
[components/metal/plugin](../components/metal/plugin/README.md) drives it from user space.

With `gpu=1` (packaged default) the driver runs the bring-up below with the read-only survey steps 10–12
skipped, no pauses and no watch, then keeps the GPU on for the system: it initialises the buffer, IOVA and
fence allocator and publishes the service and its user client.

## Firmware

Stage these private files from `firmware/nabu/fw/` into `/fw/` in the small image (they are never published):

- `a640_gmu.bin`: GMU firmware;
- `a630_sqe.fw`: command processor microcode (version ≥ `0x190`, or patched low nibble `0xa` with patch ≥ 1);
- `a640_zap.mdt` and every loadable `a640_zap.bNN` named by its program headers.

The ZAP image has three program headers; only entry 2 is payload (relocatable at ELF `0x5000`, size `0x7b0`,
PAS span `0x1000`). It relocates into the DTS reservation `0x98f15000/0x2000` (`no-map`), PAS ID 13. The loader
checks each segment's exact length, bounds, overlaps, relocation and BSS before use.

## Bring-up steps

Every step prints `adreno: step N: ...` before its register accesses and ends with `done` or
`FAILED; the steps after it are not attempted`. If a trap or hypervisor reset hides the completion line, the last
announcement identifies the boundary. For manual diagnostics use `adreno=N adreno_skip=MASK` (see the
[boot argument reference](boot-args.md)); `adreno_repeat=1..4096` repeats the final command test.

| N | Success establishes | Failure evidence |
|---|---|---|
| 1 | GCC GPU clock and vote values; command-db `gfx.lvl`, `cx.lvl`, `mx.lvl` | Missing resources are logged (read-only) |
| 2 | Speed bin from QFPROM + `0x4130` bits 31:29; both bins default to 257 MHz | Unsupported bin |
| 3 | GCC register clock responds; SM8150 GPUCC readable | Register clock stays off |
| 4 | `CX is on` | Hardware-owned collapse switch, CX timeout, unexpectedly live GX |
| 5 | GPLL vote at `0x52004`; GMU source at 200 MHz; branch checks | RCG update or branch timeout |
| 6 | GMU registers, advancing always-on counter, GBIF values | Counter does not advance |
| 7 | RSC state and TCS status at GMU + `0x23000` | CX or clock prerequisite failure |
| 8 | SMMU IDs, page and context counts, stream table | Register window differs from the DTS `0x10000` |
| 9 | Context 0 SCTLR/TTBR/TCR/fault state | Layout or CX prerequisite failure |
| 10 | DTCM round-trip (`TAKES WHAT IS WRITTEN`) | Memory does not hold the words |
| 11–12 | Optional TrustZone/PAS and ZAP-header surveys | Skipped by default |
| 13 | GMU firmware framing; cache backing; GMU SID 5 gets an exclusive SMMU match and context | Bad block, layout failure, overlapping match, refused SMMU writes |
| 14 | TCM readback; `THE GMU'S FIRMWARE IS LOADED` with core/power/HFI versions | Unmapped block or TCM mismatch |
| 15 | RSC/PDC/TCS programming; `THE GMU'S FIRMWARE RUNS` | Sequencer mismatch, wake failure, SMMU fault, boot timeout |
| 16 | HFI queues ready (`THE GMU'S MESSAGE QUEUES ARE UP`) | Queue-ready timeout or SMMU fault |
| 17 | Speed and bandwidth tables, core start, frequency vote, GX power grant (`THE 3D CORE HAS POWER AND ANSWERS`) | Missing ARC level, HFI rejection, absent GX grant |
| 18 | SQE accepted; ring, SQE and scratch mapped; GPU SID 0 gets its own SMMU match and context 0, leaving the GMU's match alone | Old SQE, ambiguous stream overlap, SMMU fault |
| 19 | `TRUSTZONE HAS AUTHENTICATED AND STARTED THE A640 ZAP SHADER` | Invalid MDT, SCM/PAS unavailable, INIT_IMAGE, MEM_SETUP or AUTH_AND_RESET failure |
| 20 | HWCG, protection table, UCHE/GBIF/UBWC; ME_INIT drains (`THE 3D CORE TAKES COMMANDS`) | Register mismatch, SQE fault, ring or idle timeout |
| 21 | `CP_SET_SECURE_MODE(0)`; 64 NOP + memory write + fence retirements with matching fences (`A640 CP PASS`) | Stale fence, wrong write, guard corruption, stalled ring |

Step 20 uses A640 HWCG with GMU CGC `0x20202` and the A630 protection table (32 entries,
`CP_PROTECT_CNTL=0xb`). GMEM is `0x100000–0x1fffff`; RB/TPL1/SP/UCHE/RBBM NC values are
`0x14/0x4/0x4/0x400000/0` (highest bank bit 15). LPAC, expanded APRIV and A660-only settings are not programmed.
The sequence follows [Linux a6xx_gpu.c](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_gpu.c)
and the [A6xx catalog](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/adreno/a6xx_catalog.c).

The GMU firmware's core version (`0x20000105`) selects the older `0xbabeface` boot-completion cookie rather than
the later `(result & 0x1ff) == 0x100` check.

## ZAP authentication (SCM/PAS)

Step 19 probes the secure-monitor calling convention itself:

| Purpose | fn | x1 | x2, x3, x4 |
|---|---|---|---|
| Detect SMC64 | `0xc2000601` | `1` | `0x02000601, 0, 0` |
| PAS availability (×4) | `0x42000601` | `1` | `0x02000201`, `0x02000202`, `0x02000205`, `0x02000206` |
| INIT_IMAGE | `0x42000201` | `0x82` | `0xd, metadata_PA, 0` |
| MEM_SETUP | `0x42000202` | `3` | `0xd, 0x98f15000, 0x1000` |
| AUTH_AND_RESET | `0x42000205` | `1` | `0xd, 0, 0` |
| Teardown (only after this kernel loaded PAS) | `0x42000206` | `1` | `0xd, 0, 0` |

If SMC64 detection fails, the driver tries FAST SMC32 (`0x82000601`); if both fail it stops, since the legacy
buffer protocol is not implemented. Metadata comes from contiguous kernel RAM flushed to PoC; the payload mapping
is write-combining with a barrier before AUTH_AND_RESET.

Every SMC logs its registers before and after. `INTERRUPTED` resumes with the returned token; busy retries after
30 ms (at most 20 times); `WAITQ_SLEEP` polls `GET_WQ_CTX` and issues `WAITQ_RESUME`. All nested calls share a
256-instruction / 2-second budget. This bounds retries, not an SMC that never returns. If authentication fails,
the log names the stage and step 19 fails; nothing bypasses it.

Transport and probing follow Linux's [qcom_scm-smc.c](https://github.com/torvalds/linux/blob/master/drivers/firmware/qcom/qcom_scm-smc.c)
and [qcom_scm.c](https://github.com/torvalds/linux/blob/master/drivers/firmware/qcom/qcom_scm.c); relocation follows
[mdt_loader.c](https://github.com/torvalds/linux/blob/v6.12/drivers/soc/qcom/mdt_loader.c).

## Presenting frames

**One hardware plane.** With `fb_single=1` (default) the display service publishes
`IOMFBNumLayers = { MaxNumLayers = 1, FullFrameRequired = 1 }` and `IOMFBRGBMultiPlaneSupportKey = false`, so
CoreAnimation flattens the scene with its own Metal renderer and submits one full-panel surface. QuartzCore's
`AppleDisplay` setup reads exactly these properties. If a multi-layer swap still arrives, the CPU fallback
composes the later BGRA layers as premultiplied source-over.

**Direct scanout.** With `fb_flip=1` (packaged default) full-panel BGRA surfaces are scanned out directly by the
DPU, without a copy. See [Display page flips](display-flip.md).

**GPU copy.** Otherwise, `gpu_present=1` copies the surface to scanout with the A6xx 2D `CP_BLIT` engine. Only
full-panel, single-plane BGRA surfaces qualify; scaling, overlays, software dimming and other layouts use the
CPU. The presenter returns after submission: one blit owns scanout at a time, the next scanout writer drains its
fence, and a 1 ms worker retires the source if swaps stop. A 2 s deadline stops the GPU on a hang before the CPU
fallback, and memory stays retained against late DMA. When the producer was the GPU, the 16 MB CPU cache clean
is skipped. This path is not synchronised to vblank and can tear.

`gpu_present_stats=1` reports average microseconds for drain, preparation, cache clean and submission every five
seconds. `gpu_fair_ms=N` throttles clients other than the window server between submissions, since the GPU has
one ring and no preemption.

## Metal profile

The Metal plug-in selects the A640 profile before creating a queue or compiler threads. Values follow
[Mesa 25.0.7's device table](https://raw.githubusercontent.com/chaotic-cx/mesa-mirror/mesa-25.0.7/src/freedreno/common/freedreno_devices.py):
no LPAC or cubic filtering, 64 instruction-preload units, 8192 fibers per SP, two CCUs and SPs, 32 KiB shared
memory and 1 MiB GMEM at `0x100000`. The chip identity is part of the compiled-stage cache key. Cubic filtering
is refused by name.

## Host tests

- [workbench/adreno_test.c](../workbench/adreno_test.c): MDT parsing (truncation, multiple segments, relocation,
  BSS, overlap and carveout bounds), SQE version boundaries and SMMU stream ownership.
- `python3 workbench/gpu_present_test.py`: the real presenter code with fake fences, memory and clock, plus
  CPU source-over composition.
- `make -C components/metal/plugin test`: the Metal core, PM4 packets and the A640 profile.

All run from [workbench/run.sh](../workbench/run.sh) or `make check`. Host tests cannot establish TrustZone
permissions or real command execution.

## Values not yet confirmed on hardware

- The command database at `0x85f20000/0x20000` comes from upstream Linux; ARC addresses and MX dependencies are
  read at run time.
- The HFI bandwidth table uses
  [Linux's A640 reference values](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_hfi.c#L328);
  there is no bandwidth scaling yet.
- RSC/PDC programs and TCS resources `{0x30010, 0x30000, 0x30090}` follow
  [Linux's sequence](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/msm/adreno/a6xx_gmu.c#L499);
  resource `0x30090` and the derived RSC base `0x02c8d000` are unconfirmed.
- Clock debug-mux values are unknown, so 200 MHz (GMU) and 257 MHz (GX) are requested, not measured, frequencies.
