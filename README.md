# iPadOS on Xiaomi Pad 5 (`nabu`)

HakiOS boots **iPadOS 27.2 (`24B119`, iPad 9)** on the Xiaomi Pad 5 (`nabu`, Snapdragon 860 / Adreno 640) using an XNU port, a UEFI loader, and an Android DSU image.

## Simple status

| Feature | Notes | Status |
|---|---|:---:|
| 🔊 Audio | Quad CS35L41 speakers with orientation-aware stereo; internal Tavil mic working | ✅ |
| 🔋 Battery & Charging | Battery percentage, voltage/current, sleep/wake, USB charging | ✅ |
| 🎆 GPU & Display | 120 Hz panel, direct DPU scanout, Adreno 640 Metal & Liquid Glass; Metal for apps; light scenes ~105 fps, heavy animations 20–50 fps | ⚠️ |
| 👆 Touch & Buttons | 10-point Novatek multi-touch, power & volume buttons, brightness | ✅ |
| 🛜 Wi-Fi | 2.4 GHz and non-DFS 5 GHz (ch 36–48, 149–165) | ✅ |
| 🔵 Bluetooth | Discovery and HCI over Cherokee UART | ✅ |
| 🪵 USB | USB Ethernet (`en1`) and device charging; OTG attach detected, host mode and PD 9V not yet supported | ⚠️ |
| 🧭 Sensors | Accelerometer, gyroscope, magnetometer, ambient light, Hall Smart Cover, auto-rotation | ✅ |
| 📷 Camera | Rear 30 fps preview with CN3927 autofocus and tap-to-focus, front at 1x; photos at 2080×1560; video recording in testing | ⚠️ |
| 💾 Storage & Files | Android DSU install, persistent HFS+ data, Files.app (`On My iPad`) | ✅ |
| 🔒 Lock Screen | Native Liquid Glass clock, wallpaper gallery, and media controls | ✅ |
| 📦 Sileo & TrollStore | TrollStore installs and launches apps (Swiftgram); NewTerm icon shows; Sileo tweak installs in testing | ⚠️ |
| 🎬 Hardware Video Decode | Venus decodes a built-in H.264 frame (`venus=2` probe); VideoToolbox streaming pending | ❌ |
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
| ✨ Metal & Liquid Glass | Adreno 640 GMEM/sysmem, argument buffers, Liquid Glass specialisations cached on disk, half-size wallpaper, window server first in the GPU queue | ⚠️ |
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
| 📸 Rear camera (OV13B10) | 30 fps preview, CN3927 autofocus, 2080×1560 photos, video recording in testing | ⚠️ |
| 🤳 Front camera (OV8856) | Preview at 1x with 78° FOV, half-resolution preview ISP | ✅ |

### 🧭 Sensors & Buttons

| Feature | Notes | Status |
|---|---|:---:|
| 🧭 Accelerometer & Gyroscope | SLPI SEE sensors, auto-rotation | ✅ |
| 🧭 Magnetometer & ALS | Compass and ambient light sensor | ✅ |
| 💻 Smart Cover (Hall) | Magnetic cover sleep/wake | ✅ |
| ⌨️ Side buttons | Power, Volume Up, Volume Down | ✅ |

## Next device test

Boot `hakios.img` from the `Build iPadOS system image` workflow (release `nabu-test-20261204`) or a local build.

| Area | What to check | Log lines |
|---|---|---|
| 🎆 Freezes and GPU latency | Home Screen, app switcher, Control Center, app open/close; no hitches behind the wallpaper or widgets | `frames in`, `from one frame to the next`, `GPU time by program`, `window server:`, `made ahead` |
| 🧠 Memory | Camera and heavy apps without jetsam storms or resprings | `memory: free`, `memory: short`, `ends by signal 9, reason namespace 1 code 0x4` |
| 📷 Camera | Rear and front preview, tap-to-focus, photos (2080×1560), 10 s video played back in Photos | `hakios: camera:`, `focus:`, `VideoRecordingInProgress` |
| 🖼 Icons | Dock Downloads folder, Settings row icons, wallpaper thumbnails | `refused:` |
| 📦 Sileo | Install a simple tweak; the console shows apt's exit status | `hakios: Sileo:`, `exit` |
| 📦 TrollStore & NewTerm | Swiftgram opens; NewTerm icon on the Home Screen | `trollinstall:`, `uicache:`, `hakios: tweaks: SpringBoard` |
| 💤 Sleep | Screen off stays off until the power key or the cover; wake is instant | `sleep_key:`, `relight` |
| 🔵 Bluetooth | Pair headphones (A2DP) and a keyboard | `bt_host:`, `L2CAP` |
| 🌡 Thermal | No early throttling below 90 °C | `thermal: nabu: trip 90.0 C` |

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
