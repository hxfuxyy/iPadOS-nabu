# 🔄 Update HakiOS

[⬅️ Back to README](../../README.md) · [Install](install.md) · [Uninstall](uninstall.md)

Run the same command as for the installation. Only what changed is rebuilt.

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

## Own partitions

Your iPadOS apps and data stay.

1. Put the tablet in fastboot (Power + Volume Down) and connect it to the PC where you installed HakiOS.
2. Run the command and agree to the installation. The script recognises the tablet by the backup it made.
3. Give it the same recovery image as before. It replaces `hakios_system`, leaves `hakios_data` alone and starts HakiOS. Android and root are not needed.

This path has not been tested on a tablet yet. Back up important iPadOS files first.

## Next to Android (DSU)

> [!WARNING]
> Installing the DSU again erases the iPadOS data.

To keep the data, start rooted Android and replace only the system:

```sh
cd ~/hakios
bash scripts/install-dsu.sh --update out/system27-ipad.apfs
```

The new image must not be larger than the installed one. Then start `out/hakios.img` with `fastboot boot`.
