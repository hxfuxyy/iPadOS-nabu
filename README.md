# Running iPadOS 27.2 on Xiaomi Pad 5

<img align="right" src="Documentation/assets/nabu-home-screen.png" width="440" alt="HakiOS iPadOS 27.2 on Xiaomi Pad 5">

**HakiOS** · `nabu` · Snapdragon 860 (SM8150) · Adreno 640 · 120 Hz

[![Release 27.2](https://img.shields.io/badge/Release-iPadOS%2027.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram Community](https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](NOTICE.md)

**Language:** **`English`** | [`Українська`](guide/Ukrainian/README.md) | [`Русский`](guide/Russian/README.md)

**Version / Branch:** **`27.2`** *(current / default — iPadOS 27.2 `24B119`)* | [`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2) *(recommended — iPadOS 18.6.2 `22G100`)*

**HakiOS** runs **iPadOS 27.2** (build `24B119`, from the iPad 9 `iPad12,1` IPSW) natively on the **Xiaomi Pad 5 (`nabu`)** via Apple's open-source XNU kernel and a custom UEFI loader. Choose **brick-proof Dual-Boot** alongside Android (DSU, no PC needed) or **Standalone iPadOS** with full internal storage via the 2-in-1 TWRP / OrangeFox flasher.

<br clear="right">

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) ONLY.** Xiaomi Pad 5 Pro (`elish`) and all other tablets are **unsupported** — flashing on the wrong device will fail or brick your device. Always **back up your important data** before unlocking your bootloader, modifying DSU, or flashing in recovery.

> [!IMPORTANT]
> **Follow this official guide — not random or outdated YouTube / TikTok tutorials.** HakiOS evolves rapidly; third-party video guides frequently use outdated files, wrong boot slots, or unsafe commands.

---

## Get Started

Start here and follow the steps in order:

- [**`📖 IMPORTANT: Read First`**](guide/English/important.md) — Device verification, requirements, Dual-Boot vs. Standalone overview
- [**`📊 Project Status & Hardware`**](guide/English/status.md) — Full hardware & software compatibility matrix
- [**`📥 Installation (Choose Your Method)`**](guide/English/install.md) — No-PC APK Dual-Boot, 2-in-1 TWRP/OrangeFox ZIP, or PC `adb`/`fastboot`
- [**`🔄 Updating iPadOS (Keep Data)`**](guide/English/update.md) — Upgrade `system.img` & `boot.img` without losing apps or files
- [**`🗑️ Uninstallation & Restore Android`**](guide/English/uninstall.md) — Cleanly remove HakiOS or return to Android from any mode

---

## Guides & Reference

- [**`⚡ 2-in-1 TWRP / OrangeFox Flasher (Dual-Boot or Standalone)`**](Documentation/twrp-flashing.md)
- [**`🔧 Troubleshooting & FAQ`**](guide/English/troubleshooting.md)
- [**`🛠️ Building from Source`**](guide/English/building.md)
- [**`📚 Technical Documentation`**](Documentation/README.md)

---

## Status Overview

At-a-glance compatibility for **HakiOS (iPadOS 27.2 `24B119`)** on **Xiaomi Pad 5 (`nabu`)** — see [**`guide/English/status.md`**](guide/English/status.md) for full technical details and roadmap.

✅ Works · ⚠️ Partial / WIP · ❌ Not Working / Unsupported

| Category | ✅ Works | ⚠️ Partial / WIP | ❌ Not Working |
|---|:-:|:-:|:-:|
| **Boot & Storage** | UEFI, Boot Menu, Offline Charging, Dual-Boot DSU, Standalone, Unplugged Boot, Persistent HFS+, Clean Shutdown, Non-Destructive Updates | Persistent Boot Logs | APFS/SEP Encryption, Apple OTA |
| **CPU, Thermal & Power** | 8-Core SD860, `cpufreq` & Core Pinning, TSENS, Battery Telemetry, QC/DCP/CDP Charging at 5 V / 3 A + JEITA, Low-Power Sleep | Deep S3 Suspend | 33 W Fast Charge |
| **Display & GPU** | 1600×2560 @ 120 Hz Scanout, Brightness & Auto-Brightness, Night Shift (DPU PCC), Adreno 640 Metal, Screenshots, Auto-Rotation | — | AirPlay / Sidecar |
| **Touch, Stylus & Controls** | 10-Point Touch (`NT36523`), Power/Volume Buttons, Smart Cover Hall Sensor, On-Screen Keyboard | External BT/USB Keyboards & Mice | Xiaomi Smart Pen / Apple Pencil, Pogo Keyboard |
| **Audio & Video** | Quad Speakers (Rotating Stereo), Top & Main Mics, Media Playback & Volume, Venus HW Decode, BT Audio (A2DP) | Venus HW Encode | USB-C Audio DAC, Dolby Atmos / Spatial Audio |
| **Cameras** | Rear 13 MP (`OV13B10`), Front 8 MP (`OV8856`), 1080p H.264 Video, Rear LED Flash / Torch | — | 4K / Slow-Mo / ProRAW |
| **Networking & Connectivity** | Wi-Fi 2.4/5 GHz (`WCN3990`, ~400 Mbps), 5 GHz DFS & CSA, USB Ethernet (`usbnet`), MTP File Transfer, Bluetooth (Pairing & A2DP) | USB Host / OTG | WPA3 / 802.1X, Hotspot / AirDrop / AWDL |
| **Sensors** | Accelerometer, Gyroscope, Magnetometer, Ambient Light, Hall Sensor | — | — |
| **iPadOS System & Apps** | SpringBoard, Multitasking, Safari, Files, Photos, Stock Apps, Sileo + ElleKit, TrollStore | 3rd-Party `.ipa` Apps & Games | Apple Account / iCloud / App Store / iMessage / FaceTime / Find My / Handoff, APNs, Siri / Dictation / Screen Time |

<sub>*Note: Features absent from Xiaomi Pad 5 (`nabu`) hardware — Face ID / Touch ID, GPS, Cellular / SIM, wireless charging, and USB-C DisplayPort — are omitted.*</sub>

<details>
<summary>📋 Full Feature-by-Feature Matrix (74 features: 54 ✅ · 6 ⚠️ · 14 ❌)</summary>

<br>

#### 1. Boot & Storage
| Feature | Status | Notes |
|---|:-:|---|
| UEFI loader | ✅ | Custom Project Silicium UEFI chainloader |
| Boot menu | ✅ | HakiOS, HakiOS with `/var` in RAM, data reset (confirmed), charging, fastboot, power off, and Android when it is still installed; Vol- moves, Vol+ chooses |
| Offline charging screen | ✅ | Shown when the charger powers the tablet on or the battery is under 15 %: level, fast/normal indicator, charger type, input and battery current, mAh; Vol+ starts HakiOS, unplugging powers off |
| Brick-proof Dual-Boot DSU (APK / TWRP) | ✅ | One-shot A/B launch alongside Android |
| Standalone iPadOS (`super` + full `userdata`) | ✅ | 2-in-1 TWRP / OrangeFox ZIP |
| Unplugged boot | ✅ | Boots on battery without USB |
| Persistent HFS+ `/private/var` | ✅ | `userdata_gsi` or full `userdata`; after an unclean reset fsck-lite repairs the volume (cross-linked blocks copied, inconsistency mark cleared when sound, primary header rebuilt from the alternate) instead of falling back to `/var` in RAM |
| Persistent boot logs | ⚠️ | Saved to `logdump` every 10–30 s while running; previous run via `fastboot oem lastlog` and over MTP in `HakiOS Logs` (awaiting on-device verification) |
| Clean UI shutdown back to Android | ✅ | Restores Android cleanly in Dual-Boot |
| Non-destructive system updates | ✅ | Keeps apps and user files |
| APFS encryption / Data Protection (SEP) | ❌ | No Apple SEP; uses unencrypted HFS+ |
| Apple OTA updates | ❌ | Updates delivered via HakiOS releases |

#### 2. CPU, Thermal & Power
| Feature | Status | Notes |
|---|:-:|---|
| 8-core Snapdragon 860 (Kryo 485) | ✅ | Full SMP across all clusters |
| Dynamic `cpufreq` & Prime/Gold UI core pinning | ✅ | UI/compositor pinned to Prime/Gold |
| Thermal management | ✅ | TSENS monitoring & 75/68/86°C throttling |
| Battery telemetry (`PM8150B`) | ✅ | Percentage, voltage, current, status |
| USB-C QC/DCP/CDP charging + JEITA | ✅ | 5 V up to 3 A (~15 W, about 2.5 A into the battery), in the system and on the charging screen; 9 V is not requested |
| 33 W fast charge (QC3 / PD 9 V, `BQ25970` charge pumps) | ❌ | Needs a charge-pump driver; 9 V input collapsed to 50 mA on the main charger |
| Low-power screen-off sleep | ✅ | 2 Hz VSync, 300 MHz standby OPP, KTZ8866/NT36523 sleep (-43..-70 mA), 95 ms wake |
| Deep S3 suspend-to-RAM | ⚠️ | Uses more overnight battery than Android |

#### 3. Display & GPU
| Feature | Status | Notes |
|---|:-:|---|
| 11" 1600×2560 @ 120 Hz direct scanout | ✅ | Native 120 Hz DPU scanout & IOMFB VSync |
| Brightness slider & smooth ramp | ✅ | Control Center / Settings backlight control |
| Auto-Brightness | ✅ | SLPI `tcs3701` ALS wired to `hw.backlight.auto` |
| Adreno 640 Metal GPU (`HakiosMetal`) | ✅ | RGBA16Float UBWC, 352 MiB pool, shader cache |
| Native screenshots (Power + Vol Up) | ✅ | GPU-synced, saved to Photos |
| Auto-rotation (0° / 90° / 180° / 270°) | ✅ | Full 4-way orientation switching |
| Night Shift (Hardware DPU PCC) | ✅ | SM8150 DSPP0/DSPP1 PCC v4 color warmth in Control Center & Settings (no True Tone sensor) |
| AirPlay / Sidecar | ❌ | Requires Apple AWDL / Continuity |

#### 4. Touch, Stylus & Controls
| Feature | Status | Notes |
|---|:-:|---|
| 10-point multi-touch (`NT36523`) | ✅ | Full 10-finger capacitive touch |
| Power & Volume buttons | ✅ | Sleep/wake, volume, screenshots |
| Magnetic Smart Cover (Hall sensor) | ✅ | Automatic cover wake/sleep |
| On-screen iPadOS keyboard | ✅ | Portrait & landscape layouts |
| External BT / USB keyboards & mice | ⚠️ | Virtual BT HID bridge wired (pending live verification); USB HID Interrupt IN implemented |
| Xiaomi Smart Pen / Apple Pencil | ❌ | Unsupported |
| Pogo-pin Xiaomi Keyboard Cover | ❌ | Unsupported |

#### 5. Audio & Video
| Feature | Status | Notes |
|---|:-:|---|
| Quad speakers (`4× CS35L41`, rotation-aware stereo) | ✅ | Stereo follows tablet orientation |
| Built-in top & main microphones | ✅ | Voice recording & system input |
| Media playback & volume control | ✅ | System & in-app playback |
| Venus 4xx HW video decode (H.264 / HEVC) | ✅ | VideoToolbox `venus=2`, stay-booted PAS; H.264 streaming decode live-verified |
| Venus 4xx HW video encode | ⚠️ | Work in progress |
| Bluetooth A2DP Audio | ✅ | Live-verified Bluetooth headphones via `BTAudioHALPlugin` (`BTAvrcp` / `BTLEServer`) |
| USB-C audio DAC / headphones | ❌ | Needs USB Host / OTG stack |
| Dolby Atmos / Spatial Audio | ❌ | Unsupported |

#### 6. Cameras
| Feature | Status | Notes |
|---|:-:|---|
| Rear camera (`OV13B10`, 13 MP) | ✅ | 30 fps preview, tap-to-focus, photos |
| Front camera (`OV8856`, 8 MP) | ✅ | 1× preview, photos |
| 1080p H.264 video recording (rear & front) | ✅ | Full HD capture on both cameras |
| Rear LED Flash / Torch | ✅ | PM8150L flash LED v2 @ `0x5d3`, 150 mA cap & Control Center toggle, live-verified |
| 4K / Slow-Mo / ProRAW | ❌ | Unsupported |

#### 7. Networking & Connectivity
| Feature | Status | Notes |
|---|:-:|---|
| Wi-Fi 2.4 GHz (`WCN3990`) | ✅ | HT20 2×2, Open / WPA2 |
| Wi-Fi 5 GHz (`WCN3990`) | ✅ | WCN3990 VHT80 2×2 MIMO, 32-slot pipelined TX, ~400 Mbps measured, Open/WPA2 |
| Wi-Fi 5 GHz DFS channels & CSA | ✅ | Channels 52–64 & 100–144 with CSA |
| USB Ethernet (`usbnet`) | ✅ | PC internet sharing over USB |
| MTP file transfer | ✅ | Internal storage (`/private/var/mobile/Media`) on the PC next to fastboot, after the boot sound; ~12 MB/s from the tablet, ~1.8 MB/s to it |
| Bluetooth (`WCN3990`, discovery / pairing / A2DP) | ✅ | Discovery, pairing & A2DP audio live-verified; virtual BT HID bridge wired |
| USB Host / OTG (drives, hubs, peripherals) | ⚠️ | xHCI enumeration, config parsing & HID keyboard/mouse Interrupt IN implemented |
| Wi-Fi WPA3 / 802.1X Enterprise | ❌ | Unsupported |
| Personal Hotspot / AirDrop / AWDL | ❌ | Unsupported |

#### 8. Sensors
| Feature | Status | Notes |
|---|:-:|---|
| Accelerometer | ✅ | Orientation & motion |
| Gyroscope | ✅ | Angular velocity |
| Magnetometer (Compass) | ✅ | Heading & compass |
| Ambient Light Sensor | ✅ | Auto-brightness |
| Hall Sensor (Smart Cover) | ✅ | Magnetic cover wake/sleep |

#### 9. iPadOS System, Apps & Services
| Feature | Status | Notes |
|---|:-:|---|
| SpringBoard, Dock, Control Center, Spotlight | ✅ | Full iPadOS 27.2 shell |
| Multitasking (Split View, Slide Over, App Switcher) | ✅ | Native window multitasking |
| Safari (WebGL / Metal, local Downloads) | ✅ | Hardware-accelerated, saves to Files |
| Files.app | ✅ | Local storage, folders, file picker, Save to Files |
| Photos.app | ✅ | Viewing, camera roll, screenshots |
| Stock apps | ✅ | Settings, Notes, Calendar, Clock, Calculator, Camera, Reminders |
| Sileo + Procursus + ElleKit tweaks | ✅ | Preinstalled package manager & tweaks |
| TrollStore IPA installation + file picker | ✅ | Preinstalled permanent IPA sideloading |
| 3rd-party `.ipa` apps & games (via TrollStore) | ⚠️ | Most UIKit/Metal apps work; FairPlay DRM / App Store receipts / niche Metal features may fail |
| Apple Account / iCloud / App Store / iMessage / FaceTime / Find My / Handoff | ❌ | Requires Apple SEP / FairPlay |
| APNs Push Notifications | ❌ | Requires Apple SEP / FairPlay |
| Siri / Dictation / Screen Time | ❌ | Unsupported |

For full hardware notes and roadmap, see [**`guide/English/status.md`**](guide/English/status.md).

</details>

---

## `18.6.2` vs `27.2`

| | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2)** *(recommended)* | **`27.2`** *(current / default branch)* |
|---|---|---|
| **iPadOS Build** | iPadOS 18.6.2 (`22G100`) | iPadOS 27.2 (`24B119`) |
| **UI & Visuals** | Classic iPadOS 18 UI (lighter GPU load) | Latest UI with Liquid Glass |
| **120 Hz Performance** | Lower compositor overhead, cooler sustained 120 Hz | Smooth 120 Hz Metal |
| **Apps & Tweaks** | Broadest iOS 18 TrollStore & ElleKit compatibility | Newer SDK ecosystem |
| **Release** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## Credits & Community

- **Maintainer:** [hxfuxyy](https://github.com/hxfuxyy)
- **Community Chat:** [HakiOS Telegram](https://t.me/ipadosnabu)
- **Issue Tracker:** [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues)
- **Licenses:** Kernel, loader & userland derived from XNU/HakiOS under [APSL-2.0](LICENSES/other/APSL-2.0); repository tools, tests, device packages & docs under [MIT](LICENSES/preferred/MIT). See [NOTICE.md](NOTICE.md) for third-party attributions.

HakiOS is an independent project and distributes no Apple software or proprietary device firmware. Built on Apple's open-source XNU and HFS+, the original HakiOS kernel work, [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) UEFI, `libdeflate`, `libzbitmap`, and Qualcomm Linux driver documentation.

<sub>Apple, iPad, iPadOS, and Metal are trademarks of Apple Inc. Xiaomi is a trademark of Xiaomi Inc.</sub>
