# 📥 Installation Guide

[⬅️ Back to README](../../README.md) · [📖 Read First](important.md) · [🔄 Updating](update.md) · [🗑️ Uninstalling](uninstall.md) · [🔧 Troubleshooting](troubleshooting.md)

> [!WARNING]
> **Xiaomi Pad 5 (`nabu`) only.** Check with `adb shell getprop ro.product.device` (it must print `nabu`). The Pad 5 Pro (`elish`) and other tablets are refused by the installer APK and the TWRP ZIPs. Back up your data before you start.

---

## Which method?

| Method | Keeps Android? | Needs a PC? | How HakiOS starts | Android after a reboot |
|---|:-:|:-:|---|---|
| **A. Dual-Boot with HakiOS Installer APK** *(recommended)* | Yes | No | **Boot HakiOS (No PC)** in the app, each time | Yes, automatically |
| **B. Dual-Boot from a PC** (`fastboot boot`) | Yes | Yes | `fastboot boot boot.img`, each time (RAM boot, nothing flashed) | Yes, automatically |
| **C. Dual-Boot with the TWRP / OrangeFox ZIP** (`Vol+`) | Yes | No | On every power-on (`boot.img` replaces the active boot slot) | No: restore the Android boot image first |
| **D. Standalone with the TWRP / OrangeFox ZIP** (`Vol-`) | **No, Android is erased** | No | On every power-on | Only after reflashing an Android ROM |

All Dual-Boot methods use Android's **Dynamic System Updates (DSU)**: the iPadOS system image goes into the `system_gsi` partition and HakiOS keeps its `/private/var` on `userdata_gsi` as an HFS+ volume. Android's own system and data are not touched. Standalone writes the system image to `super` and uses the whole `userdata` partition for iPadOS.

