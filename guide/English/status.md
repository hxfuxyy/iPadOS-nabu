# 📊 Project Status & Hardware Compatibility

[⬅️ Back to README](../../README.md) · [📖 Read First](important.md) · [📥 Installation](install.md)

Current hardware and software support for **HakiOS (iPadOS 18.6.2 `22G100`)** on **Xiaomi Pad 5 (`nabu`)**.

✅ Works · ⚠️ Partial / in progress · ❌ Unsupported

---

## Overview

| Subsystem | Summary | Status |
|---|---|:-:|
| 🔁 **Dual-Boot & Shutdown** | Brick-proof no-PC one-shot A/B launch from Android APK, unplugged boot, clean UI shutdown back to Android, 2-in-1 TWRP flasher (Dual-Boot & Standalone), PC `fastboot boot` fallback | ✅ |
| 🎆 **Display & Metal GPU** | 1600×2560 @ 120 Hz direct scanout, IOMFB VSync at 120 Hz, Adreno 640 Metal (`-O2`, RGBA16Float UBWC, 352 MiB buffer pool, Prime/Gold UI core pinning, precompiled shader cache) | ✅ |
| 👆 **Touch & Buttons** | 10-point multi-touch (Novatek NT36523), power & volume buttons, display brightness & auto-brightness | ✅ |
| 🔊 **Quad Speakers & Mics** | Quad CS35L41 speakers with orientation-aware rotating stereo, dual built-in microphones (top & main) | ✅ |
| 📷 **Cameras** | Rear (`OV13B10`) & front (`OV8856`) cameras with 30 fps preview, tap-to-focus, photos, and 1080p H.264 video recording | ✅ |
| 🛜 **Wi-Fi (incl. DFS)** | 2.4 GHz & 5 GHz (`WCN3990`), Open/WPA2, DFS channels 52–64 & 100–144 with CSA, targeted roam scans, BT coexistence | ✅ |
| 🔋 **Battery & Fast Charge** | Battery telemetry, automatic PM8150B QC/DCP/CDP fast charging with JEITA thermal protection, low-power sleep (2 Hz VSync, 300 MHz standby OPP, 95 ms wake to 120 Hz) | ✅ |
| 🧭 **Sensors** | Accelerometer, gyroscope, compass (magnetometer), ambient light, Smart Cover Hall sensor wake/sleep, auto-rotation | ✅ |
| 📁 **Files, Photos & Keyboard** | Persistent HFS+ data partition (`userdata_gsi` or full `userdata`), Files app, Photos, on-screen keyboard, non-destructive system updates | ✅ |
| 📦 **Sileo & TrollStore** | Procursus + Sileo tweaks (ElleKit) and TrollStore IPA installation preinstalled | ✅ |
| 🎬 **Venus HW Video Decode** | Qualcomm Venus 4xx H.264/HEVC driver (RAM-cached firmware, 192 MiB 1080p pool) wired into VideoToolbox (`venus=2`); streaming polish & HW encode in progress | ⚠️ |
| 🔵 **Bluetooth** | Discovery, pairing & connections (`WCN3990`, Qualcomm IBS sleep/wake, 3 Mbps UART); A2DP audio & HID coverage still expanding | ⚠️ |
| 🔌 **USB & USB OTG** | USB Ethernet (`usbnet`) and fast charging work; USB Host (OTG) clocks/PHY/xHCI rings implemented, device enumeration in progress | ⚠️ |
| 🍎 **Apple Services** | Apple Account, App Store, iCloud, and Apple push notifications (requires Apple Silicon FairPlay/SEP hardware attestation) | ❌ |

---

## Detailed Hardware Breakdown

### 🎆 Display & GPU
| Component | Notes | Status |
|---|---|:-:|
| Panel (`1600 × 2560`) | 120 Hz refresh with direct DPU scanout and smooth brightness ramp | ✅ |
| Adreno 640 (`Metal`) | `-O2` Metal driver, RGBA16Float UBWC, 352 MiB GPU buffer pool, precompiled shader cache | ✅ |
| Sleep & Wake | 2 Hz VSync standby, 300 MHz standby OPP, 95 ms wake back to 120 Hz | ✅ |

### 🔊 Audio & Cameras
| Component | Notes | Status |
|---|---|:-:|
| 4 × CS35L41 Speakers | Quad-speaker output; stereo channels follow tablet rotation | ✅ |
| Top & Main Microphones | Voice recording & system audio input | ✅ |
| Rear Camera (`OV13B10`) | 30 fps preview, tap-to-focus, still photos, 1080p H.264 video recording | ✅ |
| Front Camera (`OV8856`) | Tuned 1× preview, still photos, 1080p H.264 video recording | ✅ |

### 🌐 Wireless & USB
| Component | Notes | Status |
|---|---|:-:|
| Wi-Fi 2.4 GHz & 5 GHz | Open/WPA2, DFS 52–64 & 100–144 with Channel Switch Announcement (CSA) | ✅ |
| Bluetooth (`WCN3990`) | Discovery, pairing, Wi-Fi coexistence, IBS wake; A2DP audio & HID expanding | ⚠️ |
| USB Ethernet (`usbnet`) | Share a Linux host's internet over USB via `scripts/usb-internet.sh` | ✅ |
| USB Charging & OTG | Automatic PM8150B QC/DCP/CDP fast charge + JEITA; OTG host enumeration in progress | ⚠️ |

### 🧭 Sensors, Input & Apps
| Component | Notes | Status |
|---|---|:-:|
| Touch (`NT36523`) | 10-point multi-touch | ✅ |
| Motion & Light | Accelerometer, gyroscope, magnetometer, ambient light sensor | ✅ |
| Smart Cover & Buttons | Hall sensor sleep/wake, power & volume buttons | ✅ |
| Apps & Tweaks | Files, Photos, on-screen keyboard, Sileo (Procursus + ElleKit), TrollStore | ✅ |

---

## Roadmap

- **Hardware Video:** Finalize Venus 4xx H.264/HEVC streaming polish and enable hardware video encoding.
- **Bluetooth:** Complete A2DP audio headphone and HID keyboard/mouse/controller support.
- **USB Host (OTG):** Complete xHCI device enumeration and IOKit USB host stack (drives, keyboards, USB-C audio).
- **120 Hz Metal:** Expand game/app shader coverage and keep frame pacing locked at 120 Hz.
- **Distribution:** Single-file `system.img.zst` hosting and in-app OTA downloads in HakiOS Installer.

---

## Next Step

- [**`📥 Installation (Choose Your Method)`**](install.md)
- [**`🔧 Troubleshooting & FAQ`**](troubleshooting.md)
