<div align="center">

# HakiOS — iPadOS 18.6.2 on Xiaomi Pad 5

<img src="Documentation/assets/nabu-home-screen.png" width="420" alt="HakiOS iPadOS 18.6.2 on Xiaomi Pad 5">

**Native iPadOS on `nabu`** · Snapdragon 860 · Adreno 640 · 120 Hz

[![Release 18.6.2](https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=18.6.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=18.6.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram](https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](NOTICE.md)

**English** · [Українська](guide/Ukrainian/README.md) · [Русский](guide/Russian/README.md)

**`18.6.2`** *(this branch, `22G100`)* · [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) *(default, `24B119`)*

</div>

iPadOS 18.6.2 (iPad 9 `iPad12,1` IPSW) running on Apple's open-source XNU kernel through a custom UEFI loader. Install it as a **Dual-Boot** next to Android (DSU, no PC needed) or as **Standalone** iPadOS on the full internal storage.

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) only.** The Pad 5 Pro (`elish`) and other tablets will fail or brick. Back up your data first, and follow this guide rather than video tutorials, which are usually outdated.

---

## 🚀 Get Started

| | Guide | What's inside |
|:-:|---|---|
| 1 | [**Read First**](guide/English/important.md) | Device check, requirements, Dual-Boot vs. Standalone |
| 2 | [**Installation**](guide/English/install.md) | No-PC APK, TWRP / OrangeFox ZIP, or PC `adb` / `fastboot` |
| 3 | [**Updating**](guide/English/update.md) | New `system.img` / `boot.img` without losing data |
| 4 | [**Uninstall**](guide/English/uninstall.md) | Back to Android from any mode |

[TWRP / OrangeFox flasher](Documentation/twrp-flashing.md) · [Troubleshooting & FAQ](guide/English/troubleshooting.md) · [Building from source](guide/English/building.md) · [Technical docs](Documentation/README.md) · [Status & roadmap](guide/English/status.md)

---

## 📋 Feature Matrix

**72 features: 54 ✅ works · 8 ⚠️ partial · 10 ❌ not supported**

