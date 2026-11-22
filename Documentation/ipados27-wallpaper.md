# iPadOS 27 hero wallpaper on nabu

Use `WALLPAPER=os`, rebuild **both** the poster injection library/small image and the system
image, and boot with `metal=1`. `WALLPAPER=default` still preserves the IPSW's legacy wallpaper
mapping; colours still select Stripe. The build configuration still defaults to yellow.

## What the 24B119 iPad12,1 IPSW contains

Read-only inspection of `$IOS/rootfs` found:

- `Library/Wallpaper/DefaultWallpapers~ipad.plist`: `default` is wallpaper **7570**, collection
  **62879BFA-F700-4384-83E1-7AD1CC0D081E**. There are no per-product overrides in this plist.
- `Library/Wallpaper/Collections/iPadOS_17~ipad.wallpaperCollection`: its collection and wallpaper
  plists explicitly name iPadOS 17, with logical screen class `810w-1080h@2x~ipad`.
  Its `lockAndHome` asset is `LayeredAnimation`, using background/floating `.ca` bundles and HEICs.
- The other installed collection bundles are Lake, Stripe and Bokeh. There is no iPadOS_26,
  iPadOS_27, Solarium or LiquidGlass collection bundle here. Merely changing 7570 to a guessed
  newer number would reference missing content.
- `System/Library/ExtensionKit/Extensions/MercuryPosterExtension.appex/Info.plist` identifies
  **com.apple.MercuryPoster**, display name **Collections**, extension point
  `com.apple.posterkit.provider`, with iPhone and iPad device families. This is distinct from
  `CollectionsPoster.appex`, **com.apple.WallpaperKit.CollectionsPoster**. PhotosPosterProvider
  is a third provider; it is not needed for the OS's procedural hero.
- Mercury's executable contains `CELOSIA_LOOK_IPAD_HERO` ("iPadOS Hero"),
  `CELOSIA_LOOK_HERO`, "iOS 27 Hero adaptive-sizing spring", Celosia rendering classes and
  `celosia::vertexShader` / `celosia::fragmentShader`. Its bundle has `Celosia.metallib`,
  `default.metallib`, `Space.metallib` and native rendering assets. This is procedural Metal
  animation, not an OS 27 `.mov` that needs software video decoding.

The iPad dyld cache's local symbol `_defaultLockScreenWallpaperExtensionIdentifier` is at
**0x22341fad8** (original cache `.36`, offset **0x301fad8**). Offline disassembly shows a
product-type comparison against **0xaf477c2d** and **0xa0450d7f**. The special branch chooses
`com.apple.WallpaperKit.CollectionsPoster`; the other branch chooses `com.apple.MercuryPoster`.
The associated descriptor literals are `space.dynamic` and `celosia.timeOfDay` (selected by
an earlier capability/feature query). These literals are at 0x2235d1553 and 0x2235d1561;
the provider literals start at 0x2235d1512 and 0x2235d153b. The product hash values were not
resolved to product names here; no claim that iPad12,1 is one of the exceptions is needed.
Device identity/capabilities influence Apple's provider choice; the legacy collection contents
and screen-class compatibility come from WallpaperKit's idiom-specific plists and bundles.

`mkimage26.py` previously did nothing for `WALLPAPER=default`. In addition, this port's
`libhakios-poster` redirects Mercury to the legacy Collections provider during first-boot
configuration. Thus even a native Mercury choice ends up using the iPad plist's 7570. This
is not evidence that iPadOS 17 is the current OS's hero wallpaper.

## Implementation and first boot

`WALLPAPER=os` writes `Library/Wallpaper/.hakios-os-poster` in the **system image**, after
checking Mercury's executable, Info.plist and Celosia/default shaders are present. It leaves
Apple's legacy mapping intact. The rebuilt `libhakios-poster` reads the marker and uses
Mercury with **celosia.timeOfDay** during initial poster setup, including when the incoming
provider is Collections. The existing coordinator, descriptor and incoming-configuration
hooks keep the selected template and representing identifier consistent. It uses the same
initial configuration path for both screen roles, leaving rendering, animation and home
pairing to Apple's provider. No static screenshot or handcrafted poster archive is installed.
Other modes remove a stale marker; replacement never writes through the builder's rootfs
hard links.

