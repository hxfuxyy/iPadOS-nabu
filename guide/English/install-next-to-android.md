# Next to Android

[⬅️ Choose another method](install.md)

## What you need

- An unlocked bootloader
- Android with Magisk root and USB debugging turned on
- A Linux PC (Arch, Debian, Ubuntu or Fedora) with about 40 GB free
- A USB cable

## 1. Run the script

Turn the tablet on in Android, connect it to the PC and run this in a terminal:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

> [!NOTE]
> The script downloads iPadOS from Apple and builds everything. The first time takes from 25 minutes to an hour or more. Nothing is written to the tablet until you answer its questions.

## 2. Answer the questions

1. Agree to install HakiOS on the tablet.
2. Choose **Next to Android (DSU)**.
3. Enter how many GB to give iPadOS. The script knows how much fits.

> [!NOTE]
> If Magisk asks on the tablet, allow root for the shell.

## 3. Done

The tablet restarts into iPadOS by itself. The first start takes longer than usual.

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
