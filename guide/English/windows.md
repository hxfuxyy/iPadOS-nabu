# 🪟 Windows 10 and 11

[⬅️ Installation](install.md)

The build only runs on Linux, so it cannot run on Windows directly. Windows can run Linux inside itself, though: this is called WSL, and it is made by Microsoft. You set it up once and then follow the same guides as everyone else.

> [!IMPORTANT]
> 🧪 This page has not been tried on a real Windows PC yet. If a step does not work, tell us in [Telegram](https://t.me/ipadosnabu).

## What you need

- 64-bit Windows 11, or Windows 10 version 2004 or newer. To check, press **Win + R** and type `winver`
- About 60 GB free on drive `C:`
- 16 GB of memory: Linux gets half of it
- Virtualization turned on in the BIOS (**Intel VT-x** or **AMD SVM**). Task Manager shows it under **Performance → CPU**

## 1. Install Linux

Right-click **Start**, open **Terminal (Admin)** or **PowerShell (Admin)** and run:

```powershell
wsl --install -d Ubuntu-24.04
```

Restart the PC. Then open **Ubuntu** from the Start menu and make up a user name and password. The password does not show while you type it.

## 2. Install the USB program

It passes the tablet from Windows to Linux. In PowerShell as administrator:

```powershell
wsl --update
winget install --interactive --exact dorssel.usbipd-win
```

If `winget` is not found, download the `.msi` file from the [usbipd-win page](https://github.com/dorssel/usbipd-win/releases/latest) instead. Afterwards, close PowerShell.

## 3. Set up Ubuntu

Run these in the **Ubuntu** window. The first block keeps Windows programs out of the build, the second lets Ubuntu use the tablet:

```sh
printf '\n[interop]\nappendWindowsPath=false\n' | sudo tee -a /etc/wsl.conf
```

```sh
printf 'SUBSYSTEM=="usb", ATTR{idVendor}=="%s", MODE="0666"\n' 18d1 2717 | sudo tee /etc/udev/rules.d/51-android.rules
```

Now restart Ubuntu. In PowerShell:

```powershell
wsl --shutdown
```

Open **Ubuntu** again.

## 4. Build iPadOS

In the Ubuntu window, follow [**`🛠️ Building`**](building.md) and use the commands for **Debian, Ubuntu**. Then come back here.

> [!WARNING]
> Keep everything in the Ubuntu home folder, as the guide does. Do not move it to `/mnt/c`: the build is slow there and can fail.

## 5. Connect the tablet

Turn the tablet on in Android with USB debugging on, connect it and leave the **Ubuntu** window open. In PowerShell as administrator:

```powershell
usbipd list
```

Find the tablet in the list and remember its `BUSID`, for example `2-3`. Put yours in the first line:

```powershell
$BUSID = "2-3"
usbipd bind --busid $BUSID
usbipd policy add --effect Allow --operation AutoBind --busid $BUSID
usbipd attach --wsl --busid $BUSID --auto-attach
```

The last command keeps running. **Leave this window open** until the installation is finished: the tablet restarts several times, and each time it has to be passed to Ubuntu again.

Check in the Ubuntu window:

```sh
adb devices
```

Allow debugging on the tablet screen. It should then appear in the list as `device`.

> [!CAUTION]
> Keep the tablet in the same USB port, and do not close either window or let the PC sleep while it is installing.

## 6. Install iPadOS

Pick a method in [**`📥 Installation`**](install.md) and run its commands in the Ubuntu window. You have already built the files, so skip that step.

Methods 2 and 3 need a recovery image. Download it straight into Ubuntu:

```sh
mkdir -p ~/Downloads
curl -fL https://github.com/ArKT-7/twrp_device_xiaomi_nabu/releases/download/mod-win/V4-MODDED-TWRP-WINDOWS.img -o ~/Downloads/V4-MODDED-TWRP-WINDOWS.img
```

## If Ubuntu does not see the tablet

- Look at the PowerShell window from step 5. If the command has stopped, run its last line again
- Run `usbipd list` in PowerShell. If the `BUSID` is different, repeat step 5 with the new one
- If you see `no permissions`, repeat step 3 and reconnect the tablet
- Try another cable or a USB port directly on the PC, without a hub

## When you are done

Press **Ctrl + C** in the PowerShell window and give the tablet back to Windows:

```powershell
usbipd detach --busid $BUSID
```

To start iPadOS from the PC again, repeat step 5.
