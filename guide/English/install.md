# 📥 Installation Guide

[⬅️ Back to README](../../README.md) · [📖 Read First](important.md) · [🔄 Updating](update.md) · [🗑️ Uninstalling](uninstall.md)

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) ONLY.** Before installing, confirm your device is `nabu` (`adb shell getprop ro.product.device`) and back up your important files.

---

## Choose Your Method

| Method | Best For | Needs PC? | Keeps Android? |
|---|---|:---:|:---:|
| **Option A — HakiOS Installer APK (Dual-Boot DSU)** *(Recommended)* | Everyday dual-boot directly from Android with brick-proof one-shot A/B launch | No | **Yes** |
| **Option B — 2-in-1 TWRP / OrangeFox ZIP (`hakios-nabu-twrp.zip`)** | Direct boot into iPadOS on every power-on (`Vol+` Dual-Boot DSU) **or** full-storage Standalone iPadOS (`Vol-` in `super` + `userdata`) | No | **Yes** (`Vol+`) / **No** (`Vol-`) |
| **Option C — PC (`adb` / `fastboot`)** | Quick RAM boot testing (`fastboot boot`) or permanent slot flash (`fastboot flash boot_a`) from a computer | Yes | **Yes** (RAM boot) / Replaces chosen boot slot |

---

## Step 0: Download, Verify & Decompress Release Files

Download matching files from the [`ipados-18.6.2` GitHub Release](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2):

| File | Needed For |
|---|---|
| `system.img.zst` *(or `.part00` / `.part01`)* | All methods — compressed iPadOS 18.6.2 APFS system image |
| `boot.img` | Option A & Option C — UEFI loader + XNU kernel + Metal shader cache + `venus=2` |
| `hakios-installer.apk` | Option A (and preparing DSU for Option B Dual-Boot) |
| `hakios-nabu-twrp.zip` | Option B — 2-in-1 TWRP / OrangeFox flasher |
| `hakios-restore-android-twrp.zip` | Option B (Dual-Boot) — 1-tap Android boot restore ZIP |
| `SHA256SUMS.txt` | Checksum verification |

### 1. Verify Checksums

```sh
sha256sum -c SHA256SUMS.txt
```

### 2. Decompress `system.img.zst`

- **Single file (`system.img.zst`):**

  ```sh
  zstd -d system.img.zst -o system.img
  ```

