# iPadOS on Xiaomi Pad 5 (`nabu`)

Run iPadOS 27.2 (`24B119`, `iPad12,1`) on the **Xiaomi Pad 5 (`nabu`, Qualcomm SM8150)** using an open-source `xnu-12377.121.6` kernel (`kernel/UPSTREAM`) paired with a minimal UEFI chainloader and APFS DSU image builder.

![Xiaomi Pad 5 boot architecture](Documentation/assets/banner.svg)

> [!IMPORTANT]
> **Clean-room & redistribution policy:** This repository contains **zero** Apple proprietary binaries, IPSW files, `dyld_shared_cache` extracts, DeviceTree files, identity headers, or Xiaomi/Qualcomm firmware blobs. Everything proprietary is fetched directly from official upstream sources or extracted locally from your own device at build time:
> - **Apple XNU (`xnu-12377.121.6`)** is fetched from `apple-oss-distributions/xnu` by `kernel/assemble.sh`.
> - **Apple IPSW (`iPad12,1_27.2_24B119_Restore.ipsw`)** is downloaded locally from Apple's CDN on demand via `darwin/tools/fetch-ipsw.sh` or `darwin/tools/unpack.sh --fetch`, then unpacked and patched only in your local build directory.
> - **Touch & SoC firmware** (`novatek_nt36523_k82_fw01.bin`, `fw/`, UEFI outputs) must be supplied from your own device and kept under gitignored `firmware/nabu/`.

---

## Status

| Feature | Description | State |
|---|---|---|
| Display | 120 Hz | ✅ |
| Touchscreen | | ✅ |
| Internal Storage | HFS+ data volume | ✅ |
| Side Buttons | | ✅ |
| Light Sensor | SLPI illuminance readings and automatic brightness enabled by default | ✅ |
| Accelerometer Sensor | SLPI auto-rotation enabled by default | ✅ |
| Compass Sensor | | ❌ |
| Gyroscope Sensor | | ❌ |
| Hall Sensor | | ✅ |
| Temperature Sensor | | ✅ |
| Battery | | ✅ |
| Charging | | ✅ |
| USB Host Mode | | ❌ |
| USB Device Mode | | ✅ |
| USB Power Delivery | | ❌ |
| WLAN | WCN3990 scans by default and after a power toggle; joining a network fails | ❌ |
| Bluetooth | WCN3990 over UART; nearby device discovery verified | ✅ |
| CPU | | ✅ |
| GPU | Metal | ✅ |
| Brightness | | ✅ |
| Sleep / Wake | | ✅ |
| Rotation | volume keys | ✅ |
| Speakers | | ❌ |
| Microphone | | ❌ |
| Camera | | ❌ |
| 120 FPS | 38-80 fps now | ❌ |
| Video Decoding | Venus | ❌ |
| USB Networking | Enabled by default; internet through the host bridge | ✅ |
| Audio DSP | ADSP | ✅ |
| Sileo | Opens and installs packages; LaunchServices rejects new app registration | ✅ |
| Tweaks | ElleKit | ❌ |
| Apple Account / App Store | | ❌ |

---

## Temporary Internet over USB Cable (`scripts/usb-internet.sh`)

While WCN3990 association is still being debugged, USB networking (`en0` over USB NCM/RNDIS through the host bridge) is enabled by default so the tablet has full network access over USB:

```sh
sudo bash scripts/usb-internet.sh
```

Useful variants:

```sh
sudo bash scripts/usb-internet.sh --status      # show bridge interface and route state
sudo bash scripts/usb-internet.sh --down        # tear down NAT / forwarding rules cleanly
```

For manual host-bridge usage or logs, see `darwin/tools/usbnet-host.py`.

---

## Quick Start (Helper Scripts)

All day-to-day workflows live in `scripts/`:

