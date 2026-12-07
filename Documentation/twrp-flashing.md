# Flashing HakiOS via TWRP / OrangeFox (2-in-1 Flasher)

`hakios-nabu-twrp.zip` is a brick-safe **2-in-1 TWRP / OrangeFox flashable ZIP** for the **Xiaomi Pad 5 (`nabu`)**. During flashing, you choose between two modes using the tablet's **Volume buttons**:

| Mode | Volume Key | Storage Layout | Keeps Android? |
|---|---|---|:-:|
| **Dual-Boot (DSU)** *(default)* | **Vol+** | DSU `system_gsi` + `userdata_gsi` + active `boot_a`/`boot_b` | **Yes** (1-tap restore) |
| **Standalone iPadOS** | **Vol-** | `super` (`system.img`) + full-size HFS+ `userdata` + active `boot_a`/`boot_b` | **No** (replaces Android) |

> [!TIP]
> **Filename Overrides:** You can skip the mode prompt by renaming the ZIP so its filename contains `dualboot` (e.g. `hakios-nabu-dualboot.zip`) or `standalone` (e.g. `hakios-nabu-standalone.zip`). Standalone mode still asks for a confirmation press (`Vol-`) before modifying `super` or `userdata`. If `getevent` is unavailable in recovery, the installer safely defaults to **Dual-Boot (DSU)**.

> [!NOTE]
> For everyday dual-boot without replacing your Android boot slot, you can also use **HakiOS Installer APK** (one-shot A/B handoff) or `fastboot boot`. See [Booting HakiOS on Nabu](booting-nabu.md).

---

## Prerequisites

- **Device:** Xiaomi Pad 5 (`nabu`) only. Xiaomi Pad 5 Pro (`elish`) and other devices are unsupported and automatically blocked by the ZIP installer.
- **Recovery:** TWRP or OrangeFox Recovery for `nabu`.
- **Files from the [GitHub Release](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/ipados-18.6.2) (or a local build):**
  - `hakios-nabu-twrp.zip`
  - Decompressed `system.img` (from `zstd -d system.img.zst -o system.img`)
  - `hakios-restore-android-twrp.zip` (recommended for Dual-Boot so you can revert to Android in 1 tap)

---

## Mode 1: Dual-Boot (`Vol+`) — Keeps Android

In Dual-Boot mode, HakiOS stores `system.img` and its data inside Android's **DSU** container (`/metadata/gsi/dsu` + `/data/gsi/dsu`) and only replaces your active `boot_a`/`boot_b` slot.

1. **Install `system.img` to DSU first** (if you have not already done so):
   - In Android, open **HakiOS Installer**, tap **Install iPadOS**, and select your decompressed `system.img` — or run `bash scripts/install-dsu.sh` from a computer.
2. **Copy `hakios-nabu-twrp.zip` and `hakios-restore-android-twrp.zip`** to internal storage (e.g. `/sdcard/Download/`).
3. **Reboot to TWRP / OrangeFox** (**Volume Up + Power**, or `adb reboot recovery`) and decrypt `/data` if prompted so `/data/media/0` is writable for the automatic Android boot backup.
4. **Flash `hakios-nabu-twrp.zip`:**
   - Tap **Install**, select `hakios-nabu-twrp.zip`, and swipe to confirm.
   - When prompted for the installation mode, press **Volume Up (`Vol+`)**.
   - The installer automatically:
     1. Verifies the device is `nabu` and detects the active A/B slot (`_a` or `_b`).
     2. Verifies `boot.img` SHA-256 against `boot.img.sha256`.
     3. Backs up your current Android `boot_a`/`boot_b` to `/data/media/0/hakios-android-boot<slot>-backup.img` (if no backup exists yet).
     4. Checks `/metadata/gsi/dsu` and warns if DSU `system.img` is missing.
     5. Flashes `boot.img` to `/dev/block/bootdevice/by-name/boot<slot>` and verifies the written bytes with SHA-256 readback.
5. **Tap Reboot System** to boot directly into HakiOS.

---

## Mode 2: Standalone iPadOS (`Vol-`) — Full Storage, No DSU

> [!WARNING]
> **Standalone mode replaces Android completely.** `system.img` is written directly to the `super` partition and Android's `userdata` partition is cleared so UEFI `loader.efi` can provision a full-size HFS+ iPadOS data volume on first boot. **Back up all Android files first.**

### Where to Place `system.img`

Decompress `system.img.zst` to `system.img` and place it in any of the following locations before flashing (searched in order):

1. Bundled inside the ZIP itself (`system.img`)
2. `/data/media/0/Download/system.img`
3. `/data/media/0/system.img`
4. `/sdcard/Download/system.img`
5. `/sdcard/system.img`
6. `/external_sd/system.img`
7. `/usb_otg/system.img`

If `system.img` is not found in any of these paths (or fails the APFS `NXSB` magic check), the installer aborts cleanly **before touching any partition**.

### Flashing Standalone iPadOS

1. **Copy `hakios-nabu-twrp.zip` and `system.img`** to `/sdcard/Download/` (or USB OTG / SD card).
2. **Reboot to TWRP / OrangeFox** and decrypt `/data` if `system.img` is stored on internal storage.
3. **Tap Install**, select `hakios-nabu-twrp.zip`, and swipe to confirm.
4. **Select Standalone mode:** press **Volume Down (`Vol-`)**.
   - The script locates `system.img`, verifies its APFS container magic (`NXSB` at byte offset 32), and confirms it fits inside `super`.
