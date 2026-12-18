# Booting HakiOS on Nabu

HakiOS is installed as an Android Dynamic System Update (DSU) and can be booted either **directly on the tablet without a PC** (via one-shot A/B slot handoff in HakiOS Installer) or from a computer via `fastboot boot`. Android remains intact and every normal shutdown or reboot returns safely to Android.

## Requirements

- Xiaomi Pad 5 (`nabu`) with an unlocked bootloader and rooted Android 11 or newer (Magisk) with DSU support.
- `system27-ipad.apfs`, matching `hakios.img`, and `hakios-installer.apk` from the same release or a [local build](building.md).
- Optional: a computer with `adb` and `fastboot` (Android SDK Platform-Tools) for USB booting or log capture.

## Install or update the system image

**On the tablet, with HakiOS Installer (`hakios-installer.apk`):**

1. Install the app and grant root. It refuses devices other than `nabu`.
2. Tap **Install iPadOS**, select `system27-ipad.apfs` (a raw image or a ZIP described in the [installer README](../tools/android/hakios-installer/README.md)), and choose the iPadOS data size (16 GiB default; at least 5 GiB stays free for Android).
3. To upgrade `system27-ipad.apfs` later without wiping iPadOS apps, photos, or settings, use **Update system (keep data)** in the app.

**From a computer**, with the tablet in Android and root available over `adb`:

```sh
bash scripts/install-dsu.sh system27-ipad.apfs
```

The script replaces any existing DSU and creates a 2 GiB data partition; use the Android installer to choose a larger data size or perform a non-destructive system update.

## Boot HakiOS

### Tablet-only boot (No PC)

1. Open **HakiOS Installer** in Android.
2. Select `hakios.img` and tap **Boot HakiOS**.
3. The installer performs a brick-proof one-shot handoff:
   - Flashes `hakios.img` to the **inactive** Android boot slot (`boot_b` when running Android on `_a`).
   - Marks the inactive slot one-shot (`tries=1, successful=0`) in GPT (resyncing any stale backup GPT from Qualcomm `abl` automatically) and switches UFS `bBootLunEn` via the static `libhakios_bootlun.so` helper.
   - Reboots straight into `hakios.img`.
4. Immediately on UEFI entry, `ab_slot_restore_if_oneshot()` in `loader.efi` restores both the active Android GPT slot (`_a`) and UFS `bBootLunEn` before XNU starts.
5. As a result, a clean UI shutdown, reboot, crash, or forced 10-second Power reset always returns directly to Android without needing a computer.

### Computer boot (`fastboot boot`)

1. Reboot to fastboot (`adb reboot bootloader` or **Reboot to fastboot** in the installer).
2. Boot `hakios.img` into RAM:

   ```sh
   fastboot boot hakios.img
   ```

   `bash scripts/boot.sh [hakios.img]` automates both steps.

## Boot menu

On every start the loader shows the HakiOS mark and a menu for 3 seconds. **Vol-** moves, **Vol+** chooses; without a key HakiOS starts.

| Item | What it does |
| --- | --- |
| HAKIOS | The normal start, with `/private/var` on the HFS+ data volume. |
| RESET DATA | After a confirmation (**Vol+** erases, **Vol-** goes back), formats the data volume empty, then starts. |
| CHARGING | The charging screen. |
| FASTBOOT | Stays in the loader's fastboot (`xnuloader`). |
| POWER OFF | Switches the tablet off. |
| ANDROID | Shown only when the other boot slot holds an Android boot image and `super` holds Android's partition table: switches to that slot and restarts. |

## Charging screen

When the charger switches the tablet on, or the battery is under 15 %, the loader stays on a charging screen instead of starting the system. It shows the battery level, a speed indicator (green and fast while fast charging, amber otherwise), the charger type, voltage, input and battery currents, and the estimated charge in mAh. The loader switches charging on and detects the charger itself, at 5 V up to 3 A. **Vol+** starts HakiOS (Power does not); unplugging the charger switches the tablet off.

## Logs and files over USB

The loader is a fastboot device (`xnuloader`) from the start. After the boot sound, once the system's MTP daemon runs, the same USB device also offers MTP: the PC sees the tablet's internal storage (`/private/var/mobile/Media`).

While the system runs, the loader writes its log and the kernel's to the `logdump` partition every 10 s for two minutes and every 30 s after, so a hang or a reset leaves the log behind. At the next start:

```sh
fastboot oem lastlog
fastboot get_staged previous-boot.log
```

The same log is written to `HakiOS Logs/previous-boot.log` in the internal storage, and the running system's log to `HakiOS Logs/current-boot.log` every minute.