| Script | Purpose |
|---|---|
| `scripts/build-all.sh` | Fetches `iPad12,1` (`24B119`) IPSW from Apple CDN (if absent), strips PAC, builds XNU + APFS images + `hakios.img`, and builds the Android DSU installer APK |
| `scripts/install-dsu.sh` | Installs `root26-dsu.apfs`, `system27-ipad.apfs`, and `hakios.img` onto the connected Nabu over ADB/fastboot |
| `scripts/boot.sh` | Boots Nabu into iPadOS via `fastboot boot` using the built Android boot image |
| `scripts/logs.sh` | Captures kernel & early-boot logs from the device |
| `scripts/usb-internet.sh` | Bridges internet from your Linux host over USB to the tablet |

Example end-to-end local build:

```sh
bash scripts/build-all.sh --work "$PWD/build"
```

Pass `--skip-apk`, `--skip-kernel`, `--skip-system`, or `--wallpaper <name>` as needed (`bash scripts/build-all.sh --help`).

---

## Building from Source & GitHub Workflows

- **Device configuration:** [`devices/nabu/`](devices/nabu/README.md) (`board.dts`, `soc.dtsi`)
- **Build guides:** [Building guide](Documentation/building.md) and [GitHub Actions workflows](Documentation/build-workflows.md)
- **UEFI chainloader:** [UEFI inputs](arch/arm64/boot/uefi/README.md) and [Loader docs](arch/arm64/boot/README.md)
- **Automated workflows** in `.github/workflows/`:
  - `.github/workflows/check.yml` — runs `make check`, `kernel/verify.sh`, and `kernel/syntax-check.sh` on every push and PR.
  - `.github/workflows/build-apk.yml` — builds the Android DSU installer (`tools/android/hakios-installer/build.sh`).
  - `.github/workflows/build-uefi.yml` — builds `SILICIUM_UEFI.fd` and `BootShim.bin` on self-hosted `nabu-build` runners.
  - `.github/workflows/build-system.yml` — automatically fetches the official IPSW, compiles XNU, unpacks/patches iPadOS 27.2, and packs `system27-ipad.apfs`, `root26-dsu.apfs`, and `hakios.img`.

Run the offline verification suite locally at any time:

```sh
make check
```

---

## Repository Structure

| Directory | Contents |
|---|---|
| `scripts/` | High-level user scripts (`build-all.sh`, `usb-internet.sh`, `install-dsu.sh`, `boot.sh`, `logs.sh`) |
| `devices/nabu/` | Xiaomi Pad 5 (`nabu` / SM8150) device tree, clocks, PMICs, and boot arguments |
| `arch/arm64/` | UEFI loader, `BootShim` integration, `pacstrip`, generic ARM64 kernel glue (`psci`, `gicv3`, MMU/PAC) |
| `kernel/` | `xnu-12377.121.6` patch series, dependency wrappers, assemble/export/verify scripts |
| `drivers/` | SM8150 kernel drivers (`adreno`, `nt36523`, `bt_uart`, `mpss`, `slpi`, `adsp`, `battery`, `thermal`, `ufs`, IOKit shims) |
| `fs/` | APFS and RAMFS VFS drivers (`apfs`, `ramfs`) |
| `darwin/` | IPSW downloader (`fetch-ipsw.sh`), unpacker, APFS image builder (`mkimage26.py`), launchd & userland hooks |
| `components/` | Core subsystems: Metal (`components/metal/`), Apple ID stubs, HFS+, camera, audio, tweaks |
| `tools/` | Build/validation utilities (`boards.py`, `bootargs.py`, `apfs/`, `android/hakios-installer/`, `lint.sh`, `check-publishable.sh`) |
| `Documentation/` | Subsystem notes (`building.md`, `build-workflows.md`, `boot-args.md`, `adreno-a640.md`, `bluetooth.md`, `dsudata.md`, etc.) |
| `workbench/` | Host-side C and Python test suite (`make test` / `make check`) |

---

## Documentation & Licenses

- [Documentation index](Documentation/README.md) · [Boot arguments](Documentation/boot-args.md) · [DSU data volume](Documentation/dsudata.md)
- Licensing details and upstream component notices live in [NOTICE.md](NOTICE.md) and [`LICENSES/`](LICENSES/). Apple XNU sources and APSL-2.0 components follow [APSL-2.0](LICENSES/other/APSL-2.0); original repository tooling and board files are under [MIT](LICENSES/preferred/MIT).
