# iPadOS on Xiaomi Pad 5

HakiOS runs iPadOS 27.2 (24B119, iPad12,1) on the Xiaomi Pad 5 (`nabu`, Snapdragon 860). Android stores the iPadOS system image as a Dynamic System Update (DSU). The PC starts the loader and kernel from RAM over fastboot. A normal reboot returns to Android.

## Quick start

You need a Pad 5 with an unlocked bootloader, root in Android for the one-time DSU installation, and a Linux PC with `adb` and `fastboot`. Prepare matching `system27-ipad.apfs` and `hakios.img` files using the [build guide](Documentation/building.md).

1. With the tablet in Android and USB debugging authorized, install the system image once.

   ```sh
   bash darwin/tools/dsu-install.sh system27-ipad.apfs
   ```

   Replacing a DSU deletes the previous DSU and can erase its iPadOS data. Keep an existing working DSU when updating only `hakios.img`. Installation needs space for the temporarily copied image, the DSU system image and DSU userdata. The [Android installer](tools/android/hakios-installer/) is also available as source. Its compatibility varies by Android build. If installation returns to Android, check `adb shell su -c 'gsi_tool status'` for an installed image before starting iPadOS.

2. Put the tablet in fastboot with `adb reboot bootloader` if Android is still running. Then start iPadOS.

   ```sh
   fastboot boot hakios.img
   ```

3. To return to Android, run `fastboot -s xnuloader reboot`. The loader lets XNU finish writing the HFS+ data volume before resetting.

## Status on the tablet

| Feature | Status | Details |
| --- | :---: | --- |
| Boot and display | ✅ | Home screen reached. The LCD runs at 120 Hz. Frame rate varies. |
| Touch, buttons, brightness and sleep/wake | ✅ | Working. Touch requires the tablet's Novatek firmware when building XNU. |
| GPU and Metal | ✅ | Adreno 640 renders Core Animation, including Liquid Glass. |
| Sensors | 🟡 | Auto-rotation and ambient light readings verified. Gyroscope and compass data remain unverified. |
| Storage | ✅ | APFS system image and persistent HFS+ data volume. |
| Bluetooth | ✅ | Nearby device discovery verified. |
| Wi-Fi | 🟡 | Scans and returns after toggling. Joining a network still fails. |
| USB networking | ✅ | Internet access through the Linux host is available. See the [Nabu notes](devices/nabu/README.md#usb-networking). |
| Audio | ❌ | CoreAudio sends PCM to the ADSP. Speakers are silent, and microphone recording remains unverified. |
| Sileo and tweaks | 🟡 | Sileo opens. Registration of newly installed apps and tweak injection remain unresolved. |
| Other peripherals and services | ❌ | Camera, hardware video decoding, USB host mode and Apple Account/App Store are pending. |

## Builds

See the [build workflows](Documentation/build-workflows.md) for APK, UEFI and APFS builds.

## Source layout

| Path | Contents |
| --- | --- |
| [devices/nabu](devices/nabu/) | Board configuration, boot defaults and device notes |
| [arch/arm64/boot](arch/arm64/boot/) | UEFI integration, USB loader and boot image tools |
| [kernel](kernel/), [drivers](drivers/), [fs](fs/) | XNU assembly, system and device drivers |
| [darwin](darwin/), [components](components/) | iPadOS image tooling and runtime components |
| [tools/android/hakios-installer](tools/android/hakios-installer/) | Android DSU installer source |
| [workbench](workbench/) | Host-side tests |

This port builds on `xnu-12377.121.6`. The build uses your own iPadOS IPSW and tablet firmware locally. See [licenses and upstream credits](NOTICE.md).
