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

## Installation & Dual-Boot

### Does HakiOS erase my Android data?
No. HakiOS installs inside Android's **Dynamic System Updates (DSU)** container on `userdata` and uses a one-shot A/B boot handoff (`tries=1`). Early UEFI automatically restores your Android boot slot on every boot, so shutting down or rebooting always returns to Android safely.

### Can I boot straight into iPadOS without using Android or a PC every time?
Yes. After installing `system.img` into DSU (via **HakiOS Installer APK** or `scripts/install-dsu.sh`), you can permanently flash `boot.img` to your active boot slot:
```sh
fastboot flash boot_a boot.img
fastboot reboot
```
To return to Android permanently, flash your stock/Magisk Android `boot.img` back to `boot_a`.

### How do I update iPadOS without losing my apps and data?
Open **HakiOS Installer** in Android and tap **Update system (keep data)**. Select the new `system.img` and pair it with the matching `boot.img` from the same GitHub Release.

### Why is `system.img.zst` sometimes split into `.part00` / `.part01`?
GitHub Releases enforces a hard **2.00 GiB** limit per uploaded asset. CI compresses `system.img` with `zstd --ultra -22 --long=27`; if the result is under 2 GiB it is uploaded as a single `system.img.zst`, otherwise it is split into 1950 MiB parts. Reassemble and decompress with:
```sh
# Single file
zstd -d system.img.zst -o system.img

# Split parts
cat system.img.zst.part* | zstd -d -o system.img
```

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
