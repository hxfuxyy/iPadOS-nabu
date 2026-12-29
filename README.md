<img align="right" src="Documentation/assets/nabu-home-screen.png" width="300" alt="iPadOS 27.2 on a Xiaomi Pad 5">

# iPadOS on the Xiaomi Pad 5

[![Telegram](https://img.shields.io/badge/Chat-Telegram-229ED9?style=flat-square&logo=telegram&logoColor=white)](https://t.me/ipadosnabu)

HakiOS runs iPadOS 27.2 on the Xiaomi Pad 5 (`nabu`): not an emulator or a launcher, but iPadOS itself on Apple's open-source kernel with drivers for this tablet.

## Language

**`English`** | [`Українська`](guide/Ukrainian/README.md) | [`Русский`](guide/Russian/README.md) | [`العربية`](guide/Arabic/README.md)

## ⚠️ Before you start

> [!WARNING]
> This is for the **Xiaomi Pad 5 (`nabu`) only**, not the Pad 5 Pro. You do it at your own risk, so back up your data first.

> [!NOTE]
> Follow the guides here rather than videos: videos go out of date quickly.

## What works

- **Every day:** touch, 120 Hz screen, sound, cameras, Wi-Fi, Bluetooth, sensors, keyboard cover
- **System:** apps on Adreno 640 through Metal, multitasking, passcode, unlocking with the front camera, screen recording
- **Apps:** Sileo with ElleKit and TrollStore are already there
- **Apple Account:** signing in works. Apps from the App Store do not open, they are encrypted for Apple's hardware
- **Charging:** USB-PD and Quick Charge at 9 V
- **Not yet:** iMessage, FaceTime, notifications from Apple's servers, Siri

The [full list](guide/English/status.md) says what is only partly done.

## Get started

- [**`📖 Read this first`**](guide/English/important.md)
- [**`📊 What works`**](guide/English/status.md)
- [**`📥 Installation`**](guide/English/install.md)
- [**`🔄 Update`**](guide/English/update.md)
- [**`🗑️ Uninstall`**](guide/English/uninstall.md)

Something went wrong? See [**`🔧 Troubleshooting`**](guide/English/troubleshooting.md) or ask in [Telegram](https://t.me/ipadosnabu).

<br clear="right">

<details>
<summary><b>For developers</b></summary>

- [Building from source](guide/English/building.md)
- [Technical documentation](Documentation/README.md)
- [Contributing](CONTRIBUTING.md)
- [iPadOS 18.6.2 branch](https://github.com/hxfuxyy/iPadOS-nabu/tree/18.6.2) (work in progress)
- [Licence](LICENSE) and [third-party notices](NOTICE.md)

</details>

## Credits

Built on Apple's open-source XNU and [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium).

<sub>An independent project, not affiliated with Apple or Xiaomi. No Apple software is distributed here: your own PC downloads iPadOS from Apple. The firmware in `firmware/nabu` belongs to its vendors.</sub>
