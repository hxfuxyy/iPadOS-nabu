# HakiOS: iPadOS on the Xiaomi Pad 5

HakiOS runs **iPadOS 27.2** (build `24B119`, from the iPad 9 `iPad12,1` IPSW) on the
**Xiaomi Pad 5** (`nabu`, Snapdragon 860 / Adreno 640). It is built from three parts:

- a port of Apple's open-source **XNU** kernel with drivers for the tablet's hardware,
- a **UEFI loader** that starts the kernel from a `fastboot boot` image held in RAM,
- an **Android DSU image** that holds the iPadOS system next to Android, so Android stays installed and untouched.

> HakiOS is an experimental research project. It is not affiliated with Apple or Xiaomi. The repository holds
> no Apple software and no device firmware: you build from Apple's public IPSW and your own tablet's firmware.

## Status

✅ works · ⚠️ works with limitations · ❌ not working

| Feature | Notes | Status |
|---|---|:---:|
| 🔊 Audio | Four speakers with stereo that follows the rotation; built-in microphones | ✅ |
| 🔋 Battery & charging | Battery level, USB charging, sleep and wake | ✅ |
| 🎆 GPU & display | 120 Hz panel with Metal and Liquid Glass; heavy animations can still drop frames | ⚠️ |
| 👆 Touch & buttons | 10-point multi-touch, power and volume buttons, brightness | ✅ |
| 🛜 Wi-Fi | 2.4 GHz and 5 GHz (non-DFS channels) | ✅ |
| 🔵 Bluetooth | Turns on and finds nearby devices; headphones and keyboards are not yet reliable | ⚠️ |
| 🪵 USB | USB Ethernet and charging; no USB host (OTG) or fast charging yet | ⚠️ |
| 🧭 Sensors | Accelerometer, gyroscope, compass, ambient light, Smart Cover, auto-rotation | ✅ |
| 📷 Camera | Rear and front preview, autofocus, photos; video recording is unreliable | ⚠️ |
| 💾 Storage & files | Installs as Android DSU; your data persists; Files app works | ✅ |
| 🔒 Lock Screen | Liquid Glass clock, wallpaper gallery, media controls | ✅ |
| 📦 Sileo & TrollStore | TrollStore installs and opens apps; installing tweaks from Sileo is unreliable | ⚠️ |
| 🎬 Hardware video decode | Not yet available | ❌ |
| 🍎 Apple Account & App Store | Unsupported | ❌ |

<details>
<summary><b>Detailed status</b></summary>

### 🔊 Audio

| Feature | Notes | Status |
|---|---|:---:|
| 🔉 Speakers (4 × CS35L41) | All four speakers; stereo channels swap with the orientation | ✅ |
| 🎙️ Top microphone | Default recording input | ✅ |
| 🎙️ Main microphone | Alternative recording input | ✅ |

### 🎆 GPU & display

| Feature | Notes | Status |
|---|---|:---:|
| 🖥 Display | 1600 × 2560 at 120 Hz with direct scanout | ✅ |
| ✨ Metal & Liquid Glass | Adreno 640 Metal driver for the system and apps; most UI is smooth, heavy effects slow down | ⚠️ |
| 🔆 Brightness | Brightness slider and screen off/on | ✅ |

### 🌐 Wireless & connectivity

| Feature | Notes | Status |
|---|---|:---:|
| 🌐 Wi-Fi 2.4 GHz | Open and WPA2 networks from Settings | ✅ |
| 🌐 Wi-Fi 5 GHz | Channels 36–48 and 149–165; DFS channels are not supported | ✅ |
| 🔵 Bluetooth | Controller and device discovery; pairing audio and input devices is not yet reliable | ⚠️ |
| 🪵 USB Ethernet | Shares a computer's internet connection over the USB cable | ✅ |
| 🪵 USB host (OTG) & fast charging | Not yet supported | ❌ |

### 📷 Camera

