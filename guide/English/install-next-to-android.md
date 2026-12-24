# Next to Android

[⬅️ Choose another method](install.md)

> [!TIP]
> **Prefer not to type?** This script does every step below for you and asks what it needs:
>
> ```sh
> curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash
> ```

## What you need

- The tablet: unlocked bootloader, root through Magisk or KernelSU, USB debugging on
- A Linux PC with `adb`, `fastboot` and about 50 GB free, [Windows 10/11](windows.md), or [macOS](macos.md)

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
SIZE=$(stat -c %s out/system18-ipad.apfs)
```

Check the tablet:

```sh
adb shell getprop ro.product.device
adb shell "su -c id"
```

The first answer has to be `nabu`, the second has to start with `uid=0(root)`. If Magisk asks, allow root. In KernelSU, allow it for **Shell** in the app.

## 3. Copy iPadOS to the tablet

```sh
adb push out/system18-ipad.apfs /data/local/tmp/hakios.img
```

## 4. Install it

Here iPadOS gets 24 GB for data. Change `24` if you want another size, but leave at least 5 GB free for Android.

> [!WARNING]
> This erases an iPadOS already installed this way.

```sh
adb shell "su -c 'gsi_tool wipe'"
adb shell "su -c 'cat /data/local/tmp/hakios.img | gsi_tool install --no-reboot --gsi-size $SIZE --userdata-size $((24*1024*1024*1024))'"
```

Clean up and check. The last command has to say `installed`:

```sh
adb shell "su -c 'rm /data/local/tmp/hakios.img'"
adb shell "su -c 'gsi_tool disable'"
adb shell "su -c 'gsi_tool status'"
```

## 5. Make the boot images

They only fit this one installation, so make them again if you reinstall:

```sh
adb exec-out "su -c 'cat /metadata/gsi/dsu/dsu/lp_metadata'" > .hakios/lp_metadata
ID=$(python3 tools/dsudata-lp-id.py .hakios/lp_metadata | grep -m1 dsudata_id)
PACK="python3 darwin/tools/mk-hakios-img.py --identity $(cat build/nabu-identity) --kernel .hakios/xnu/BUILD/obj/mach.development.bcm2837 --root .hakios/ios/root26-dsu.apfs --boot-arg dsudata=1 --boot-arg $ID --boot-arg venus=2"
$PACK -o out/hakios.img
$PACK --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img
```

## 6. Start iPadOS

The first start uses `hakios-wipe.img`, which prepares an empty data volume:

```sh
adb reboot bootloader
fastboot boot out/hakios-wipe.img
```

> [!IMPORTANT]
> The first start takes 2 to 3 minutes. The screen can stay black or frozen for about a minute: do not turn the tablet off. [What to do if it does not pass](troubleshooting.md#the-wallpaper-stays-black-and-everything-is-very-slow).

> [!NOTE]
> Use `hakios-wipe.img` only once: it erases iPadOS data when that data is damaged.

## Starting iPadOS next time

A normal restart opens Android. To start iPadOS, turn the tablet off, hold **Power + Volume Down** until fastboot appears, and run:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Always turn iPadOS off with its own slider. Cutting the power often can damage your data.

## Next

- [**`🔄 Update`**](update.md)
- [**`🗑️ Uninstall`**](uninstall.md)
- [**`🔧 Troubleshooting`**](troubleshooting.md)
