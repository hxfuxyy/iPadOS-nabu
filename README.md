<div align="center">

<h1>iPadOS 18.6.2 on Xiaomi Pad 5</h1>

<p><strong>HakiOS</strong> · <code>nabu</code> · Snapdragon 860 (SM8150) · Adreno 640 · 120 Hz</p>

<p>
  <a href="https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2"><img alt="Release 18.6.2" src="https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square"></a>
  <a href="https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml"><img alt="CI Check" src="https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/check.yml?branch=18.6.2&amp;style=flat-square&amp;label=CI"></a>
  <a href="https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml"><img alt="Android Installer" src="https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/build-apk.yml?branch=18.6.2&amp;style=flat-square&amp;label=APK"></a>
  <a href="https://t.me/ipadosnabu"><img alt="Telegram Community" src="https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&amp;logo=telegram&amp;logoColor=white"></a>
  <a href="NOTICE.md"><img alt="License" src="https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square"></a>
</p>

<p>
  <strong>Branches:</strong> <code>18.6.2</code> <em>(current — iPadOS 18.6.2)</em> · <a href="https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2"><code>27.2</code></a> <em>(iPadOS 27.2)</em>
</p>

<p>
  <a href="#highlights">Highlights</a> ·
  <a href="#which-version-should-i-choose">18.6.2 vs 27.2</a> ·
  <a href="#status">Status</a> ·
  <a href="#quick-start">Quick Start</a> ·
  <a href="#faq--troubleshooting">FAQ</a> ·
  <a href="#building-from-source">Build</a> ·
  <a href="#documentation">Docs</a>
</p>

<br>

<img src="Documentation/assets/nabu-home-screen.png" width="820" alt="HakiOS running on a Xiaomi Pad 5 in landscape">

</div>

---

**HakiOS** is an experimental port of Apple's open-source XNU kernel running **iPadOS 18.6.2** (build `22G100`, from the iPad 9 `iPad12,1` IPSW) natively on the **Xiaomi Pad 5 (`nabu`)**. A custom UEFI loader boots XNU alongside Android using Android Dynamic System Updates (DSU) — keeping Android untouched and giving you clean, reversible dual-boot right from the tablet.

## Which Version Should I Choose?

| | **`18.6.2`** *(this branch)* | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** *(default branch)* |
|---|---|---|
| **iPadOS Build** | iPadOS 18.6.2 (`22G100`) | iPadOS 27.2 (`24B119`) |
| **UI & Visuals** | Classic iPadOS 18 UI (lighter GPU load) | Latest UI with Liquid Glass |
| **120 Hz Performance** | Lower compositor overhead, cooler sustained 120 Hz | Smooth 120 Hz Metal |
| **Apps & Tweaks** | Broadest iOS 18 TrollStore & ElleKit compatibility | Newer SDK ecosystem |
| **Download** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## Highlights

- **No-PC Dual-Boot:** Boot directly into iPadOS from Android using **HakiOS Installer** via brick-proof one-shot A/B slot handoff (`boot_b` + UFS `bBootLunEn`), with automatic early-UEFI slot restoration and unplugged boot support.
- **Clean UI Shutdown:** Powering off from the iPadOS UI cleanly syncs storage, powers down the tablet, and returns straight to Android on the next power-on.
- **Non-Destructive System Updates:** Update `system.img` directly inside the Android installer while preserving all iPadOS apps, photos, and settings.
- **120 Hz Metal:** Direct 120 Hz panel scanout, IOMFB VSync at 120 Hz, `-O2` Adreno 640 Metal driver with RGBA16Float UBWC, Prime/Gold UI core pinning, and 352 MiB GPU buffer pool.
- **Hardware Media & Cameras:** Rear (OV13B10) and front (OV8856) cameras with 30 fps preview, autofocus, photos, and 1080p H.264 video recording; Venus 4xx H.264/HEVC hardware decode wired into VideoToolbox (`venus=2`).
- **Full Connectivity & Power:** 2.4/5 GHz Wi-Fi (including DFS channels with CSA), Bluetooth with Qualcomm IBS sleep/wake, 4-speaker rotating stereo audio, safe PM8150B fast charging with JEITA protection, and low-power standby sleep.

