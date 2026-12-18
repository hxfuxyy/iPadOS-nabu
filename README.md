# HakiOS: iPadOS 27.2 on the Xiaomi Pad 5

<img src="Documentation/assets/nabu-home-screen.png" width="420" alt="HakiOS iPadOS 27.2 on Xiaomi Pad 5">

[![CI Check](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml/badge.svg?branch=27.2)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)

Install guides: English ([install](guide/English/install.md)) · Українською ([встановлення](guide/Ukrainian/install.md)) · Русский ([установка](guide/Russian/install.md))

HakiOS runs iPadOS 27.2 (build `24B119`, from the iPad 9 `iPad12,1` IPSW) on the Xiaomi Pad 5 (`nabu`: Snapdragon 860, Adreno 640, 120 Hz panel). It boots Apple's open-source XNU kernel through a custom UEFI loader. You can install it as Dual-Boot next to Android (through Android's DSU, no PC needed) or as Standalone iPadOS on the whole internal storage. This branch, `27.2`, is the default. The [`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2) branch (`22G100`) is smoother and uses less battery.

> [!WARNING]
> Xiaomi Pad 5 (`nabu`) only. On the Pad 5 Pro (`elish`) or any other tablet it will fail or brick the device. Back up your data first. Follow these guides, not video tutorials, which are usually out of date.

## Requirements

- A Xiaomi Pad 5 (`nabu`) with an unlocked bootloader. Unlocking wipes the tablet.
- Dual-Boot: Android 11 or newer with working DSU (`gsi_tool`), root (`su` from Magisk, KernelSU or similar), and free space for the system image, the iPadOS data (2–512 GiB, 16 GiB default) and at least 5 GiB left for Android.
- Standalone, or Dual-Boot method C: TWRP or OrangeFox for `nabu`.
- Optional, on a PC: [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`, `fastboot`), `zstd`, `sha256sum`.

