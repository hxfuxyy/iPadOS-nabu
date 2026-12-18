# Updating HakiOS

[README](../../README.md) · [Install](install.md) · [Uninstall](uninstall.md)

A newer HakiOS `27.2` release can be installed over the old one. Your iPadOS apps, photos, tweaks and settings stay.

> [!IMPORTANT]
> Take `system.img` and `boot.img` (or `hakios-nabu-twrp.zip`) from the same [release](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest). A kernel and a system image from different releases may not boot.

Verify and decompress the new files first:

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
zstd -d system.img.zst -o system.img
# or, if the image is split into parts:
cat system.img.zst.part* | zstd -d -o system.img
```

## Method 1: Dual-Boot (HakiOS Installer APK)

1. Shut down iPadOS (or reboot) to get back to Android.
2. Copy the new decompressed `system.img` and the matching `boot.img` to the tablet, for example to `/sdcard/Download/`.
3. If the release has a newer `hakios-installer.apk`, install it over the old app.
4. Open HakiOS Installer, tap **Update system (keep data)** and select the new `system.img`. This replaces `system_gsi` in place and leaves the HFS+ `userdata_gsi` partition untouched.
5. Select the new `boot.img` and tap **Boot HakiOS**.

> [!WARNING]
> Do not tap **Install iPadOS** to update. It removes the existing DSU together with its iPadOS data.

### From a PC

With the tablet in rooted Android and the new `system.img` (or `system.img.zst`) on the PC:

```sh
bash scripts/install-dsu.sh --update system.img
fastboot boot boot.img     # after adb reboot bootloader, or use Boot HakiOS in the APK
```

`--update` writes the new image into the existing `system_gsi` extents and keeps `userdata_gsi`. Both `--update` and **Update system (keep data)** need the new image to be no larger than the current `system_gsi`. If it is larger, you have to reinstall, and a reinstall erases the iPadOS data.

If you start Dual-Boot on every power-on through the TWRP ZIP instead of the APK's one-shot boot: after updating `system.img`, flash the new `hakios-nabu-twrp.zip` in TWRP and press `Vol+` (Dual-Boot). The existing Android boot backup is kept and never overwritten.

## Method 2: Standalone (TWRP / OrangeFox)

On an existing Standalone install (`super` plus HFS+ `userdata`), `hakios-nabu-twrp.zip` detects the HFS+ data partition and asks whether to keep it.

1. Copy the new `hakios-nabu-twrp.zip` and the decompressed `system.img` to `/sdcard/Download/` (or a USB drive or SD card).
2. Reboot to TWRP / OrangeFox (Volume Up + Power).
3. **Install** → `hakios-nabu-twrp.zip` → swipe.
4. Press `Vol-` for Standalone, then `Vol-` again to confirm flashing `super`.
5. When the installer finds the existing HFS+ `userdata` and asks:
   - press `Vol+` to keep the iPadOS apps and data (use this for updates);
   - press `Vol-` only if you want to wipe `userdata`.

   > [!WARNING]
   > `Vol-` at this prompt erases all iPadOS data.
6. Wait for the SHA-256 readback check of `boot.img`, then tap **Reboot System**.

## See also

- [Troubleshooting](troubleshooting.md)
- [Uninstall and restore Android](uninstall.md)
