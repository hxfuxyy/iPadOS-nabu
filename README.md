<img align="right" src="Documentation/assets/nabu-home-screen.png" width="440" alt="HakiOS iPadOS 18.6.2 on Xiaomi Pad 5">

# Running iPadOS 18.6.2 on Xiaomi Pad 5

**HakiOS** · `nabu` · Snapdragon 860 (SM8150) · Adreno 640 · 120 Hz

[![Release 18.6.2](https://img.shields.io/badge/Release-iPadOS%2018.6.2-24292f?style=flat-square)](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2)
[![CI Check](https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/check.yml?branch=18.6.2&style=flat-square&label=CI)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/check.yml)
[![Android Installer](https://img.shields.io/github/actions/workflow/status/hxfuxyy/iPadOS-nabu/build-apk.yml?branch=18.6.2&style=flat-square&label=APK)](https://github.com/hxfuxyy/iPadOS-nabu/actions/workflows/build-apk.yml)
[![Telegram Community](https://img.shields.io/badge/Telegram-Community-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)
[![License](https://img.shields.io/badge/License-APSL--2.0%20%2F%20MIT-4c1?style=flat-square)](NOTICE.md)

**Language:** **`English`** | [`Українська`](guide/Ukrainian/README.md) | [`Русский`](guide/Russian/README.md)

**Version / Branch:** **`18.6.2`** *(current — iPadOS 18.6.2 `22G100`)* | [`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2) *(default — iPadOS 27.2 `24B119`)*

**HakiOS** runs **iPadOS 18.6.2** (build `22G100`, from the iPad 9 `iPad12,1` IPSW) natively on the **Xiaomi Pad 5 (`nabu`)** via Apple's open-source XNU kernel and a custom UEFI loader. Choose **brick-proof Dual-Boot** alongside Android (DSU, no PC needed) or **Standalone iPadOS** with full internal storage via the 2-in-1 TWRP / OrangeFox flasher.

<br clear="right">

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) ONLY.** Xiaomi Pad 5 Pro (`elish`) and all other tablets are **unsupported** — flashing on the wrong device will fail or brick your device. Always **back up your important data** before unlocking your bootloader, modifying DSU, or flashing in recovery.

> [!IMPORTANT]
> **Follow this official guide — not random or outdated YouTube / TikTok tutorials.** HakiOS evolves rapidly; third-party video guides frequently use outdated files, wrong boot slots, or unsafe commands.

---

## Get Started

Start here and follow the steps in order:

- [**`📖 IMPORTANT: Read First`**](guide/English/important.md) — Device verification, requirements, Dual-Boot vs. Standalone overview
- [**`📊 Project Status & Hardware`**](guide/English/status.md) — Full hardware & software compatibility matrix
- [**`📥 Installation (Choose Your Method)`**](guide/English/install.md) — No-PC APK Dual-Boot, 2-in-1 TWRP/OrangeFox ZIP, or PC `adb`/`fastboot`
- [**`🔄 Updating iPadOS (Keep Data)`**](guide/English/update.md) — Upgrade `system.img` & `boot.img` without losing apps or files
- [**`🗑️ Uninstallation & Restore Android`**](guide/English/uninstall.md) — Cleanly remove HakiOS or return to Android from any mode

---

## Guides & Reference

- [**`⚡ 2-in-1 TWRP / OrangeFox Flasher (Dual-Boot or Standalone)`**](Documentation/twrp-flashing.md)
- [**`🔧 Troubleshooting & FAQ`**](guide/English/troubleshooting.md)
- [**`🛠️ Building from Source`**](guide/English/building.md)
- [**`📚 Technical Documentation`**](Documentation/README.md)

---

## `18.6.2` vs `27.2`

| | **`18.6.2`** *(current branch)* | **[`27.2`](https://github.com/hxfuxyy/iPadOS-nabu/tree/27.2)** *(default branch)* |
|---|---|---|
| **iPadOS Build** | iPadOS 18.6.2 (`22G100`) | iPadOS 27.2 (`24B119`) |
| **UI & Visuals** | Classic iPadOS 18 UI (lighter GPU load) | Latest UI with Liquid Glass |
| **120 Hz Performance** | Lower compositor overhead, cooler sustained 120 Hz | Smooth 120 Hz Metal |
| **Apps & Tweaks** | Broadest iOS 18 TrollStore & ElleKit compatibility | Newer SDK ecosystem |
| **Release** | [`ipados-18.6.2`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) | [`latest`](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest) |

---

## Credits & Community

- **Maintainer:** [hxfuxyy](https://github.com/hxfuxyy)
- **Community Chat:** [HakiOS Telegram](https://t.me/ipadosnabu)
- **Issue Tracker:** [GitHub Issues](https://github.com/hxfuxyy/iPadOS-nabu/issues)
- **Licenses:** Kernel, loader & userland derived from XNU/HakiOS under [APSL-2.0](LICENSES/other/APSL-2.0); repository tools, tests, device packages & docs under [MIT](LICENSES/preferred/MIT). See [NOTICE.md](NOTICE.md) for third-party attributions.

HakiOS is an independent project and distributes no Apple software or proprietary device firmware. Built on Apple's open-source XNU and HFS+, the original HakiOS kernel work, [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) UEFI, `libdeflate`, `libzbitmap`, and Qualcomm Linux driver documentation.

<sub>Apple, iPad, iPadOS, and Metal are trademarks of Apple Inc. Xiaomi is a trademark of Xiaomi Inc.</sub>
