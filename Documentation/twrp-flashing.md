# Flashing HakiOS via TWRP / OrangeFox (2-in-1 All-in-One Flasher)

`hakios-nabu-twrp.zip` is a brick-safe **2-in-1 TWRP / OrangeFox flashable ZIP** for the **Xiaomi Pad 5 (`nabu`)** that flashes **BOTH the full iPadOS system image AND `boot.img` together** in a single recovery flash — with **zero PC required**.

During flashing, you choose between two modes using the tablet's **Volume buttons**:

| Mode | Volume Key | What It Flashes | Storage Layout | Keeps Android? |
|---|---|---|---|:---:|
| **Dual-Boot (DSU)** *(default)* | **Vol+** | Full APFS system into DSU + `boot_a`/`boot_b` | DSU `system_gsi` + `userdata_gsi` + active `boot<slot>` | **Yes** (1-tap restore) |
| **Standalone iPadOS** | **Vol-** | Full APFS system to `super` + `userdata` + `boot_a`/`boot_b` | `super` (APFS) + full-size HFS+ `userdata` + active `boot<slot>` | **No** (replaces Android) |

> [!TIP]
> **Filename Overrides:** You can skip the mode prompt by renaming the ZIP so its filename contains `dualboot` (e.g. `hakios-nabu-dualboot.zip`) or `standalone` (e.g. `hakios-nabu-standalone.zip`). Standalone mode still asks for a confirmation press (`Vol-`) before modifying `super` or `userdata`. If `getevent` is unavailable in recovery, the installer safely defaults to **Dual-Boot (DSU)**.

> [!NOTE]
> For everyday dual-boot without replacing your Android boot slot, you can also use **HakiOS Installer APK** (one-shot A/B handoff) or `fastboot boot`. See [Booting HakiOS on Nabu](booting-nabu.md).

---

## Prerequisites

- **Device:** Xiaomi Pad 5 (`nabu`) only. Xiaomi Pad 5 Pro (`elish`) and other devices are unsupported and automatically blocked by the ZIP installer.
- **Recovery:** TWRP or OrangeFox Recovery for `nabu`.
- **Files from your [local build](../guide/English/building.md):**
  - `hakios-nabu-twrp.zip` (bundles `boot.img` and, when built with `--zstd`, a static `aarch64` `bin/zstd` for streaming `.zst` / `.zst.part*` in any recovery)
  - System image (unless already embedded inside an All-in-One ZIP built with `--system`):
    - **GitHub Releases (no decompression needed!):** `system.img.zst.part00` + `system.img.zst.part01` (or single `system.img.zst`) placed in the same folder as `hakios-nabu-twrp.zip` (e.g. `Download`)
    - **Or raw image:** `system.img` / `system18-ipad.apfs` / `system27-ipad.apfs`
  - `hakios-restore-android-twrp.zip` (recommended for Dual-Boot so you can revert to Android in 1 tap)

---

## Automatic System Image Discovery (Priority Order)

At flash time, `update-binary` automatically locates and streams the iPadOS APFS system image in this exact priority order — without needing gigabytes of `/tmp` RAM:

1. **Embedded `system.img`** inside the ZIP (`unzip -p "$ZIPFILE" system.img`)
2. **Embedded `system.img.zst`** inside the ZIP (`unzip -p "$ZIPFILE" system.img.zst | zstd -dc`)
3. **Raw image** (`system.img`, `system18-ipad.apfs`, or `system27-ipad.apfs`) in the same folder as the ZIP, or in `/data/media/0/Download`, `/data/media/0`, `/sdcard/Download`, `/sdcard`, `/external_sd`, `/usb_otg`
4. **Single compressed archive** (`system.img.zst`) in those same folders (`zstd -dc`)
5. **Split GitHub Releases archives** (`system.img.zst.part00`, `part01`, ...) in those same folders (`cat system.img.zst.part* | zstd -dc`)

Before modifying any partition or DSU file, the flasher reads the first 4096 bytes of the stream and verifies the APFS container magic (`NXSB` at byte offset 32). If the image is missing, corrupt, or fails verification, the installer aborts cleanly **without touching any partition**.

---

