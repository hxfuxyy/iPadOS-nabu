# 📊 Project Status & Hardware Compatibility

[⬅️ Back to README](../../README.md) · [📖 Read First](important.md) · [📥 Installation](install.md)

Complete feature-by-feature hardware and software compatibility matrix for **HakiOS (iPadOS 27.2 `24B119`)** on **Xiaomi Pad 5 (`nabu`)**.

**Legend:** ✅ Works · ⚠️ Partial / WIP · ❌ Not Working / Unsupported

---

## Summary by Category

| Category | ✅ Works | ⚠️ Partial / WIP | ❌ Not Working | Highlights |
|---|:-:|:-:|:-:|---|
| [🔁 Boot & Storage](#1-boot--storage) | 9 | 2 | 2 | UEFI, boot menu, offline charging, Dual-Boot DSU & Standalone, persistent HFS+ repaired after an unclean reset, clean shutdown; persistent boot logs and rEFInd start WIP; no SEP/APFS or Apple OTA |
| [⚡ CPU, Thermal & Power](#2-cpu-thermal--power) | 6 | 1 | 1 | 8-core SD860, `cpufreq`, TSENS (83/76/92°C), QC/DCP/CDP charging at 5 V / 3 A, 95 ms wake (-64% idle wakeups); S3 deep suspend WIP; no 33 W yet |
| [🎆 Display & GPU](#3-display--gpu) | 7 | 1 | 1 | 1600×2560 @ 120 Hz direct scanout, Adreno 640 Metal, `tcs3701` auto-brightness, hardware Night Shift (DPU PCC) & rotation; Liquid Glass smoother, still short of 120 Hz; no AirPlay / Sidecar |
| [👆 Touch, Stylus & Controls](#4-touch-stylus--controls) | 5 | 1 | 1 | 10-point touch, buttons, Smart Cover, on-screen and pogo-pin keyboards; BT/USB HID wired/WIP; no stylus |
| [🔊 Audio & Video](#5-audio--video) | 4 | 3 | 1 | Quad rotating stereo speakers, dual mics, BT A2DP headphones; Venus HW decode (SW fallback regression), Venus HW encode (audio distorted/silent) & USB-C audio (awaiting live test) partial; no Dolby Atmos |
| [📷 Cameras](#6-cameras) | 4 | 0 | 0 | Rear 13 MP & front 8 MP photos + 1080p H.264 video + PM8150L LED flash/torch |
| [🌐 Networking & Connectivity](#7-networking--connectivity) | 7 | 3 | 1 | 2.4/5 GHz Wi-Fi (~400 Mbps, incl. DFS/CSA & WPA3-SAE), USB Ethernet, MTP file transfer, Bluetooth (pairing & A2DP); Wi-Fi auto-join partial (no rejoin after reboot), 802.1X Enterprise & USB OTG awaiting live test; no AirDrop/AWDL |
| [🧭 Sensors](#8-sensors) | 5 | 0 | 0 | Accelerometer, gyroscope, magnetometer, `tcs3701` ambient light, Smart Cover Hall sensor |
| [📱 iPadOS System, Apps & Services](#9-ipados-system-apps--services) | 8 | 2 | 3 | SpringBoard, Multitasking, Files, Photos, Sileo, TrollStore, 3rd-party `.ipa` apps; Safari (lags, esp. YouTube) & full-screen iPhone apps partial; no Apple ID/iCloud/App Store/APNs |
| **Total (78 features)** | **55** | **13** | **10** | |

<sub>*Note: Features absent from Xiaomi Pad 5 (`nabu`) hardware — Face ID / Touch ID, GPS, Cellular / SIM, wireless charging, USB-C DisplayPort, and 4K / Slow-Mo / ProRAW camera modes — are omitted.*</sub>

---

## 1. Boot & Storage

| Feature | Status | Details |
|---|:-:|---|
| **UEFI Loader** | ✅ | Custom Project Silicium (`Mu-Silicium`) UEFI chainloader tailored for `nabu` |
| **Boot Menu** | ✅ | 3 s menu with the HakiOS mark: HakiOS, data reset (after a confirmation), charging, fastboot, power off, and Android when the other slot still holds it. Vol- moves, Vol+ chooses |
| **Offline Charging Screen** | ✅ | When the charger powers the tablet on, or the battery is under 15 %: level, fast/normal indicator, charger type, voltage, input and battery current, estimated mAh. Vol+ starts HakiOS, Power does not; unplugging powers off |
| **Brick-proof Dual-Boot DSU (APK / TWRP)** | ✅ | No-PC one-shot A/B launch from the Android HakiOS Installer APK or TWRP / OrangeFox |
| **Standalone iPadOS (`super` + full `userdata`)** | ✅ | Dedicated install using full internal storage via the 2-in-1 TWRP / OrangeFox ZIP |
| **Unplugged Boot** | ✅ | Boots cleanly on battery without a USB cable attached (`fastboot boot` PC fallback also supported) |
| **Persistent HFS+ `/private/var`** | ✅ | User data, apps, and settings persist across reboots (`userdata_gsi` in Dual-Boot or full `userdata` in Standalone). After an unclean reset fsck-lite repairs the volume before the mount: blocks shared by two files are copied, a sound volume's inconsistency mark is cleared, and the loader rebuilds a lost primary header from the alternate. Repeated hard power-offs have corrupted a volume beyond that, which took a data reset: shut down from the menu. A blank DSU data volume is formatted on first boot with `hfs_wipe_damaged=1` |
| **Persistent Boot Logs** | ⚠️ | The loader writes the running log to `logdump` every 10 s (first 2 min) then every 30 s; the previous run is staged by `fastboot oem lastlog` and written to `HakiOS Logs/previous-boot.log` over MTP, the current one to `current-boot.log` every minute (awaiting on-device verification) |
| **Start from rEFInd** | ⚠️ | `hakios.efi` (`arch/arm64/boot/refind/`) finds `hakios.xnup` on the ESP, loads it into RAM, applies optional `cmdline.txt`, patches and starts the embedded `loader.efi` (which also supports direct ESP fallback); built and host-tested, awaiting live test on device |
| **Clean UI Shutdown Back to Android** | ✅ | Shutting down from the iPadOS UI cleanly restores Android on the next boot in Dual-Boot mode |
| **Non-Destructive System Updates** | ✅ | Upgrade `system.img` and `boot.img` without wiping installed apps or personal files |
| **APFS Encryption / Data Protection (SEP)** | ❌ | Requires Apple Secure Enclave Processor (SEP); HakiOS uses unencrypted HFS+ |
| **Apple OTA Updates** | ❌ | Requires Apple-signed firmware and SEP attestation; updates are distributed through HakiOS releases |

---

## 2. CPU, Thermal & Power

| Feature | Status | Details |
|---|:-:|---|
| **8-Core Snapdragon 860 (Kryo 485)** | ✅ | Full 8-core SMP bring-up across Silver, Gold, and Prime CPU clusters |
| **Dynamic `cpufreq` & Prime/Gold UI Core Pinning** | ✅ | Dynamic frequency scaling with UI and compositor threads pinned to Prime & Gold cores; background work is kept below the top frequencies while the picture is still |
| **Thermal Management** | ✅ | TSENS monitoring & 83/76/92°C throttling |
| **Battery Telemetry (`PM8150B`)** | ✅ | Accurate battery percentage, voltage, current draw, and charging status |
| **USB-C QC / DCP / CDP Charging + JEITA** | ✅ | 5 V up to 3 A (~15 W; measured 3000 mA in, about 2.5 A into the battery) in the system and on the charging screen, with JEITA thermal protection; 9 V is never requested |
| **33 W Fast Charge** | ❌ | Needs QC3 / PD 9 V and a driver for the two `BQ25970` charge pumps; 9 V straight into the PM8150B collapsed the input to 50 mA |
| **Low-Power Screen-Off Sleep** | ✅ | 2 Hz VSync, 300 MHz standby OPP, KTZ8866 boost gate & NT36523 sleep (-43..-70 mA), 95 ms wake |
| **Deep S3 Suspend-to-RAM** | ⚠️ | Low-power standby works reliably, but consumes more overnight battery than Android |

---

## 3. Display & GPU

| Feature | Status | Details |
|---|:-:|---|
| **11" 1600×2560 @ 120 Hz Direct Scanout** | ✅ | Native panel resolution and 120 Hz refresh via direct DPU scanout and IOMFB VSync |
| **Brightness Slider & Smooth Ramp** | ✅ | Manual brightness control in Control Center and Settings with smooth backlight ramping |
| **Auto-Brightness** | ✅ | SLPI `tcs3701` ALS wired to `hw.backlight.auto` |
| **Adreno 640 Metal GPU (`HakiosMetal`)** | ✅ | `-O2` Metal driver with RGBA16Float UBWC, 352 MiB buffer pool, and precompiled shader cache |
| **Smooth Liquid Glass** | ⚠️ | Noticeably smoother (GPU DCVS, GMEM, UBWC), still short of a steady 120 Hz |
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
| **External BT / USB Keyboards & Mice** | ⚠️ | Virtual BT HID bridge and USB xHCI HID implemented with HID report parsing, consumer keys, and re-plug recovery (awaiting live test) |
| **Xiaomi Smart Pen / Apple Pencil** | ❌ | Unsupported — proprietary stylus protocols are not implemented |
| **Pogo-Pin Xiaomi Keyboard Cover** | ✅ | `xiaomi_kb` driver on the second USB controller; the keyboard appears when docked. Caps Lock LED and undocking await on-device verification |

---

## 5. Audio & Video

| Feature | Status | Details |
|---|:-:|---|
| **Quad Speakers (`4× CS35L41`, Rotation-Aware Stereo)** | ✅ | All four speakers active with stereo channels dynamically rotating to match tablet orientation |
| **Built-In Top & Main Microphones** | ✅ | Voice recording and system audio input |
| **Media Playback & Volume Control** | ✅ | System audio, in-app media playback, and hardware/UI volume controls |
| **Venus 4xx HW Video Decode (H.264 / HEVC)** | ⚠️ | Regression: the firmware faults on the first frame in the two-session build and decoding falls back to software; YouTube loads slowly or not at all |
| **Venus 4xx HW Video Encode** | ⚠️ | Recorded video plays without artifacts; recorded audio is distorted for ~3 s and then silent |
| **Bluetooth A2DP Audio** | ✅ | Live-verified Bluetooth headphones audio routing via `BTAudioHALPlugin` (`BTAvrcp` / `BTLEServer`) |
| **USB-C Audio (UAC1/UAC2)** | ⚠️ | Isochronous OUT over xHCI with hot-swap implemented, awaiting live test |
| **Dolby Atmos / Spatial Audio** | ❌ | Unsupported |

---

## 6. Cameras

| Feature | Status | Details |
|---|:-:|---|
| **Rear Camera (`OV13B10`, 13 MP)** | ✅ | 30 fps live preview, tap-to-focus, and still photo capture |
| **Front Camera (`OV8856`, 8 MP)** | ✅ | Tuned 1× live preview and still photo capture |
| **1080p H.264 Video Recording (Rear & Front)** | ✅ | Full HD video recording on both rear and front cameras |
| **Rear LED Flash / Torch** | ✅ | PM8150L flash LED v2 @ `0x5d3`, 150 mA cap & Control Center toggle, live-verified |

---

## 7. Networking & Connectivity

| Feature | Status | Details |
|---|:-:|---|
| **Wi-Fi 2.4 GHz (`WCN3990`)** | ✅ | HT20 2×2, Open and WPA2 networks |
| **Wi-Fi 5 GHz (`WCN3990`)** | ✅ | WCN3990 VHT80 2×2 MIMO, 32-slot pipelined TX, ~400 Mbps measured, Open/WPA2 |
| **Wi-Fi 5 GHz DFS Channels & CSA** | ✅ | DFS channels 52–64 and 100–144 with Channel Switch Announcement (CSA) |
| **Wi-Fi Auto-Join** | ⚠️ | Connects, but does not rejoin by itself after a reboot; status-bar icon stays grey although Wi-Fi works |
| **USB Ethernet (`usbnet`)** | ✅ | Share a Linux PC's internet connection over USB via `scripts/usb-internet.sh` |
| **MTP File Transfer** | ✅ | Internal storage (`/private/var/mobile/Media`) on the PC, on the same USB device as fastboot; the MTP interface appears after the boot sound. ~12 MB/s from the tablet, ~1.8 MB/s to it |
| **Bluetooth (`WCN3990`, Discovery / Pairing / A2DP)** | ✅ | Discovery, pairing, Qualcomm IBS sleep/wake, 3 Mbps UART, Wi-Fi coexistence, and A2DP audio live-verified; virtual BT HID bridge wired |
| **USB Host / OTG (Drives, Hubs, Peripherals)** | ⚠️ | xHCI enumeration, config parsing, HID keyboard/mouse Interrupt IN, and mass storage automount in Files implemented, awaiting live test |
| **Wi-Fi WPA3-SAE** | ✅ | Supported (SAE authentication on `WCN3990`) |
| **WPA2/WPA3-Enterprise 802.1X** | ⚠️ | Implemented, awaiting live test (no PMF-required WPA3-Enterprise, Suite-B, or 802.11r) |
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
| **SpringBoard, Dock, Control Center & Spotlight** | ✅ | Full iPadOS 27.2 home screen, widgets, gestures, and system search; animations run 1.3 times as fast ([how to change](../../Documentation/faq.md#how-do-i-change-the-speed-of-the-animations)) |
| **Multitasking (Split View, Slide Over, App Switcher)** | ✅ | Native side-by-side multitasking and app switching |
| **Safari (WebGL / Metal, Local Downloads)** | ⚠️ | Hardware-accelerated web browsing, WebGL/Metal rendering, and Downloads saved to Files; lags, especially YouTube |
| **Files.app** | ✅ | Local storage browsing, folder creation, document/file picker, and Save to Files |
| **Photos.app** | ✅ | Photo and video viewing, camera roll, and native screenshots |
| **Stock Apps** | ✅ | Settings, Notes, Calendar, Clock, Calculator, Camera, and Reminders |
| **Sileo + Procursus + ElleKit Tweaks** | ✅ | Preinstalled jailbreak package manager, bootstrap, and tweak injection |
| **TrollStore IPA Installation & File Picker** | ✅ | Preinstalled permanent `.ipa` sideloading with working system file picker |
| **3rd-Party `.ipa` Apps & Games (via TrollStore)** | ✅ | UIKit/Metal apps and games install and run; apps that need FairPlay DRM or App Store receipts do not |
| **iPhone-Only & Old iPad Apps Full Screen** | ⚠️ | Laid out for the whole screen instead of the scaled classic mode; awaiting verification across apps ([exceptions](../../Documentation/faq.md#why-do-iphone-only-and-old-ipad-apps-fill-the-screen)) |
| **Apple Account / iCloud / App Store / iMessage / FaceTime / Find My / Handoff** | ❌ | Requires Apple Silicon SEP & FairPlay hardware attestation |
| **APNs Push Notifications** | ❌ | Requires Apple device activation and FairPlay/SEP certificates |
| **Siri / Dictation / Screen Time** | ❌ | Requires Apple cloud attestation / unsupported subsystems |

---

## Roadmap

- **Smooth Liquid Glass:** Cheaper full-screen glass and blur passes, and compiled shaders shipped in the image.
- **Wi-Fi:** Auto-join of known networks.
- **Hardware Video:** Complete Venus 4xx hardware video encoding and expand HEVC/high-bitrate decode coverage.
- **Bluetooth:** Live-verify virtual BT HID bridge for external Bluetooth keyboards and mice.
- **USB Host (OTG):** Expand beyond xHCI enumeration and HID keyboard/mouse Interrupt IN to mass storage drives, hubs, and USB-C audio.
- **Power Management:** Improve idle battery life toward deeper suspend states.
- **33 W Charging:** `BQ25970` charge-pump driver and QC3 / PD 9 V negotiation.
- **120 Hz Metal:** Expand game/app shader coverage and keep frame pacing locked at 120 Hz.
- **Distribution:** Single-file `system.img.zst` hosting and in-app OTA downloads in HakiOS Installer.

---

## Next Step

- [**`📥 Installation (Choose Your Method)`**](install.md)
- [**`🔧 Troubleshooting & FAQ`**](troubleshooting.md)