| Feature | Notes | Status |
|---|---|:---:|
| 📸 Rear camera (OV13B10) | 30 fps preview, autofocus with tap-to-focus, photos; video recording is unreliable | ⚠️ |
| 🤳 Front camera (OV8856) | Preview at 1× | ✅ |

### 🧭 Sensors & buttons

| Feature | Notes | Status |
|---|---|:---:|
| 🧭 Accelerometer & gyroscope | Auto-rotation and motion | ✅ |
| 🧭 Compass & ambient light | Magnetometer and ambient light sensor | ✅ |
| 💻 Smart Cover | Closing the cover sleeps, opening it wakes | ✅ |
| ⌨️ Side buttons | Power, volume up, volume down | ✅ |

</details>

## Roadmap

The goal is a tablet that works as well as stock Android. The main open work:

- **Smoothness:** a steady 120 Hz in every part of the UI, adaptive refresh rate, better coverage of Metal for games.
- **Media:** hardware video decoding (H.264, HEVC) and encoding; reliable camera video recording; correct front camera colours.
- **Bluetooth:** headphones (A2DP) and keyboards, mice and controllers (HID).
- **Connectivity:** 5 GHz DFS channels, Wi-Fi power saving, AirDrop and hotspot.
- **USB & accessories:** USB host mode (drives, keyboards, USB-C audio), fast charging, Xiaomi Smart Pen and keyboard cover.
- **Power:** deep sleep with low standby drain and battery life close to Android.
- **System:** booting without a computer, image updates, and a clean shutdown from the UI.
- **Apple services:** Apple Account, App Store, iCloud and push notifications are out of reach today.

## Requirements

- A Xiaomi Pad 5 (`nabu`). The Pad 5 Pro (`elish`) and other devices are not supported.
- An unlocked bootloader and **rooted** Android 11 or newer (Magisk) with Dynamic System Updates (DSU).
- Free internal storage for the system image plus the iPadOS data partition (16 GiB by default); the installer
  keeps at least 5 GiB free for Android.
- A computer with `fastboot` ([Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools))
  and `zstd`. A computer is needed **for every HakiOS boot**.

## Install and boot

