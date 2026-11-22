# iPadOS 27.2 (24B119) injected hooks

All 18 failing expected addresses were retained Darwin 16.5 / 20F66 defaults in
`userland/userland/src/inject.c` and `inject_sb.c`. None reproduces as the intended
hook in the supplied iPhone 24B119 cache. The target methods/functions below were
looked up independently in both 24B119 caches; all 18 have the same address on
iPhone and iPad. The Metal global they depend on does differ.

`inj26.sh` copies those sources to `$OBJ/src` before compiling. Previously its
build table only adapted five SpringBoard hooks, and its product override only
adapted SplashBoard's snapshot format. The new substitutions and ABI flag are
inside the existing `case $BUILD/$PRODUCT in 24B119/iPad*)` override. The iPhone
branch and 16.5 defaults remain unchanged. The final column names the generated
source changed by that override, not a replacement of the shared source default.

| Hook | 24B119 symbol/method | Old expected (20F66) | iPhone 24B119 | iPad 24B119 | Generated source |
|---|---|---|---|---|---|
| begin_update | `CA::WindowServer::IOMFBDisplay::begin_update(CA::Render::Update*)` | `0x1882ddda4` | `0x1843472a0` | `0x1843472a0` | `inject.c` |
| finish_update | `CA::WindowServer::IOMFBDisplay::finish_update(CA::Render::Update*, unsigned, unsigned long long)` | `0x1882c8568` | `0x18435d61c` | `0x18435d61c` | `inject.c` |
| ignore_update_p | `CA::WindowServer::IOMFBDisplay::ignore_update_p(CA::Render::Update const*)` | `0x1882e0c90` | `0x184348d80` | `0x184348d80` | `inject.c` |
| is_ready | `CA::WindowServer::IOMFBDisplay::is_ready()` | `0x1882f0908` | `0x18430bc1c` | `0x18430bc1c` | `inject.c` |
| renderer | `CA::WindowServer::AccelServer::renderer()` | `0x1882e2548` | `0x184301bb4` | `0x184301bb4` | `inject.c` |
| render_update | `CA::WindowServer::AccelServer::render_update(CA::Render::Update*, unsigned&)` | `0x18835770c` | `0x1843442ec` | `0x1843442ec` | `inject.c` |
| _detectDisplays | `-[CAWindowServer _detectDisplays]` | `0x1884da264` | `0x18465272c` | `0x18465272c` | `inject.c` |
| batteryChargingLevel | `-[CSBatteryChargingRingView batteryChargingLevel]` | `0x1c48c2cf4` | `0x226d6d274` | `0x226d6d274` | `inject_sb.c` |
| personasAreSupported | `+[MCMUserIdentityCache personasAreSupported]` | `0x1c3ea6298` | `0x2089f966c` | `0x2089f966c` | `inject.c` |
| _createOrDestroyWallpaperOverlayView | `-[SBAppSwitcherPageView _createOrDestroyWallpaperOverlayView]` | `0x1c4af7860` | `0x2272a7ef8` | `0x2272a7ef8` | `inject_sb.c` |
| prewarmOrbViewShaders | `-[SiriPresentationViewController(SUIC) prewarmOrbViewShaders]` | `0x1f0144c30` | `0x226749a6c` | `0x226749a6c` | `inject_sb.c` |
| chargePercent | `-[_UIBatteryView chargePercent]` | `0x189a935d8` | `0x184a90bbc` | `0x184a90bbc` | `inject_sb.c` |
| setChargePercent: | `-[_UIBatteryView setChargePercent:]` | `0x18928d310` | `0x184e58184` | `0x184e58184` | `inject_sb.c` |
| setShowsPercentage: | `-[_UIBatteryView setShowsPercentage:]` | `0x18926e150` | `0x1847a8908` | `0x1847a8908` | `inject_sb.c` |
| _shouldShowBolt | `-[_UIBatteryView _shouldShowBolt]` | `0x189203e28` | `0x184d8deac` | `0x184d8deac` | `inject_sb.c` |
| showsPercentage | `-[_UIBatteryView showsPercentage]` | `0x189a9370c` | `0x184dd3838` | `0x184dd3838` | `inject_sb.c` |
| batteryLevel | `-[UIDevice batteryLevel]` | `0x1897021b0` | `0x1855c6bec` | `0x1855c6bec` | `inject_sb.c` |
| batteryState | `-[UIDevice batteryState]` | `0x189209794` | `0x184c6c448` | `0x184c6c448` | `inject_sb.c` |

The `_detectDisplays` hook also needs Metal's `__ZL12_deviceArray`:
old `0x1e1efe9a0`, iPhone 24B119 `0x1ee059c38`, iPad 24B119 `0x1ee051c38`.
The iPad substitution updates it in generated `inject.c` before enabling the hook.

## Vtables and ABI

QuartzCore 27.2 uses IOMFBDisplay / AccelServer for these hooks, replacing the
16.5 AppleCLCDDisplay / EAGLServer targets. Both 24B119 caches contain:

| Table | Symbol address | Slots (offset from address point = symbol + 0x10) |
|---|---|---|
| `CA::WindowServer::IOMFBDisplay` | `0x1e2256f00` | is_ready `0xf8`, ignore_update_p `0x170`, begin_update `0x1c0`, finish_update `0x1c8` |
| `CA::WindowServer::AccelServer` | `0x1e2258720` | renderer `0x1d0`, render_update `0x1f8` |

