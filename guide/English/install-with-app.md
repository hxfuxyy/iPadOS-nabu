# With the app on the tablet

[⬅️ Choose another method](install.md)

iPadOS is installed next to Android, as in the [first method](install-next-to-android.md). The PC builds it once. Then HakiOS Installer on the tablet installs it, starts it without a PC and updates it.

> [!NOTE]
> 🧪 This method is new: the app was started on a tablet, but installing with it has not been tried yet. If something goes wrong, open **Log** in the app, copy it and send it in [Telegram](https://t.me/ipadosnabu).

## What you need

- The tablet: unlocked bootloader, root through Magisk or KernelSU
- Free space on the tablet: about 4 GB for the package, 4 GB for the system, 9 GB kept for Android, and what you give iPadOS
- A Linux PC with about 50 GB free, or [Windows 10/11](windows.md), to build the package

## 1. Make the package

With the tablet connected and USB debugging on, this builds iPadOS and puts the package and the app on the tablet:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash -s -- --method app --apk
```

Without the tablet, make only the package and copy `hakios.zip` and `hakios-installer.apk` from `~/hakios/out` to the tablet yourself:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/18.6.2/get-hakios.sh | bash -s -- --package --apk
```

The app is `~/hakios/out/hakios-installer.apk`. Building it (`--apk`) needs Android SDK build-tools 36.0.0 in `~/Android/Sdk` or `ANDROID_HOME`.

> [!IMPORTANT]
> Do not share `hakios.zip`: it contains Apple's software. Everyone makes their own.

## 2. Install

1. Open **HakiOS Installer** and allow root.
2. Press **Choose package** and select `hakios.zip`.
3. Drag the line on the drawn tablet: above it is the space for iPadOS, below it Android's.
4. Press **Install** and keep the app open until it finishes.

You can delete `hakios.zip` afterwards.

## 3. Start iPadOS

> [!WARNING]
> Do not start iPadOS from the app with a version built before 29 December 2026: on some tablets it left both boot slots unusable, with only fastboot opening. Build the app again. Starting without a PC is off in it until the fix has been tried on a tablet.

Press **Restart to fastboot** in the app, connect the tablet to the PC and run:

```sh
fastboot boot ~/hakios/out/hakios.img
```

> [!IMPORTANT]
> The first start takes 2 to 3 minutes. The screen can stay black or frozen for about a minute: do not turn the tablet off. [What to do if it does not pass](troubleshooting.md#the-wallpaper-stays-black-and-everything-is-very-slow).

After the next restart the tablet is back in Android. To start iPadOS again, do the same.

## Update

Make a new package, copy it to the tablet, and in the app press **Update the system**. Apps and files in iPadOS stay.

## Remove

In the app press **Remove iPadOS**. Android gets the space back.
