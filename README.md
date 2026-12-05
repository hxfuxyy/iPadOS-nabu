<h1 align="center">iPadOS 27.2 on the Xiaomi Pad 5</h1>

<p align="center"><code>nabu</code> · Snapdragon 860 · Adreno 640</p>

<p align="center">
  <a href="https://github.com/hxfuxyy/iPadOS-nabu/releases"><img alt="GitHub Releases" src="https://img.shields.io/badge/GitHub-Releases-24292f?style=flat-square&amp;logo=github"></a>
  <a href="https://t.me/ipadosnabu"><img alt="Telegram community chat" src="https://img.shields.io/badge/Telegram-Community%20chat-229ED9?style=flat-square&amp;logo=telegram&amp;logoColor=white"></a>
</p>

<p align="center">
  <a href="#get-started">Get started</a> ·
  <a href="#status">Status</a> ·
  <a href="#troubleshooting">Troubleshooting</a> ·
  <a href="#building-from-source">Build from source</a>
</p>

<p align="center">
  <img src="Documentation/assets/nabu-home-screen.png" width="800" alt="HakiOS Home Screen running on a Xiaomi Pad 5 in landscape">
</p>

HakiOS is an experimental port of Apple's open-source XNU kernel. It runs iPadOS 27.2 (build `24B119`,
from the iPad 9 `iPad12,1` IPSW) on the Xiaomi Pad 5. A UEFI loader starts XNU from RAM, and Android's
Dynamic System Updates (DSU) store the iPadOS system alongside Android.

## Get started

