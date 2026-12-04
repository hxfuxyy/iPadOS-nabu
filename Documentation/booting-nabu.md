# Booting HakiOS on Nabu

HakiOS is installed once as an Android Dynamic System Update (DSU) and then started from a computer with
`fastboot boot` for every session. Android stays installed; a normal restart returns to it.

## Requirements

- Xiaomi Pad 5 (`nabu`) with an unlocked bootloader and rooted Android 11 or newer (Magisk) that supports DSU.
- A computer with `fastboot` and `adb` (Android SDK Platform-Tools).
- A system image (`system27-ipad.apfs`) and the matching `hakios.img`, from the project's releases or a
  [local build](building.md).

## Install the system image

**On the tablet, with HakiOS Installer** (`hakios-installer.apk`):

1. Install the app and grant it root. It refuses devices other than `nabu`.
2. Select `system27-ipad.apfs` (a raw image, or a ZIP described in the
   [installer README](../tools/android/hakios-installer/README.md)). Release images are `zstd`-compressed;
   decompress them on a computer first.
3. Choose the size of the iPadOS data partition (16 GiB by default; at least 5 GiB stays free for Android) and
   confirm. Replacing an existing HakiOS DSU erases its iPadOS data.

**From a computer**, with the tablet in Android and root available to `adb`:

```sh
bash scripts/install-dsu.sh system27-ipad.apfs
```

The script replaces any existing DSU and creates a 2 GiB data partition; use the installer to choose another
size. The DSU only needs to be reinstalled when a new release changes the system image.

## Boot

1. Put the tablet in fastboot: tap **Reboot to fastboot** in the installer, or run `adb reboot bootloader`.
2. On the computer:

   ```sh
   fastboot boot hakios.img
   ```

   `bash scripts/boot.sh [hakios.img]` does both steps: it reboots from Android if `adb` sees the tablet, waits
   for fastboot and boots the image.

The image is loaded into RAM; no partition is flashed. Always use the `hakios.img` built together with the
installed system image.

To leave HakiOS, restart the tablet. `bash scripts/logs.sh --reboot` restarts cleanly from the computer after
syncing the data volume, and `bash scripts/logs.sh --log` saves the kernel and loader log.

## How the boot works

ABL, the Qualcomm bootloader, starts the downloaded Android-format image from memory. That image carries BootShim,
the [Mu-Silicium](../arch/arm64/boot/uefi/README.md) UEFI firmware and the payload. BootShim places the payload in
RAM, Mu-Silicium starts `loader.efi`, and the [loader](../arch/arm64/boot/README.md) starts XNU. The kernel mounts
the iPadOS system from the DSU's `system_gsi` partition and its data volume from `userdata_gsi`
(see [DSU data volume](dsudata.md)).

The partitions on a stock Nabu layout:

| Partitions | Role |
| --- | --- |
| `abl_a`, `abl_b` | Qualcomm Android Boot Loader copies |
| `boot_a`, `boot_b` | Android slot boot images |
| `vendor_boot_a/b`, `dtbo_a/b`, `vbmeta_a/b` | Slot-specific vendor boot resources, device tree overlays and verified boot metadata |
| `super`, `userdata`, `misc` | Android's logical partition container, shared data (including the DSU files), and boot/recovery messages |
| `recovery`, `esp` | Absent; recovery uses the Android boot chain, including `vendor_boot` on some ROMs ([AxionAOSP Nabu notes](https://github.com/AxionAOSP/official_devices/blob/main/Wiki/nabu.md)) |

**Check tablet-only boot** in the installer reports the current slot, boot and vendor-boot partitions, recovery
names and AVB state without rebooting. An unlocked device normally reports AVB state `orange`.

## Why a computer is still needed

There is no tablet-only boot yet, because every option found so far puts Android's ability to start at risk:

- **The DSU cannot hold a bootable image.** Android applies its DSU mappings in first-stage init, after ABL has
  already chosen and loaded the boot image, so an EFI file or boot image inside the DSU is never executed by ABL.
  ([Android DSU boot sequence](https://source.android.com/docs/core/ota/dynamic-system-updates#multiple-partition-dsu-in-zip-file))
- **Flashing the inactive slot risks a soft brick.** `boot_b` may be the running slot or an OTA target, slot
  activation persists, and fallback depends on the other slot being bootable and marked successful. A reset from
  HakiOS does not restore Android's slot selection.
  ([Android bootloader slot rules](https://source.android.com/docs/core/architecture/bootloader/updating))
- **RAM and partition boots differ.** `hakios.img` uses boot header v1, while Android's `boot_a` uses v3, and a
  partition boot may depend on matching vendor boot, DT overlay and AVB metadata.
  ([Android Verified Boot](https://android.googlesource.com/platform/external/avb/+/refs/heads/main/README.md#recommended-bootflow))
- **Recovery and EFI storage give no one-shot entry.** Reusing `vendor_boot` could break Android startup and
  recovery for that slot, and a bare EFI file still needs firmware that will load it.

The preferred design is an in-memory handoff from a compatible Android kernel (kexec), leaving boot slots,
verified boot metadata, GPT and recovery untouched, so the next ordinary reset always reaches Android. It would
need to validate the DSU and image pair, place the decompressed BootShim and matching FDT at the required
addresses, quiesce Android's storage and devices, and keep a working reset path. Kernels tested so far have
`CONFIG_KEXEC` disabled. Before such a launcher is enabled it must be shown, on the exact kernel and firmware,
that a missing or mismatched DSU, a bad boot package, an early handoff failure, a HakiOS hang and a normal HakiOS
reboot all return to the same Android slot and data, with recovery still working.
