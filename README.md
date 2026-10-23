<h1 align="center">iPadOS-nabu</h1>

<p align="center"><strong>Apple's XNU and the iPadOS userland on the Xiaomi Pad 5</strong><br>
RAM-only boot</p>

<p align="center">No emulator &nbsp;·&nbsp; nothing flashed &nbsp;·&nbsp; one reboot and Android is back</p>

---

## What is this

`nabu` is the Xiaomi Pad 5 (Snapdragon 860 / SM8150, Adreno 640). This repository brings iPadOS to it the same
way [ios-macan](https://github.com/hxfuxyy/ios-macan) runs iOS 16.5 on the OnePlus Ace 6T: our UEFI image
starts from RAM with `fastboot boot`, loads Apple's XNU kernel and starts the iPadOS userland. A reboot gives
Android back as it was.

## Quick start

You need a **Xiaomi Pad 5 with an unlocked bootloader** and USB debugging on (or the tablet in fastboot:
**Volume Down + Power**), and a **Linux PC** with Python 3.8+.

```sh
git clone https://github.com/hxfuxyy/iPadOS-nabu.git && cd iPadOS-nabu
./hackios --get     # the UEFI image from the latest release
./hackios --boot    # the tablet goes to fastboot, then into the UEFI image from RAM
```

- `adb` and `fastboot` are downloaded into `work/` by themselves if they are missing.
- While the repository is private, `--get` downloads the release with `gh` (sign in once with `gh auth login`).
- Back to Android: hold the power button until the tablet restarts, or `./hackios --android` from fastboot.
- To build the UEFI image yourself: `./hackios --build` (clang, lld, llvm, make, python3-venv).

## State

| Step | Status |
| :--- | :---: |
| UEFI firmware for the Pad 5, built from this repository | ✅ |
| UEFI started on the tablet from RAM, the HackIOS menu on screen | ✅ |
| The USB loader for XNU | ⏳ next |
| XNU on SM8150: CPU, interrupts, timers, display | ⏳ |
| iPadOS userland: SpringBoard on the 2560 × 1600 screen | ⏳ |
| Touch, GPU, Wi-Fi, battery, sound | ⏳ |

## If something goes wrong

- **"no tablet over USB"**: check the cable and that USB debugging is on; allow the PC on the tablet.
- **"no permissions"**: `./hackios --udev` once, then plug the tablet in again.
- **Anything else**: the message says what to do; unexpected errors go to `work/logs/hackios.log`.

## Inside

| | |
| :--- | :--- |
| `hackios` | the one entry point |
| `uefi/mu` | the complete UEFI firmware source: Project Silicium with the Pad 5 platform (`Platforms/Xiaomi/nabuPkg`), SM8150 (`Silicon/Qualcomm/HanaPkg`), its ACPI tables and binaries, with our overlay applied |
| `uefi/overlay`, `uefi/apply-overlay.py` | the HackIOS menu and boot logo, and the script that puts them into a fresh Silicium tree |
| `scripts/` | download and boot |
| `.github/workflows/` | the release build |

## Credits

@netusd · @wannqn · @oodze

The UEFI firmware is [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) on Microsoft's Project
Mu (BSD-2-Clause-Patent). Not affiliated with Apple or Xiaomi.