Prebuilt images are published on the [Releases page](https://github.com/hxfuxyy/iPadOS-nabu/releases) by the
[GitHub Actions workflows](Documentation/build-workflows.md):

| File | What it is |
|---|---|
| `hakios-installer.apk` | Android app that installs the system image as DSU |
| `system27-ipad.apfs.zst` (or `.zst.part00`, `.part01`, …) | The compressed iPadOS system image |
| `hakios.img` | The boot image you start with `fastboot boot` |
| `hakios-fast.img` | Optional boot image with experimental GPU optimisations; may show visual glitches |
| `SHA256SUMS.txt` | System image part list and checksums for the system and boot images |

1. **Install the system image** from a computer with root over `adb`. Use the release tag (for example, `latest`):

   ```sh
   bash scripts/install-dsu.sh latest
   ```

   If you already downloaded the system image assets and `SHA256SUMS.txt`, pass their folder instead:

   ```sh
   bash scripts/install-dsu.sh ./release-files
   ```

   Both commands verify and assemble the image automatically using `sha256sum` and `zstd`. The tag
   command also needs `curl`. Allow temporary disk space for the decompressed image and one compressed asset.
   The script replaces any existing DSU and creates a 2 GiB data partition.

   With an existing `system27-ipad.apfs`, pass it directly to the script or copy it to the tablet and select
   it in the rooted `hakios-installer.apk` to choose the data partition size. Replacing an existing HakiOS
   installation erases its iPadOS data.

2. **Boot HakiOS.** Download `hakios.img` from the same release. Tap **Reboot to fastboot** in the Android
   installer or run `adb reboot bootloader`, then on the
   computer run:

   ```sh
   fastboot boot hakios.img          # or: bash scripts/boot.sh hakios.img
   ```

   The image runs from RAM; nothing is flashed. Restart the tablet normally to return to Android.

Updating: always boot with the `hakios.img` from the same release as the installed system image. Installing a
new system image replaces the DSU and erases the iPadOS data. Details, the tablet's boot layout and why there is no
tablet-only boot yet: [Booting HakiOS on nabu](Documentation/booting-nabu.md).

### Helper scripts

| Script | What it does |
|---|---|
| `scripts/build-all.sh` | Builds everything from source (`--help` lists the steps) |
| `scripts/install-dsu.sh` | Installs the system image as DSU from a computer |
| `scripts/boot.sh` | Reboots the tablet to fastboot if needed and boots `hakios.img` |
| `scripts/logs.sh` | Saves the boot log or a screenshot, or reboots back to Android cleanly |
| `scripts/usb-internet.sh` | Shares a Linux computer's internet connection with the tablet over USB (run with `sudo`) |

## Building from source

Building needs a Linux machine, the official iPadOS IPSW (downloaded automatically from Apple) and firmware
copied from your own tablet. In short:

```sh
export TOUCH_FW=/path/to/novatek_nt36523_k82_fw01.bin
bash scripts/build-all.sh --all
```

See the [build guide](Documentation/building.md) for the toolchain, the firmware and the step-by-step build,
and [Build workflows](Documentation/build-workflows.md) to build with GitHub Actions. Run `make check` for
the host tests that need no tablet.

## Documentation

All guides and technical notes are indexed in [Documentation/](Documentation/README.md). Start with
[Writing a driver](Documentation/writing-a-driver.md) to contribute hardware support, and see the
[boot argument reference](Documentation/boot-args.md) for driver options.

## Project layout

| Path | Contents |
|---|---|
| `arch/` | arm64 platform code for XNU and the UEFI loader with its UEFI build glue (`arch/arm64/boot/`) |
| `components/` | iPadOS-side parts: Metal driver, audio, camera, HFS+, VideoToolbox, wallpaper, tweaks, and more |
| `crypto/` | Crypto stand-ins for the kernel |
| `darwin/` | Tools that unpack the IPSW and build the iPadOS userland, RAM disk and system image |
| `devices/` | Device packages: the [Xiaomi Pad 5 board](devices/nabu/README.md) and a template for new boards |
| `Documentation/` | Guides and technical notes |
| `drivers/` | Kernel drivers for the tablet's hardware and stand-ins for Apple's closed kernel extensions |
| `fs/` | APFS and RAM file systems for the kernel |
| `include/` | Headers shared between the kernel drivers and user space |
| `init/` | The first process of the iPadOS boot (mounts the data volume, then starts `launchd`) |
| `kernel/` | How the XNU tree is assembled, patched, built and verified ([kernel/README.md](kernel/README.md)) |
| `lib/` | The minimal C library the first process is built with |
| `scripts/` | User-facing helper scripts to build, install, boot and collect logs |
| `security/` | Code-signing policy for the kernel |
| `tools/` | Developer tools: board tables, APFS images, boot-argument docs, checks, and the Android installer |
| `userland/` | Runtime libraries and launch configuration inherited from the original HakiOS userland |
| `workbench/` | Host tests that run the drivers against hardware models (`make check`) |
| `.github/` | CI checks and the release build workflows |

Proprietary inputs stay outside Git: put your firmware in `firmware/nabu/` and expect build output in `build/`.

## Credits and license

HakiOS builds on Apple's open-source XNU and HFS+, the original HakiOS XNU kernel work, the
[Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) UEFI firmware, libdeflate, libzbitmap and the register
documentation in the Linux kernel's Qualcomm drivers. The Bluetooth bridge credits the HakiOS MediaTek port and the
OnePlus Nord 2 port.

- Kernel, loader and userland code derived from XNU and HakiOS: [Apple Public Source License 2.0](LICENSES/other/APSL-2.0)
- Tools, tests, device packages and documentation written for this repository: [MIT](LICENSES/preferred/MIT)
- Imported third-party code keeps its own license and notices.

See [NOTICE.md](NOTICE.md) for the exact file-by-file breakdown. Apple, iPad, iPadOS and Metal are trademarks of
Apple Inc.; Xiaomi is a trademark of Xiaomi Inc.
