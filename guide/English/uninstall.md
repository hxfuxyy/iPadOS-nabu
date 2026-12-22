# Uninstalling HakiOS

[README](../../README.md) · [Install](install.md) · [Update](update.md)

How to go back to Android or remove HakiOS, depending on how you installed it.

## 1. Back to Android for now (APK one-shot boot or `fastboot boot`)

If you started HakiOS with the HakiOS Installer APK (one-shot A/B boot) or with `fastboot boot` from a PC:

- From iPadOS: shut down normally. HakiOS syncs storage and powers off in about 15 seconds. The next power-on starts Android.
- Over USB from a PC: `bash scripts/logs.sh --reboot` syncs storage and reboots to Android.
- If it hangs: hold Power for about 10 seconds. The loader already restored the Android boot slot at start, so the tablet comes back in Android.
- From the boot menu: the loader's ANDROID item (`Vol-` moves, `Vol+` chooses) switches to the other boot slot when that slot holds an Android boot image and `super` still holds Android.

## 2. Remove Dual-Boot HakiOS and free the space

> [!WARNING]
> This deletes all iPadOS data.

1. Boot into Android.
2. Open HakiOS Installer.
3. Tap **Remove iPadOS**. This deletes the DSU `system_gsi` and `userdata_gsi` partitions and gives the space back to Android.
4. Uninstall HakiOS Installer if you no longer need it.

The same from a PC:

```sh
adb shell su -c 'gsi_tool wipe'
adb shell su -c 'gsi_tool status'
```

## 3. Remove dual boot or "instead of Android" (own partitions)

> [!WARNING]
> This deletes all iPadOS data and formats Android's `userdata`.

The install saved the original partition table and boot partitions to the PC (`.hakios/partition-backups/SERIAL`). Put the tablet in the bootloader (Volume Down + Power) and run from the HakiOS folder:

```sh
bash scripts/hakios-restore.sh --serial SERIAL --backup .hakios/partition-backups/SERIAL --recovery /path/to/nabu-recovery.img
```

It RAM-boots the recovery, writes the original partition table back and checks it against the backup, formats `userdata`, restores any boot slot the install changed and returns to the original Android slot. Android then starts with its first-run setup; install Magisk again if you need root. The restore has not been tested on a tablet yet.

## 4. Restore Android after the TWRP Dual-Boot ZIP (`Vol+`)

If you flashed `hakios-nabu-twrp.zip` in Dual-Boot mode (`Vol+`), your Android boot image was saved to `/data/media/0/hakios-android-boot<slot>-backup.img`.

### Option A: restore in TWRP / OrangeFox (no PC)

1. Reboot to TWRP / OrangeFox (hold Volume Up + Power) and decrypt `/data` if asked.
2. **Install** → `hakios-restore-android-twrp.zip` → swipe. The script checks that the device is `nabu`, checks the backup's SHA-256, flashes it back to `boot<slot>` and verifies the written bytes.
3. Tap **Reboot System** to start Android.
4. Optional: open HakiOS Installer in Android and tap **Remove iPadOS** to free the DSU space.

### Option B: restore with `fastboot` from a PC

Reboot to fastboot (Volume Down + Power) and flash your stock or Magisk-patched Android `boot.img`:

```sh
fastboot getvar current-slot
fastboot flash boot_a android-boot.img   # boot_b if current-slot is b
fastboot reboot
```

## 5. Restore Android after Standalone (`Vol-`)

Standalone overwrote `super` with `system.img` and formatted `userdata` as HFS+. To get Android back you have to flash an Android ROM.

> [!WARNING]
> Flashing a ROM erases HakiOS and all iPadOS data.

- Stock MIUI / HyperOS:
  1. Boot to fastboot (Volume Down + Power).
  2. Flash an official Xiaomi Pad 5 (`nabu`) fastboot ROM with MiFlash or the ROM's `flash_all.sh` / `flash_all.bat`.
- Custom Android ROM (LineageOS and others):
  1. Boot to TWRP / OrangeFox (Volume Up + Power).
  2. Format Data (`ext4`/`f2fs`).
  3. Flash your Android ROM ZIP and Android `boot.img`, then reboot.

## See also

- [Troubleshooting](troubleshooting.md)
- [TWRP / OrangeFox flashing](../../Documentation/twrp-flashing.md)
