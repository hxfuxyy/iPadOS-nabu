# 🗑️ Uninstall

[⬅️ Home](../../README.md)

## Back to Android for now

Turn iPadOS off with its slider and turn the tablet on again: Android starts. If iPadOS hangs, hold **Power** for about 10 seconds. If you replaced Android, only the restore below brings it back.

## Installed next to Android (DSU)

> [!WARNING]
> This deletes all iPadOS data.

In Android:

```sh
adb shell "su -c 'gsi_tool wipe'"
```

## Installed on own partitions or instead of Android

> [!CAUTION]
> This deletes all iPadOS data and all data in Android.

The commands are for `bash`, one block after another in the same terminal. Start it first:

```sh
bash
```

You need the backup from the installation. Hold **Power + Volume Down** until fastboot appears, connect the tablet and run:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

Then the script does the rest:

```sh
bash scripts/hakios-restore.sh --serial $SERIAL --backup $B --recovery $REC
```

<details>
<summary><b>By hand, command by command</b></summary>

```sh
[ ! -f $B/flashed-slot ] || { fastboot set_active $(cat $B/slot); fastboot reboot bootloader; sleep 5; }
fastboot boot $REC
adb wait-for-recovery
```

Wait until the recovery menu appears on the tablet, then release the data partition:

```sh
adb shell "while umount /sdcard 2>/dev/null; do :; done"
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

If a command says that something is not mounted or not found, go on.

Write the original partition table back:

```sh
SECTORS=$(( $(adb shell blockdev --getsize64 /dev/block/sda) / 4096 ))
dd if=$B/backup.gpt of=/tmp/gpt-end bs=4096 skip=3 count=3
dd if=$B/primary.gpt of=/tmp/gpt-start bs=4096 count=4
adb push /tmp/gpt-end /tmp/gpt-start /tmp/
adb shell "dd if=/tmp/gpt-end of=/dev/block/sda bs=4096 seek=$((SECTORS-3)) conv=notrunc,fsync"
adb shell "dd if=/tmp/gpt-start of=/dev/block/sda bs=4096 seek=0 conv=notrunc,fsync"
```

Check. It has to say `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt --exact && echo OK
```

> [!WARNING]
> If it does not say `OK`, do not restart the tablet. Ask in [Telegram](https://t.me/ipadosnabu).

Start the recovery again, release the data partition and format it for Android:

```sh
adb reboot bootloader
[ ! -f $B/flashed-slot ] || { fastboot set_active $(cat $B/slot); fastboot reboot bootloader; sleep 5; }
fastboot boot $REC
adb wait-for-recovery
```

Wait until the recovery menu appears on the tablet, then release the data partition:

```sh
adb shell "while umount /sdcard 2>/dev/null; do :; done"
adb shell umount /data
sleep 3
adb shell dmctl delete userdata
```

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
rm -f $B/prepared-*
```

If you wrote the iPadOS boot image to a slot, put the original one back:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER $B/boot_$OTHER.bin
fastboot set_active $(cat $B/slot)
rm $B/flashed-slot
fastboot reboot
```

Otherwise, just restart the tablet:

```sh
adb reboot
```

Android starts with its first-run setup.

</details>

## Installed earlier from a TWRP ZIP?

See [TWRP / OrangeFox flashing](../../Documentation/twrp-flashing.md#restoring-android-cleanly).
