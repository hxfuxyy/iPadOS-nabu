# Booting HakiOS on Nabu

How to install, update and remove HakiOS is in the [installation guide](../guide/English/install.md). This page describes what happens underneath.

## Where HakiOS lives

| Method | System | Data |
| --- | --- | --- |
| Next to Android | `system_gsi` in Android's Dynamic System Update (DSU) container | `userdata_gsi` in the same container |
| Own partitions | `hakios_system` (`sda32`) | `hakios_data` (`sda33`) |
| Instead of Android | `hakios_system` (`sda31`) | `hakios_data` (`sda32`) |

The loader looks for the partitions first, then for a standalone `super`, then for a DSU.

## How it is started

- **From RAM:** `fastboot boot hakios.img`. Nothing is written, the next start is Android's.
- **From the free boot slot:** the image is in the slot Android does not use and that slot is active. The loader marks it as successful, so Qualcomm's ABL does not give up on it after seven starts. **ANDROID** in the boot menu switches back.
- **Once, from [HakiOS Installer](../tools/android/hakios-installer/README.md):** the app writes the image to the free slot for a single start, and the loader makes Android's slot active again right away.

## Boot menu

HakiOS starts directly by default. Hold or press **Vol+** while the UEFI logo is shown to open the boot menu. **Vol+/Vol-** move between items and **Power** selects.

| Item | What it does |
| --- | --- |
| HAKIOS | The normal start, with `/private/var` on the HFS+ data volume. |
| RESET DATA | After a confirmation (**Power** erases, either volume key goes back), formats the data volume empty, then starts. |
| CHARGING | The charging screen. |
| FASTBOOT | Stays in the loader's fastboot (`xnuloader`). |
| POWER OFF | Switches the tablet off. |
| ANDROID | Shown only when the other boot slot holds an Android boot image and `super` holds Android's partition table: switches to that slot and restarts. |

## Charging screen

Select **CHARGING** in the boot menu to open the charging screen. Power-on, reboot and RAM boot start HakiOS directly even with a charger connected or a firmware charger-boot indication. It shows the battery level, a speed indicator (green and fast while fast charging, amber otherwise), the charger type, voltage, input and battery currents, and the estimated charge in mAh. The loader switches charging on and detects the charger itself, at 5 V up to 3 A. **Vol+** starts HakiOS (Power does not); unplugging the charger switches the tablet off.

## Logs and files over USB

The loader is a fastboot device (`xnuloader`) from the start. After the boot sound, once the system's MTP daemon runs, the same USB device also offers MTP: the PC sees the tablet's internal storage (`/private/var/mobile/Media`).

`fastboot -s xnuloader reboot` restarts the tablet cleanly, and `fastboot -s xnuloader reboot bootloader` takes it to fastboot.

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

## How the boot chain works

Qualcomm's ABL loads `hakios.img` (either from the one-shot inactive boot slot or from RAM via `fastboot boot`). The image carries BootShim, the [Mu-Silicium](../arch/arm64/boot/uefi/README.md) UEFI firmware, and the `XNUP` payload (`loader.efi`, XNU kernel, `root26-dsu.apfs`, and boot arguments). BootShim places the payload in RAM, Mu-Silicium starts `loader.efi`, `ab_slot` restores the Android boot slot if one-shot, and the [loader](../arch/arm64/boot/README.md) starts XNU on core 7 while keeping UEFI storage on core 0 and the USB gadget on a reserved separate core. XNU then mounts the system and the data volume found above (see also [DSU data volume](dsudata.md)).

### Stock Nabu partition layout

| Partitions | Role |
| --- | --- |
| `abl_a`, `abl_b` | Qualcomm Android Boot Loader copies |
| `boot_a`, `boot_b` | Android slot boot images (inactive slot used for one-shot HakiOS launch) |
| `vendor_boot_a/b`, `dtbo_a/b`, `vbmeta_a/b` | Slot-specific vendor boot resources, DT overlays, and AVB metadata |
| `super`, `userdata`, `misc` | Android dynamic partitions, shared storage (including DSU files), and boot messages |
| `recovery`, `esp` | Absent; recovery uses the Android boot chain |
