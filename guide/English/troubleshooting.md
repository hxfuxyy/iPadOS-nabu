# 🔧 Troubleshooting & FAQ

[⬅️ Back to README](../../README.md) · [📖 Read First](important.md) · [📥 Installation](install.md)

---

## Common Symptoms & Fixes

| Symptom | Fix |
|---|---|
| **Installer cannot open `system.img`** | Pass a raw, decompressed `system.img` (from `zstd -d system.img.zst -o system.img`) or a [supported ZIP](../../tools/android/hakios-installer/README.md). Do not pass `.zst` directly. |
| **Insufficient storage error in HakiOS Installer** | Lower the iPadOS data size slider in the installer so at least **5 GiB** stays free for Android. |
| **Tablet does not boot or hangs on boot text** | Hold **Power for ~10 s** to force reboot. With one-shot A/B (APK) or `fastboot boot`, the tablet automatically returns to Android. With TWRP Dual-Boot, hold **Volume Up + Power** to enter recovery and flash `hakios-restore-android-twrp.zip`. |
| **TWRP Dual-Boot warns that DSU `system.img` is missing** | Boot back into Android (restore Android boot if needed), install `system.img` via **HakiOS Installer** or `scripts/install-dsu.sh`, then re-flash `hakios-nabu-twrp.zip` (`Vol+`). |
| **TWRP Standalone aborts with "`system.img` not found" or "invalid APFS magic"** | Make sure `system.img` is decompressed (not `.zst`), decrypt `/data` in TWRP, and place `system.img` in `/sdcard/Download/system.img` (or `/sdcard/`, `/external_sd/`, `/usb_otg/`). |
| **Computer does not see the tablet** | Check `adb devices` in Android or `fastboot devices` in bootloader. Try a data-capable USB cable and a different USB port (USB 2.0 / rear motherboard ports are often more reliable for `fastboot`). |
| **Apple Account / App Store / iCloud sign-in fails** | Apple cloud & DRM services are unsupported (no Apple Silicon FairPlay/SEP hardware). Use preinstalled **Sileo** and **TrollStore** for apps and tweaks. |
| **Wi-Fi / 5 GHz network missing** | Both 2.4 GHz and 5 GHz (including DFS 52–64 and 100–144) are supported for Open and WPA2 networks. If your router is set to WPA3-only, enable WPA2/WPA3 transition mode. |

---

## Frequently Asked Questions

### Does HakiOS erase my Android data?
- **Dual-Boot (APK, TWRP `Vol+`, or PC `adb`/`fastboot`):** **No.** HakiOS lives inside Android's DSU container (`system_gsi` + `userdata_gsi`). With HakiOS Installer APK, early UEFI restores your Android boot slot on every boot so shutting down or rebooting always returns safely to Android.
- **Standalone (TWRP `Vol-`):** **Yes.** Standalone mode replaces Android by flashing `super` and formatting `userdata` as HFS+.

### Can I boot straight into iPadOS without Android or a PC every time?
Yes. Use the [2-in-1 TWRP / OrangeFox flasher](../../Documentation/twrp-flashing.md) (`hakios-nabu-twrp.zip`) in either **Dual-Boot (`Vol+`)** or **Standalone (`Vol-`)** mode, or flash `boot.img` permanently with `fastboot flash boot_a boot.img`.

### Why is `system.img.zst` sometimes split into `.part00` / `.part01`?
GitHub Releases enforces a hard **2.00 GiB** limit per uploaded asset. CI compresses `system.img` with `zstd --ultra -22 --long=27`; if the result exceeds 2 GiB, it is split into 1950 MiB parts. Reassemble and decompress with:

```sh
cat system.img.zst.part* | zstd -d -o system.img
```

### Does Xiaomi Pad 5 Pro (`elish`) work?
No. Only **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150)** is supported. Verify with `adb shell getprop ro.product.device`.

### How do I share my Linux PC's internet over USB?
Connect the tablet to your Linux host and run:

```sh
sudo bash scripts/usb-internet.sh
```

---

## Capturing Logs for a Bug Report

While HakiOS is running (or booting) with USB connected to your computer, capture the full kernel and loader log:

```sh
bash scripts/logs.sh --log
```

Other handy `scripts/logs.sh` flags:
- `bash scripts/logs.sh --reboot` — cleanly sync storage and reboot back to Android.

When [opening a GitHub issue](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose), please include:
1. Branch / release tag (e.g. `ipados-18.6.2`)
2. Install mode (APK Dual-Boot, TWRP Dual-Boot, TWRP Standalone, or PC `fastboot`) and Android ROM
3. Clear reproduction steps
4. A sanitized log excerpt (remove any personal or device identifiers)

You can also ask the community in [HakiOS Telegram](https://t.me/ipadosnabu).
