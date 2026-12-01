# iPadOS on Xiaomi Pad 5 (`nabu`)

HakiOS boots **iPadOS 27.2 (`24B119`, iPad 9)** on the Xiaomi Pad 5 (`nabu`, Snapdragon 860 / Adreno 640) using an XNU port, a UEFI loader, and an Android DSU image.

## Simple status

| Feature | Notes | Status |
|---|---|:---:|
| 🔊 Audio | Quad CS35L41 speakers with orientation-aware stereo; internal Tavil mic working | ✅ |
| 🔋 Battery & Charging | Battery percentage, voltage/current, sleep/wake, USB charging | ✅ |
| 🎆 GPU & Display | 120 Hz panel, direct DPU scanout, Adreno 640 Metal & Liquid Glass; minor UI stutter under heavy transitions | ⚠️ |
| 👆 Touch & Buttons | 10-point Novatek multi-touch, power & volume buttons, brightness | ✅ |
| 🛜 Wi-Fi | 2.4 GHz and non-DFS 5 GHz (ch 36–48, 149–165) | ✅ |
| 🔵 Bluetooth | Discovery and HCI over Cherokee UART | ✅ |
| 🪵 USB | USB Ethernet (`en1`) and device charging; USB Host (OTG) & PD 9V not yet supported | ⚠️ |
| 🧭 Sensors | Accelerometer, gyroscope, magnetometer, ambient light, Hall Smart Cover, auto-rotation | ✅ |
| 📷 Camera | Rear OV13B10 works with ping-pong DMA; front OV8856 & ISP color/speed under active tuning | ⚠️ |
| 💾 Storage & Files | Android DSU install, persistent HFS+ data, Files.app (`On My iPad`) | ✅ |
| 🔒 Lock Screen | Native Liquid Glass clock, wallpaper gallery, and media controls | ✅ |
| 📦 Sileo & TrollStore | Optional Procursus/ElleKit bootstrap & TrollStore; iPadOS 27 `uicache` registration in testing | ⚠️ |
| 🎬 Hardware Video Decode | Venus H.264 buffer negotiation passes; frame decode pending | ❌ |
| 🍎 Apple Account & App Store | Unsupported | ❌ |

## Detailed status

### 🔊 Audio

| Feature | Notes | Status |
|---|---|:---:|
| 🔉 Quad speakers (CS35L41) | All 4 speakers over QUAT_TDM_RX_0 (slots 4–7) with dynamic 4-orientation stereo rotation | ✅ |
| 🎙️ Internal top mic (AMIC3) | Tavil WCD934x over SLIMbus TX5 (`mic=9`, default route); live voice recording works | ✅ |
| 🎙️ Internal main mic (AMIC1) | Tavil WCD934x over SLIMbus TX6 (`mic_route=0`) | ✅ |

### 🎆 GPU & Display

| Feature | Notes | Status |
|---|---|:---:|
| 🖥 120 Hz direct scanout | DPU `fb_flip` zero-copy scanout on 1600 × 2560 panel | ✅ |
| ✨ Metal & Liquid Glass | Adreno 640 GMEM/sysmem + precompiled shader cache; occasional stutter on heavy blur transitions | ⚠️ |
| 🔆 Brightness control | Backlight slider and sleep/wake transitions | ✅ |

### 🌐 Wi-Fi & Connectivity

| Feature | Notes | Status |
|---|---|:---:|
| 🌐 Wi-Fi (2.4 GHz) | Open and WPA2 networks connect via Settings without join errors | ✅ |
| 🌐 Wi-Fi (5 GHz) | Non-DFS UNII-1 (ch 36–48) & UNII-3 (ch 149–165) over WCN3990 | ✅ |
| 🔵 Bluetooth | WCN3990 Cherokee UART HCI | ✅ |
| 🪵 USB Ethernet | Host internet sharing via `en1` | ✅ |
| 🪵 USB Host (OTG) & PD | Not yet supported | ❌ |

### 📷 Camera

| Feature | Notes | Status |
|---|---|:---:|
| 📸 Rear camera (OV13B10) | Live preview & ping-pong DMA in `Camera.app` (`camera=3`) | ⚠️ |
| 🤳 Front camera (OV8856) | RAW10 capture verified; `Camera.app` switch & BGGR ISP tuning in testing | ⚠️ |

### 🧭 Sensors & Buttons

| Feature | Notes | Status |
|---|---|:---:|
| 🧭 Accelerometer & Gyroscope | SLPI SEE sensors, auto-rotation | ✅ |
| 🧭 Magnetometer & ALS | Compass and ambient light sensor | ✅ |
| 💻 Smart Cover (Hall) | Magnetic cover sleep/wake | ✅ |
| ⌨️ Side buttons | Power, Volume Up, Volume Down | ✅ |

## Quick start

Requirements are a Xiaomi Pad 5 (`nabu`), an unlocked bootloader, rooted Android 11 or newer with DSU support, and a computer with `fastboot`.

1. Install `hakios-installer.apk` in Android and grant root.
2. Select `system27-ipad.apfs` in HakiOS Installer. Replacing an existing DSU erases its iPadOS data.
3. After installation, reboot to fastboot and run the following from the folder with the boot image:

```sh
fastboot boot hakios.img
```

Reboot normally to return to Android.

### Quick Start (Helper Scripts)

Run `bash scripts/build-all.sh --all` to build the kit. Use `bash scripts/install-dsu.sh` to install from a connected computer and `bash scripts/boot.sh` to boot it. `bash scripts/logs.sh` captures boot logs. `sudo bash scripts/usb-internet.sh` shares the host connection over USB.

The source repository excludes proprietary IPSW contents and device firmware. Build locally from Apple's IPSW and firmware from your own device. See the [Nabu device page](devices/nabu/README.md), [build guide](Documentation/building.md), [GitHub Actions](Documentation/build-workflows.md) and [licenses](NOTICE.md).
