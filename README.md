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

## Next device test

Two boot images come from the `Build iPadOS system image` workflow: `hakios.img` (safe defaults) and `hakios-fast.img` (adds `adreno_llcc=1 metal_draw_state=1 metal_preload_changed=1`). Boot `hakios.img` first, then `hakios-fast.img`, and compare.

| Area | What to check | Log lines |
|---|---|---|
| 🎆 120 Hz smoothness | Home Screen, app switcher, Control Center, Liquid Glass blur; compare both images | `frames in`, `the GPU worked`, `window server:`, `GPU time by program` |
| 🖥 Frame pacing | No doubled or skipped frames while scrolling | `fb_vsync: start`, `measured over 2 s`, `after wake` |
| ⚠️ GPU speed-ups (fast image) | No GPU hang, corruption or glitches in glass/blur | `adreno: llcc: GPU slices active`, GPU faults |
| 📷 Camera | Contrast and colour (no grey look), noise in low light, preview frame rate, rear exposure above 16.8 ms indoors | `hakios: camera:`, `rendered in` |
| 📷 Camera shaders | Apple's camera kernels no longer refused | `refused: a compute pipeline` |
| 📦 TrollStore | Install an IPA without Error 181 | `trollinstall:` |
| 📦 NewTerm | Reinstall from Sileo (or `uicache -p /var/jb/Applications/NewTerm.app`); icon on the Home Screen; `sudo id` without a password | `uicache: registered` |
| 🔌 Shut down / restart | Settings → Shut Down and the power slider; next boot finds existing data | `Darwin shutdown`, `hfs: synced and marked clean`, `audio DSP is off`, `(existing data)` |
| 🧩 Daemons | No crash loops of replicatord, callservicesd, spotlightknowledged.updater, icloudmailagent, StocksWidget | `ends by signal` |
| 🛠 Metal tuning | Edit `/private/var/hakios/metal.args` in NewTerm and reboot to change Metal switches without a rebuild | |
| Thermal and battery | Check CPU ceilings under load and reported design capacity during a normal boot | `thermal: ... held back`, `kern.hakios.battery_design_uah` |
| Wi-Fi and Bluetooth trials | Test DFS with the actual local country code. Test Bluetooth's optional UART and TX paths separately. | [Boot arguments](Documentation/boot-args.md), [Bluetooth](Documentation/bluetooth.md) |

## Roadmap to Android parity

The goal is a tablet that works as well as stock Android on `nabu`. Open work, most important first in each area:

### 🍎 Apple Account, App Store & apps

- [ ] Apple Account sign-in: password step fails with `Verification failed`; capture the `akd` error (ADI/anisette `-45059`, `-43004`, ACM `-5`) and fix ADI provisioning, device identity (serial, MLB) and keybag classes
- [ ] App Store: browse, sign in to media account, buy/get free apps
- [ ] App Store downloads: `appstored`/`installd` download, FairPlay (`fairplayd`) decryption and launch of store apps
- [ ] App updates, restore purchases, Family Sharing
- [ ] iCloud (Drive, Photos, Keychain, Backup), Find My
- [ ] Push notifications (`apsd`), iMessage & FaceTime (`identityservicesd`)
- [ ] TrollStore: confirm install/registration after the iPadOS 27 `uicache` fix (Error 181)
- [ ] `sudo` without a password in NewTerm

### 🎆 Display, GPU & smoothness

- [ ] Steady 120 Hz in all UI: median GPU frame ≤ 6.8 ms (now ~11.5 ms)
- [ ] UBWC for sRGB, `PixelFormatView`, `RGBA16F` and memoryless render targets
- [ ] GPU buffer cache without thrashing (192 MB / 1536 slots, cheaper `gemNew()`)
- [ ] Asynchronous DPU flip with fence completion instead of a blocking present
- [ ] Static `CP_SET_DRAW_STATE` groups instead of re-emitting state for every GMEM tile
- [ ] Check the Adreno bus bandwidth table (GPU→DDR)
- [ ] Adaptive refresh (ProMotion-like 30/60/120 Hz) to save power
- [ ] Games and 3D apps: Metal feature coverage, compute, stability under load

### 🎬 Media

- [ ] Venus hardware decode: H.264 frame in kernel → `/dev/hakios-venus` → VideoToolbox plugin
- [ ] HEVC decode, hardware encode (screen/camera recording)
- [ ] Smooth video playback in Safari, Photos, YouTube

### 📷 Camera

- [ ] Front OV8856 correct colours (GRBG Bayer) and ISP calibration for both sensors
- [ ] Autofocus, exposure and white balance on the rear OV13B10
- [ ] Photo capture (full resolution), video recording, front/back switch
- [ ] Camera in third-party apps (FaceTime, Telegram, browser)

### 🔊 Audio & Bluetooth

- [ ] Bluetooth A2DP audio (3 Mbaud UART, separate TX/RX threads)
- [ ] Bluetooth keyboards, mice, game controllers (HID)
- [ ] USB-C audio (needs USB Host)
- [ ] Speaker volume curve and EQ close to Android

### 🌐 Connectivity

- [ ] 5 GHz DFS channels (52–144)
- [ ] Wi-Fi power save and roaming
- [ ] AirDrop / AWDL, hotspot sharing
- [ ] Wi-Fi location (`locationd` is denied today)

### 🪵 USB & accessories

- [ ] USB Host (OTG): flash drives, keyboards, hubs, USB-C audio
- [ ] USB PD fast charging (9 V)
- [ ] Xiaomi Smart Pen (pressure, palm rejection) and keyboard cover

### 🔋 Power & thermal

- [ ] Verify active thermal control with the CPU governor under sustained load on nabu
- [ ] Deep sleep with low standby drain; battery life close to Android
- [ ] Accurate battery health and charge limit

### 💾 System

- [ ] Normal install and boot without a host computer (no `fastboot boot` each time)
- [ ] Software updates of the HakiOS image
- [ ] Settings/Control Center items that are still dead or crash
- [ ] Clean shutdown/reboot from the UI (HFS+ data always consistent)

## Quick start

Requirements are a Xiaomi Pad 5 (`nabu`), an unlocked bootloader, rooted Android 11 or newer with DSU support, and a computer with `fastboot`.

1. Install `hakios-installer.apk` in Android and grant root.
2. Select `system27-ipad.apfs` in HakiOS Installer. Replacing an existing DSU erases its iPadOS data.
3. After installation, tap **Reboot to fastboot** in the installer. On the
   computer, run the following from the folder containing the boot image.

```sh
fastboot boot hakios.img
```

Reboot normally to return to Android. A computer is required for each HakiOS
boot. In the installer, **Check tablet-only boot** reads the current slot and
boot layout without rebooting. See [Nabu boot options](Documentation/booting-nabu.md).

### Quick Start (Helper Scripts)

Run `bash scripts/build-all.sh --all` to build the kit. Use `bash scripts/install-dsu.sh` to install from a connected computer and `bash scripts/boot.sh` to boot it. `bash scripts/logs.sh` captures boot logs. `sudo bash scripts/usb-internet.sh` shares the host connection over USB.

The source repository excludes proprietary IPSW contents and device firmware. Build locally from Apple's IPSW and firmware from your own device. See the [Nabu device page](devices/nabu/README.md), [build guide](Documentation/building.md), [GitHub Actions](Documentation/build-workflows.md) and [licenses](NOTICE.md).
