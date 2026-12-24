# On its own partitions

[⬅️ Choose another method](install.md)

> [!CAUTION]
> This erases all data in Android once. Android then starts with its first-run setup, without Magisk.

> [!TIP]
> **Prefer not to type?** This script does every step below for you and asks what it needs:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

## What you need

- The tablet: unlocked bootloader, root through Magisk or KernelSU, USB debugging on
- A Linux PC with `adb`, `fastboot` and about 50 GB free, [Windows 10/11](windows.md), or [macOS](macos.md)
- The recovery image [`V4-MODDED-TWRP-WINDOWS.img`](https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/tag/mod-win) in `~/Downloads`

## 1. Build the files

Follow [**`🛠️ Building`**](building.md). At the end you have two files in `~/hakios/out`:

- `system18-ipad.apfs`: iPadOS itself
- `hakios.img`: what starts it

## 2. Prepare the terminal

The commands are for `bash`, one block after another in the same terminal. Start it first:

```sh
bash
```

Turn the tablet on in Android, connect it and run:

```sh
cd ~/hakios
SERIAL=$(adb get-serialno)
B=.hakios/partition-backups/$SERIAL
SIZE=$(stat -c %s out/system18-ipad.apfs)
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

Check the tablet:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

The first answer has to be `nabu`, the second has to start with `uid=0(root)`. If Magisk asks, allow root. In KernelSU, allow it for **Shell** in the app.

## 3. Back up the partitions

Do not skip this. It is the only way back to the original layout.

```sh
mkdir -p $B
SECTORS=$(( $(adb shell "su -c 'blockdev --getsize64 /dev/block/sda'") / 4096 ))
adb exec-out "su -c 'dd if=/dev/block/sda bs=4096 count=6 2>/dev/null'" > $B/primary.gpt
adb exec-out "su -c 'dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null'" > $B/backup.gpt
for p in devinfo frp misc metadata boot_a boot_b; do
  adb exec-out "su -c 'cat /dev/block/by-name/$p'" > $B/$p.bin
done
adb shell getprop ro.boot.slot_suffix | tr -d '_\r' > $B/slot
(cd $B && sha256sum primary.gpt backup.gpt *.bin slot > SHA256SUMS)
```

Check the backup:

```sh
python3 tools/nabu-gpt.py check $B/primary.gpt --backup $B/backup.gpt
```

It has to answer `stock` and a number. If it does not, stop here: the partitions on your tablet are not the ones this guide was made for.

> [!IMPORTANT]
> **Copy the folder `~/hakios/.hakios/partition-backups` somewhere safe.**

## 4. Start the recovery

It runs from memory and is not flashed:

```sh
adb reboot bootloader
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

## 5. Change the partitions

Here iPadOS gets 24 GB for data and Android keeps the rest. Change `24` to what you want:

```sh
PLAN=$(python3 tools/nabu-gpt.py plan $B/primary.gpt --backup $B/backup.gpt --mode dual --system-bytes $SIZE --data-gib 24)
```

The command only makes a plan and prints it. Look at the sizes:

```text
   31  userdata              2654272   23163135    78.24
   32  hakios_system        23163136   24379135     4.64
   33  hakios_data          24379136   30670591    24.00
```

If they are right, apply the plan. **From here on, the data in Android is gone:**

```sh
adb shell "$PLAN"
```

Check that the other 30 partitions have not changed. It has to say `OK`:

```sh
mkdir -p .hakios/check
adb exec-out "dd if=/dev/block/sda bs=4096 count=6 2>/dev/null" > .hakios/check/primary.gpt
adb exec-out "dd if=/dev/block/sda bs=4096 skip=$((SECTORS-6)) count=6 2>/dev/null" > .hakios/check/backup.gpt
python3 tools/nabu-gpt.py compare $B/primary.gpt --backup $B/backup.gpt .hakios/check/primary.gpt --current-backup .hakios/check/backup.gpt && echo OK
```

> [!WARNING]
> If it does not say `OK`, do not restart the tablet. Ask in [Telegram](https://t.me/ipadosnabu).

## 6. Start the recovery again

The tablet sees the new partitions only after a restart:

```sh
adb reboot bootloader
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

Check the names before you write anything:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

`sda31` has to be `userdata`, `sda32` `hakios_system` and `sda33` `hakios_data`.

## 7. Write iPadOS

The image goes over in 1 GB parts:

```sh
split -b 1G -d out/system18-ipad.apfs out/part-
i=0
for part in out/part-*; do
  adb push $part /tmp/part
  adb shell "dd if=/tmp/part of=/dev/block/sda32 bs=1M seek=$((i*1024)) conv=notrunc,fsync"
  i=$((i+1))
done
adb shell rm /tmp/part
rm out/part-*
```

Compare. Both lines have to start with the same long number:

```sh
adb shell "head -c $SIZE /dev/block/sda32 | sha256sum"
sha256sum out/system18-ipad.apfs
```

## 8. Prepare the data

Empty the start of the iPadOS data partition:

```sh
adb shell "dd if=/dev/zero of=/dev/block/sda33 bs=4096 count=4096 conv=fsync"
```

Format the Android data partition:

```sh
adb shell make_f2fs -f -O encrypt,quota,verity /dev/block/sda31
```

## 9. Start iPadOS

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

> [!IMPORTANT]
> The first start takes 2 to 3 minutes. The screen can stay black or frozen for about a minute: do not turn the tablet off. [What to do if it does not pass](troubleshooting.md#the-wallpaper-stays-black-and-everything-is-very-slow).

So that the script can later update this installation, add a mark:

```sh
touch $B/prepared-dual
```

## Starting iPadOS next time

A normal restart opens Android. To start iPadOS, turn the tablet off, hold **Power + Volume Down** until fastboot appears, and run:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Always turn iPadOS off with its own slider. Cutting the power often can damage your data.

## Starting without a PC

If you want iPadOS to start by itself when you turn the tablet on, hold **Power + Volume Down** until fastboot appears and write the boot image to the free slot:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
OTHER=$([ "$(cat $B/slot)" = a ] && echo b || echo a)
fastboot flash boot_$OTHER out/hakios.img
echo $OTHER > $B/flashed-slot
fastboot set_active $OTHER
fastboot reboot
```

To open Android, hold **Volume Up** at the start and choose **ANDROID** in the menu.

## Next

- [**`🔄 Update`**](update.md)
- [**`🗑️ Uninstall`**](uninstall.md)
- [**`🔧 Troubleshooting`**](troubleshooting.md)
