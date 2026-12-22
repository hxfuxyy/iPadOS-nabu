# 🛠️ Building from Source

[⬅️ Back to README](../../README.md) · [📚 Technical Documentation](../../Documentation/README.md)

HakiOS builds locally on Linux. Device firmware for `nabu` ships in `firmware/nabu/`; Apple software is downloaded from Apple's CDN during the build and stays on your machine.

## One-command build

```sh
curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | bash
```

Use `bash -s -- --dry-run` at the end of the pipeline to preview the build. The default checkout is `~/hakios`, with outputs under `out/`. Allow approximately 40 GiB of free disk space and at least 4 GiB RAM.

| Option | Purpose |
|---|---|
| `--dir PATH` | Checkout and work directory |
| `--ref BRANCH_OR_TAG` | Select a source revision |
| `--serial SERIAL` | Select the connected tablet |
| `--container` | Build with Podman or Docker |
| `--clean` | Re-run build stages |
| `--no-jb` | Skip the jailbreak bootstrap |
| `--install` | Install and RAM-boot the DSU (see [install](install.md)) |

## Device inputs

`firmware/nabu/` holds everything the tablet needs besides Apple's software:

- `novatek_nt36523_k82_fw01.bin`: touch firmware
- `fw/`: GPU, Bluetooth, Wi-Fi and DSP firmware, checked against `fw/SHA256SUMS`
- `sensors/`: the sensor configuration and registry
- `uefi/`: `SILICIUM_UEFI.fd`, `BootShim.bin` and the stock `device-tree.dtb` (see [UEFI inputs](../../arch/arm64/boot/uefi/README.md))

The builder verifies these files and stops if any is missing or changed.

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
