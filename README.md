<h1 align="center">iPadOS-nabu</h1>

<p align="center"><strong>Apple's XNU and the iPadOS userland on the Xiaomi Pad 5.</strong><br>
RAM-only boot · no emulator · nothing flashed</p>

---

## What is this

`nabu` is the Xiaomi Pad 5 (Snapdragon 860 / SM8150, Adreno 640). This repository is where iPadOS is brought
to it, the same way [ios-macan](https://github.com/hxfuxyy/ios-macan) runs iOS 16.5 on the OnePlus Ace 6T:
a UEFI image of ours starts from RAM with `fastboot boot`, loads Apple's XNU kernel and starts the iPadOS
userland. A reboot gives Android back as it was.

## State (22 October 2026)

| Step | Status |
| :--- | :--- |
| UEFI firmware for the Pad 5, built from this repository | ✅ builds: current Project Silicium (`42fe563`, Mu_Basecore `3c9c7b2`) with the HackIOS menu |
| UEFI started on the tablet from RAM | ✅ boots with `fastboot boot`, the HackIOS menu on screen (v0.2) |
| | ⏳ next: the USB loader for XNU |
| XNU on SM8150: CPU, interrupts, timers, display | ⏳ |
| iPadOS userland: SpringBoard on the 2560 × 1600 screen | ⏳ |
| Touch, GPU, Wi-Fi, battery, sound | ⏳ |

## The tablet

| | |
| :--- | :--- |
| SoC | Qualcomm Snapdragon 860 (SM8150), 8 cores |
| GPU | Adreno 640 |
| Display | 11", 2560 × 1600, 120 Hz |
| Codename | `nabu` |

## Tutorial: Windows 10 / 11

1. Install Python 3 once: `winget install -e --id Python.Python.3.12`.
2. Download this repository (green *Code* button → *Download ZIP*) and open a terminal in its folder.
3. Unlock the bootloader of the tablet (Xiaomi's unlock tool). Turn on USB debugging in Android, or boot the
   tablet into fastboot (hold **Volume Down + Power**).
4. Run:
   ```bat
   hackios.bat --get
   hackios.bat --boot
   ```
   `--get` downloads the UEFI image from the latest release; `--boot` sends it into the tablet's RAM. Nothing
   is flashed. `adb` and `fastboot` are downloaded automatically if missing.
5. Back to Android: hold **Power** until the tablet restarts, or `hackios.bat --android` from fastboot.

## Tutorial: Linux

```sh
git clone https://github.com/hxfuxyy/iPadOS-nabu.git
cd iPadOS-nabu
./hackios --get        # or ./hackios --build to build the UEFI image yourself
./hackios --boot
```

`--build` needs clang, lld, llvm, make and python3 (`sudo apt install clang lld llvm make python3-venv`).

## Commands

| Command | What it does |
| :--- | :--- |
| `--get` | the UEFI image from the latest release into `work/` |
| `--build` | build the UEFI image from `uefi/mu` (Linux; on Windows inside WSL) |
| `--boot` | Android or fastboot → the UEFI image in RAM |
| `--android` | back to Android from fastboot |
| `--status` | what is connected and what is ready |

## Inside

| | |
| :--- | :--- |
| `hackios`, `hackios.bat` | the entry point (Linux, Windows) |
| `uefi/mu` | the complete UEFI firmware source: Project Silicium with the Pad 5 platform (`Platforms/Xiaomi/nabuPkg`), SM8150 (`Silicon/Qualcomm/HanaPkg`), its ACPI tables and binaries, with our overlay applied |
| `uefi/overlay`, `uefi/apply-overlay.py` | the HackIOS menu and boot logo, and the script that puts them into a fresh Silicium tree |
| `scripts/` | boot and download helpers |
| `.github/workflows/` | the release build |

## Credits

OOSexGang: [@netusd](https://t.me/netusd), [@wannqn](https://t.me/wannqn), [@hxfuxyyXD](https://t.me/hxfuxyyXD),
[@oodze](https://t.me/oodze) · [channel](https://t.me/oosexgangdevs).

The UEFI firmware is [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) on Microsoft's Project
Mu (BSD-2-Clause-Patent). Not affiliated with Apple or Xiaomi.