The six decoded slot contents match the six named functions above in both caches.
Updating only expected function addresses would still leave the old tables/slots
pointing into unrelated memory. The build override updates both.

`HAKIOS_CA_IOMFB` selects the four-argument finish_update wrapper in shared
`inject.c`; disassembly confirms the target consumes x3 and the wrapper forwards
it intact. It also removes diagnostic reads at the old Display/Update field
offsets on this build. Without the flag the original signature and diagnostics
are retained. The other five wrappers retain their argument shapes.

## What changes behavior

- **renderer:** caches an unsuccessful accelerated-renderer lookup, avoiding a
  repeated context-creation attempt each frame; software rendering remains the
  fallback. This is the direct per-frame performance hook in this group.
- **render_update:** calls the real renderer and logs the first six return values
  and output flags. It observes rendering; it does not accelerate or replace it.
- **is_ready / ignore_update_p / begin_update / finish_update:** call through and
  log readiness, suppression, and update boundaries. They diagnose missing frames;
  they do not force readiness, bypass suppression, or alter submission policy.
- **_detectDisplays:** before display/server construction, removes Metal devices
  from Metal's cached device array to keep CoreAnimation on the OpenGL ES path.
  `camtl=1` bypasses this policy. The device is deliberately retained.
- **prewarmOrbViewShaders:** skips Siri orb shader prewarming, avoiding its Metal
  failure/abort path in SpringBoard.
- **_createOrDestroyWallpaperOverlayView:** skips the app switcher's wallpaper wash
  when there is no real wallpaper snapshot, avoiding the colored placeholder and
  its drawing; `switcher_wallpaper=1` restores the original call.
- **personasAreSupported:** returns NO, avoiding container-manager persona queries
  and their startup waits. This affects startup/service availability, not frame
  rendering directly.
- **battery accessors / charging ring:** expose Qualcomm battery sysctls and keep
  the percentage/bolt UI consistent. They defer to Darwin when HakiosBattery is
  present or the required sysctls are missing. These hooks are UI correctness,
  not rendering acceleration. They execute in SpringBoard's injected library.

## Reproduction and host checks

Run `ipsw` from the repository or another path outside the localized volume name.
The caches used were:

- iPhone: `$HOME/ios-macan/macan-build/ios27-assets/dyld-strip/dyld_shared_cache_arm64e`
- iPad: `$IOS/dyld/dyld_shared_cache_arm64e`

Method lookup (the `// 0x...` line immediately preceding the declaration is its IMP):

```sh
ipsw class-dump "$CACHE" "$DYLIB" --class '^CLASS$' --re -V
```

Use exact image paths to avoid accessibility-bundle name collisions. Images:
QuartzCore (CAWindowServer), UIKitCore (UIDevice, _UIBatteryView), CoverSheet
(CSBatteryChargingRingView), ContainerManagerCommon (MCMUserIdentityCache),
SpringBoard (SBAppSwitcherPageView), and SiriUIActivation (SiriPresentationViewController,
SUIC category). For the last, include `--cat SUIC`.

```sh
ipsw dyld symaddr "$CACHE" -i QuartzCore
ipsw dyld a2s "$CACHE" 0x1843442ec -i
ipsw dyld dump "$CACHE" 0x1e2256f00 -c 85 -a
ipsw dyld dump "$CACHE" 0x1e2258720 -c 85 -a
ipsw dyld symaddr "$CACHE" -i /System/Library/Frameworks/Metal.framework/Metal
ipsw dyld disass "$CACHE" -a 0x18435d61c -c 45 -q
```

The old 20F66 cache available on this host lacks its `.symbols` sidecar, so its
private-symbol dump could not independently confirm those legacy C++ names.
The 24B119 symbols and slots were verified directly, as described above.

Host validation completed on 2026-11-17:

- `bash -n darwin/userland/inj26.sh` and whitespace checks passed.
- `. $WORK/tools-local/denv.sh && bash darwin/userland/inj26.sh`
  succeeded; the generated libraries are in `ipados27/obj/`.
- Disassembled libhakios, libhakios-sb and libhakios-layers: all 18 requested
  expected addresses, the Metal global, and all six vtable slot/function pairs
  are materialized correctly in the built arm64 code. The finish_update wrapper
  leaves x3 intact through its original-function call.
- Compared the old/new inj26.sh iPhone 24B119 source-generation paths: identical
  generated sources and compiler flags. Compared preprocessed original/current
  inject.c with the default flags: identical (the new ABI is iPad-only).
- Rebuilt root26-darwin.apfs, root26-dsu.apfs and flashboot.apfs. The initial
  root26-darwin.sh invocation hid a Python 3.14 forkserver Unix-socket sandbox
  failure behind its `tail` pipeline. The successful retry used
  `PYTHONPATH=/tmp/ipad-hooks/python-fork bash -o pipefail darwin/userland/root26-darwin.sh`,
  where a temporary sitecustomize.py selected multiprocessing's `fork` start
  method. No repository build-tool change was needed.
- `apfsck -cw` passed for both root26-darwin.apfs and root26-dsu.apfs. Read all
  three affected dylibs back from each image: byte-identical to the respective
  signed staging files and disassembly-identical to the built libraries.


Raw class dumps, symbol dumps, disassembly and build logs are in
`/tmp/ipad-hooks/` for this session. No device runtime verification was performed.
The separate GLESContext/shader-table hooks remain outside this change and still
use their existing guarded defaults.