1. [Check your device and prerequisites](#read-before-installing).
2. [Download the installer and images](#downloads) from the same release.
3. [Install the system image and boot HakiOS](#install-and-boot).
4. [Return to Android, update or remove HakiOS](#update-or-remove-hakios) when needed.

## Read before installing

> [!WARNING]
> Back up important data before unlocking the bootloader or replacing a DSU. Installing a new system image replaces
> the existing DSU and erases its data. The HakiOS boot command loads an image into RAM. Use `fastboot boot` for it.

- A Xiaomi Pad 5 (`nabu`). The Pad 5 Pro (`elish`) and other devices are not supported. From Android, run
  `adb shell getprop ro.product.device` to check the codename.
- An unlocked bootloader and rooted Android 11 or newer with Dynamic System Updates (DSU). The installer uses
  root through Magisk.
- Enough internal storage for the system image and the iPadOS data partition. The app defaults to 16 GiB
  for iPadOS data when space permits and reserves at least 5 GiB for Android.
- A computer with [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools)
  and a USB data cable for each HakiOS boot. Installing compressed release assets from a computer also needs
  `zstd` and `sha256sum`.

## Status

✅ works · ⚠️ works with limitations · ❌ not working

| Feature | Notes | Status |
|---|---|:---:|
| 🔊 Audio | Four speakers with stereo that follows the rotation; built-in microphones | ✅ |
| 🔋 Battery & charging | Battery level, USB charging, safe QC/PD fast-charge planner, low-power sleep (2 Hz VSync, 300 MHz standby OPP, PSCI retention), clean shutdown | ✅ |
| 🎆 GPU & display | 120 Hz panel, fast direct scanout, `-O2` Metal acceleration with RGBA16Float UBWC, Liquid Glass, Prime/Gold UI core pinning, 288 MiB GPU buffer pool, and precompiled shader cache | ✅ |
| 👆 Touch & buttons | 10-point multi-touch, power and volume buttons, brightness | ✅ |
| 🛜 Wi-Fi | 2.4 GHz and 5 GHz (including DFS channels 52–64, 100–144 with CSA), targeted roam scans, and BT coexistence | ✅ |
| 🔵 Bluetooth | Discovers and connects to compatible devices with Wi-Fi coexistence, Qualcomm IBS wake, and low-jitter 3 Mbps UART. Audio and input coverage still varies by device. | ⚠️ |
| 🔌 USB | USB Ethernet, charging and automatic PM8150B QC 2.0/DCP/CDP fast charging with JEITA protection; USB host (OTG) in progress | ⚠️ |
| 🧭 Sensors | Accelerometer, gyroscope, compass, ambient light, Smart Cover, auto-rotation | ✅ |
| 📷 Camera | Rear and front preview, autofocus, tuned front colours, photos, H.264 1080p video recording | ✅ |
| 💾 Storage & files | Installs as Android DSU with non-destructive `--update`; your data persists; Files app works | ✅ |
| 🔒 Lock Screen | Liquid Glass clock, wallpaper gallery, media controls | ✅ |
| 📦 Sileo & TrollStore | Sileo installs tweaks. TrollStore installs and launches apps. | ✅ |
| 🎬 Hardware video decode | Venus 4xx H.264/HEVC driver (RAM-cached firmware, 192 MiB 1080p stream pool) and iPadOS 27 VideoToolbox dylib (`libhakios-venus-vt.dylib`, opt-in `venus=2`) | ⚠️ |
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
| ✨ Metal & Liquid Glass | GPU acceleration for the system and apps. Heavy effects can reduce frame rate. | ✅ |
| 🔆 Brightness | Brightness slider and screen off/on | ✅ |

### 🌐 Wireless & connectivity

| Feature | Notes | Status |
|---|---|:---:|
| 🌐 Wi-Fi 2.4 GHz | Open and WPA2 networks from Settings | ✅ |
| 🌐 Wi-Fi 5 GHz | Channels 36–48, 149–165, and DFS channels 52–64, 100–144 with CSA and targeted roam scans | ✅ |
| 🔵 Bluetooth | Discovery, pairing and connection with Wi-Fi coexistence and IBS wake; A2DP audio and HID input have limited coverage | ⚠️ |
| 🔌 USB Ethernet | Shares a computer's internet connection over the USB cable | ✅ |
| 🔌 USB host (OTG) & fast charging | PM8150B QC/PD fast-charge planner implemented; USB host (OTG) in progress | ⚠️ |

### 📷 Camera

| Feature | Notes | Status |
|---|---|:---:|
| 📸 Rear camera (OV13B10) | 30 fps preview, autofocus with tap-to-focus, photos, and H.264 1080p video recording | ✅ |
| 🤳 Front camera (OV8856) | Preview at 1× with tuned colours, photos, and H.264 1080p video recording | ✅ |

### 🧭 Sensors & buttons

| Feature | Notes | Status |
|---|---|:---:|
| 🧭 Accelerometer & gyroscope | Auto-rotation and motion | ✅ |
| 🧭 Compass & ambient light | Magnetometer and ambient light sensor | ✅ |
| 💻 Smart Cover | Closing the cover sleeps, opening it wakes | ✅ |
| ⌨️ Side buttons | Power, volume up, volume down | ✅ |

### 📦 Apps & tweaks

| Feature | Notes | Status |
|---|---|:---:|
| Sileo | Installs tweaks from configured repositories | ✅ |
| TrollStore | Installs and launches compatible IPA apps | ✅ |

</details>

## Downloads

Choose one build on the [Releases page](https://github.com/hxfuxyy/iPadOS-nabu/releases) and keep its boot
image and system image together. Sign in to GitHub with an account that has access to the repository.

| File | Use |
|---|---|
| `hakios-installer.apk` | Installs the DSU on rooted Android |
| `system27-ipad.apfs` | Raw iPadOS system image. Release downloads ship as `.apfs.zst` or split `.zst.part00`, `.part01`, … |
| `hakios.img` | Standard boot image. It already contains the UEFI loader |
| `hakios-fast.img` | Experimental boot image. GPU optimisations may cause visual glitches |
| `SHA256SUMS.txt` | Checksums and ordering for the release assets |

## Install and boot

### Install the system image

**On the tablet:** install HakiOS Installer in Android, grant root, then select the raw `system27-ipad.apfs`
and choose the iPadOS data size. Assemble and decompress split release downloads on your computer before
copying a raw APFS image to the tablet. Check the downloaded assets against `SHA256SUMS.txt` first.
From the download folder, use the command that matches your release:

```sh
# Single archive
zstd -dc system27-ipad.apfs.zst > system27-ipad.apfs

# All split parts, in numbered order
cat system27-ipad.apfs.zst.part* | zstd -dc > system27-ipad.apfs
```

See the [installer guide](tools/android/hakios-installer/README.md) for supported formats.

**From a computer:** download the system archive or all its parts and `SHA256SUMS.txt` from the same release
into one folder. With the tablet in Android and root available over ADB, run:

```sh
bash scripts/install-dsu.sh ./release-files
```

The script verifies the archive or parts and decompresses them. Allow temporary disk space for the decompressed
image. If you already have a raw APFS image, pass its path directly. The script creates a 2 GiB data partition.
Use the Android installer to choose a different size.

### Boot HakiOS

1. In Android, tap **Reboot to fastboot** in HakiOS Installer or run `adb reboot bootloader`.
2. On the computer, start the matching boot image:

   ```sh
   fastboot boot hakios.img
   ```

`bash scripts/boot.sh hakios.img` can handle both steps from the computer.
See [Booting HakiOS on nabu](Documentation/booting-nabu.md) for the boot chain and tablet-only boot status.

## Update or remove HakiOS

- **Return to Android:** from HakiOS, run `bash scripts/logs.sh --reboot` on the computer for a clean reboot.
- **Update:** use the boot image that matches the installed system image. When a release changes the system
  image, back up the iPadOS data before installing the replacement DSU.
- **Uninstall:** boot Android, open HakiOS Installer and choose **Remove iPadOS**. Confirm only after you have
  saved anything you want to keep from iPadOS. This deletes the DSU, including its apps, photos and settings.

## Troubleshooting

| Symptom | Check |
|---|---|
| Installer cannot open the image | Use a raw `.apfs` or a [supported ZIP](tools/android/hakios-installer/README.md#hakios-installer). Use the computer-side script for split `.zst` downloads. |
| Installer reports insufficient space | Check the storage estimate in the app and lower the iPadOS data size if there is room for the system image and Android reserve. |
| Computer cannot see the tablet | Check `adb devices` while Android is running and `fastboot devices` after rebooting to fastboot. Try a USB data cable or another port. |
| Boot hangs or a driver misbehaves | Use the standard `hakios.img` from the matching release. If `xnuloader` is visible, collect the log with `bash scripts/logs.sh --log`. |
| Apple Account or App Store fails to sign in | System sign-in is currently unsupported. See [Project status](#status). |

When [reporting a bug](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose), include the release or commit,
Android ROM, what you did, and the relevant log excerpt. Remove account details and device identifiers from logs.

## Roadmap

The goal is a tablet that works as well as stock Android. The main open work:

- **Smoothness:** a steady 120 Hz in every part of the UI, adaptive refresh rate, better coverage of Metal for games.
- **Media:** hardware video decoding (H.264, HEVC via Venus) and encoding; reliable camera video recording.
- **Bluetooth:** headphones (A2DP) and keyboards, mice and controllers (HID).
- **Connectivity:** Wi-Fi power saving, AirDrop and hotspot.
- **USB & accessories:** USB host mode (drives, keyboards, USB-C audio), fast charging, Xiaomi Smart Pen and keyboard cover.
- **Power:** deep sleep with low standby drain and battery life close to Android.
- **System:** booting without a computer, image updates, and a clean shutdown from the UI.
- **Apple services:** Apple Account, App Store, iCloud and push notifications are out of reach today.

## Helper scripts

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

## Community

Discuss builds, testing and device support in the [HakiOS Telegram chat](https://t.me/ipadosnabu).
For reproducible problems, use [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues).

## Credits and license

HakiOS is an independent project. The repository contains no Apple software or device firmware.

Maintainer: [hxfuxyy](https://github.com/hxfuxyy).

HakiOS builds on Apple's open-source XNU and HFS+, the original HakiOS XNU kernel work, the
[Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) UEFI firmware, libdeflate, libzbitmap and the register
documentation in the Linux kernel's Qualcomm drivers. The Bluetooth bridge credits the HakiOS MediaTek port and the
OnePlus Nord 2 port.

- Kernel, loader and userland code derived from XNU and HakiOS: [Apple Public Source License 2.0](LICENSES/other/APSL-2.0)
- Tools, tests, device packages and documentation written for this repository: [MIT](LICENSES/preferred/MIT)
- Imported third-party code keeps its own license and notices.

See [NOTICE.md](NOTICE.md) for the exact file-by-file breakdown. Apple, iPad, iPadOS and Metal are trademarks of
Apple Inc.; Xiaomi is a trademark of Xiaomi Inc.