## Mode 1: Dual-Boot (`Vol+`) — Keeps Android

In Dual-Boot mode, HakiOS stores its APFS system image and data inside Android's **DSU** container (`/metadata/gsi/dsu` + `/data/gsi/dsu`) and replaces only your active `boot_a`/`boot_b` slot (while preserving a backup of your original Android `boot`).

1. **Download directly on your tablet (no PC needed):**
   - Put `hakios-nabu-twrp.zip`, `hakios-restore-android-twrp.zip`, and `system.img.zst.part*` (or `system.img.zst` / `system.img`) in `/sdcard/Download/` — or use an All-in-One ZIP built with `--system`.
2. **Reboot to TWRP / OrangeFox** (**Volume Up + Power**, or `adb reboot recovery`) and **decrypt `/data`** if prompted so the installer can access `/data/gsi/dsu` and save your automatic Android boot backup to `/data/media/0`.
3. **Flash `hakios-nabu-twrp.zip`:**
   - Tap **Install**, select `hakios-nabu-twrp.zip`, and swipe to confirm.
   - When prompted for the installation mode, press **Volume Up (`Vol+`)**.
   - The installer automatically:
     1. Verifies the device is `nabu`, detects the active A/B slot (`_a` or `_b`), and verifies `boot.img` SHA-256.
     2. Auto-discovers the system image (embedded, raw, `.zst`, or `.zst.part*`) and verifies its APFS `NXSB` header.
     3. **Installs or updates the DSU system image** when `/data` is decrypted and writable:
        - If an existing single-file DSU image (`/data/gsi/dsu/.../system_gsi.img.0000` or `system_gsi.img`) is present and large enough, streams the new APFS image in-place (`conv=notrunc,fsync`), **preserving `userdata_gsi` (your iPadOS apps & data)** and never touching Android files.
        - Otherwise, if `gsi_tool` is available and active in recovery, creates/repopulates the DSU slot cleanly via `gsi_tool install`.
        - If `/data` is encrypted or a brand-new DSU slot cannot be initialized in recovery (no `gsi_tool` and no existing DSU), prints exact instructions (decrypt `/data` in TWRP, or run **HakiOS Installer APK** / `bash scripts/install-dsu.sh` once in Android) and either lets you flash `boot.img` only (if a DSU slot already exists) or aborts cleanly without modifying any partition.
     4. Backs up your current Android `boot_a`/`boot_b` to `/data/media/0/hakios-android-boot<slot>-backup.img` (preserving any pre-existing backup so reflashing never overwrites your original Android boot).
     5. Flashes `boot.img` to `/dev/block/bootdevice/by-name/boot<slot>` and verifies the written bytes with SHA-256 readback.
4. **Tap Reboot System** to boot directly into HakiOS.

---

## Mode 2: Standalone iPadOS (`Vol-`) — Full Storage, No DSU

> [!WARNING]
> **Standalone mode replaces Android completely.** The full APFS system image is streamed directly to the `super` partition and Android's `userdata` partition is cleared (first 16 MiB zeroed) so the loader can provision a full-size HFS+ iPadOS data volume on first boot. **Back up all Android files first.**

### Flashing Standalone iPadOS (No PC Needed)

1. **Place files on the tablet** (e.g. `/sdcard/Download/`, `/external_sd/`, or `/usb_otg/`):
   - `hakios-nabu-twrp.zip` + `system.img.zst.part*` (or `system.img.zst` / `system.img`), **or** a single All-in-One ZIP built with `--system`.
2. **Reboot to TWRP / OrangeFox** and decrypt `/data` if the files are stored on internal storage.
3. **Tap Install**, select `hakios-nabu-twrp.zip`, and swipe to confirm.
4. **Select Standalone mode:** press **Volume Down (`Vol-`)**.
   - The script auto-discovers the system image, verifies its APFS container magic (`NXSB` at byte offset 32) from the first 4096 bytes of the stream, and confirms it fits inside `super`.
