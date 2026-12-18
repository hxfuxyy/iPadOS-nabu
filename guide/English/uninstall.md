# 🗑️ Uninstallation & Restoring Android

[⬅️ Back to README](../../README.md) · [📥 Installation](install.md) · [🔄 Updating](update.md)

How to return to Android or completely remove HakiOS, depending on how you installed it.

---

## 1. Returning to Android Temporarily (Dual-Boot APK / RAM Boot)

If you launched HakiOS via **HakiOS Installer APK** (one-shot A/B) or PC **`fastboot boot`**:

- **From iPadOS:** Shut down normally from the iPadOS UI. HakiOS syncs storage and powers off cleanly in ~15 seconds; the next power-on boots straight into Android.
- **Over USB (PC):** Run `bash scripts/logs.sh --reboot` to sync storage and reboot cleanly to Android.
- **Emergency reset:** Hold **Power for ~10 seconds** — because early UEFI already restored your Android boot slot, the tablet boots straight back into Android.
- **Boot menu:** the loader's **ANDROID** item (Vol- moves, Vol+ chooses) switches to the other boot slot when that slot holds an Android boot image and `super` still holds Android.

---

## 2. Removing Dual-Boot HakiOS Completely (Reclaim Storage)

1. Boot into **Android**.
2. Open **HakiOS Installer**.
3. Tap **Remove iPadOS**.
   - This deletes the DSU `system_gsi` and `userdata_gsi` partitions and frees all space back to Android.
4. Uninstall **HakiOS Installer** if you no longer need it.

From a PC, the same removal is:

```sh
adb shell su -c 'gsi_tool wipe'
adb shell su -c 'gsi_tool status'
```

---

## 3. Restoring Android from TWRP Dual-Boot (`Vol+`)

If you flashed `hakios-nabu-twrp.zip` in **Dual-Boot (`Vol+`)** mode, your original Android boot image was automatically backed up to `/data/media/0/hakios-android-boot<slot>-backup.img`.

### Option A — 1-Tap Restore in TWRP / OrangeFox (No PC)

1. Reboot to **TWRP / OrangeFox** (hold **Volume Up + Power**) and decrypt `/data` if prompted.
2. Tap **Install** → select `hakios-restore-android-twrp.zip` → swipe to confirm.
   - The script verifies `nabu`, checks the backup's SHA-256, flashes it back to `boot<slot>`, and verifies the written bytes.
3. Tap **Reboot System** to boot back into Android.
4. *(Optional)* Open **HakiOS Installer** in Android and tap **Remove iPadOS** to reclaim DSU storage.

### Option B — Restore via `fastboot` (From a Computer)

Reboot to fastboot (**Volume Down + Power**) and flash your stock or Magisk-patched Android `boot.img`:

```sh
fastboot getvar current-slot
fastboot flash boot_a android-boot.img   # use boot_b if current-slot is b
fastboot reboot
```

---

## 4. Restoring Android from Standalone Mode (`Vol-`)

> [!NOTE]
> Standalone mode overwrites `super` with `system.img` and formats `userdata` as HFS+. Returning to Android requires reflashing an Android ROM.

- **Stock MIUI / HyperOS:**
  1. Boot to fastboot (**Volume Down + Power**).
  2. Flash an official Xiaomi Pad 5 (`nabu`) fastboot ROM using **MiFlash** or the ROM's `flash_all.sh` / `flash_all.bat` script.
- **Custom Android ROM (LineageOS, etc.):**
  1. Boot to **TWRP / OrangeFox** (**Volume Up + Power**).
  2. Format **Data** (`ext4`/`f2fs`).
  3. Flash your Android ROM ZIP and Android `boot.img`, then reboot.

---

## Need Help?

- [**`🔧 Troubleshooting & FAQ`**](troubleshooting.md)
- [**`⚡ TWRP / OrangeFox Flashing Guide`**](../../Documentation/twrp-flashing.md)
