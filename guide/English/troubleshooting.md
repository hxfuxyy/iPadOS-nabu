# 🔧 Troubleshooting

[⬅️ Home](../../README.md)

> [!NOTE]
> Still stuck? Ask in [Telegram](https://t.me/ipadosnabu) and attach a log, see [below](#logs).

## Installing

### The computer does not see the tablet

In Android, turn on USB debugging and allow it on the tablet screen, then check `adb devices`. In fastboot, check `fastboot devices`. Try another cable and a USB port directly on the PC. On Windows, see [**`🪟 Windows 10 and 11`**](windows.md).

### `no permissions` in `adb devices` or `fastboot devices`

On Debian and Ubuntu run `sudo apt install android-sdk-platform-tools-common`, then reconnect the tablet.

### Not enough space on the tablet

Next to Android: choose a smaller size for iPadOS data. At least 5 GB must stay free for Android.

### The build stops with an error

Check that about 50 GB is free, then run the same command again: finished steps are not repeated. The script keeps its logs in `~/hakios/.hakios/logs`.

### Recovery says the data partition is busy

Wait until the recovery menu is on the screen and repeat the step that releases the data partition.

## Starting

### The screen is black or frozen on the first start

Wait. The first start takes 2 to 3 minutes: iPadOS prepares its graphics, and for about a minute the screen can stay black or not react to touch. The wallpaper appears last. Do not turn the tablet off during this. Later starts are faster.

### The wallpaper stays black and everything is very slow

If this does not pass after 5 minutes, the graphics chip (GPU) probably did not start and the processor draws everything. Leave the tablet on, connect it to the PC and run:

```sh
cd ~/hakios
bash scripts/logs.sh --check
```

If it says `GPU: NOT WORKING`, restart the tablet and start iPadOS once more. If it happens again, send us that text and the log file: we cannot find the cause without them.

### The tablet hangs or shows only text

Hold **Power** for about 10 seconds. With `fastboot boot`, the next start opens Android again. Then start iPadOS once more. If it happens every time, take a log.

### Only fastboot opens after **Start iPadOS** in the app

Versions of the app built before 29 December 2026 switched the boot slot without the partition types that belong to it. The bootloader then answers `Device Error` to every `fastboot boot`, on both slots, whatever image you give it.

- Your data is still there. Do not format it, do not lock the bootloader and do not flash `partition:4`: that erases the bootloader partitions.
- Flashing `boot`, `dtbo` or `vbmeta` and `fastboot set_active` do not help.
- We know no way out through fastboot alone. The partition table of LUN 4 has to be corrected through EDL, after saving a copy of it. Ask in [Telegram](https://t.me/ipadosnabu) or in [the issue](https://github.com/hxfuxyy/iPadOS-nabu/issues/13) before you try it.

### The tablet opens Android instead of iPadOS

That is normal unless you set up [starting without a PC](install-own-partitions.md#starting-without-a-pc). Start iPadOS with `fastboot boot ~/hakios/out/hakios.img`.

### The tablet opens iPadOS and I need Android

Hold **Volume Up** at the start and choose **ANDROID**.

### iPadOS asks to be set up again or loses data

The data was damaged by a sudden power-off. Turn iPadOS off with its own slider.

## Using it

### App Store does not work

Signing in to an Apple Account works, but apps from the App Store are encrypted for Apple's chips. Install apps with **TrollStore** and **Sileo**, which are already there.

### Wi-Fi does not connect

WPA2 and open networks work. If the router uses WPA3 only, turn on WPA2/WPA3 mode.

### Something else does not work

Look at [**`📊 What works`**](../English/status.md): it may not be supported yet.

## Questions

### Does it erase Android?

Next to Android: no. On its own partitions: the data once, Android stays. Instead of Android: everything.

### Does it work on the Pad 5 Pro?

No, only on the Xiaomi Pad 5 (`nabu`). Check with `adb shell getprop ro.product.device`.

### How do I give the tablet internet over USB?

While iPadOS is running, run `sudo bash scripts/usb-internet.sh` in `~/hakios` on the PC.

## Logs

While iPadOS is running, connect the tablet to the PC and run:

```sh
cd ~/hakios
bash scripts/logs.sh --log
```

If iPadOS crashed, start it again and take the log of the previous run:

```sh
bash scripts/logs.sh --lastlog
```

The files are saved in `~/hakios/logs`. Before you send one, remove Wi-Fi names and other personal data. You can also [open an issue](https://github.com/hxfuxyy/iPadOS-nabu/issues/new/choose).