5. **Confirm destructive wipe:** press **Volume Down (`Vol-`)** again to confirm (or **Volume Up (`Vol+`)** to cancel without modifying any partition).
6. **Automatic streaming & userdata handling:**
   - Streams the full APFS system image directly to `/dev/block/by-name/super` (`bs=4M`, `conv=fsync`).
   - Inspects `/dev/block/by-name/userdata` for an existing HFS+ signature (`H+` / `HX` at offset 1024):
     - **Existing Standalone install (HFS+ detected):** prompts you to choose:
       - **`Vol+` — Keep existing iPadOS apps & data** (recommended for updates)
       - **`Vol-` — Clean wipe `userdata`** (zeros the first 16 MiB so the loader creates a fresh full-size HFS+ volume on first boot)
     - **Fresh install (Android ext4/f2fs detected):** prompts **`Vol-`** to confirm zeroing the first 16 MiB of `userdata` for a fresh full-size HFS+ volume.
   - Flashes `boot.img` to active `boot<slot>` and verifies the written bytes with SHA-256 readback.
7. **Tap Reboot System.** The loader sees the APFS header on `super` and selects standalone storage.
   On a fresh install it formats `userdata` as HFS+, and XNU init mounts it on `/private/var`.

A valid LUN0 pair named `hakios_system` and `hakios_data` takes precedence over standalone storage.
See [System and data storage](dsudata.md) for the full detection order.

---

## Building Your Own TWRP ZIPs Locally

Use [`tools/mk-twrp-zip.sh`](../tools/mk-twrp-zip.sh) on Linux or macOS to build either a lightweight ZIP (for GitHub Releases split parts) or a self-contained All-in-One ZIP (for local / Telegram / Drive sharing):

```sh
# 1. All-in-One ZIP with embedded raw APFS system image (stored uncompressed for fast streaming)
bash tools/mk-twrp-zip.sh --system build/system.img build/boot.img build/hakios-nabu-aio-twrp.zip

# 2. All-in-One ZIP with embedded .zst system image + bundled aarch64 zstd binary
bash tools/mk-twrp-zip.sh --system build/system.img.zst --zstd path/to/zstd-arm64 build/boot.img build/hakios-nabu-aio-zst-twrp.zip

# 3. Lightweight ZIP (auto-streams adjacent system.img / system.img.zst / system.img.zst.part*)
bash tools/mk-twrp-zip.sh --zstd path/to/zstd-arm64 build/boot.img build/hakios-nabu-twrp.zip

# 4. 1-tap Android boot restore ZIP (for Dual-Boot)
bash tools/mk-twrp-zip.sh --restore build/hakios-restore-android-twrp.zip
```

The builder:
- Validates `<boot.img>` has a valid `ANDROID!` boot header and embeds `boot.img.sha256` + `metadata.env`.
- When `--system` is given, verifies APFS `NXSB` magic (offset 32) or zstd magic (`28 b5 2f fd`), embeds `system.img` or `system.img.zst` with `ZIP_STORED` (uncompressed, streamed in 4 MiB chunks with Zip64 support), and records `system.sha256` + raw size in `metadata.env`.
- When `--zstd` is given, verifies the binary is a little-endian 64-bit `aarch64` ELF executable and embeds it as `bin/zstd`.
- Writes a pure POSIX `sh` `META-INF/com/google/android/update-binary` compatible with TWRP and OrangeFox BusyBox `sh`.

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
- **Pre-Flight APFS Stream Check:** Both modes read the first 4096 bytes of the system image stream and verify `NXSB` at offset 32 **before** writing to `super` or DSU. Missing, truncated, or corrupt files never brick `super`.
- **Automatic Boot Backup Never Overwrites Itself (Dual-Boot):** The first Dual-Boot flash saves your Android boot partition to `/data/media/0/hakios-android-boot<slot>-backup.img` alongside its `.sha256` file. Subsequent HakiOS updates detect the existing backup and leave it untouched.
- **In-Place DSU Safety:** Dual-Boot recovery updates only overwrite existing single-file DSU allocations in-place (`conv=notrunc,fsync`) when the new image fits within the existing allocation, ensuring Android `/data` and `userdata_gsi` are never corrupted.
- **Post-Flash Readback Check:** After `dd` writes `boot.img`, the script reads back the exact image byte length from `boot<slot>` and checks its SHA-256. If verification ever fails, do **not** reboot — restore your Android boot image first.
