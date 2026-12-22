# 📖 Read this first

[⬅️ Home](../../README.md)

## 1. Check your tablet

Only the **Xiaomi Pad 5 (`nabu`)** will do. Turn it on in Android, connect it to the PC and run:

```sh
adb shell getprop ro.product.device
```

It has to answer `nabu`. If it says anything else, stop here.

## 2. Know what gets erased

- Unlocking the bootloader erases the tablet.
- **Next to Android** keeps Android and your data.
- **On its own partitions** erases the data in Android once.
- **Instead of Android** erases everything.

## 3. Know what does not work

There is no Apple Account, App Store, iCloud, iMessage or notifications from Apple. Apps are installed with Sileo and TrollStore. See the [full list](status.md).

## 4. Keep these in mind

- Turn iPadOS off with its own slider. Cutting the power often can damage your data.
- Keep the backup folder the script makes. It brings the original partitions back.
- If the tablet hangs, hold **Power + Volume Down** until fastboot appears.
- Do not follow video guides.

## Which version?

This is iPadOS 27.2 with the new design. It is heavier and uses more battery than [18.6.2](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2-wip), which is still in progress.

[**`📥 Go to installation`**](install.md)