On nabu, HakiOS Logs also offers read-only downloads of the console and the full forwarded stderr stream of wifid. Each stream keeps four 8 MiB files under `/private/var/log/hakios`. File 1 is active. Read from the highest number down and concatenate the bytes before splitting lines. These files may contain private diagnostic data.

With the existing `pull=1` USB exporter enabled, fetch individual files while iPadOS runs. Use a fresh destination for each capture.

```sh
scripts/logs.sh --archive oslog-1.log logs/capture
scripts/logs.sh --archive console-1.log logs/capture
```

`scripts/logs.sh --lastlog` retrieves the previous console from the loader. It works independently of the file exporter.

## Returning to Android

- **From iPadOS UI:** Use the standard iPadOS power-off slider/button. HakiOS unmounts cleanly, powers off in ~15 seconds, and the next power-on boots directly into Android.
- **From a computer:** `bash scripts/logs.sh --reboot` syncs storage and reboots cleanly; `bash scripts/logs.sh --log` captures the full kernel and loader log.

## How the boot chain works

Qualcomm's ABL loads `hakios.img` (either from the one-shot inactive boot slot or from RAM via `fastboot boot`). The image carries BootShim, the [Mu-Silicium](../arch/arm64/boot/uefi/README.md) UEFI firmware, and the `XNUPLOAD` payload (`loader.efi`, XNU kernel, `root26-dsu.apfs`, and boot arguments). BootShim places the payload in RAM, Mu-Silicium starts `loader.efi`, `ab_slot` restores the Android boot slot if one-shot, and the [loader](../arch/arm64/boot/README.md) starts XNU on core 7 while keeping UEFI storage/USB services on core 0. XNU mounts the iPadOS system from `system_gsi` and persistent user data from `userdata_gsi` (see [DSU data volume](dsudata.md)).

### Starting from rEFInd

`scripts/build-all.sh --boot-img`, `build.sh`, and the `build-uefi.yml` / `build-system.yml` workflows build both `hakios.efi` (the standalone ARM64 UEFI launcher in [`arch/arm64/boot/refind/`](../arch/arm64/boot/refind/hakios.c)) and `hakios.xnup` (the `XNUP` payload without BootShim and UEFI firmware, containing `loader.efi`, the XNU kernel, `root26-dsu.apfs`, and the full `nabu` boot arguments including `dsudata=auto`, `ufs_write=1`, `hfs=1`). `mk-hakios-img.py --xnup FILE` builds `hakios.xnup` alone without firmware files, and `arch/arm64/boot/refind/build.sh` builds `hakios.efi`.

To boot HakiOS from rEFInd on Mu-Silicium UEFI:

1. Copy `hakios.efi` and `hakios.xnup` to `\EFI\HakiOS\` on the ESP (or any FAT volume visible to UEFI).
2. Add the menu entry from [`arch/arm64/boot/refind/refind.conf.example`](../arch/arm64/boot/refind/refind.conf.example) to `\EFI\refind\refind.conf`:

   ```text
   menuentry "HakiOS (iPadOS 27.2)" {
       loader \EFI\HakiOS\hakios.efi
   }
   ```

3. Optional: place `\EFI\HakiOS\cmdline.txt` beside `hakios.xnup` to override the embedded boot arguments.

When chosen in rEFInd, `hakios.efi` resets rEFInd's GOP rotation to native 0°, locates `hakios.xnup` in its own directory (falling back to `\EFI\HakiOS\hakios.xnup` and `\hakios.xnup` across all UEFI SimpleFileSystem volumes), reads it into a 64 MiB RAM window (preferring `0xA4000000`), applies `cmdline.txt` if present, extracts the embedded `loader.efi`, patches its unique `payload_at` slot (`0xF0000000`) to the allocated RAM address with a refreshed PE checksum, and starts `loader.efi` via `LoadImage`/`StartImage`. `loader.efi` detects the preloaded payload, leaves Android A/B boot slots untouched, and boots XNU with the same kernel, DSU root, Apple device tree, and `dsudata` path as `fastboot boot`. If `loader.efi` itself is started directly from rEFInd without `hakios.efi`, it falls back to loading `hakios.xnup` from its own volume or ESP.

### Stock Nabu partition layout

| Partitions | Role |
| --- | --- |
| `abl_a`, `abl_b` | Qualcomm Android Boot Loader copies |
| `boot_a`, `boot_b` | Android slot boot images (inactive slot used for one-shot HakiOS launch) |
| `vendor_boot_a/b`, `dtbo_a/b`, `vbmeta_a/b` | Slot-specific vendor boot resources, DT overlays, and AVB metadata |
| `super`, `userdata`, `misc` | Android dynamic partitions, shared storage (including DSU files), and boot messages |
| `recovery`, `esp` | Absent; recovery uses the Android boot chain |
