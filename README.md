<div align="center">

# HakiOS — iPadOS 27.2 on Xiaomi Pad 5

<img src="Documentation/assets/nabu-home-screen.png" width="420" alt="HakiOS iPadOS 27.2 on Xiaomi Pad 5">

**Native iPadOS on `nabu`** · Snapdragon 860 · Adreno 640 · 120 Hz

[![Release 27.2](https://img.shields.io/badge/Release-iPadOS%2027.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram](https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](NOTICE.md)

**English** · [Українська](guide/Ukrainian/README.md) · [Русский](guide/Russian/README.md)

**`27.2`** *(this branch, default, `24B119`)* · [`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2) *(`22G100`, smoother and lighter on battery)*

</div>

iPadOS 27.2 (iPad 9 `iPad12,1` IPSW) running on Apple's open-source XNU kernel through a custom UEFI loader. Install it as a **Dual-Boot** next to Android (DSU, no PC needed) or as **Standalone** iPadOS on the full internal storage.

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) only.** The Pad 5 Pro (`elish`) and other tablets will fail or brick. Back up your data first, and follow this guide rather than video tutorials, which are usually outdated.

---

## 🚀 Install

Download every file from one release on the [Releases page](https://github.com/hxfuxyy/iPadOS-nabu/releases), verify it with `SHA256SUMS.txt`, then pick a method:

| Method | Keeps Android | PC | Guide |
|---|:-:|:-:|---|
| Dual-Boot with HakiOS Installer APK *(recommended)* | ✅ | – | [A](guide/English/install.md#a-dual-boot-with-hakios-installer-apk-no-pc) |
| Dual-Boot, RAM boot with `fastboot boot` | ✅ | ✅ | [B](guide/English/install.md#b-dual-boot-from-a-pc-fastboot-boot) |
| Dual-Boot with TWRP / OrangeFox ZIP (`Vol+`) | ✅ | – | [C](guide/English/install.md#c-dual-boot-with-the-twrp--orangefox-zip-vol) |
| Standalone with TWRP / OrangeFox ZIP (`Vol-`), erases Android | ❌ | – | [D](guide/English/install.md#d-standalone-with-the-twrp--orangefox-zip-vol-) |

[Read first](guide/English/important.md) · [Install](guide/English/install.md) · [Update](guide/English/update.md) · [Uninstall](guide/English/uninstall.md) · [Troubleshooting](guide/English/troubleshooting.md) · [TWRP details](Documentation/twrp-flashing.md) · [Building](guide/English/building.md) · [Technical docs](Documentation/README.md) · [Status](guide/English/status.md)

Інструкція українською: [встановлення](guide/Ukrainian/install.md) · Инструкция на русском: [установка](guide/Russian/install.md)

---

## 📋 Feature Matrix

**77 features: 55 ✅ works · 8 ⚠️ partial · 14 ❌ not working**

| Category | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Boot & Storage](#-boot--storage) | 9 | 1 | 2 |
| [CPU, Thermal & Power](#-cpu-thermal--power) | 6 | 1 | 1 |
| [Display & GPU](#-display--gpu) | 6 | 1 | 1 |
| [Touch & Controls](#-touch--controls) | 6 | 0 | 1 |
| [Audio & Video](#-audio--video) | 4 | 1 | 3 |
| [Cameras](#-cameras) | 3 | 0 | 1 |
| [Networking](#-networking) | 7 | 2 | 2 |
| [Sensors](#-sensors) | 5 | 0 | 0 |
| [System & Apps](#-system--apps) | 8 | 2 | 3 |

### 💾 Boot & Storage
| Feature | | Notes |
|---|:-:|---|
| UEFI loader | ✅ | Project Silicium chainloader |
| Boot menu | ✅ | HakiOS, data reset, charging, fastboot, power off, Android |
| Offline charging screen | ✅ | Level, charger type, currents; light off after 5 s, any key wakes it |
| Dual-Boot DSU (APK / TWRP) | ✅ | One-shot launch next to Android |
| Standalone (`super` + full `userdata`) | ✅ | TWRP / OrangeFox ZIP |
| Unplugged boot | ✅ | Boots on battery |
| Persistent HFS+ `/private/var` | ✅ | `userdata_gsi` or full `userdata`; repaired after an unclean reset, but repeated hard power-offs have corrupted it beyond repair; a blank DSU data volume is formatted on first boot with `hfs_wipe_damaged=1` |
| Persistent boot logs | ⚠️ | Kept in reserved RAM across warm reboots (`fastboot oem lastlog`, `oem lastpanic`) and saved to `/private/var/log/hakios`; awaiting a direct warm-reboot test |
| Clean shutdown back to Android | ✅ | |
| Non-destructive updates | ✅ | Keeps apps and files |
| APFS encryption / SEP | ❌ | No Apple SEP |
| Apple OTA updates | ❌ | Updates come as HakiOS releases |

### ⚡ CPU, Thermal & Power
| Feature | | Notes |
|---|:-:|---|
| 8-core Snapdragon 860 | ✅ | Full SMP |
| `cpufreq` & UI core pinning | ✅ | Compositor on Prime/Gold |
| Thermal management | ✅ | TSENS, 83/76/92 °C limits |
| Battery telemetry (`PM8150B`) | ✅ | |
| QC / DCP / CDP charging + JEITA | ✅ | 5 V up to 3 A |
| 33 W fast charge (`BQ25970`) | ❌ | LN8000 charge pump detected and initialised; USB-PD negotiation does not start, charging stays at 500 mA |
| Screen-off sleep | ✅ | −43…−70 mA, 95 ms wake |
| Deep S3 suspend | ⚠️ | PSCI standby, DDR floor, paused sensors and Wi-Fi power save while dark; overnight drain not measured yet |

### 🖥️ Display & GPU
| Feature | | Notes |
|---|:-:|---|
| 1600×2560 @ 120 Hz scanout | ✅ | Direct DPU scanout |
| Brightness & auto-brightness | ✅ | `tcs3701` ALS |
| Adreno 640 Metal (`HakiosMetal`) | ✅ | UBWC, shader cache |
| Smooth Liquid Glass | ⚠️ | Smoother than before, still short of a steady 120 Hz; about 1 s between tapping an icon and the app-open animation |
| Screenshots | ✅ | Saved to Photos |
| Auto-rotation | ✅ | All 4 orientations |
| Night Shift | ✅ | Hardware DSPP PCC |
| AirPlay / Sidecar | ❌ | Needs AWDL / Continuity |

### ✋ Touch & Controls
| Feature | | Notes |
|---|:-:|---|
| 10-point touch (`NT36523`) | ✅ | |
| Power & volume buttons | ✅ | |
| Smart Cover (Hall sensor) | ✅ | |
| On-screen keyboard | ✅ | |
| Pogo-pin keyboard cover | ✅ | `xiaomi_kb`; Caps Lock LED awaiting verification |
| External BT / USB keyboards & mice | ✅ | USB keyboards through hubs, consumer keys, re-plug recovery; mice untested |
| Smart Pen / Apple Pencil | ❌ | |

### 🔊 Audio & Video
| Feature | | Notes |
|---|:-:|---|
| Quad speakers (`4× CS35L41`) | ✅ | Rotation-aware stereo |
| Microphones | ✅ | |
| Media playback & volume | ✅ | |
| Venus HW decode (H.264 / HEVC) | ❌ | Decoding stops after the stream changes format, so YouTube videos do not load |
| Bluetooth A2DP | ✅ | |
| Venus HW encode | ❌ | Video recording hangs at 00:00 |
| USB-C audio (UAC1/UAC2) | ⚠️ | Composite headsets, devices behind hubs and a USB output in iPadOS are implemented; awaiting test |
| Dolby Atmos / Spatial Audio | ❌ | |

### 📷 Cameras
| Feature | | Notes |
|---|:-:|---|
| Rear 13 MP (`OV13B10`) | ✅ | Preview, tap-to-focus, photos |
| Front 8 MP (`OV8856`) | ✅ | |
| 1080p H.264 video | ❌ | Recording hangs at 00:00 |
| LED flash / flashlight | ✅ | Control Center toggle |

### 📶 Networking
| Feature | | Notes |
|---|:-:|---|
| Wi-Fi 2.4 GHz (`WCN3990`) | ✅ | |
| Wi-Fi 5 GHz | ✅ | VHT80 2×2, ~400 Mbps |
| 5 GHz DFS & CSA | ✅ | |
| Wi-Fi auto-join | ❌ | WPA2 networks join manually; open networks do not join, no rejoin after a reboot, status-bar icon grey |
| USB Ethernet (`usbnet`) | ✅ | |
| MTP file transfer | ✅ | Internal storage next to fastboot |
| Bluetooth | ✅ | Pairing, A2DP |
| USB host / OTG | ⚠️ | Hubs, keyboards and USB audio work; flash drives are detected but mounting fails, the folder in Files stays empty |
| WPA3-SAE | ✅ | |
| WPA2/WPA3-Enterprise 802.1X | ⚠️ | Implemented, awaiting live test (no PMF-required WPA3-Enterprise, Suite-B, 802.11r) |
| Hotspot / AirDrop / AWDL | ❌ | Personal Hotspot shows in Settings and the access point starts, but devices cannot connect; no AirDrop/AWDL |

### 🧭 Sensors
| Feature | | Notes |
|---|:-:|---|
| Accelerometer | ✅ | |
| Gyroscope | ✅ | |
| Magnetometer | ✅ | |
| Ambient light | ✅ | |
| Hall sensor | ✅ | |

### 📱 System & Apps
| Feature | | Notes |
|---|:-:|---|
| SpringBoard, Dock, Control Center, widgets | ✅ | |
| Multitasking | ✅ | Split View, Slide Over |
| Safari | ⚠️ | Metal, local downloads; smoother scrolling; YouTube videos do not load |
| Files | ✅ | Folders, file picker, Save to Files |
| Photos | ✅ | |
| Stock apps | ✅ | |
| Sileo + ElleKit | ✅ | |
| TrollStore | ✅ | Permanent IPA sideloading |
| 3rd-party `.ipa` apps & games | ✅ | DRM / App Store receipts may fail |
| iPhone-only & old iPad apps full screen | ⚠️ | Awaiting verification across apps |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Needs SEP / FairPlay |
| Push notifications (APNs) | ❌ | Needs SEP / FairPlay |
| Siri / Dictation / Screen Time | ❌ | |

<sub>Hardware the tablet doesn't have (Face ID, Touch ID, GPS, cellular, wireless charging, DisplayPort, 4K / Slow-Mo / ProRAW) is not listed.</sub>

---

## 🔀 `18.6.2` vs `27.2`

| | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2)** | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** |
|---|---|---|
| **Build** | iPadOS 18.6.2 `22G100` | iPadOS 27.2 `24B119` |
| **Interface** | Classic iPadOS 18 | Liquid Glass |
| **Smoothness** | Smoother, lighter on the GPU | Heavier visual effects |
| **Battery** | Lasts longer | Drains faster |
| **Heat** | Runs cooler | Warmer under load |
| **Apps & tweaks** | Widest TrollStore / ElleKit support | Newer SDK apps |
| **Pick it for** | Everyday use and battery life | The newest look |
| **Release** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## ❤️ Credits

Built on Apple's open-source **XNU** and **HFS+**, [**Project Silicium**](https://github.com/Project-Silicium/Mu-Silicium) UEFI, `libdeflate`, `libzbitmap` and Qualcomm Linux driver documentation. Everyone who worked on HakiOS is listed under [**Contributors**](https://github.com/hxfuxyy/iPadOS-nabu/graphs/contributors).

💬 [Telegram](https://t.me/ipadosnabu) · 🐞 [Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues) · 📜 Kernel, loader & userland: [APSL-2.0](LICENSES/other/APSL-2.0) · tools, tests & docs: [MIT](LICENSES/preferred/MIT) · [NOTICE.md](NOTICE.md)

<sub>HakiOS is an independent project and distributes no Apple software or proprietary firmware. Apple, iPad, iPadOS and Metal are trademarks of Apple Inc. Xiaomi is a trademark of Xiaomi Inc.</sub>
