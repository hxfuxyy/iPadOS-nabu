# 🚀 Install HakiOS

[⬅️ Back to README](../../README.md) · [Building](building.md)

> [!WARNING]
> Xiaomi Pad 5 (`nabu`) only. The bootloader must be unlocked and Android must have working root. Back up your data and any existing DSU before proceeding.

## Dual-boot with RAM boot

Connect the tablet in Android with USB debugging authorized. Build and install from a Linux PC:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash -s -- --install
```

For prepared firmware add `--firmware-dir PATH`. See [Building](building.md) for local prerequisites and UEFI inputs.

The tool pushes the local APFS system image to Android, installs it as a DSU with 24 GiB of userdata and disables Android DSU boot. It checks the selected DSU metadata and builds two boot images with its identity. The first boot uses `out/hakios-wipe.img` to initialize HFS+ userdata and runs via `fastboot boot`.

For subsequent boots, reboot into the bootloader and use:

```sh
fastboot boot ~/hakios/out/hakios.img
```

Use the wipe image only for initial setup. The normal image keeps the DSU data volume. Repeat the installation if the DSU is deleted or resized, since its identity changes.

## Next steps

- [Update](update.md)
- [Uninstall](uninstall.md)
- [Troubleshooting](troubleshooting.md)
- [DSU data volume](../../Documentation/dsudata.md)
