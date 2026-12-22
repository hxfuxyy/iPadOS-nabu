# Frequently Asked Questions & Troubleshooting

## Choosing a Version (`27.2` vs `18.6.2`)

| Aspect | `27.2` (`24B119`, default branch) | `18.6.2` (`22G100`) |
|---|---|---|
| **UI & Visuals** | Latest iPadOS 27.2 with Liquid Glass | Classic iPadOS 18.6.2 (lighter GPU load) |
| **120 Hz Performance** | Smooth 120 Hz with Metal acceleration | Lighter compositor overhead, cooler sustained 120 Hz |
| **App & Tweak Compatibility** | Newer SDK / tweak ecosystem | Broadest iOS 18 / TrollStore / ElleKit compatibility |
| **Release Tag** | `latest` | `ipados-18.6.2` |

Both branches share the same Xiaomi Pad 5 (`nabu`) XNU kernel drivers, Adreno 640 Metal stack, 120 Hz direct DPU scanout, and HakiOS Installer APK.

---

## Installing

See the [installation guide](../guide/English/install.md) and [troubleshooting](../guide/English/troubleshooting.md). The older ways, [HakiOS Installer](../tools/android/hakios-installer/README.md) and the [TWRP ZIP](twrp-flashing.md), use a DSU image called `system.img` and are kept for existing installations.

---

## Hardware & Apps

### Does Xiaomi Pad 5 Pro (`elish`) work?
No. Only **Xiaomi Pad 5 (`nabu`, SM8150 / Snapdragon 860)** is supported. Check with `adb shell getprop ro.product.device`.

### Why don't Apple Account, App Store, or iCloud sign-in work?
Apple cloud/DRM authentication requires hardware-bound Apple Silicon FairPlay/SEP attestation. Use **Sileo** (Procursus + ElleKit) and **TrollStore** (preinstalled) to install apps and tweaks.

### Why do iPhone-only and old iPad apps fill the screen?
SpringBoard would run them in its classic mode: a smaller canvas, scaled, with black bars. `libhakios-fullscreen.dylib` turns that mode off, so an app is laid out for the whole screen. Two keys of `/var/mobile/Library/Preferences/com.hakios.fullscreen.plist` change this: `Excluded`, an array of bundle identifiers that keep the classic mode, and `Enabled`, `false` to keep it for every app. Respring afterwards.

### How do I change the speed of the animations?
`libhakios-animations.dylib` runs SpringBoard's springs (an app opening and closing, the app switcher, folders) 1.3 times as fast; what follows the finger keeps its own pace. `Speed` in `/var/mobile/Library/Preferences/com.hakios.animations.plist`, a number from 0.5 to 3, changes that; 1 is iPadOS's own speed. Respring afterwards.

### How do I capture logs for a bug report?
While iPadOS is running with USB connected to your PC:
```sh
bash scripts/logs.sh --log
```
Attach the relevant excerpt (never full proprietary files or personal identifiers) using the [Bug Report template](https://github.com/hxfuxyy/iPadOS-nabu/issues/new?template=bug.yml).
