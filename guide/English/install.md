# 🚀 Install HakiOS

[⬅️ Back to README](../../README.md) · [Building](building.md) · [Uninstall](uninstall.md)

> [!WARNING]
> Xiaomi Pad 5 (`nabu`) only. The bootloader must be unlocked and Android must have Magisk root. Back up everything you care about first.

## The short way

Connect the tablet in Android with USB debugging allowed, then run on a Linux PC:

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

The script builds HakiOS (or reuses an earlier build), finds the tablet and asks three things: whether to install now, which method, and how much space iPadOS gets. Nothing is written to the tablet before you answer.

## Choosing a method

### 1. Next to Android (DSU), recommended

iPadOS is installed into Android's Dynamic System Update slot. Android and all its data stay. The script checks the tablet's free space, leaves 5 GiB for Android and asks how big the iPadOS data volume should be (24 GiB by default).

The first start erases and prepares the iPadOS data volume (`out/hakios-wipe.img`). Afterwards start HakiOS from the bootloader with:

```sh
fastboot boot ~/hakios/out/hakios.img
```

A normal reboot returns to Android. Reinstalling or resizing the DSU starts iPadOS data from scratch.

### 2. Dual boot on its own partitions

Like the Windows setup on the Pad 5: `userdata` is shrunk and two partitions are added after it, `hakios_system` and `hakios_data`. Android keeps working but **its data is wiped once**. The script shows the storage split before anything is changed:

```
  Share the 106.9 GiB of storage between Android and iPadOS
  ? iPadOS data in GiB (Android gets the rest, at least 4 GiB) (4-98) [49]: 30
    ████████████████████████████████████████████████
    █ Android 72.2 GiB   █ iPadOS system 4.6 GiB   █ iPadOS data 30.0 GiB
  ? Use this split? [Y/n]:
```

You need a TWRP or OrangeFox image for `nabu` on the PC. It is only RAM-booted with `fastboot boot`, never flashed, and gives a root shell after Android's data is gone.

What the script does, in order:

1. In rooted Android, saves to the PC the partition table (both copies), `devinfo`, `frp`, `misc`, `metadata` and both boot partitions, with checksums.
2. Reboots to the bootloader and RAM-boots the recovery.
3. Changes only the last partition entry and adds the two new ones, then checks that every other entry is byte-for-byte the same as the backup.
4. Writes the iPadOS system and checks it with SHA-256, formats Android's smaller `userdata`.
5. RAM-boots HakiOS; iPadOS prepares its data volume on the first start.

Every step that changes the tablet is shown first and waits for you to type `yes`.

### 3. Instead of Android

The same as dual boot, but the whole former `userdata` area goes to iPadOS and Android no longer starts. `super` (Android's system) is left alone, so the backup can bring Android back.

## Starting HakiOS without a PC

Pass `--boot flash` to put HakiOS on the inactive boot slot instead of RAM-booting it. The tablet then starts HakiOS on its own; the boot menu (hold Volume Up at the logo) still offers Android.

## Options for scripts

| Option | Meaning |
|---|---|
| `--install` / `--no-install` | install without asking / only build |
| `--method dsu\|dual\|replace` | install method |
| `--userdata GIB` | iPadOS data size |
| `--recovery PATH` | TWRP/OrangeFox image for methods 2 and 3 |
| `--boot ram\|flash` | RAM-boot HakiOS (default) or put it on the inactive slot |
| `--backup DIR` | where the original partition backup lives (default `.hakios/partition-backups/SERIAL`) |
| `--from-recovery` | continue a partition install from a running recovery |
| `--dry-run` | print every step without touching anything |

## Next steps

- [Update](update.md)
- [Uninstall and go back to Android](uninstall.md)
- [Troubleshooting](troubleshooting.md)