`mkimage26.py` excludes ordinary `private/var` files from its selection. `root26-darwin.sh`
puts the data-volume directory list plus file seeds in the small image's `etc/var.skel`;
`init/init.c` mounts fresh ramfs on `/private/var` and processes `d`, `l` and `f` records,
copying file seeds from the small image. A poster preference placed only in the system
image's `private/var` would therefore disappear. This change needs no var seed: its marker
is on the root volume and is read before PosterBoard creates its first configuration.
If `var_store=1` restores an existing poster database, that database may bypass initial
selection. Test without restoring that store; this change does not erase user configurations.

## Rebuild (not run during this task)

The following makes a local build input directory so the inspected unpacked IPSW stays
read-only. Run from this worktree; it uses the existing compiler, SDK, object files and
board configuration. Ensure the same device/firmware configuration as the current working
image is selected. No kernel rebuild is needed.

```sh
cd .
export WALLPAPER=os METAL=1
export THEOS=$THEOS
export XNU_SRC=$XNU_SRC
export XNUDEPS=$XNUDEPS
export IOS="$PWD/out/wallpaper27/ios"
export OBJ="$IOS/obj"
mkdir -p "$IOS"
for entry in rootfs cryptex dyld-strip var.skel BuildManifest.plist; do
    ln -s "$IOS/$entry" "$IOS/$entry"
done
cp -a $IOS/obj "$OBJ"
bash darwin/userland/inj26.sh
bash darwin/userland/root26-darwin.sh
LAUNCHDAEMONS="$IOS/jobs26" WORK="$IOS/image-tree-metal" \
    python3 darwin/tools/mkimage26.py --prune --metal "$IOS/system27-ipad-metal.apfs"
```

Use a new `out/wallpaper27` directory for this command (the link setup is intentionally not
an overwrite operation). The existing Metal plugin in the copied objects is reused;
`root26-darwin.sh` must report that firmware is included. Deploy the resulting system image
and matching `root26-darwin.apfs` / `root26-dsu.apfs` as appropriate for the existing boot
method. Replacing the large system image alone leaves the old poster redirection library
active. This command builds images only; it does not flash or access a device.

## Offline validation and tablet checks

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s darwin/tools -p test_mkimage26.py
/usr/bin/clang -target arm64e-apple-ios16.0 \
    -isysroot $THEOS/sdks/iPhoneOS16.5.sdk \
    -fsyntax-only -Wall -Wextra components/wallpaper/inject_poster.c
git diff --check
```

Tests cover os/default/Stripe transitions, source-hardlink safety, unknown modes and a missing
Celosia shader. All 45 IPSW wallpaper plists were parsed, and Mercury's 139 nonlocalized resources
were checked against `select-system.py` and `--prune` rules. They are retained, including its
shader libraries; no selection-rule widening is needed. A smoke check with actual IPSW inputs
created the marker, preserved the legacy mapping, and left source SHA-256 hashes unchanged.

Confidence is high in the legacy-default diagnosis and the identified native hero provider;
moderate in first-boot integration. No image build or device test was performed. On the tablet:

1. Boot with `metal=1` and fresh poster state. Look for
   `hakios: PosterBoard: OS hero selection enabled (Mercury / celosia.timeOfDay)` and
   `hakios: PosterBoard: OS hero com.apple.MercuryPoster / celosia.timeOfDay`.
   The old "becomes the collections poster" message should not appear in this mode.
2. Check that the blue OS hero appears behind the lock screen and on the home screen,
   in portrait and landscape. Check light/dark appearance and lock/wake/unlock transitions.
   Home wallpaper may be a provider snapshot; continuous home-screen animation is not established.
3. Verify animation on wake/transition, rather than expecting perpetual motion. If black,
   inspect Mercury extension launches, missing-resource/shader messages, Metal errors,
   PosterBoard descriptor-lookup errors and snapshot/watchdog timeouts. The existing watchdog
   relaxation applies only under `rwa_software=1`, not to the tablet's hardware Metal path.
4. If it still shows waves, check that both images were replaced and that a restored var store
   did not restore an old poster. If Mercury launches but looks wrong, record its descriptor
   and rendering errors: blue appearance and animation have not been visually confirmed here.
