# Xiaomi Pad 5 (`nabu`)

Snapdragon 860 (SM8150), Adreno 640 and a 1600 × 2560 display. The tested system is iPadOS 27.2 (24B119) from the iPad 9.

- [Install and start](#how-it-starts)
- [Verified features and open issues](../../guide/English/status.md)
- [Build from source](../../Documentation/building.md)
- [Boot settings](../../Documentation/boot-args.md)

## How it starts

Install `system27-ipad.apfs` from rooted Android with HakiOS Installer. After it finishes, reboot to fastboot and run `fastboot boot hakios.img` from a computer. [Full installation steps](../../Documentation/booting-nabu.md)

## Logs

```sh
fastboot -s xnuloader oem log
fastboot -s xnuloader get_staged nabu-boot.log
```
