# 📊 Project Status & Hardware Compatibility

[⬅️ Back to README](../../README.md) · [📖 Read First](important.md) · [📥 Installation](install.md)

Complete feature-by-feature hardware and software compatibility matrix for **HakiOS (iPadOS 18.6.2 `22G100`)** on **Xiaomi Pad 5 (`nabu`)**.

**Legend:** ✅ Works · ⚠️ Partial / WIP · ❌ Not Working / Unsupported

---

## Summary by Category

| Category | ✅ Works | ⚠️ Partial / WIP | ❌ Not Working | Highlights |
|---|:-:|:-:|:-:|---|
| [🔁 Boot & Storage](#1-boot--storage) | 7 | 0 | 2 | UEFI, Dual-Boot DSU & Standalone, persistent HFS+, clean shutdown; no SEP/APFS or Apple OTA |
| [⚡ CPU, Thermal & Power](#2-cpu-thermal--power) | 6 | 1 | 0 | 8-core SD860, `cpufreq`, TSENS (75/68/86°C), QC/DCP/CDP fast charge, Deep Sleep Tier-1/Tier-2 (95 ms wake); S3 deep suspend WIP |
| [🎆 Display & GPU](#3-display--gpu) | 7 | 0 | 1 | 1600×2560 @ 120 Hz direct scanout, Adreno 640 Metal, `tcs3701` auto-brightness, hardware Night Shift (DPU PCC) & rotation; no AirPlay / Sidecar |
| [👆 Touch, Stylus & Controls](#4-touch-stylus--controls) | 4 | 1 | 2 | 10-point touch, buttons, Smart Cover, on-screen keyboard; BT/USB HID wired/WIP; no stylus/pogo keyboard |
| [🔊 Audio & Video](#5-audio--video) | 7 | 0 | 1 | Quad rotating stereo speakers, dual mics, Venus HW decode & H.264 encode, BT A2DP headphones, USB-C audio DAC (UAC1/UAC2); no Dolby Atmos |
| [📷 Cameras](#6-cameras) | 3 | 2 | 0 | Front 8 MP photos + 1080p H.264 video + Control Center Flashlight; rear 13 MP photo saving under investigation; LED flash for photos WIP |
| [🌐 Networking & Connectivity](#7-networking--connectivity) | 7 | 1 | 1 | 2.4/5 GHz Wi-Fi (~400 Mbps, incl. DFS/CSA), WPA3-SAE, USB Ethernet, Bluetooth (pairing & A2DP), USB OTG mass storage; 802.1X Enterprise WIP; no AirDrop/AWDL |
| [🧭 Sensors](#8-sensors) | 5 | 0 | 0 | Accelerometer, gyroscope, magnetometer, `tcs3701` ambient light, Smart Cover Hall sensor |
| [📱 iPadOS System, Apps & Services](#9-ipados-system-apps--services) | 8 | 3 | 3 | SpringBoard, Multitasking, Safari, Files, Photos, Sileo; TrollStore file picker & Location Services WIP; no Apple ID/iCloud/App Store/APNs |
| **Total (72 features)** | **54** | **8** | **10** | |

<sub>*Note: Features absent from Xiaomi Pad 5 (`nabu`) hardware — Face ID / Touch ID, GPS, Cellular / SIM, wireless charging, USB-C DisplayPort, and 4K / Slow-Mo / ProRAW camera modes — are omitted.*</sub>

---

## 1. Boot & Storage

| Feature | Status | Details |
|---|:-:|---|
| **UEFI Loader** | ✅ | Custom Project Silicium (`Mu-Silicium`) UEFI chainloader tailored for `nabu` |
| **Brick-proof Dual-Boot DSU (APK / TWRP)** | ✅ | No-PC one-shot A/B launch from the Android HakiOS Installer APK or TWRP / OrangeFox |
| **Standalone iPadOS (`super` + full `userdata`)** | ✅ | Dedicated install using full internal storage via the 2-in-1 TWRP / OrangeFox ZIP |
| **Unplugged Boot** | ✅ | Boots cleanly on battery without a USB cable attached (`fastboot boot` PC fallback also supported) |
| **Persistent HFS+ `/private/var`** | ✅ | User data, apps, and settings persist across reboots (`userdata_gsi` in Dual-Boot or full `userdata` in Standalone) |
| **Clean UI Shutdown Back to Android** | ✅ | Shutting down from the iPadOS UI cleanly restores Android on the next boot in Dual-Boot mode |
| **Non-Destructive System Updates** | ✅ | Upgrade `system.img` and `boot.img` without wiping installed apps or personal files |
| **APFS Encryption / Data Protection (SEP)** | ❌ | Requires Apple Secure Enclave Processor (SEP); HakiOS uses unencrypted HFS+ |
| **Apple OTA Updates** | ❌ | Requires Apple-signed firmware and SEP attestation; updates are distributed through HakiOS releases |

---

## 2. CPU, Thermal & Power

| Feature | Status | Details |
|---|:-:|---|
| **8-Core Snapdragon 860 (Kryo 485)** | ✅ | Full 8-core SMP bring-up across Silver, Gold, and Prime CPU clusters |
| **Dynamic `cpufreq` & Prime/Gold UI Core Pinning** | ✅ | Dynamic frequency scaling with UI and compositor threads pinned to Prime & Gold cores |
| **Thermal Management** | ✅ | TSENS monitoring & 75/68/86°C throttling |
| **Battery Telemetry (`PM8150B`)** | ✅ | Accurate battery percentage, voltage, current draw, and charging status |
| **USB-C QC / DCP / CDP Fast Charging + JEITA** | ✅ | Automatic Qualcomm Quick Charge, DCP, and CDP fast charging with JEITA thermal protection |
| **Low-Power Screen-Off Sleep (Deep Sleep Tier-1 / Tier-2)** | ✅ | Silver-core sleep, 2 Hz VSync, 300 MHz standby OPP, KTZ8866 boost gate & NT36523 sleep (-43..-70 mA), 95 ms wake, live-verified |
| **Deep S3 Suspend-to-RAM** | ⚠️ | Low-power standby works reliably, but consumes more overnight battery than Android |

---

## 3. Display & GPU

| Feature | Status | Details |
|---|:-:|---|
| **11" 1600×2560 @ 120 Hz Direct Scanout** | ✅ | Native panel resolution and 120 Hz refresh via direct DPU scanout and IOMFB VSync |
| **Brightness Slider & Smooth Ramp** | ✅ | Manual brightness control in Control Center and Settings with smooth backlight ramping |
| **Auto-Brightness** | ✅ | SLPI `tcs3701` ALS wired to `hw.backlight.auto` |
| **Adreno 640 Metal GPU (`HakiosMetal`)** | ✅ | `-O2` Metal driver with RGBA16Float UBWC, 352 MiB buffer pool, and precompiled shader cache |
| **Native Screenshots (Power + Vol Up)** | ✅ | GPU-synced native screen capture saved directly to Photos |
| **Auto-Rotation (0° / 90° / 180° / 270°)** | ✅ | Full 4-way orientation switching with hardware-accelerated rotation |
| **Night Shift (Hardware DPU PCC)** | ✅ | SM8150 DSPP0/DSPP1 PCC v4 hardware color warmth in Control Center & Settings (no True Tone calibration) |
| **AirPlay / Sidecar** | ❌ | Unsupported — requires Apple AWDL, FairPlay, and Continuity services |

---

## 4. Touch, Stylus & Controls

| Feature | Status | Details |
|---|:-:|---|
| **10-Point Multi-Touch (`NT36523`)** | ✅ | Full 10-finger capacitive multi-touch via Novatek NT36523 driver |
| **Power & Volume Buttons** | ✅ | Wake/sleep, shutdown, volume up/down, and screenshot chord |
| **Magnetic Smart Cover (Hall Sensor)** | ✅ | Automatic wake on cover open and sleep on cover close |
| **On-Screen iPadOS Keyboard** | ✅ | Full portrait and landscape touch keyboard (including floating/split layouts) |
| **External BT / USB Keyboards & Mice** | ⚠️ | Virtual BT HID bridge wired (pending live verification); USB xHCI HID keyboard/mouse Interrupt IN implemented |
| **Xiaomi Smart Pen / Apple Pencil** | ❌ | Unsupported — proprietary stylus protocols are not implemented |
| **Pogo-Pin Xiaomi Keyboard Cover** | ❌ | Unsupported — proprietary pogo-pin accessory interface is not implemented |

---

## 5. Audio & Video

| Feature | Status | Details |
|---|:-:|---|
| **Quad Speakers (`4× CS35L41`, Rotation-Aware Stereo)** | ✅ | All four speakers active with stereo channels dynamically rotating to match tablet orientation |
| **Built-In Top & Main Microphones** | ✅ | Voice recording and system audio input |
| **Media Playback & Volume Control** | ✅ | System audio, in-app media playback, and hardware/UI volume controls |
| **Venus 4xx HW Video Decode (H.264 / HEVC)** | ✅ | Wired into VideoToolbox (`venus=2`) with stay-booted PAS, RAM-cached firmware, and 192 MiB 1080p pool; H.264 streaming decode live-verified |
| **Venus 4xx HW Video Encode (H.264)** | ✅ | H.264 HFI encoder session and VideoToolbox adapter with correct SYNCFRAME / CODECCONFIG buffer flags |
| **Bluetooth A2DP Audio** | ✅ | Live-verified Bluetooth headphones audio routing via `BTAudioHALPlugin` (`BTAvrcp` / `BTLEServer`) |
| **USB-C Audio DAC / Headphones (UAC1 / UAC2)** | ✅ | USB Audio Class 1/2 parser, PCM converter, and hot-swap audio output over USB Host / OTG |
| **Dolby Atmos / Spatial Audio** | ❌ | Unsupported |

---

## 6. Cameras

| Feature | Status | Details |
|---|:-:|---|
| **Rear Camera (`OV13B10`, 13 MP)** | ⚠️ | 30 fps live preview and tap-to-focus work; photo saving under investigation |
| **Front Camera (`OV8856`, 8 MP)** | ✅ | Tuned 1× live preview and still photo capture |
| **1080p H.264 Video Recording (Rear & Front)** | ✅ | Full HD video recording on both rear and front cameras |
| **Flashlight (Control Center)** | ✅ | PM8150L flash LED v2 @ `0x5d3`, 150 mA cap & Control Center toggle, live-verified |
| **Rear LED Flash for Photos** | ⚠️ | `FlashMode` (On/Auto) with AE/AF pre-flash and flash still capture in progress |

---

## 7. Networking & Connectivity

| Feature | Status | Details |
|---|:-:|---|
| **Wi-Fi 2.4 GHz (`WCN3990`)** | ✅ | HT20 2×2, Open and WPA2 networks |
| **Wi-Fi 5 GHz (`WCN3990`)** | ✅ | WCN3990 VHT80 2×2 MIMO, 32-slot pipelined TX, ~400 Mbps measured, Open/WPA2 |
| **Wi-Fi 5 GHz DFS Channels & CSA** | ✅ | DFS channels 52–64 and 100–144 with Channel Switch Announcement (CSA) |
| **USB Ethernet (`usbnet`)** | ✅ | Share a Linux PC's internet connection over USB via `scripts/usb-internet.sh` |
| **Bluetooth (`WCN3990`, Discovery / Pairing / A2DP)** | ✅ | Discovery, pairing, Qualcomm IBS sleep/wake, 3 Mbps UART, Wi-Fi coexistence, and A2DP audio live-verified; virtual BT HID bridge wired |
| **USB Host / OTG Mass Storage (Hot-Plug Automount)** | ✅ | xHCI Bulk-Only (BOT/SCSI) drives, MBR/GPT slices `/dev/usb_disk0s1..s8`, Type-C hot-plug and Files.app automount with hot-swap |
| **Wi-Fi WPA3-SAE** | ✅ | WCN3990 SAE P-256 Commit/Confirm with BIP-CMAC-128 management frame protection |
| **Wi-Fi WPA2 / WPA3-Enterprise (802.1X)** | ⚠️ | AKM 00-0F-AC:1/5 via `eapolclient` with SHA256 EAPOL-Key handshake, awaiting live test; PMF-required WPA3-Enterprise, Suite-B, and 802.11r are not supported |
| **Personal Hotspot / AirDrop / AWDL** | ❌ | Unsupported — requires Apple AWDL and Continuity stack |

---

## 8. Sensors

| Feature | Status | Details |
|---|:-:|---|
| **Accelerometer** | ✅ | Orientation sensing, motion apps, and games |
| **Gyroscope** | ✅ | Angular velocity and motion controls |
| **Magnetometer (Compass)** | ✅ | Heading and compass orientation |
| **Ambient Light Sensor** | ✅ | Drives automatic display brightness |
| **Hall Sensor (Smart Cover)** | ✅ | Detects magnetic Smart Cover open/close for wake and sleep |

---

## 9. iPadOS System, Apps & Services

| Feature | Status | Details |
|---|:-:|---|
| **SpringBoard, Dock, Control Center & Spotlight** | ✅ | Full iPadOS 18.6.2 home screen, widgets (including Stocks), gestures, and system search |
| **Multitasking (Split View, Slide Over, App Switcher)** | ✅ | Native side-by-side multitasking and app switching |
| **Safari (WebGL / Metal, Local Downloads)** | ✅ | Hardware-accelerated web browsing, WebGL/Metal rendering, and Downloads saved to Files |
| **Files.app** | ✅ | Local storage browsing, folder creation, document/file picker, and Save to Files |
| **Files.app Rename** | ✅ | Rename of On My iPad items on HFS+ storage |
| **Photos.app** | ✅ | Photo and video viewing, camera roll, and native screenshots |
| **Stock Apps** | ✅ | Settings, Notes, Calendar, Clock, Calculator, Camera, and Reminders |
| **Sileo + Procursus + ElleKit Tweaks** | ✅ | Preinstalled jailbreak package manager, bootstrap, and tweak injection |
| **TrollStore IPA Installation & File Picker** | ⚠️ | Preinstalled permanent `.ipa` sideloading; file picker under investigation |
| **Location Services** | ⚠️ | `locationd` starts and finds its LocationBundles; requires a new system image |
| **3rd-Party `.ipa` Apps & Games (via TrollStore)** | ⚠️ | Most UIKit/Metal apps work; apps requiring FairPlay DRM, App Store receipts, or niche Metal features may fail |
| **Apple Account / iCloud / App Store / iMessage / FaceTime / Find My / Handoff** | ❌ | Requires Apple Silicon SEP & FairPlay hardware attestation |
| **APNs Push Notifications** | ❌ | Requires Apple device activation and FairPlay/SEP certificates |
| **Siri / Dictation / Screen Time** | ❌ | Requires Apple cloud attestation / unsupported subsystems |

---

## Roadmap

- **Hardware Video:** Expand Venus 4xx HEVC/high-bitrate decode coverage.
- **Bluetooth:** Live-verify virtual BT HID bridge for external Bluetooth keyboards and mice.
- **USB Host (OTG):** Live-verify USB HID keyboards/mice and add hub support.
- **Wi-Fi:** Live-verify WPA2/WPA3-Enterprise 802.1X networks.
- **Cameras:** Finish rear LED flash for photo capture.
- **Power Management:** Improve idle battery life toward deeper suspend states.
- **120 Hz Metal:** Expand game/app shader coverage and keep frame pacing locked at 120 Hz.
- **Distribution:** Single-file `system.img.zst` hosting and in-app OTA downloads in HakiOS Installer.

---

## Next Step

- [**`📥 Installation (Choose Your Method)`**](install.md)
- [**`🔧 Troubleshooting & FAQ`**](troubleshooting.md)