---

## Status

✅ Works · ⚠️ Partial / in progress · ❌ Unsupported

| Subsystem | Summary | Status |
|---|---|:-:|
| 🔁 **Dual-Boot & Shutdown** | Brick-proof no-PC one-shot A/B launch from Android APK, unplugged boot, clean UI shutdown back to Android, PC `fastboot boot` fallback | ✅ |
| 🎆 **Display & Metal GPU** | 1600×2560 @ 120 Hz direct scanout, Adreno 640 Metal (`-O2`, RGBA16Float UBWC, 352 MiB pool, Prime/Gold pinning, precompiled shader cache) | ✅ |
| 👆 **Touch & Buttons** | 10-point multi-touch, power & volume buttons, display brightness & auto-brightness | ✅ |
| 🔊 **Audio & Mics** | Quad CS35L41 speakers with orientation-aware stereo, dual built-in microphones | ✅ |
| 📷 **Cameras** | Rear (OV13B10) & front (OV8856) preview, autofocus, photos, and 1080p H.264 video recording | ✅ |
| 🛜 **Wi-Fi** | 2.4 GHz & 5 GHz (including DFS 52–64 / 100–144 with CSA), targeted roam scans, BT coexistence | ✅ |
| 🔋 **Battery & Sleep** | Battery telemetry, automatic PM8150B QC/DCP/CDP fast charging with JEITA protection, low-power sleep (2 Hz VSync, 300 MHz standby OPP) | ✅ |
| 🧭 **Sensors** | Accelerometer, gyroscope, compass, ambient light, Smart Cover wake/sleep, auto-rotation | ✅ |
| 💾 **Storage & DSU** | Persistent HFS+ data partition (`userdata_gsi`), non-destructive system updates, Files app | ✅ |
| 📦 **Sileo & TrollStore** | Procursus + Sileo tweaks (ElleKit) and TrollStore IPA installation | ✅ |
| 🎬 **HW Video Decode** | Qualcomm Venus 4xx H.264/HEVC driver (RAM-cached firmware, 192 MiB 1080p pool) & VideoToolbox dylib (`venus=2`) | ⚠️ |
| 🔵 **Bluetooth** | Discovery, pairing & connections with IBS wake and 3 Mbps UART; A2DP audio & HID coverage still expanding | ⚠️ |
| 🔌 **USB** | USB Ethernet and fast charging work; USB Host (OTG) clocks/PHY/xHCI rings implemented, device enumeration in progress | ⚠️ |
| 🍎 **Apple Services** | Apple Account, App Store, iCloud, and push notifications | ❌ |

<details>
<summary><b>Detailed hardware breakdown</b></summary>

### 🎆 Display & GPU
| Component | Notes | Status |
|---|---|:-:|
| Panel (`1600 × 2560`) | 120 Hz refresh with direct scanout and brightness ramp | ✅ |
| Adreno 640 (`Metal`) | Hardware acceleration, UBWC, precompiled shader cache | ✅ |
| Brightness & Sleep | Smooth backlight control, 2 Hz VSync standby, 95 ms wake to 120 Hz | ✅ |

### 🔊 Audio & Cameras
| Component | Notes | Status |
|---|---|:-:|
| 4 × CS35L41 Speakers | Quad-speaker output; stereo follows tablet rotation | ✅ |
| Top & Main Microphones | Recording & system audio input | ✅ |
| Rear Camera (`OV13B10`) | 30 fps preview, tap-to-focus, photos, 1080p H.264 video | ✅ |
| Front Camera (`OV8856`) | Tuned 1× preview, photos, 1080p H.264 video | ✅ |

### 🌐 Wireless & USB
| Component | Notes | Status |
|---|---|:-:|
| Wi-Fi 2.4 GHz & 5 GHz | Open/WPA2, DFS 52–64 & 100–144 with CSA | ✅ |
| Bluetooth (`WCN3990`) | Pairing/connect, Wi-Fi coexistence, IBS wake; A2DP/HID partial | ⚠️ |
| USB Ethernet (`usbnet`) | Shares Linux host internet over USB cable | ✅ |
| USB Charging & OTG | Automatic PM8150B QC/DCP/CDP + JEITA; OTG host in progress | ⚠️ |

