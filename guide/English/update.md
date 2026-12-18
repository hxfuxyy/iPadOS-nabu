# 🔄 Updating iPadOS (Keep Data)

[⬅️ Back to README](../../README.md) · [📥 Installation](install.md) · [🗑️ Uninstalling](uninstall.md)

You can upgrade to a newer HakiOS `27.2` release **without losing your iPadOS apps, photos, tweaks, or settings**.

> [!IMPORTANT]
> Always download and pair **`system.img`** and **`boot.img`** (or **`hakios-nabu-twrp.zip`**) from the **same** [GitHub Release](https://github.com/hxfuxyy/iPadOS-nabu/releases/tag/latest). Mismatched kernel and system images can fail to boot.

First, verify and decompress the new release files:

```sh
sha256sum --ignore-missing -c SHA256SUMS.txt
zstd -d system.img.zst -o system.img
# Or if split into parts:
cat system.img.zst.part* | zstd -d -o system.img
```

---

## Method 1: Updating Dual-Boot (HakiOS Installer APK)

1. Shut down iPadOS from the UI (or reboot) to return to **Android**.
2. Copy the new decompressed `system.img` and matching `boot.img` to your tablet (e.g. `/sdcard/Download/`).
3. If the release includes a newer `hakios-installer.apk`, install it over the existing app.
4. Open **HakiOS Installer** and tap **Update system (keep data)**.
   - Select the new `system.img` — this replaces `system_gsi` in place while keeping your HFS+ `userdata_gsi` partition untouched.
5. Select the new `boot.img` and tap **Boot HakiOS**.

### From a PC

With the tablet in rooted Android and the new `system.img` (or `system.img.zst`) on the PC:

```sh
bash scripts/install-dsu.sh --update system.img
fastboot boot boot.img     # after adb reboot bootloader, or use the APK's Boot HakiOS
```

`--update` writes the new image into the existing `system_gsi` extents and keeps `userdata_gsi`. Both `--update` and **Update system (keep data)** need the new image to be no larger than the current `system_gsi`; otherwise a full reinstall (which erases iPadOS data) is required.

> [!TIP]
> If you boot Dual-Boot permanently via TWRP instead of the APK's one-shot boot, flash the new `hakios-nabu-twrp.zip` in TWRP and press **`Vol+`** (Dual-Boot) after updating `system.img`. Your original Android boot backup is automatically preserved and never overwritten.

---

## Method 2: Updating Standalone iPadOS (TWRP / OrangeFox)

When updating an existing Standalone installation (`super` + HFS+ `userdata`), `hakios-nabu-twrp.zip` automatically detects your existing HFS+ data partition and asks whether to keep it:

1. Copy the new `hakios-nabu-twrp.zip` and decompressed `system.img` to `/sdcard/Download/` (or USB OTG / SD card).
2. Reboot to **TWRP / OrangeFox** (**Volume Up + Power**).
3. Tap **Install** → select `hakios-nabu-twrp.zip` → swipe to confirm.
4. Press **`Vol-`** to choose **Standalone iPadOS**, then press **`Vol-`** again to confirm flashing `super`.
5. When the installer detects your existing HFS+ `userdata` partition and prompts you:
   - Press **`Vol+` — Keep existing iPadOS apps & data** *(recommended for updates)*
   - *(Only press `Vol-` if you intentionally want a clean wipe of `userdata`.)*
6. Wait for `boot.img` SHA-256 readback verification to finish, then tap **Reboot System**.

---

## Next Steps

- [**`🔧 Troubleshooting & FAQ`**](troubleshooting.md)
- [**`🗑️ Uninstallation & Restore Android`**](uninstall.md)
