# On its own partitions

[⬅️ Choose another method](install.md)

> [!CAUTION]
> This erases all data in Android once.

## What you need

- An unlocked bootloader
- Android with Magisk root and USB debugging turned on
- A Linux PC (Arch, Debian, Ubuntu or Fedora) with about 40 GB free
- A USB cable
- The recovery image [`V4-MODDED-TWRP-WINDOWS.img`](https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/tag/mod-win), downloaded to the PC

## 1. Run the script

Turn the tablet on in Android, connect it to the PC and run this in a terminal:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

> [!NOTE]
> The script downloads iPadOS from Apple and builds everything. The first time takes from 25 minutes to an hour or more. Nothing is written to the tablet until you answer its questions.

## 2. Answer the questions

1. Agree to install HakiOS on the tablet.
2. Choose **Dual boot on its own partitions**.
3. Enter the path to the recovery image. It only starts from memory and is never flashed.
4. Choose whether to start HakiOS once from memory. Take the first option: the second one is not tested yet.

## 3. Keep the backup

Before changing anything, the script saves the original partitions to the PC, in this folder:

```text
~/hakios/.hakios/partition-backups
```

> [!IMPORTANT]
> **Copy this folder somewhere safe.** You need it to go back to the original layout.

## 4. Share the storage

Enter how many GB of data iPadOS gets. You see the result before anything changes:

```text
? iPadOS data in GiB (Android gets the rest, at least 4 GiB) (4-98) [49]: 24
  ████████████████████████████████████████████████
  █ Android 78.2 GiB   █ iPadOS system 4.6 GiB   █ iPadOS data 24.0 GiB
? Use this split? [Y/n]:
```

Type `yes` before each step. Only the Android data partition gets smaller; the script checks that the other 30 stay exactly the same.

## 5. Done

The script writes the system, checks it and starts iPadOS. Android starts later with its first-run setup, without Magisk.

<details>
<summary><b>The script stopped half way?</b></summary>

Nothing is lost. Hold **Power + Volume Down** until fastboot appears, then start the recovery again and continue. `SERIAL` is the number that `fastboot devices` shows.

```sh
fastboot boot V4-MODDED-TWRP-WINDOWS.img
bash ~/hakios/get-hakios.sh --install-only --method dual --from-recovery --serial SERIAL
```

</details>

## Starting iPadOS next time

A normal restart opens Android. To start iPadOS:

1. Turn the tablet off and hold **Power + Volume Down** until fastboot appears.
2. Connect it to the PC and run:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!NOTE]
> Always turn iPadOS off with its own slider. Cutting the power often can damage your data.

## Next

- [**`🔄 Update`**](update.md)
- [**`🗑️ Uninstall`**](uninstall.md)
- [**`🔧 Troubleshooting`**](troubleshooting.md)
