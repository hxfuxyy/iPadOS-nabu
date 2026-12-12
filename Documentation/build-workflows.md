# Build workflows

The GitHub Actions workflows in `.github/workflows/` run on `ubuntu-24.04` runners. Release workflows upload their outputs to a GitHub Release (`latest` by default, or any tag passed via `release_tag`).

| Workflow | Trigger | Output / Checks |
| --- | --- | --- |
| **check** (`check.yml`) | Every push and pull request | `tools/check-publishable.sh`, `make check` (lint, board tables, boot-args, host tests), 336 Metal plugin host tests, `kernel/verify.sh`, and `kernel/syntax-check.sh` |
| **Build Android installer** (`build-apk.yml`) | Manual, or push to `main` touching the installer | `hakios-installer.apk` (Android SDK 35, build-tools 36.0.0) uploaded to the target release |
| **Build Nabu UEFI** (`build-uefi.yml`) | Manual | `SILICIUM_UEFI.fd`, `BootShim.bin`, `device-tree.dtb`; `loader.efi`; `hakios.xnup` (each of the three can be turned off) |
| **Build iPadOS system image** (`build-system.yml`) | Manual | `hakios.img` (with `venus=2`), `root26-dsu.apfs`, `system27-ipad.apfs.zst` (or split `.part00`/`.part01`), `SHA256SUMS.txt` |

## System image workflow

The workflow installs pinned Darwin cross-toolchains (Theos cctools, iPhoneOS 16.5 SDK, `ipsw`, `ldid`, 7-Zip, clang 19, and clang 23), downloads the official `iPad12,1` (24B119) IPSW from Apple's CDN, and builds XNU, userland dylibs (including `libhakios-venus-vt.dylib`), the `-O2` Metal driver, `root26-dsu.apfs`, `system27-ipad.apfs`, and `hakios.img`. It then verifies that Sileo, TrollStore, ElleKit, and board firmware are present inside the images.

To stay under GitHub's 2 GiB release asset limit, `system27-ipad.apfs` is compressed with `zstd` and split into `system27-ipad.apfs.zst.part00`, `.part01`, … when larger than 2 GB. `SHA256SUMS.txt` lists all assets in order with SHA-256 checksums.

```sh
bash scripts/install-dsu.sh latest
```

Pass a release tag or a local folder containing `SHA256SUMS.txt` and the downloaded assets.

### Workflow inputs

| Input | Default | Meaning |
| --- | --- | --- |
| `wallpaper` | `os` | [First-boot wallpaper](ipados27-wallpaper.md) |
| `bootstrap` | `true` | Include Procursus, Sileo, ElleKit, and TrollStore |
| `identity_seed` | random | 16 hex digits for the device identity in `hakios.img` (reuse one seed per tablet) |
| `release_tag` | `latest` | Target GitHub Release tag (non-`latest` tags are created as pre-releases) |
| `publish` | `true` | Upload built assets to the GitHub Release |
| `inputs_tag` | `build-inputs` | Release tag holding the private board firmware inputs |

## Private inputs

Device firmware cannot be committed to Git, so the system and UEFI workflows fetch it from the `build-inputs` release of the repository running the workflow:

- `nabu-system-inputs.tar.gz`: `novatek_nt36523_k82_fw01.bin`, `fw/` (GPU, DSP, Wi-Fi, Bluetooth, and camera firmware), and optionally `sensors/` and `uefi/` (outputs of `build-uefi.yml`).
- `nabu-uefi-inputs.tar.gz`: `uefi-overlay/` (vendor UEFI drivers) and `device-tree.dtb`.

Keep `build-inputs` private or draft on public repositories. For local builds see the [build guide](building.md) and [UEFI inputs](../arch/arm64/boot/uefi/README.md).
