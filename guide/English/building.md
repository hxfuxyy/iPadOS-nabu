# 🛠️ Building from Source

[⬅️ Back to README](../../README.md) · [📚 Technical Documentation](../../Documentation/README.md)

HakiOS builds locally on Linux. Apple software and device firmware are acquired by the user and remain local.

## One-command build

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

Use `bash -s -- --dry-run` at the end of the pipeline to preview the build. The default checkout is `~/hakios`, with outputs under `out/`. Allow approximately 40 GiB of free disk space and at least 4 GiB RAM.

| Option | Purpose |
|---|---|
| `--dir PATH` | Checkout and work directory |
| `--ref BRANCH_OR_TAG` | Select a source revision |
| `--firmware-dir PATH` | Use your prepared local device inputs |
| `--rom FILE` | Unpack your official Xiaomi fastboot ROM |
| `--serial SERIAL` | Select the connected tablet |
| `--container` | Build with Podman or Docker using a prepared firmware directory |
| `--clean` | Re-run build stages |
| `--no-jb` | Skip the jailbreak bootstrap |
| `--install` | Install and RAM-boot the DSU (see [install](install.md)) |

## Device inputs

The builder reads firmware from rooted stock Android using ADB. It can also accept a prepared directory with the following layout.

- `novatek_nt36523_k82_fw01.bin` (196608 bytes)
- `fw/` containing GPU, Bluetooth and DSP firmware (see [Darwin README](../../darwin/README.md))
- `modem/image/` containing the stock firmware mount's image directory
- `sensors/` containing the tablet's sensor registry when available
- `uefi/device-tree.dtb` and either `uefi-overlay/` or the locally built UEFI and BootShim binaries (see [UEFI inputs](../../arch/arm64/boot/uefi/README.md))

Follow the UEFI instructions to prepare the stock drivers and matching DTB before building. Fastboot ROM archives can contain sparse partition images. Extract the vendor and modem files locally (using Android's sparse image and logical partition tools when necessary) and put them in the layout above. Keep device-specific calibration data private.

The tool installs system packages with permission, fetches Theos, the Linux cctools and iPhoneOS16.5 SDK at runtime, and downloads the verified iPad12,1 24B119 IPSW from Apple's CDN. On arm64 supply native Linux cctools via `THEOS`. The optional installer APK is built when Android SDK platform 35 and build-tools 36.0.0 are available.

## Outputs

| File | Purpose |
|---|---|
| `out/system27-ipad.apfs` | DSU system image |
| `out/root26-dsu.apfs` | Small RAM disk |
| `out/hakios.img` | RAM boot image |
| `out/hakios.xnup` | Embedded payload |
| `out/SHA256SUMS.txt` | Local verification |

Stages use local checksums to resume. For manual stages see [Detailed Build Guide](../../Documentation/building.md) and `scripts/build-all.sh --help`.

## Host tests

```sh
make check
make -C components/metal/plugin test
```
