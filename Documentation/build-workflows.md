# Build workflows

The GitHub Actions workflows in `.github/workflows/` run on `ubuntu-24.04` runners. The release workflows
upload their outputs to a GitHub Release (`latest` by default, set with the `release_tag` input).

| Workflow | Trigger | Output |
| --- | --- | --- |
| **check** (`check.yml`) | every push and pull request | Runs `make check` (lint, board tables, boot-argument docs, host tests) and `kernel/verify.sh` |
| **Build Android installer** (`build-apk.yml`) | manual, or a push to `main` touching the installer | `hakios-installer.apk` (Android SDK platform 35, build-tools 36.0.0) |
| **Build Nabu UEFI** (`build-uefi.yml`) | manual | `SILICIUM_UEFI.fd`, `BootShim.bin`, `device-tree.dtb` |
| **Build iPadOS system image** (`build-system.yml`) | manual | `hakios.img`, `hakios-fast.img`, `root26-dsu.apfs`, `system27-ipad.apfs.zst`, `SHA256SUMS.txt` |

## System image workflow

The workflow installs the Darwin cross-toolchains (Theos cctools, the iPhoneOS 16.5 SDK, `ipsw`, `ldid`, 7-Zip,
clang 19 and clang 23, all pinned by version and checksum), downloads the `iPad12,1` (24B119) IPSW from Apple's
CDN, and builds XNU, the userland, the Metal driver, `root26-dsu.apfs`, `system27-ipad.apfs` and the boot images.
It then checks that the packaged apps and firmware are present in the images.

The workflow compresses the system image with `zstd` and splits large archives into
`system27-ipad.apfs.zst.part00`, `.part01`, and subsequent parts to fit GitHub's asset limit.
`SHA256SUMS.txt` lists the image assets in order and records their SHA-256 hashes.
The installer downloads, verifies, and assembles the image using this manifest.

```sh
bash scripts/install-dsu.sh latest
```

Pass the release tag or a local folder containing the manifest and image assets.

`hakios-fast.img` is the same boot image with experimental GPU optimisations enabled; it may show visual
glitches. Use `hakios.img` unless you are testing those options.

Inputs:

| Input | Default | Meaning |
| --- | --- | --- |
| `wallpaper` | `os` | [First-boot wallpaper](ipados27-wallpaper.md) |
| `bootstrap` | `true` | Include Procursus, Sileo, ElleKit and TrollStore |
| `identity_seed` | random | 16 hex digits for the device identity in `hakios.img`; reuse one seed for a tablet |
| `release_tag` | `latest` | Release to upload to; other tags are created as pre-releases |
| `publish` | `true` | Upload the outputs to the release |
| `inputs_tag` | `build-inputs` | Release holding the private board inputs |

## Private inputs

Device firmware cannot be published, so the system and UEFI workflows download it from a release asset of the
repository running the workflow (the `build-inputs` tag by default). To run them in a fork, create that release
and upload:

- `nabu-system-inputs.tar.gz`: `novatek_nt36523_k82_fw01.bin`, `fw/` (GPU, DSP, Wi-Fi, Bluetooth and camera
  firmware) and, optionally, `sensors/` and `uefi/` (the outputs of the UEFI workflow);
- `nabu-uefi-inputs.tar.gz`: `uefi-overlay/` (vendor UEFI drivers) and `device-tree.dtb`.

Keep that release private or draft if your repository is public. For local builds see the
[build guide](building.md) and the [UEFI inputs](../arch/arm64/boot/uefi/README.md).