5. **Confirm destructive wipe:** press **Volume Down (`Vol-`)** again to confirm (or **Volume Up (`Vol+`)** to cancel without modifying any partition).
6. **Automatic flashing & userdata handling:**
   - Flashes `system.img` to `/dev/block/bootdevice/by-name/super`.
   - Inspects `/dev/block/bootdevice/by-name/userdata` for an existing HFS+ signature (`H+` at offset 1024):
     - **Fresh install (Android ext4/f2fs detected):** unmounts `/data` and zeros the first 1 MiB of `userdata` so UEFI `loader.efi` automatically formats a fresh full-size HFS+ volume on first boot.
     - **Updating an existing Standalone install (HFS+ detected):** prompts you to choose:
       - **`Vol+` — Keep existing iPadOS apps & data** (recommended for updates)
       - **`Vol-` — Wipe `userdata`** (zeros the first 1 MiB for a fresh HFS+ volume)
   - Flashes `boot.img` to `/dev/block/bootdevice/by-name/boot<slot>` and verifies the written bytes with SHA-256 readback.
7. **Tap Reboot System.** On a fresh Standalone install, UEFI `loader.efi` automatically detects `super` + `userdata` and initializes your full-size HFS+ data volume on first boot.

---

## Building Your Own TWRP ZIPs Locally

Use [`tools/mk-twrp-zip.sh`](../tools/mk-twrp-zip.sh) to pack any HakiOS `boot.img` (or generate the 1-tap Android boot restore ZIP) on Linux or macOS:

```sh
# Pack a 2-in-1 flashable HakiOS TWRP ZIP from a local boot.img
bash tools/mk-twrp-zip.sh build/boot.img build/hakios-nabu-twrp.zip

# Generate the 1-tap Android boot restore ZIP (for Dual-Boot)
bash tools/mk-twrp-zip.sh --restore build/hakios-restore-android-twrp.zip
```

The builder checks that `<boot.img>` has a valid `ANDROID!` boot header, embeds `boot.img.sha256`, and writes a pure POSIX `sh` `META-INF/com/google/android/update-binary` that runs natively in TWRP and OrangeFox without requiring `bash`.

---

## Restoring Android Cleanly

### Returning from Dual-Boot (`Vol+`)

#### Option 1 — 1-Tap Restore in TWRP / OrangeFox (No PC)

When you flashed `hakios-nabu-twrp.zip` in Dual-Boot mode, it saved your original Android boot image to `/data/media/0/hakios-android-boot<slot>-backup.img`.

1. Reboot to **TWRP / OrangeFox** (hold **Volume Up + Power**) and decrypt `/data` if prompted.
2. Tap **Install**, select `hakios-restore-android-twrp.zip`, and swipe to confirm.
3. The script verifies `nabu`, checks the backup SHA-256, restores it to `boot<slot>`, and verifies the written bytes.
4. Tap **Reboot System** to boot back into Android.

#### Option 2 — Restore via `fastboot` (From a Computer)

Reboot to bootloader (**Volume Down + Power**) and flash your stock or Magisk-patched Android `boot.img`:

```sh
fastboot getvar current-slot
fastboot flash boot_a android-boot.img   # use boot_b if current-slot is b
fastboot reboot
```

### Returning from Standalone Mode (`Vol-`)

Because Standalone mode overwrites `super` and formats `userdata` as HFS+, returning to Android requires reflashing an Android ROM:

- **Stock MIUI / HyperOS:** Flash an official `nabu` fastboot ROM via MiFlash or the ROM's `flash_all.sh` / `flash_all.bat` script from fastboot mode (**Volume Down + Power**).
- **Custom Android ROM (LineageOS, etc.):** Boot to TWRP / OrangeFox, format Data (`ext4`/`f2fs`), and flash your Android ROM ZIP and Android `boot.img`.

---

## Safety Notes

- **`nabu`-Only Protection:** Both `hakios-nabu-twrp.zip` and `hakios-restore-android-twrp.zip` check `ro.product.device`, `ro.build.product`, `ro.product.vendor.device`, and `/proc/device-tree/model`. Flashing on Xiaomi Pad 5 Pro (`elish`) or any non-`nabu` device aborts immediately before touching any partition.
- **Automatic Boot Backup Never Overwrites Itself (Dual-Boot):** The first Dual-Boot flash saves your Android boot partition to `/data/media/0/hakios-android-boot<slot>-backup.img` alongside its `.sha256` file. Subsequent HakiOS updates detect the existing backup and leave it untouched.
- **Standalone Pre-Flight Checks:** Standalone mode verifies `system.img` exists, has valid APFS `NXSB` magic at offset 32, fits inside `super`, and requires an explicit second `Vol-` confirmation press before modifying `super`, `userdata`, or `boot`.
- **If DSU `system.img` Is Missing (Dual-Boot):** The installer checks `/metadata/gsi/dsu` (mounting `/metadata` read-only if needed) and prints a warning if no DSU is found. If you reboot without a DSU installed, hold **Volume Up + Power** to enter TWRP, flash `hakios-restore-android-twrp.zip`, install `system.img` in Android, and re-flash.
- **Post-Flash Readback Check:** After `dd` writes `boot.img`, the script reads back the exact image byte length from `boot<slot>` and checks its SHA-256. If verification ever fails, do **not** reboot — restore your Android boot image first.