### 🧭 Sensors & Input
| Component | Notes | Status |
|---|---|:-:|
| Motion & Light | Accelerometer, gyroscope, magnetometer, ambient light | ✅ |
| Smart Cover & Buttons | Hall sensor sleep/wake, power & volume buttons | ✅ |

</details>

---

## Requirements

> [!WARNING]
> Back up important data before unlocking the bootloader or replacing a DSU. Replacing an existing DSU erases its iPadOS data partition unless you use **Update system (keep data)**.

- **Device:** Xiaomi Pad 5 (**`nabu`** only — Pad 5 Pro `elish` is not supported). Verify with `adb shell getprop ro.product.device`.
- **Android:** Unlocked bootloader + rooted Android 11 or newer (**Magisk**) with DSU support.
- **Storage:** Enough free internal storage for `system.img` (~3.2 GiB) plus the iPadOS data partition (defaults to 16 GiB, reserving at least 5 GiB for Android).
- **Optional PC tools:** [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`/`fastboot`), `zstd`, and `sha256sum` for decompressing `system.img.zst` or flashing/booting from a computer.

---

## Downloads

Download matching files from the [`ipados-18.6.2` release](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2):

| File | Purpose |
|---|---|
| `hakios-installer.apk` | Android app: installs/updates DSU and boots HakiOS directly without a PC |
| `system.img.zst` | Single-file compressed iPadOS 18.6.2 APFS system image (`zstd --ultra -22`) |
| `boot.img` | Flashable Android boot image (UEFI loader + XNU kernel + Metal shader cache + `venus=2`) |
| `SHA256SUMS.txt` | SHA-256 checksums for release verification |

Verify checksums and decompress `system.img.zst` before installing:

```sh
sha256sum -c SHA256SUMS.txt
zstd -d system.img.zst -o system.img
```

---

## Quick Start

| Method | Best for | Touches Android? |
|---|---|:-:|
| **Option A — HakiOS Installer APK (DSU)** | Everyday dual-boot, no PC required | No (one-shot A/B) |
| **Option B — PC `adb` / `fastboot boot`** | Quick testing from a computer | No (RAM boot) |
| **Option C — Permanent `fastboot flash boot`** | Booting directly into iPadOS on every power-on | Replaces chosen `boot_a`/`boot_b` slot |

### Option A — Tablet-Only (Recommended, No PC)

1. Copy `hakios-installer.apk`, `system.img`, and `boot.img` to your tablet (e.g. `/sdcard/Download/`).
2. Install **HakiOS Installer** in Android and grant root permission.
3. Tap **Install iPadOS**, select `system.img`, choose the iPadOS data size (16 GiB default), and wait for installation to finish.
4. Select `boot.img` and tap **Boot HakiOS** — the app writes `boot.img` to the inactive A/B boot slot as a one-shot boot (`tries=1`), switches UFS boot LUN, and reboots straight into iPadOS.
5. On startup, the early UEFI loader automatically restores your Android boot slot and UFS boot LUN — so a normal shutdown, reboot, or unexpected reset always returns safely to Android.

See [Booting HakiOS on Nabu](Documentation/booting-nabu.md) and the [Installer Guide](tools/android/hakios-installer/README.md) for technical details.

### Option B — From a Computer (`adb` / `fastboot`)

Install `system.img` over ADB and boot `boot.img` into RAM without flashing any partition:

```sh
bash scripts/install-dsu.sh ./release-files
bash scripts/boot.sh boot.img
```

### Option C — Permanent Boot Slot Flash (TWRP / OrangeFox or `fastboot`)

After installing `system.img` to DSU (via Option A or B), you can flash HakiOS permanently to your active boot slot so the tablet boots directly into iPadOS without a PC:

- **TWRP / OrangeFox (Recommended):** Flash `hakios-nabu-twrp.zip` in recovery (auto-checks `nabu`, backs up Android `boot`, and verifies SHA-256). See the [TWRP / OrangeFox Flashing Guide](Documentation/twrp-flashing.md).
- **`fastboot`:**

```sh
fastboot flash boot_a boot.img
fastboot reboot
```

---

## Update, Switch Back, or Uninstall

- **Return to Android:** Shut down from the iPadOS UI (powers off cleanly in ~15 s; next power-on boots straight into Android), or run `bash scripts/logs.sh --reboot` over USB.
- **Update system (keep data):** Open **HakiOS Installer** in Android and choose **Update system (keep data)** to replace `system.img` in place while keeping your apps, photos, and settings intact. Use the matching `boot.img` from the same release.
- **Uninstall HakiOS:** Boot Android, open **HakiOS Installer**, and tap **Remove iPadOS**. This removes the DSU system and data partitions completely.

---

## FAQ & Troubleshooting

<details>
<summary><b>Does HakiOS erase my Android data?</b></summary>
<p>No. HakiOS installs inside Android's DSU container and uses a one-shot A/B handoff. Early UEFI automatically restores your Android boot slot on every boot, so shutting down or rebooting always returns safely to Android.</p>
</details>

<details>
<summary><b>Can I boot straight into iPadOS without Android or a PC?</b></summary>
<p>Yes — after installing <code>system.img</code> into DSU, flash <code>fastboot flash boot_a boot.img</code> (see Option C above). Flash your stock/Magisk Android <code>boot.img</code> back anytime to return to Android.</p>
</details>

<details>
<summary><b>Why is <code>system.img.zst</code> sometimes split into <code>.part00</code> / <code>.part01</code>?</b></summary>
<p>GitHub Releases limits single assets to 2.00 GiB. CI compresses with <code>zstd --ultra -22 --long=27</code> and only splits into 1950 MiB parts if the file exceeds 2 GiB. Reassemble with <code>cat system.img.zst.part* | zstd -d -o system.img</code>.</p>
</details>

See the full [FAQ & Troubleshooting Guide](Documentation/faq.md) for more answers.

| Symptom | Fix |
|---|---|
| Installer cannot open the system image | Pass a raw `system.img` (decompressed from `system.img.zst`) or a [supported ZIP](tools/android/hakios-installer/README.md). |
| Insufficient storage error | Lower the iPadOS data size in the installer so at least 5 GiB stays free for Android. |
| Tablet does not boot or hangs on text | Hold **Power for ~10 s** to force reboot — one-shot A/B automatically returns to Android. To capture diagnostics, boot with USB connected and run `bash scripts/logs.sh --log`. |
| Computer does not see the tablet | Verify `adb devices` in Android or `fastboot devices` in bootloader; try a data-capable USB cable/port. |
| Apple Account / App Store sign-in fails | Apple cloud/DRM sign-in is unsupported. Use Sileo and TrollStore for apps and tweaks. |

When [opening an issue](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose), include your branch/release tag, Android ROM, reproduction steps, and a sanitized log excerpt (remove personal/device identifiers).

---

## Roadmap

- **Hardware Video:** Finalize Venus 4xx H.264/HEVC streaming polish & enable hardware video encoding.
- **Bluetooth:** Full A2DP audio headphone and HID keyboard/mouse/controller support.
- **USB Host (OTG):** Complete xHCI device enumeration and IOKit USB host stack (drives, keyboards, USB-C audio).
- **120 Hz Metal:** Expand game/app shader coverage and keep frame pacing locked at 120 Hz.
- **Distribution:** Single-file `system.img.zst` hosting + in-app OTA downloads in HakiOS Installer.

---

## Helper Scripts

| Script | Description |
|---|---|
| `scripts/build-all.sh` | Full local build from source (`--help` lists individual steps) |
| `scripts/install-dsu.sh` | Verifies, decompresses, and installs `system.img` over ADB |
| `scripts/boot.sh` | Reboots tablet to fastboot if needed and boots `boot.img` |
| `scripts/logs.sh` | Captures `oem log`, screenshots, or triggers a clean reboot to Android |
| `scripts/usb-internet.sh` | Shares a Linux host's internet over USB (`sudo`) |

---

## Building from Source

Requires Linux, the official `iPad12,1` (22G100) IPSW (fetched automatically from Apple), and firmware extracted from your own `nabu`:

```sh
export TOUCH_FW=/path/to/novatek_nt36523_k82_fw01.bin
bash scripts/build-all.sh --all
```

Run host-side verification tests (no tablet required):

```sh
make check
make -C components/metal/plugin test
```

See the [Build Guide](Documentation/building.md) for local toolchains and [Build Workflows](Documentation/build-workflows.md) for GitHub Actions CI/CD.

---

## Documentation

All guides and hardware notes are indexed in [Documentation/README.md](Documentation/README.md):

- [Booting HakiOS on Nabu](Documentation/booting-nabu.md) — no-PC A/B boot chain, DSU layout, and PC fallback
- [Flashing via TWRP / OrangeFox](Documentation/twrp-flashing.md) — brick-safe flashable ZIP, automatic Android boot backup, and 1-tap restore
- [Building from Source](Documentation/building.md) & [Build Workflows](Documentation/build-workflows.md)
- [Writing a Driver](Documentation/writing-a-driver.md), [Drivers Reference](Documentation/drivers.md), and [Boot Arguments](Documentation/boot-args.md)
- Hardware deep dives: [Adreno 640](Documentation/adreno-a640.md), [Display Flip](Documentation/display-flip.md), [Backlight](Documentation/backlight.md), [Bluetooth](Documentation/bluetooth.md), [Sleep & Wake](Documentation/sleepwake.md), [Thermal](Documentation/thermal.md), [DSU Data](Documentation/dsudata.md)

---

## Project Layout

| Directory | Contents |
|---|---|
| `arch/` | `arm64` platform glue for XNU and the UEFI loader (`arch/arm64/boot/`) |
| `components/` | iPadOS-side components: Metal driver, audio, camera, HFS+, VideoToolbox (Venus), wallpaper, tweaks |
| `crypto/` | Kernel crypto stand-ins |
| `darwin/` | IPSW unpacking, userland build scripts, ramdisk and APFS image builders |
| `devices/` | Board packages ([Xiaomi Pad 5 `nabu`](devices/nabu/README.md) and board template) |
| `Documentation/` | User guides, architecture notes, and hardware documentation |
| `drivers/` | Kernel hardware drivers (Adreno, Venus, WCN3990 Wi-Fi/BT, camera, audio, PMIC, UFS, sensors) |
| `fs/` | APFS and RAM file systems for XNU |
| `include/` | Shared kernel/userland headers |
| `init/` | First-stage boot (`stage0dsu`, `init`, DSU/HFS+ mounting, `launchd` handoff) |
| `kernel/` | XNU source assembly, patches, build, and verification ([kernel/README.md](kernel/README.md)) |
| `lib/` | Minimal freestanding C library for `init` |
| `scripts/` | User-facing build, install, boot, logging, and USB networking scripts |
| `security/` | Kernel code-signing policy |
| `tools/` | Board generators, APFS tools, lint/checks, and [HakiOS Android Installer](tools/android/hakios-installer/README.md) |
| `userland/` | Runtime hooks and launchd configuration |
| `workbench/` | Host unit tests (`make check`) |
| `.github/` | CI checks (`check.yml`) and release workflows (`build-apk.yml`, `build-uefi.yml`, `build-system.yml`) |

> Proprietary firmware stays outside Git under `firmware/nabu/`; build outputs go to `build/`.

---

## Community & License

- **Community Chat:** [HakiOS Telegram](https://t.me/ipadosnabu)
- **Bug Tracker:** [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues)
- **Maintainer:** [hxfuxyy](https://github.com/hxfuxyy)

HakiOS is an independent project and distributes no Apple software or proprietary device firmware. It builds on Apple's open-source XNU and HFS+, the original HakiOS kernel work, [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) UEFI, `libdeflate`, `libzbitmap`, and Qualcomm Linux driver documentation.

- Kernel, loader, and userland code derived from XNU/HakiOS: [APSL-2.0](LICENSES/other/APSL-2.0)
- Repository tools, tests, device packages, and documentation: [MIT](LICENSES/preferred/MIT)
- File-by-file third-party attributions: [NOTICE.md](NOTICE.md)

<sub>Apple, iPad, iPadOS, and Metal are trademarks of Apple Inc. Xiaomi is a trademark of Xiaomi Inc.</sub>