| Category | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Boot & Storage](#-boot--storage) | 7 | 0 | 2 |
| [CPU, Thermal & Power](#-cpu-thermal--power) | 6 | 1 | 0 |
| [Display & GPU](#-display--gpu) | 7 | 0 | 1 |
| [Touch & Controls](#-touch--controls) | 4 | 1 | 2 |
| [Audio & Video](#-audio--video) | 7 | 0 | 1 |
| [Cameras](#-cameras) | 3 | 2 | 0 |
| [Networking](#-networking) | 7 | 1 | 1 |
| [Sensors](#-sensors) | 5 | 0 | 0 |
| [System & Apps](#-system--apps) | 8 | 3 | 3 |

### 💾 Boot & Storage
| Feature | | Notes |
|---|:-:|---|
| UEFI loader | ✅ | Project Silicium chainloader |
| Dual-Boot DSU (APK / TWRP) | ✅ | One-shot launch next to Android |
| Standalone (`super` + full `userdata`) | ✅ | TWRP / OrangeFox ZIP |
| Unplugged boot | ✅ | Boots on battery |
| Persistent HFS+ `/private/var` | ✅ | `userdata_gsi` or full `userdata` |
| Clean shutdown back to Android | ✅ | |
| Non-destructive updates | ✅ | Keeps apps and files |
| APFS encryption / SEP | ❌ | No Apple SEP |
| Apple OTA updates | ❌ | Updates come as HakiOS releases |

### ⚡ CPU, Thermal & Power
| Feature | | Notes |
|---|:-:|---|
| 8-core Snapdragon 860 | ✅ | Full SMP |
| `cpufreq` & UI core pinning | ✅ | Compositor on Prime/Gold |
| Thermal management | ✅ | TSENS, 75/68/86 °C limits |
| Battery telemetry (`PM8150B`) | ✅ | |
| QC / DCP / CDP fast charging + JEITA | ✅ | |
| Screen-off sleep (Tier-1 / Tier-2) | ✅ | Silver cores, −43…−70 mA, 95 ms wake |
| Deep S3 suspend | ⚠️ | Higher overnight drain than Android |

### 🖥️ Display & GPU
| Feature | | Notes |
|---|:-:|---|
| 1600×2560 @ 120 Hz scanout | ✅ | Direct DPU scanout |
| Brightness slider | ✅ | |
| Auto-brightness | ✅ | `tcs3701` ALS |
| Adreno 640 Metal (`HakiosMetal`) | ✅ | UBWC, shader cache |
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
| External BT / USB keyboards & mice | ⚠️ | Implemented, not live-verified |
| Smart Pen / Apple Pencil | ❌ | |
| Pogo-pin keyboard cover | ❌ | |

### 🔊 Audio & Video
| Feature | | Notes |
|---|:-:|---|
| Quad speakers (`4× CS35L41`) | ✅ | Rotation-aware stereo, auto-recovery |
| Microphones | ✅ | |
| Media playback & volume | ✅ | |
| Venus HW decode (H.264 / HEVC) | ✅ | |
| Venus HW encode (H.264) | ✅ | |
| Bluetooth A2DP | ✅ | |
| USB-C audio (UAC1 / UAC2) | ✅ | Hot-swap |
| Dolby Atmos / Spatial Audio | ❌ | |

### 📷 Cameras
| Feature | | Notes |
|---|:-:|---|
| Rear 13 MP (`OV13B10`) | ⚠️ | Preview works, photo saving under investigation |
| Front 8 MP (`OV8856`) | ✅ | |
| 1080p H.264 video | ✅ | Both cameras |
| Flashlight (Control Center) | ✅ | |
| LED flash for photos | ⚠️ | In progress |

### 📶 Networking
| Feature | | Notes |
|---|:-:|---|
| Wi-Fi 2.4 GHz (`WCN3990`) | ✅ | |
| Wi-Fi 5 GHz | ✅ | VHT80 2×2, ~400 Mbps |
| 5 GHz DFS & CSA | ✅ | |
| WPA3-SAE | ✅ | |
| USB Ethernet (`usbnet`) | ✅ | |
| Bluetooth | ✅ | Pairing, A2DP |
| USB OTG mass storage | ✅ | Hot-plug automount in Files |
| WPA2 / WPA3-Enterprise (802.1X) | ⚠️ | Not live-verified |
| Hotspot / AirDrop / AWDL | ❌ | |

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
| Safari | ✅ | Metal, local downloads |
| Files | ✅ | Folders, Save to Files |
| Files rename | ✅ | |
| Photos | ✅ | |
| Stock apps | ✅ | |
| Sileo + ElleKit | ✅ | |
| TrollStore | ⚠️ | File picker under investigation |
| Location Services | ⚠️ | Needs a new system image |
| 3rd-party `.ipa` apps & games | ⚠️ | Most work; DRM may fail |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Needs SEP / FairPlay |
| Push notifications (APNs) | ❌ | Needs SEP / FairPlay |
| Siri / Dictation / Screen Time | ❌ | |

### ⚠️ Known issues
- **Camera photos are not saved** — preview and video work; the still is captured but Camera.app drops it (`-11800` / `-16808`)
- **TrollStore file picker** — tapping an `.ipa` does nothing
- **Weather / Location Services** — `locationd` crashes until the next system image (`system18-ipad.apfs`) is installed
- **Fastboot over USB** stops answering after the cable is re-plugged while iPadOS runs; reboot to recover
- **LED flash for photos** — waits for the photo-saving fix

<sub>Hardware the tablet doesn't have (Face ID, Touch ID, GPS, cellular, wireless charging, DisplayPort, 4K / Slow-Mo) is not listed.</sub>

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
