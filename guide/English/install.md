# 🚀 Install HakiOS

[⬅️ Back to README](../../README.md) · [Read first](important.md) · [Update](update.md) · [Uninstall](uninstall.md) · [Troubleshooting](troubleshooting.md)

> [!WARNING]
> Xiaomi Pad 5 (`nabu`) only. Back up everything you care about before you start.

## What you need

- An unlocked bootloader and Android with Magisk root.
- USB debugging turned on, and a USB cable.
- A Linux PC (Arch/CachyOS, Debian/Ubuntu or Fedora) with about 40 GB free.
- For methods 2 and 3: a TWRP or OrangeFox image for `nabu`. Tested with `V4-MODDED-TWRP-WINDOWS.img` from [ArKT-7](https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/tag/mod-win).

## Which method

| | 1. Next to Android (DSU) | 2. Own partitions | 3. Instead of Android |
|---|:-:|:-:|:-:|
| Android stays | ✅ | ✅ | ❌ |
| Android data stays | ✅ | ❌ wiped once | ❌ |
| iPadOS survives an Android data reset | ❌ | ✅ | – |
| Needs a recovery image | no | yes | yes |
| Tested on a tablet | ✅ | ✅ | not yet |

Take method 1 to try HakiOS out. Take method 2 to keep it: iPadOS gets real partitions and no longer depends on Android's DSU.

## Start the script

Connect the tablet in Android and run:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

The script checks the PC, builds HakiOS (the first time takes from 25 minutes to an hour or more), finds the tablet and asks which method you want. Nothing is written to the tablet before you answer.

## Method 1: next to Android (DSU)

1. Choose **Next to Android (DSU)**.
2. Enter the size of the iPadOS data. The script knows how much fits and leaves 5 GiB for Android.
3. Allow root for the shell if Magisk asks. The tablet restarts into HakiOS by itself.

## Method 2: own partitions next to Android

> [!CAUTION]
> This erases all Android data once. Android then starts with its first-run setup, without Magisk.

1. Download the recovery image to the PC.
2. Choose **Dual boot on its own partitions** and enter the path to the recovery image.
3. The script saves the original partition table, both boot partitions and the service partitions to the PC, in `~/hakios/.hakios/partition-backups/SERIAL`. **Copy this folder somewhere safe**: it is how you get back to the original layout.
4. The tablet restarts into the recovery. It is only started from memory, never flashed.
5. Choose how to share the storage. You see the result before anything changes:

   ```text
     Share the 106.9 GiB of storage between Android and iPadOS
     ? iPadOS data in GiB (Android gets the rest, at least 4 GiB) (4-98) [49]: 24
       ████████████████████████████████████████████████
       █ Android 78.2 GiB   █ iPadOS system 4.6 GiB   █ iPadOS data 24.0 GiB
     ? Use this split? [Y/n]:
   ```

6. Type `yes` before each step that changes the tablet. Only `userdata` shrinks, and `hakios_system` and `hakios_data` are added after it. The script checks that the other 30 partitions are byte for byte the same.
7. The system is written in parts, each one checked, and HakiOS starts.

If the script stops half way, nothing is lost. Start the recovery again and continue:

```sh
fastboot boot V4-MODDED-TWRP-WINDOWS.img
bash ~/hakios/get-hakios.sh --install-only --method dual --from-recovery --serial SERIAL
```

## Method 3: instead of Android

The same steps with **Instead of Android**: all of `userdata` goes to iPadOS and Android no longer starts. The backup from step 3 brings the layout back. This method has not been tested on a tablet yet.

## Starting HakiOS

Android stays the default system, so a normal restart opens Android. To start HakiOS:

1. Turn the tablet off, then hold **Power + Volume Down** until fastboot appears.
2. On the PC:

```sh
fastboot boot ~/hakios/out/hakios.img
```

To start without a PC, the script can also put HakiOS on the second boot slot (`--boot flash`). That option has not been tested on a tablet yet.

Shut iPadOS down with its own power-off slider. Cutting the power often can damage the data volume.

## Options

| Option | Meaning |
|---|---|
| `--install` / `--no-install` | install without asking / only build |
| `--install-only` | install what is already built |
| `--method dsu`, `dual` or `replace` | install method |
| `--userdata GIB` | iPadOS data size |
| `--recovery PATH` | recovery image for methods 2 and 3 |
| `--backup DIR` | where the original partitions are saved |
| `--from-recovery` | continue from a running recovery |
| `--no-jb` | leave out Sileo and TrollStore |
| `--dry-run` | show what would happen, change nothing |
