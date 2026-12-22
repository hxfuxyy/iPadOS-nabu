<div align="center">

# HakiOS — iPadOS 27.2 on Xiaomi Pad 5

<img src="Documentation/assets/nabu-home-screen.png" width="420" alt="HakiOS iPadOS 27.2 on Xiaomi Pad 5">

**Native iPadOS on `nabu`** · Snapdragon 860 · Adreno 640 · 120 Hz

[![Source 27.2](https://img.shields.io/badge/Source-iPadOS%2027.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)
[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram](https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](NOTICE.md)

**English** · [Українська](guide/Ukrainian/install.md) · [Русский](guide/Russian/install.md)

**`27.2`** *(this branch, default, `24B119`)* · [`18.6.2-wip`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2-wip) *(`22G100`, work in progress)*

</div>

iPadOS 27.2 (iPad 9 `iPad12,1` IPSW) running on Apple's open-source XNU kernel through a custom UEFI loader. You build it yourself on a Linux PC from this repository and Apple's own servers, then install it next to Android or in place of it.

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) only.** The Pad 5 Pro (`elish`) and other tablets will fail or brick. Back up your data first, and follow this guide rather than video tutorials, which are usually outdated.

---

## ⚡ Quick start

**You need:** a Xiaomi Pad 5 with an unlocked bootloader and Magisk root, a USB cable, and a Linux PC (Arch/CachyOS, Debian/Ubuntu or Fedora) with about **40 GB free**.

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

That one command does everything and only asks what it has to:

| Step | What happens |
|---|---|
| 🔍 Check | CPU, memory, disk space, internet, missing packages (installed only with your OK) |
| 📦 Prepare | Toolchain, Theos and the iOS SDK, the tablet firmware from [`firmware/nabu`](firmware/nabu) checked by SHA-256 |
| 🍎 Download | iPadOS 27.2 `24B119` straight from Apple's CDN, verified and kept for the next run |
| 🛠️ Build | XNU kernel, the iPadOS system image and the boot image, with live progress; finished steps are reused |
| 📲 Install | Finds the tablet, checks its free space, asks how much room HakiOS gets, installs and starts it |

Run the same command again to update: only what changed is rebuilt. Everything it makes stays on your PC under `out/`.

---

## 🧭 Install methods

| | Next to Android (DSU) | Dual boot on its own partitions | Instead of Android |
|---|:-:|:-:|:-:|
| Android keeps working | ✅ | ✅ | ❌ |
| Android data kept | ✅ | ❌ wiped once | ❌ |
| Space for iPadOS | up to Android's free space | your choice | whole storage |
| Needs a recovery image | no | OrangeFox / TWRP (booted, not flashed) | OrangeFox / TWRP (booted, not flashed) |
| Status | ✅ tested | ✅ tested | 🧪 not tested yet |

- **Next to Android (DSU).** HakiOS lives in Android's Dynamic System Update slot. A normal reboot returns to Android; boot HakiOS again with `fastboot boot out/hakios.img`.
- **Dual boot on its own partitions.** Like the Windows-on-Pad-5 setup: `userdata` is shrunk and `hakios_system` + `hakios_data` are added after it. You choose how the storage is shared, the partition table is backed up to your PC first, and the other 30 partitions stay untouched. iPadOS no longer depends on Android's DSU.
- **Instead of Android.** The whole of `userdata` goes to iPadOS. The same backup lets you put Android back.

[Read first](guide/English/important.md) · [Install](guide/English/install.md) · [Update](guide/English/update.md) · [Uninstall](guide/English/uninstall.md) · [Troubleshooting](guide/English/troubleshooting.md) · [Building](guide/English/building.md) · [Technical docs](Documentation/README.md)

Інструкція українською: [встановлення](guide/Ukrainian/install.md) · Инструкция на русском: [установка](guide/Russian/install.md)

---

## 📋 Feature Matrix

**64 features: 50 ✅ works · 5 ⚠️ partial · 9 ❌ not working**

| Category | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Boot & Storage](#-boot--storage) | 8 | 0 | 1 |
| [CPU, Thermal & Power](#-cpu-thermal--power) | 6 | 1 | 1 |
| [Display & GPU](#-display--gpu) | 6 | 0 | 1 |
| [Touch & Controls](#-touch--controls) | 6 | 0 | 1 |
| [Audio & Video](#-audio--video) | 4 | 1 | 1 |
| [Cameras](#-cameras) | 4 | 0 | 0 |
| [Networking](#-networking) | 7 | 4 | 0 |
| [Sensors](#-sensors) | 4 | 0 | 0 |
| [System & Apps](#-system--apps) | 5 | 0 | 3 |

### 💾 Boot & Storage
| Feature | | Notes |
|---|:-:|---|
| UEFI loader | ✅ | Project Silicium chainloader |
| Boot menu | ✅ | Starts HakiOS straight away; hold Vol+ at the UEFI logo for HakiOS, data reset, charging, fastboot, power off, Android |
| Offline charging screen | ✅ | Select CHARGING from the boot menu. Level, charger type, currents; light off after 5 s, any key wakes it |
| Next to Android (DSU) | ✅ | Installed and started by `get-hakios.sh` |
| Own partitions next to Android | ✅ | iPadOS data survives a restart, Android still starts; [Install methods](#-install-methods) |
| Persistent HFS+ `/private/var` | ✅ | `userdata_gsi` or full `userdata`; repaired after an unclean reset, but repeated hard power-offs have corrupted it beyond repair; a blank DSU data volume is formatted on first boot with `hfs_wipe_damaged=1` |
| Clean shutdown back to Android | ✅ | |
| Non-destructive updates | ✅ | Keeps apps and files |
| APFS encryption / SEP | ❌ | No Apple SEP |

### ⚡ CPU, Thermal & Power
| Feature | | Notes |
|---|:-:|---|
| 8-core Snapdragon 860 | ✅ | Full SMP |
| `cpufreq` & UI core pinning | ✅ | Compositor on Prime/Gold |
| Thermal management | ✅ | TSENS, 83/76/92 °C limits |
| Battery telemetry (`PM8150B`) | ✅ | |
| USB-PD charging | ✅ | 9 V / 2.2 A from PD chargers |
| QC and 33 W direct charging (`LN8000`) | ❌ | QC chargers stay at 5 V / 2 A; direct charging needs a PPS charger and is untested |
| Screen-off sleep | ✅ | −43…−70 mA, 95 ms wake |
| Deep S3 suspend | ⚠️ | PSCI standby, DDR floor, paused sensors and Wi-Fi power save while dark; overnight drain not measured yet |

### 🖥️ Display & GPU
| Feature | | Notes |
|---|:-:|---|
| 1600×2560 @ 120 Hz scanout | ✅ | Direct DPU scanout |
| Brightness & auto-brightness | ✅ | `tcs3701` ALS |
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
| On-screen keyboard | ✅ | Shows whenever no keyboard cover is attached |
| Pogo-pin keyboard cover | ✅ | `xiaomi_kb`; Caps Lock LED awaiting verification |
| External BT / USB keyboards & mice | ✅ | USB keyboards through hubs, consumer keys, re-plug recovery; mice untested |
| Smart Pen / Apple Pencil | ❌ | |

### 🔊 Audio & Video
| Feature | | Notes |
|---|:-:|---|
| Quad speakers (`4× CS35L41`) | ✅ | Rotation-aware stereo |
| Microphones | ✅ | |
| Media playback & volume | ✅ | |
| Venus HW decode (H.264 / HEVC) | ✅ | Two hardware sessions, frames in decode order; YouTube plays |
| USB-C audio (UAC1/UAC2) | ⚠️ | USB dongles play; wired USB-C headsets are silent and sound also plays on the speakers |
| Dolby Atmos / Spatial Audio | ❌ | |

### 📷 Cameras
| Feature | | Notes |
|---|:-:|---|
| Rear 13 MP (`OV13B10`) | ✅ | Preview, tap-to-focus, photos |
| Front 8 MP (`OV8856`) | ✅ | |
| 1080p H.264 video | ✅ | Both cameras, recorded with sound |
| LED flash / flashlight | ✅ | Control Center toggle |

### 📶 Networking
| Feature | | Notes |
|---|:-:|---|
| Wi-Fi 2.4 GHz (`WCN3990`) | ✅ | |
| Wi-Fi 5 GHz | ✅ | VHT80 2×2, ~400 Mbps |
| 5 GHz DFS & CSA | ✅ | |
| Wi-Fi auto-join | ⚠️ | WPA2 and open networks join; no rejoin after a reboot yet |
| USB Ethernet (`usbnet`) | ✅ | |
| MTP file transfer | ✅ | Internal storage next to fastboot |
| Bluetooth | ✅ | Pairing, A2DP |
| USB host / OTG | ⚠️ | Hubs, keyboards and USB audio work; the PC sees the tablet again after OTG; flash drives do not show files yet |
| WPA3-SAE | ✅ | |
| WPA2/WPA3-Enterprise 802.1X | ⚠️ | Implemented, awaiting live test (no PMF-required WPA3-Enterprise, Suite-B, 802.11r) |
| Hotspot / AirDrop / AWDL | ⚠️ | Personal Hotspot works (about 30 Mbps on a phone); no AirDrop/AWDL |

### 🧭 Sensors
| Feature | | Notes |
|---|:-:|---|
| Accelerometer | ✅ | |
| Gyroscope | ✅ | |
| Magnetometer | ✅ | |
| Ambient light | ✅ | |

### 📱 System & Apps
| Feature | | Notes |
|---|:-:|---|
| SpringBoard, Dock, Control Center, widgets | ✅ | |
| Multitasking | ✅ | Split View, Slide Over |
| Stock apps | ✅ | |
| Sileo + ElleKit | ✅ | |
| TrollStore | ✅ | Permanent IPA sideloading |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Needs SEP / FairPlay |
| Push notifications (APNs) | ❌ | Needs SEP / FairPlay |
| Siri / Dictation / Screen Time | ❌ | |


---

## 🔀 `18.6.2` vs `27.2`

| | **[`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2-wip)** | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** |
|---|---|---|
| **Build** | iPadOS 18.6.2 `22G100` | iPadOS 27.2 `24B119` |
| **Interface** | Classic iPadOS 18 | Liquid Glass |
| **Smoothness** | Smoother, lighter on the GPU | Heavier visual effects |
| **Battery** | Lasts longer | Drains faster |
| **Heat** | Runs cooler | Warmer under load |
| **Apps & tweaks** | Widest TrollStore / ElleKit support | Newer SDK apps |
| **Pick it for** | Everyday use and battery life | The newest look |
| **Source** | [`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2-wip) | [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) |

---

## ❤️ Credits

Built on Apple's open-source **XNU** and **HFS+**, [**Project Silicium**](https://github.com/Project-Silicium/Mu-Silicium) UEFI, `libdeflate`, `libzbitmap` and Qualcomm Linux driver documentation. Everyone who worked on HakiOS is listed under [**Contributors**](https://github.com/hxfuxyy/iPadOS-nabu/graphs/contributors).

💬 [Telegram](https://t.me/ipadosnabu) · 🐞 [Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues) · 📜 Kernel, loader & userland: [APSL-2.0](LICENSES/other/APSL-2.0) · tools, tests & docs: [MIT](LICENSES/preferred/MIT) · [NOTICE.md](NOTICE.md)

<sub>HakiOS is an independent project and distributes no Apple software: iPadOS is downloaded from Apple by your own PC. The Xiaomi Pad 5 firmware in `firmware/nabu` belongs to its vendors. Apple, iPad, iPadOS and Metal are trademarks of Apple Inc. Xiaomi is a trademark of Xiaomi Inc.</sub>
