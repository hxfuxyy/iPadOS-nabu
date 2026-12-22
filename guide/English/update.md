# 🔄 Update

[⬅️ Home](../../README.md)

> [!TIP]
> **Prefer not to type?** Put the tablet in fastboot (own partitions) or in Android (DSU) and run the script:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2-wip/get-hakios.sh | bash
> ```

The commands are for `bash`, one block after another in the same terminal. Start it first:

```sh
bash
```

## 1. Build the new version

Back up important iPadOS files first. In `~/hakios`, get the changes and repeat steps 4, 5, 7, 8 and 9 of [**`🛠️ Building`**](building.md):

```sh
cd ~/hakios
git pull
```

## 2. Own partitions

Your apps and data stay. Hold **Power + Volume Down** until fastboot appears, connect the tablet and run:

```sh
cd ~/hakios
SERIAL=$(fastboot devices | cut -f1)
B=.hakios/partition-backups/$SERIAL
REC=~/Downloads/V4-MODDED-TWRP-WINDOWS.img
SIZE=$(stat -c %s out/system18-ipad.apfs)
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

Check the names. Go on only if you see `hakios_system`, and remember its number:

```sh
adb shell "grep -H PARTNAME /sys/class/block/sda3[1-3]/uevent"
```

> [!WARNING]
> If you installed iPadOS instead of Android, `hakios_system` is `sda31`, so write `sda31` instead of `sda32` below.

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

Start iPadOS:

```sh
adb reboot bootloader
fastboot boot out/hakios.img
```

If you wrote the boot image to a slot, run this instead of the last block:

```sh
adb reboot bootloader
OTHER=$(cat $B/flashed-slot)
fastboot flash boot_$OTHER out/hakios.img
fastboot set_active $OTHER
fastboot reboot
```

## 3. Next to Android (DSU)

Your apps and data stay if the new image is not larger than the old one. With the tablet turned on in Android:

```sh
bash scripts/install-dsu.sh --update out/system18-ipad.apfs
```

> [!WARNING]
> Do not repeat the whole installation: it erases the iPadOS data.

Then make the boot image again as in step 5 of [the installation](install-next-to-android.md) and start `out/hakios.img`, not `hakios-wipe.img`.
