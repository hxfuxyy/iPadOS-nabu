# A640 GMEM enablement

`kA640Profile.tiledRendering` is enabled. `metal_gmem=1` still enables the existing
per-pass GMEM policy, and `metal_gmem_binning=1` requests visibility binning.
`metal_a640_sysmem=1` overrides both on A640 at device open; A635 is unaffected.

`metal_a640_fetch_sysmem=1` enables an A640-only experiment for fullscreen
passes that fetch colour 0 and an RGBA16Float or R32Float colour 1. It selects
the sysmem recording when the final GMEM grid has at least 32 bins and draws
times bins reaches 3500. The pass trace reports the draw and bin counts used
for that decision. The policy is opt-in pending pixel and timing comparisons
on A640.
No device testing or commits were performed.

## Facts and sources

Mesa references below are to the local **25.0.7** checkout at
`$XNUDEPS/build/mesa/mesa-25.0.7/`.
Paths in the source column are relative to that directory unless marked plugin
or repository. The modified profile is `include/hakios-metal/device_profile.hpp`.

| A640 field / derived value | Value | Source |
| --- | --- | --- |
| chip ID | `0x06040001` | Existing plugin `device_profile.hpp:27`; repository `drivers/board/adreno_a640.h` |
| instruction cache | 64 units | `src/freedreno/common/freedreno_devices.py:379` (Mesa marks this TODO) |
| fibers per SP | 8192 | `freedreno_devices.py:615` |
| LPAC / cubic | false / false | Existing plugin profile; gen2 lacks gen4's LPAC/cubic features, `freedreno_devices.py:377-386,408-444` |
| tiled rendering | true | Plugin policy, `device_profile.hpp:27`; implemented colour-only path |
| GMEM size | `0x100000` (1 MiB) | Existing plugin profile; repository `devices/nabu/board.dts:20` (`gmem-kb=1024`) |
| physical GMEM base for TP fetch | `0x100000` | Existing plugin profile; repository `drivers/board/adreno_a640.h:12`, `drivers/board/adreno.c:3764-3768` |
| CCUs | 2 | `freedreno_devices.py:609` |
| per-CCU bypass depth / colour cache | `0x10000` / `0x10000` bytes | `freedreno_devices.py:337-338` (inputs to the stored offsets) |
| GMEM colour cache fraction | QUARTER, enum 2 | `freedreno_devices.py:339`; cache divisor is `1 << 2` |
| GMEM colour CCU offset | `0xf8000` | `src/freedreno/vulkan/tu_device.cc:1410-1441`: `0x100000 - 2 * 0x10000 / 4` |
| GMEM depth CCU offset | 0 | `src/freedreno/vulkan/tu_cmd_buffer.cc:311-312`; tiled depth/stencil remains refused |
| bypass colour / depth CCU offsets | `0x20000` / 0 | `tu_device.cc:1410-1421` |
| depth cache size / bypass colour cache size | FULL / FULL | `tu_cmd_buffer.cc:350-359`; same encoding as A635 |
| GMEM / bypass `RB_CCU_CNTL` | `0x7c400000` / `0x10000000` | Derived by plugin `profileCcuCntl` from the above; write follows WFI |
| tile alignment W × H | 32 × 16 pixels | `freedreno_devices.py:610-611` |
| tile maximum W × H | 1024 × 1008 pixels | `freedreno_devices.py:140-143` |
| event-blit GMEM granule W × H | 16 × 4 pixels | `freedreno_devices.py:150` |
| attachment base alignment | `0x4000` bytes | Existing plugin `src/render.cpp` (`gmemPlan` / `gmemShare`), unchanged |
| VSC pipes | 32 | `freedreno_devices.py:612` |
| VSC draw / primitive pitch | `0x4000` / `0x20000` bytes per pipe | Existing plugin `render.hpp` VSC allocation policy, moved to `DeviceProfile`; these are allocation choices, not chip limits |
| VSC sizes page / total allocation | `0x1000` / `0x481000` bytes | Plugin `render.hpp` `kVscSizesBytes` / `vscBytes()` |
| `has_cp_reg_write` | true | `freedreno_devices.py:328` (base inherited by A640) |
| `concurrent_resolve` | false | Absent from A640 base/gen2; default zero in `src/freedreno/common/freedreno_dev_info.h:89`; matches existing A635 policy |
| `has_gmem_fast_clear` | true | `freedreno_devices.py:330` |
| `has_z24uint_s8uint` | true | `freedreno_devices.py:381`; recorded capability, no new tiled depth/stencil support |