Details are in [Read first](guide/English/important.md) and the [install guide](guide/English/install.md#requirements).

## Install

Download every file from one release on the [Releases page](https://github.com/hxfuxyy/iPadOS-nabu/releases) (`latest` is 27.2), check it against `SHA256SUMS.txt`, then pick a method:

| Method | Keeps Android | PC | Guide |
|---|:-:|:-:|---|
| Dual-Boot with HakiOS Installer APK (recommended) | ✅ | – | [A](guide/English/install.md#a-dual-boot-with-hakios-installer-apk-no-pc) |
| Dual-Boot, RAM boot with `fastboot boot` | ✅ | ✅ | [B](guide/English/install.md#b-dual-boot-from-a-pc-fastboot-boot) |
| Dual-Boot with TWRP / OrangeFox ZIP (`Vol+`) | ✅ | – | [C](guide/English/install.md#c-dual-boot-with-the-twrp--orangefox-zip-vol) |
| Standalone with TWRP / OrangeFox ZIP (`Vol-`), erases Android | ❌ | – | [D](guide/English/install.md#d-standalone-with-the-twrp--orangefox-zip-vol-) |

Other guides: [Update](guide/English/update.md) · [Uninstall](guide/English/uninstall.md) · [Troubleshooting](guide/English/troubleshooting.md) · [TWRP details](Documentation/twrp-flashing.md) · [Technical docs](Documentation/README.md)

## Feature matrix

69 features: 51 ✅ work, 8 ⚠️ partial, 10 ❌ not working.

| Category | ✅ | ⚠️ | ❌ |
|---|:-:|:-:|:-:|
| [Boot & Storage](#boot--storage) | 9 | 1 | 2 |
| [CPU, Thermal & Power](#cpu-thermal--power) | 6 | 1 | 1 |
| [Display & GPU](#display--gpu) | 6 | 1 | 1 |
| [Touch & Controls](#touch--controls) | 6 | 0 | 1 |
| [Audio & Video](#audio--video) | 4 | 0 | 2 |
| [Cameras](#cameras) | 4 | 0 | 0 |
| [Networking](#networking) | 7 | 4 | 0 |
| [Sensors](#sensors) | 4 | 0 | 0 |
| [System & Apps](#system--apps) | 5 | 1 | 3 |

### Boot & Storage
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

### CPU, Thermal & Power
| Feature | | Notes |
|---|:-:|---|
| 8-core Snapdragon 860 | ✅ | Full SMP |
| `cpufreq` & UI core pinning | ✅ | Compositor on Prime/Gold |
| Thermal management | ✅ | TSENS, 83/76/92 °C limits |
| Battery telemetry (`PM8150B`) | ✅ | |
| QC / DCP / CDP charging + JEITA | ✅ | 5 V up to 3 A |
| 33 W fast charge (`BQ25970`) | ❌ | LN8000 charge pump detected and initialised; USB-PD is blocked by a Type-C fault flag, charging stays slow |
| Screen-off sleep | ✅ | −43…−70 mA, 95 ms wake |
| Deep S3 suspend | ⚠️ | PSCI standby, DDR floor, paused sensors and Wi-Fi power save while dark; overnight drain not measured yet |

### Display & GPU
| Feature | | Notes |
|---|:-:|---|
| 1600×2560 @ 120 Hz scanout | ✅ | Direct DPU scanout |
| Brightness & auto-brightness | ✅ | `tcs3701` ALS |
| Adreno 640 Metal (`HakiosMetal`) | ✅ | UBWC, shader cache |
| Smooth Liquid Glass | ⚠️ | App-open animation starts right away; short freezes remain, not yet a steady 120 Hz |
| Screenshots | ✅ | Saved to Photos |
| Auto-rotation | ✅ | All 4 orientations |
| Night Shift | ✅ | Hardware DSPP PCC |
| AirPlay / Sidecar | ❌ | Needs AWDL / Continuity |

### Touch & Controls
| Feature | | Notes |
|---|:-:|---|
| 10-point touch (`NT36523`) | ✅ | |
| Power & volume buttons | ✅ | |
| Smart Cover (Hall sensor) | ✅ | |
| On-screen keyboard | ✅ | Shows whenever no keyboard cover is attached |
| Pogo-pin keyboard cover | ✅ | `xiaomi_kb`; Caps Lock LED awaiting verification |
| External BT / USB keyboards & mice | ✅ | USB keyboards through hubs, consumer keys, re-plug recovery; mice untested |
| Smart Pen / Apple Pencil | ❌ | |

### Audio & Video
| Feature | | Notes |
|---|:-:|---|
| Quad speakers (`4× CS35L41`) | ✅ | Rotation-aware stereo |
| Microphones | ✅ | |
| Media playback & volume | ✅ | |
| Venus HW decode (H.264 / HEVC) | ✅ | Two hardware sessions, frames in decode order; YouTube plays |
| USB-C audio (UAC1/UAC2) | ❌ | Headsets are detected, but plugging one in restarts SpringBoard and no audio is routed |
| Dolby Atmos / Spatial Audio | ❌ | |

### Cameras
| Feature | | Notes |
|---|:-:|---|
| Rear 13 MP (`OV13B10`) | ✅ | Preview, tap-to-focus, photos |
| Front 8 MP (`OV8856`) | ✅ | |
| 1080p H.264 video | ✅ | Both cameras, recorded with sound |
| LED flash / flashlight | ✅ | Control Center toggle |

### Networking
| Feature | | Notes |
|---|:-:|---|
| Wi-Fi 2.4 GHz (`WCN3990`) | ✅ | |
| Wi-Fi 5 GHz | ✅ | VHT80 2×2, ~400 Mbps |
| 5 GHz DFS & CSA | ✅ | |
| Wi-Fi auto-join | ⚠️ | WPA2 and open networks join; no rejoin after a reboot yet |
| USB Ethernet (`usbnet`) | ✅ | |
| MTP file transfer | ✅ | Internal storage next to fastboot |
| Bluetooth | ✅ | Pairing, A2DP |
| USB host / OTG | ⚠️ | Hubs, keyboards work; flash drives mount but show no files, and unplugging one restarts SpringBoard |
| WPA3-SAE | ✅ | |
| WPA2/WPA3-Enterprise 802.1X | ⚠️ | Implemented, awaiting live test (no PMF-required WPA3-Enterprise, Suite-B, 802.11r) |
| Hotspot / AirDrop / AWDL | ⚠️ | Personal Hotspot works (about 30 Mbps on a phone); no AirDrop/AWDL |

### Sensors
| Feature | | Notes |
|---|:-:|---|
| Accelerometer | ✅ | |
| Gyroscope | ✅ | |
| Magnetometer | ✅ | |
| Ambient light | ✅ | |

### System & Apps
| Feature | | Notes |
|---|:-:|---|
| SpringBoard, Dock, Control Center, widgets | ✅ | |
| Multitasking | ✅ | Split View, Slide Over |
| Stock apps | ✅ | |
| Sileo + ElleKit | ✅ | |
| TrollStore | ✅ | Permanent IPA sideloading |
| iPhone-only & old iPad apps full screen | ⚠️ | Awaiting verification across apps |
| Apple Account / iCloud / App Store / iMessage / FaceTime | ❌ | Needs SEP / FairPlay |
| Push notifications (APNs) | ❌ | Needs SEP / FairPlay |
| Siri / Dictation / Screen Time | ❌ | |

Hardware the tablet does not have (Face ID, Touch ID, GPS, cellular, wireless charging, DisplayPort, 4K / Slow-Mo / ProRAW) is not listed.

## Known limitations

- No Apple SEP. APFS encryption, Apple Account, iCloud, App Store, iMessage, FaceTime and push notifications (APNs) do not work.
- No Apple OTA updates. Updates come as HakiOS releases ([Update](guide/English/update.md)).
- 33 W fast charging does not work: charging stays slow.
- USB-C audio, AirPlay / Sidecar, AirDrop / AWDL, Smart Pen / Apple Pencil, Dolby Atmos / Spatial Audio, Siri, Dictation and Screen Time do not work.
- Liquid Glass animations still freeze for short moments and do not hold a steady 120 Hz.
- USB flash drives mount but show no files, and unplugging one restarts SpringBoard.
- Repeated hard power-offs have corrupted the HFS+ data volume beyond repair. Shut down from the iPadOS power-off slider.

## `18.6.2` or `27.2`

| | [`18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2) | [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) |
|---|---|---|
| Build | iPadOS 18.6.2 `22G100` | iPadOS 27.2 `24B119` |
| Interface | Classic iPadOS 18 | Liquid Glass |
| Smoothness | Smoother, lighter on the GPU | Heavier visual effects |
| Battery | Lasts longer | Drains faster |
| Heat | Runs cooler | Warmer under load |
| Apps & tweaks | Widest TrollStore / ElleKit support | Newer SDK apps |
| Pick it for | Everyday use and battery life | The newest look |
| Release | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

## Building from source

Everything builds on Linux from this repository; no Apple files are stored here. See [Documentation/building.md](Documentation/building.md). `make check` runs the lint, board, docs and host tests that need no tablet.

## Credits and license

HakiOS is built on Apple's open-source XNU and HFS+, [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) UEFI, `libdeflate`, `libzbitmap` and Qualcomm Linux driver documentation. Everyone who worked on it is listed under [Contributors](https://github.com/hxfuxyy/iPadOS-nabu/graphs/contributors).

The kernel, loader and userland are under [APSL-2.0](LICENSES/other/APSL-2.0); tools, tests and docs under [MIT](LICENSES/preferred/MIT). See [NOTICE.md](NOTICE.md).

Community: [Telegram](https://t.me/ipadosnabu) · [Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues)

HakiOS is an independent project and distributes no Apple software or proprietary firmware. Apple, iPad, iPadOS and Metal are trademarks of Apple Inc. Xiaomi is a trademark of Xiaomi Inc.