An [advanced manual DSU install](#advanced-manual-dsu-install-developers) with `gsi_tool` is described at the end for developers.

---

## Requirements

| | Dual-Boot (A, B, C) | Standalone (D) |
|---|---|---|
| Bootloader | Unlocked (unlocking wipes the tablet) | Unlocked |
| Android | Android 11 or newer with working DSU (`gsi_tool`) | Not needed afterwards |
| Root | Yes: `su` from Magisk, KernelSU or similar (the APK runs `su -c id` and stops without it) | No |
| Recovery | Only for method C: TWRP or OrangeFox for `nabu` | TWRP or OrangeFox for `nabu` |
| Free space in Android | The decompressed system image (the APK shows its size) **plus** the iPadOS data size you choose (2–512 GiB, 16 GiB default) **plus** an Android reserve of at least 5 GiB | Uses all of `super` and `userdata` |
| PC tools (optional) | [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools) (`adb`, `fastboot`), `zstd`, `sha256sum` | Same, only for downloads on a PC |

> [!NOTE]
> If more than one Android device is connected, add the serial to every command: `adb -s <serial> ...` and `fastboot -s <serial> ...`. `adb devices` and `fastboot devices` list the serials.

---

## Step 0: Download, verify and decompress

Download the files from the **[Releases page](https://github.com/hxfuxyy/iPadOS-nabu/releases)** of this repository (`latest` is the current 27.2 build). Always take every file from the **same** release.

| Asset | Used by |
|---|---|
| `system.img.zst`, or `system.img.zst.part00`, `.part01`, … | All methods: the iPadOS 27.2 APFS system image, compressed with `zstd` and split into 1950 MiB parts when it is larger than GitHub's 2 GiB limit |
| `boot.img` | A, B (and inside the TWRP ZIP for C, D): the Android boot image carrying the UEFI firmware, the loader, the XNU kernel and the small root image |
| `hakios-installer.apk` | A (and for creating the DSU before C) |
| `hakios-nabu-twrp.zip` | C, D: the 2-in-1 recovery flasher (`boot.img` is inside) |
| `hakios-restore-android-twrp.zip` | C: puts the backed-up Android boot image back |
| `SHA256SUMS.txt` | Checksums of all assets |

The other assets (`root26-dsu.apfs`, `hakios.xnup`, `hakios.efi`) are by-products of the build; `root26-dsu.apfs` is already inside `boot.img`. End users do not need them.

**Verify** (on a PC, in the folder with the downloads):

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
```

Every downloaded file must report `OK`.

**Decompress** (needed for methods A and B; the TWRP ZIP reads `.zst` and `.zst.part*` directly):

```sh
# a single archive
zstd -d system.img.zst -o system.img
# split parts, joined in order
cat system.img.zst.part* | zstd -d -o system.img
```

On the tablet itself you can do the same in Termux (`pkg install zstd`). The HakiOS Installer APK does **not** accept `.zst` files.

---

## A. Dual-Boot with HakiOS Installer APK (no PC)

### Install

1. Copy `hakios-installer.apk`, the decompressed `system.img` and `boot.img` to the tablet (for example to `Download`).
2. Install **HakiOS Installer** and open it. Grant the root request. The app checks root and that the device is `nabu`.
3. Tap **Choose image** and pick `system.img`. The app reads the whole file once to check its size and format.
4. Choose the iPadOS data size with the slider (16 GiB default; the range shown already leaves the Android reserve free).
5. Tap **Install iPadOS** and confirm. The app removes any existing DSU (and its iPadOS data), then streams the image into `gsi_tool install`. If Android cannot allocate the chosen size, the app retries with less, down to 2 GiB. Keep the app open until it reports that iPadOS is installed.

### Start HakiOS

1. In the **Start iPadOS** card tap **Boot HakiOS (No PC)** and pick `boot.img`.
2. Read the confirmation and tap **Flash & Reboot**. The app:
   - checks the `ANDROID!` header and the size of `boot.img`;
   - writes it to the **inactive** boot slot only (`boot_b` when Android runs from `_a`, and the other way round); your active Android slot is not written;
   - marks that slot as a one-shot boot (`tries=1`, `successful=0`) in the GPT, switches the UFS boot LUN, and reboots.
3. Right after the UEFI firmware starts, the HakiOS loader puts the Android slot and boot LUN back. So any later reboot, crash, or a 10-second Power press brings back Android.

Repeat step 1–2 each time you want to start HakiOS.

The app also has **Reboot to fastboot** (for method B), **Check tablet-only boot** (a read-only report of the boot slots and partitions) and **Remove iPadOS**.

---

## B. Dual-Boot from a PC (`fastboot boot`)

This boots `boot.img` from RAM. Nothing is flashed, and Android stays the default.

### Install the system image into DSU

Use **HakiOS Installer** (method A, steps 1–5), or from a PC with the tablet in rooted Android and USB debugging on:

```sh
bash scripts/install-dsu.sh path/to/system.img        # or path/to/system.img.zst
```

The script (run from a checkout of this repository) pushes the image to `/data/local/tmp`, wipes any existing DSU, runs `cat image | gsi_tool install ...` as root, and then `gsi_tool disable` so Android does not try to boot the DSU itself. It always creates a **2 GiB** data partition; use the APK if you want more space for iPadOS.

> [!NOTE]
> Pass the image **file**. `scripts/install-dsu.sh` also accepts a release tag or folder, but it looks for assets named `system27-ipad.apfs.zst*` in `SHA256SUMS.txt`, while the CI releases name them `system.img.zst*`, so that form currently fails with "no system image entries".

### Boot

```sh
adb reboot bootloader          # or "Reboot to fastboot" in the app, or Volume Down + Power
fastboot boot boot.img
```

`bash scripts/boot.sh boot.img` does both steps.

### Optional: start HakiOS on every power-on

You can also write `boot.img` to the active slot. This **replaces Android's boot image**, so save it first:

```sh
adb shell getprop ro.boot.slot_suffix                     # _a or _b
adb shell su -c 'dd if=/dev/block/by-name/boot_a of=/sdcard/android-boot_a.img'
adb pull /sdcard/android-boot_a.img
adb reboot bootloader
fastboot flash boot_a boot.img                            # boot_b if the suffix was _b
fastboot reboot
```

To go back, flash the saved image with `fastboot flash boot_a android-boot_a.img`.

---

## C. Dual-Boot with the TWRP / OrangeFox ZIP (`Vol+`)

`boot.img` is written to the **active** boot slot, so the tablet starts HakiOS on every power-on. Your Android boot image is backed up first.

1. The DSU must exist. Create it once from Android with the APK (method A) or `scripts/install-dsu.sh` (method B). The ZIP can only create a new DSU itself when the recovery has a working `gsi_tool`; otherwise it can update an existing one in place.
2. Copy `hakios-nabu-twrp.zip`, `hakios-restore-android-twrp.zip` and the system image (`system.img.zst.part*`, `system.img.zst` or `system.img`) to `Download` on the tablet.
3. Reboot to TWRP / OrangeFox and **decrypt `/data`** when asked (needed for the DSU and for the boot backup).
4. **Install** → `hakios-nabu-twrp.zip` → swipe. Press **`Vol+`** (Dual-Boot) when asked. Without key input the ZIP chooses Dual-Boot.
5. The ZIP checks the device, verifies `boot.img`, finds the system image and checks its APFS header, updates the DSU system image when the new one fits (your iPadOS data in `userdata_gsi` is kept), saves the Android boot image to `/data/media/0/hakios-android-boot<slot>-backup.img` (an existing backup is never overwritten), writes `boot.img` and reads it back to compare SHA-256.
6. **Reboot System.**

If the DSU is missing or `/data` is encrypted, the ZIP offers to flash only `boot.img` (when a DSU already exists) or stops without writing anything.

To get Android back: flash `hakios-restore-android-twrp.zip` in recovery, see [Uninstall](uninstall.md#3-restoring-android-from-twrp-dual-boot-vol).

---

## D. Standalone with the TWRP / OrangeFox ZIP (`Vol-`)

> [!CAUTION]
> **This erases Android and everything on the internal storage**, including the files you copied there. Returning to Android needs a full ROM flash. Back up first.

1. Put `hakios-nabu-twrp.zip` and the system image (`system.img.zst.part*`, `system.img.zst` or `system.img`) on the tablet: `Download`, an SD card (`/external_sd`) or a USB drive (`/usb_otg`).
2. Reboot to TWRP / OrangeFox; decrypt `/data` if the files are on internal storage.
3. **Install** → `hakios-nabu-twrp.zip` → swipe. Press **`Vol-`** (Standalone).
4. The ZIP finds the image, checks its APFS header and that it fits in `super`. Press **`Vol-`** again to confirm (or `Vol+` to cancel; nothing is written before this).
5. It streams the image to `super`, then, for a fresh install, zeroes the first 16 MiB of `userdata` (on an existing Standalone install it asks: `Vol+` keeps the iPadOS data, `Vol-` wipes it), writes `boot.img` to the active slot and verifies it.
6. **Reboot System.** On the first start the loader finds the APFS system on `super` and formats the whole `userdata` partition as the HFS+ data volume.

---

## First boot

- The loader shows the HakiOS mark and a **boot menu** for 3 seconds. **Vol-** moves, **Vol+** chooses; without a key HakiOS starts.

  | Item | Action |
  |---|---|
  | HAKIOS | Normal start |
  | RESET DATA | Asks for confirmation (**Vol+** erases, **Vol-** goes back), then formats the data volume empty and starts |
  | CHARGING | Charging screen |
  | FASTBOOT | Stays in the loader's fastboot (`xnuloader`) |
  | POWER OFF | Switches off |
  | ANDROID | Shown only when the other boot slot holds an Android boot image and `super` holds Android's partitions: switches to that slot and restarts |

- With the release `boot.img` (`dsudata=auto ufs_write=1 hfs=1`) a blank `userdata_gsi` is formatted as HFS+ by the loader on the first start; nothing has to be set by hand.
- Below 15 % battery, or when the charger switched the tablet on, the loader shows the charging screen instead; **Vol+** starts HakiOS.
- Shut down from the iPadOS power-off slider. Repeated hard power-offs can damage the data volume.

---

## Updating and removing

- New release, keeping your iPadOS data: see [Updating](update.md).
- Back to Android, or removing HakiOS: see [Uninstall](uninstall.md).

---

## Troubleshooting the installation

| Symptom | Cause and fix |
|---|---|
| **APK: "Root is needed"** or `gsi_tool` says it must run as root | Grant root to HakiOS Installer in Magisk / KernelSU. From a PC, run `gsi_tool` through `su -c`. |
| **APK refuses the image** | Pick the decompressed `system.img`, not `.zst`. The size must be a multiple of 4096 bytes. |
| **Not enough space** | Lower the data size, or free space in Android. The image, at least 2 GiB of data and the Android reserve must fit. |
| **`gsi_tool install` fails when given a file path** | Under SELinux, gsid cannot open your file. Feed it through a pipe from a root shell: `cat image \| gsi_tool install ...`, as the APK and `scripts/install-dsu.sh` do. |
| **Black screen or hang after "Boot HakiOS" / `fastboot boot`** | Hold Power for about 10 s; you come back to Android. Check that `boot.img` and the system image are from the same release, capture the log (`fastboot oem lastlog` at the next HakiOS start, or `bash scripts/logs.sh --log`) and report it. |
| **Boot loop after the TWRP ZIP (`Vol+`)** | Boot to recovery (Volume Up + Power) and flash `hakios-restore-android-twrp.zip`. |
| **Stops in the boot menu or halts with no data volume** | Choose RESET DATA in the boot menu (erases iPadOS data only). |
| **Wrong `dsudata_id`** (only with a self-built `boot.img` in explicit mode) | The loader log shows `writable=0`. The id changes every time the DSU is wiped, reinstalled or resized; compute it again (see below). The release `boot.img` uses `dsudata=auto` and needs no id. |
| **TWRP: "system image not found" / "invalid APFS magic"** | Decrypt `/data`, put the parts in `Download` next to the ZIP, and make sure all `.part` files are complete (check `SHA256SUMS.txt`). |
| **TWRP: "zstd is required"** | The recovery has no `zstd`. Decompress to `system.img` on a PC and copy that instead. |

More in [Troubleshooting & FAQ](troubleshooting.md).

---

## Advanced: manual DSU install (developers)

This is what the APK and `scripts/install-dsu.sh` do, for a root shell on the tablet. It replaces any existing DSU and its iPadOS data.

```sh
adb push system.img /data/local/tmp/hakios.img
adb shell
su
SIZE=$(stat -c %s /data/local/tmp/hakios.img)
gsi_tool status | grep -q '^installed' && gsi_tool wipe
cat /data/local/tmp/hakios.img | gsi_tool install --no-reboot --gsi-size $SIZE --userdata-size $((24*1024*1024*1024))
gsi_tool disable
gsi_tool status
rm /data/local/tmp/hakios.img
```

`--userdata-size` is the iPadOS data volume in bytes (24 GiB here). `gsi_tool disable` keeps Android from booting the DSU on its own.

**Explicit data mode.** The release `boot.img` uses `dsudata=auto`. A self-built `boot.img` can instead pin the data volume to one DSU installation with `dsudata=1 ufs_write=1 dsudata_id=HASH`. Compute `HASH` from the active slot's LP metadata (the slot name is in `/metadata/gsi/dsu/active`, usually `dsu`):

```sh
adb exec-out su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata' > lp_metadata
python3 tools/dsudata-lp-id.py lp_metadata          # prints dsudata_id=...
```

In this mode the loader does not format the volume, so the **first** boot of a new DSU needs `hfs_wipe_damaged=1` as well, which lets the kernel create an empty HFS+ volume; build again without it afterwards, since it would also replace a damaged volume. Boot arguments are added with `darwin/tools/mk-hakios-img.py --boot-arg ...`; see [Building from source](building.md), [DSU data volume](../../Documentation/dsudata.md) and [Boot arguments](../../Documentation/boot-args.md).

`darwin/tools/darwin-write.py` writes to a per-device `darwin` partition whose description is kept outside the repository. It is a development tool, not an installation method.