All A640 magic values now live in `DeviceProfile::magic`. From
`freedreno_devices.py:618-632`:

| Register | Value |
| --- | --- |
| PC_POWER_CNTL (also VFD_POWER_CNTL) | `0x1` |
| TPL1_DBG_ECO_CNTL | `0x8000` |
| GRAS_DBG_ECO_CNTL | `0x0` |
| SP_CHICKEN_BITS | `0x420` |
| UCHE_CLIENT_PF | `0x4` |
| PC_MODE_CNTL | `0x1f` |
| SP_DBG_ECO_CNTL | `0x0` |
| RB_DBG_ECO_CNTL (also Mesa's blit value) | `0x04100000` |
| HLSQ_DBG_ECO_CNTL | `0x0` |
| RB_UNKNOWN_8E01 | `0x1` |
| VPC_DBG_ECO_CNTL | `0x02000000` |
| UCHE_UNKNOWN_0E12 | `0x1` |

## Addressing and command programming

MRT and event-blit bases remain **relative** attachment offsets. Texture fetch
addresses add the profile's physical base, as in Mesa `fd6_gmem.cc:404` and
`tu_cmd_buffer.cc:1946`. CCU offsets are relative too. The fake checks both address
spaces and bounds loads, clears, stores and draw bins below the colour cache.

The kernel already programs UCHE's GMEM min/max to `0x100000..0x1fffff`
(repository `drivers/board/adreno.c:2996-3005`). This plugin does not write those
privileged range registers, nor introduce separate SP/TP range writes. SP/TP uses
the physical address in each GMEM texture descriptor. Kernel range setup must
continue to agree with this profile.

A640 uses `CP_REG_WRITE` with `TRACK_RENDER_CNTL` for `RB_RENDER_CNTL`.
The render-mode guard excludes those draw-body writes during the binning pass,
which has its own tracked BINNING value. This follows
`tu_cmd_buffer.cc:638-690` and `fd6_gmem.cc:542-550`;
`adreno_pm4.xml:1948-2008,2101-2145` defines the packets. A635 keeps its original
type-4 writes and all its original sizes, layouts and command choices.

## Validation and tablet handoff

The host tests exercise a 1600×2560 coordinate pattern through every tile's load
and store, with and without binning, including framebuffer fetch. They check the
physical fetch base, CCU literals and WFI ordering, VSC allocation, tile counts,
full stored coverage and the sysmem override. Mutation tests reject a wrong CCU
shape, missing WFI, wrong physical fetch base and blit base in the colour cache.
The existing A635 command-word expectations remain in the full suite.

Use `metal_gmem=1 metal_gmem_binning=1 metal_fps=passes`. Device open should report
`profile A640, sysmem/GMEM`; this only proves capability, not that a pass chose it.
The per-pass proof is `in GMEM (N tiles)` with N greater than zero, alongside its
GPU time. `in sysmem (reason)` explains policy/refusal. The existing tuner can
choose sysmem for a pass even with both GMEM boot arguments. Summary timing also
reports the GMEM pass/tile totals.

Watch for a frozen frame/backboardd, submission/fence timeouts, GPU faults or
resets, missing tiles, stripes at tile boundaries, wrong blur colours, or
intermittently missing geometry with binning. Compare with
`metal_a640_sysmem=1`, then GMEM without binning, to isolate failures. Overflow
still disables binning on subsequent submissions. The fake does not rasterize
or execute shaders, model cache timing, or prove firmware behavior. No frame-time
improvement or 120 fps is established until the tablet is measured. Mesa's
instruction-cache size remains marked TODO; the memory/base values come from the
existing board/kernel contract rather than a new hardware measurement.

Validation on this host:

- `make test`: 296 tests in the default A635 process, then 3 runtime-profile tests
  in the A640 process; zero failed checks. The host Mesa build is absent, so tests
  requiring that build retain their explicit skips.
- Darwin build: `make ios MESA=1 IOS_ARCH=arm64e` against the existing cross-built
  Mesa archives, then the bundle link from `darwin/userland/metal.sh` (the Metal
  build helper), succeeded. Output: `out/ios/HakiosMetal`, Mach-O arm64e bundle.
  Used `SDK=$XNUDEPS/sdk/iPhoneOS16.5.xnu.sdk` and
  `XNUDEPS=$XNUDEPS`. No rebuilding external Mesa sources,
  PAC stripping, signing, deployment or tablet execution was performed.
- Repository `workbench/run.sh` was also run. It reports failures outside this
  plugin: presenter test's unused `IOLog` under `-Werror`; stale generated global
  boot-args reference (which also needs this new argument); APFS multiprocessing
  denied by the sandbox; QMI LeakSanitizer failing under ptrace. QEMU/aarch64 runs
  are skipped because the tools are absent. These are not repaired here because
  the requested write scope is this plugin and its docs.

## Tablet-driven policy and tile tuning (2026-11-17)

This follow-up reviews and finishes the interrupted working-tree changes. Its
only source of tablet timing is the supplied `codex/m20-metal.log` (427 lines,
675 MHz); no device was accessed and nothing was committed. The changes are in
`src/render.cpp`, `src/command.cpp`, `plugin/HakiosMetalCA.m`, and
`tests/render_test.cpp`, plus this report. Unrelated working-tree edits are left
alone.

### Changes and their limits

- **A640 records both paths for every eligible pass.** At close, actual draw and
  framebuffer-fetch counts choose the recording, rather than the predecessor's
  count or a timing-tuner probe. One or two draws always choose sysmem, even
  with framebuffer fetch, `metal_gmem_draws=0`, or tuning enabled. Above that,
  the explicit draw threshold and existing fetch weight still apply: fetching
  draws weigh eight extra, and any fetch reaches the threshold. Keeping both
  paths for stable passes too makes the first unexpectedly light frame safe;
  `kGmemAlwaysDual` is effectively the A640 default. A635 retains its history,
  tuner and single-recording fast path.
- **A640 uses the most recent actual touched mask.** A pass that grows beyond
  its predicted mask falls back to its complete sysmem recording, without
  splitting or losing earlier draws. Its complete mask is recorded for the
  next like pass, including after that fallback. Diagnostics say which
  attachment had no bin. Draw areas and touched masks continue accumulating
  after fallback. A narrowed pass can use fewer attachments immediately at
  close; its recorded bases and framebuffer-fetch pitch cannot move then, so
  the next like pass gets the fully repacked layout. Clears count as touches.
- **A640 searches legal bin widths up to 1024.** For each width it fits aligned
  attachment bases below `0xf8000`, and chooses the fewest whole-window tiles,
  preferring wider bins on ties. The final attachment receives all remaining
  room below the CCU. Untouched/unplanned attachments have zero bytes per pixel
  and zero share after `gmemShare`, with no loads or stores. Neither the physical
  GMEM base nor the CCU boundary changes. In particular, `0xf8000` was already
  16 KiB aligned: this is better packing, not newly discovered memory.

  For a 1600x2560 BGRA8 + RGBA16F + R32Float pass, host planning gives:

  | Touched mask | Previous measured tiles | New bins | New tiles |
  | --- | ---: | --- | ---: |
  | `0x7` | 80 | 96x640 | 68 |
  | `0x3` | 54 | 320x256 | 50 |
  | `0x1` | 18 | 864x288 | 18 |

  Forcing 1024-wide bins loses usable area to height alignment and edge tiles;
  the search includes that width but does not force it. A635's planner and
  command-word expectations remain unchanged.
- **Load/store rules are retained and extended.** Supported Clear values clear
  directly in GMEM; A640 now supports R32Float clear words as well as BGRA8 and
  RGBA16F. Clears cover the whole render window, since pixels outside the draw
  area must also be cleared. DontCare skips loading, except when a later store
  must preserve granule rows beyond an odd-height target. A640 can skip even
  that preservation load when the final store is DontCare. Store DontCare skips
  stores; continuation segments still preserve data when needed. The Objective-C
  bridge already converts memoryless MRT attachments to Store DontCare; this
  patch extends that rule to colour attachment zero, retaining the existing
  `metal_gmem_off=4096` diagnostic override. The host test exercises the resulting
  Store DontCare contract; it does not execute the Objective-C bridge.
- **The render area already reaches the GMEM encoder.** `closePass` calls
  `gmemTiles` with the union of viewport/scissor draw areas, unless a Clear or
  the whole-area diagnostic flag requires the whole window. A full-screen CA
  draw naturally makes that union full-screen. Tests verify a partial union,
  full-window clears, and rounded bottom rows. Visibility binning is still
  disabled for a shifted grid origin, preserving the existing correctness rule.
- **Mixed-size linear attachments are allowed on A640.** Metal's render window
  is the minimum attachment size, not the display size. Each attachment keeps
  its own pitch/base and must pass the existing event-blit granule/buffer bounds
  checks. A mixed-size edge must end on a 16x4 blit granule where the
  larger target has live border pixels; otherwise GMEM is refused. Compressed
  mismatched attachments remain refused. The test round-trips
  coordinate data through 1600x2560 plus 1664x2624 targets and verifies the larger
  target's border survives.

### Expected GPU effect, not measured results

The following are estimates, not a claim of achieving 7 ms or 120 fps. They
must not be added together: tile replay, attachment traffic, and load/store
savings overlap, and shader work is not proportional to tile count.

| Change | Expected effect per affected pass and reasoning |
| --- | --- |
| 1-2 draw sysmem guard | Largest likely saving: roughly 7-13 ms for the supplied 11-17 ms screen-sized GMEM cases **if** their sysmem cost resembles the logged 3.94 ms two-draw pass. These are different passes, so this is only a comparison scenario. The 48.61 ms oversized one-draw hitch should lose its 120-tile replay/load/store penalty; tens of ms are plausible, but its matching sysmem time is absent. |
| 80 to 68 tiles, mask `0x7` | 15% fewer body replays and per-tile sequences. For a 9-17 ms pass, a purely tile-proportional model saves 1.4-2.6 ms; shader/total pixel bandwidth components can make the saving smaller, and tile shape can affect caches. |
| 54 to 50 tiles, mask `0x3` | 7.4% fewer replays: about 0.6-1.2 ms under that same model for an 8-16 ms pass. Mask `0x1` remains 18 tiles: packing alone predicts about 0 ms there. |
| Refreshing an obsolete `0x7` guess | Can move subsequent `0x3` passes from 80 to 50 tiles, or `0x1` passes to 18. This removes 37.5% or 77.5% of replay sequences, not that fraction of total shader/pixel work. Removing an unused 4-byte mask avoids up to 32.8 MB of full-screen load+store traffic; removing both auxiliary targets avoids up to 98.3 MB if both were otherwise loaded and stored. As an illustrative bandwidth model at 8-16 GB/s these traffic terms are 2.0-4.1 ms and 6.1-12.3 ms respectively, not measured A640 bandwidth or guaranteed savings. Existing touch-based elision already avoids some of this traffic; the new benefit is earlier repacking and reliable history refresh. |
| Clear/DontCare and memoryless | A skipped full-screen 4-byte transfer is 16.4 MB (illustratively 1.0-2.0 ms at 8-16 GB/s); an 8-byte transfer is twice that. R32Float Clear removes a sysmem clear followed by tile reload, replacing it with GMEM clears. Already-elided transfers save another 0 ms. Colour zero's memoryless fix only helps passes actually using a memoryless colour zero. |
| Mixed sizes / 27 draws | Removing a size refusal can enable a qualifying mixed-size pass, but there is no matched timing pair to assign an ms gain. The supplied 26.38 ms pass was explicitly refused by `27 < metal_gmem_draws=56`, not by size, so it remains sysmem at that threshold. |

The full log already has the 1664x2624, 27-draw pass in GMEM at **12.66 ms in
18 tiles** (line 282), but also a **596.89 ms in 56 tiles** outlier (line 275).
Neither proves a repeatable mode comparison; shader/fetch work and frame state
can differ. No blanket threshold reduction or oversize promotion is justified
from these samples. `metal_gmem_draws=24` explicitly admits a 27-draw eligible
pass; tests verify that 56 rejects it and 24 admits it. A635 and the bridge's
56 default are unchanged. Heavy fetching or texture-heavy `0x1` passes already
at 18 tiles can remain above 7 ms: this patch cannot promise to fix their shader
or texture cost. The panel copy's additional 2.3 ms is outside this work. The final detailed
frame in the log totals 24.38 ms across 12 passes, with three large passes at
8.726, 8.520 and 6.793 ms: the budget applies to their sum, not just the slowest
pass. Bringing one pass below 7 ms alone would not achieve 120 fps.

The CPU tradeoff is deliberate: A640 now encodes a second body for every eligible
pass and searches layouts at open. Existing comments cite about 7.5 us per extra
draw on the phone, so 100 draws could add about 0.75 ms of encoding there; the
A640/tablet cost is unmeasured. The log's 25-41 us CPU encoding per draw and gaps
between commits mean this must be checked alongside GPU time. A future stable
pass fast path needs a way to retain the light-pass fallback without committing
prematurely to tile-only commands.

### Follow-up validation

Validation results are recorded below after the final source checks. The fake
checks command layout, bounds, load/clear/store behavior and data preservation;
it does not rasterize, execute shaders, estimate cache performance, or prove the
new tile shapes on hardware. Watch the same fault/hang and tile-edge symptoms as
above, plus CPU encoding time and alternating masks falling back to sysmem.
All A640 policy/layout/R32 changes are profile-gated; the memoryless colour-zero
bridge fix follows the pre-existing, device-independent MRT rule.

Final validation:

- `make check`: **301 tests, zero failed checks** in the default A635 process;
  **8 runtime-profile tests, zero failed checks** in the A640 process. Existing
  A635 command-word/layout checks pass. The five A640-specific tests return
  early in the A635 process and run in the A640 process. Coverage includes
  heavy/light/fetching transitions with tuning enabled, explicit 56/24 draw
  thresholds, all three MRT packings executed with visibility binning, mask
  growth fallback and refresh, no traffic for unused MRTs, Load/Clear/DontCare,
  Store DontCare, partial draw-area union, odd-height preservation, and mixed
  sizes including unsafe granule-edge refusals.
- The non-Mesa host build keeps its existing explicit skips for compiler/UBWC
  cases requiring Mesa. Both Objective-C plugin test invocations from `make
  check` explicitly skip because they require macOS. No device tests were run.
- `darwin/userland/metal.sh` was attempted with its output directory under this
  plugin. It stops at `mk-mesa.sh`: the configured Theos
  `sdks/iPhoneOS16.5.sdk` is absent. The installed SDK is instead
  `$XNUDEPS/sdk/iPhoneOS16.5.xnu.sdk`.
- Fallback `make ios MESA=1 IOS_ARCH=arm64e` with that SDK and
  `XNUDEPS=$XNUDEPS` succeeded against the existing
  cross-built Mesa archives. The bundle link copied from `metal.sh`, including
  its weak bridge symbols, then succeeded: `out/ios/HakiosMetal` is a Mach-O
  arm64e bundle. Mesa sources were not rebuilt, and the bundle was not PAC
  stripped, signed, deployed, or executed.
- `git diff --check -- components/metal/plugin` passes. No commits or edits
  outside this plugin were made by this follow-up (temporary logs/scripts are
  under `/tmp`). Repository-wide workbench checks are outside the requested
  plugin host suite and were not rerun for this follow-up.