- **Split parts (`system.img.zst.part00`, `.part01`, ...)** *(used whenever the compressed image exceeds GitHub's 2 GiB asset limit)*:

  ```sh
  cat system.img.zst.part* | zstd -d -o system.img
  ```

> [!TIP]
> You can also decompress `system.img.zst` on the tablet itself using ZArchiver or Termux (`pkg install zstd`).

---

## Option A — HakiOS Installer APK (Dual-Boot DSU, No PC, Recommended)

This is the safest and easiest way to run HakiOS. Android stays untouched, and every normal shutdown or reboot returns automatically to Android.

1. Copy `hakios-installer.apk`, decompressed `system.img`, and `boot.img` to your tablet (e.g. `/sdcard/Download/`).
2. Install **HakiOS Installer** in Android, open it, and grant **Magisk root permission**.
3. Tap **Install iPadOS**, pick `system.img`, choose the iPadOS data size (**16 GiB** default; at least 5 GiB stays reserved for Android), and wait for installation to complete.
4. Select `boot.img` and tap **Boot HakiOS**.
   - The app writes `boot.img` to the **inactive** A/B boot slot as a one-shot boot (`tries=1`), switches UFS `bBootLunEn`, and reboots straight into iPadOS.
   - Immediately on startup, the early UEFI loader restores your Android boot slot and UFS boot LUN — so a normal shutdown, reboot, or forced 10-second Power reset always returns safely to Android.

For technical details on the one-shot A/B handoff, see [Booting HakiOS on Nabu](../../Documentation/booting-nabu.md) and the [HakiOS Installer README](../../tools/android/hakios-installer/README.md).

---

## Option B — 2-in-1 TWRP / OrangeFox ZIP (`hakios-nabu-twrp.zip`)

`hakios-nabu-twrp.zip` lets you choose between **Dual-Boot (DSU)** and **Standalone iPadOS** right inside recovery using the tablet's **Volume buttons**:

| Mode | Volume Key | Storage Layout | Keeps Android? |
|---|---|---|:-:|
| **Dual-Boot (DSU)** *(default)* | **`Vol+`** | DSU `system_gsi` + `userdata_gsi` + active `boot_a`/`boot_b` | **Yes** (auto-backs up Android boot) |
| **Standalone iPadOS** | **`Vol-`** | `super` (`system.img`) + full-size HFS+ `userdata` + active `boot_a`/`boot_b` | **No** (replaces Android) |

### Mode 1: Dual-Boot DSU (`Vol+`)

1. Make sure `system.img` is already installed to DSU (via **HakiOS Installer APK** in Android or `bash scripts/install-dsu.sh`).
2. Copy `hakios-nabu-twrp.zip` and `hakios-restore-android-twrp.zip` to `/sdcard/Download/`.
3. Reboot to **TWRP / OrangeFox** (**Volume Up + Power**, or `adb reboot recovery`) and decrypt `/data` if prompted.
4. Tap **Install** → select `hakios-nabu-twrp.zip` → swipe to confirm.
5. When prompted, press **`Vol+`** (Dual-Boot).
   - The installer verifies `nabu`, checks `boot.img` SHA-256, backs up your original Android boot image to `/data/media/0/hakios-android-boot<slot>-backup.img`, flashes `boot.img` to your active boot slot, and verifies the written bytes with SHA-256 readback.
6. Tap **Reboot System**.

### Mode 2: Standalone iPadOS (`Vol-`) — Full Storage, No Android

> [!CAUTION]
> **Standalone mode replaces Android completely.** It writes `system.img` to `super` and clears Android's `userdata` so UEFI `loader.efi` formats a full-size HFS+ iPadOS data volume on first boot. **Back up everything on Android first.**

1. Copy `hakios-nabu-twrp.zip` and decompressed `system.img` to `/sdcard/Download/` (or `/sdcard/`, `/external_sd/`, or `/usb_otg/`).
2. Reboot to **TWRP / OrangeFox** and decrypt `/data` if `system.img` is on internal storage.
3. Tap **Install** → select `hakios-nabu-twrp.zip` → swipe to confirm.
4. Press **`Vol-`** to select **Standalone iPadOS**.
   - The installer locates `system.img`, verifies its APFS `NXSB` magic, and checks that it fits in `super`.
5. Press **`Vol-`** a second time to confirm the destructive wipe (or **`Vol+`** to cancel safely).
   - It flashes `system.img` to `super`, clears the first 1 MiB of `userdata` (on a fresh install), flashes `boot.img` to `boot<slot>`, and verifies readback SHA-256.
6. Tap **Reboot System**. On first boot, UEFI `loader.efi` automatically provisions your full-size HFS+ data volume.

See the full [TWRP / OrangeFox Flashing Guide](../../Documentation/twrp-flashing.md) for filename overrides (`dualboot` / `standalone`), safety checks, and local ZIP building.

---

## Option C — From a Computer (`adb` / `fastboot`)

### C1. RAM Boot (Non-Destructive, Does Not Flash Boot Partition)

With your tablet booted into rooted Android and connected via USB:

```sh
# 1. Verify, decompress (if needed), and install system.img into DSU over ADB
bash scripts/install-dsu.sh ./release-files

# 2. Reboot to bootloader and boot boot.img into RAM
bash scripts/boot.sh boot.img
```

Or manually:

```sh
adb reboot bootloader
fastboot boot boot.img
```

### C2. Permanent Boot Slot Flash (`fastboot flash`)

After installing `system.img` into DSU (via Option A or `scripts/install-dsu.sh`), you can flash `boot.img` permanently to your active boot slot so the tablet boots straight into iPadOS on every power-on:

```sh
fastboot getvar current-slot
fastboot flash boot_a boot.img   # use boot_b if current-slot is b
fastboot reboot
```

---

## Next Steps

- [**`🔄 Updating iPadOS (Keep Data)`**](update.md)
- [**`🗑️ Uninstallation & Restore Android`**](uninstall.md)
- [**`🔧 Troubleshooting & FAQ`**](troubleshooting.md)
