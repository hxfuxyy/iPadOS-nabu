# Build workflows

All workflows run on GitHub-hosted `ubuntu-24.04` runners and upload their outputs both as workflow artifacts (where size permits) and to a GitHub Release (`latest` by default, configurable via `release_tag`).

- **Build Android installer** (`build-apk.yml`): installs Android SDK `platforms;android-35` and `build-tools;36.0.0`, builds `hakios-installer.apk`, and uploads it to Releases.
- **Build Nabu UEFI** (`build-uefi.yml`): fetches `nabu-uefi-inputs.tar.gz` (`uefi-overlay/` + `device-tree.dtb`) from the `build-inputs` release tag, builds `SILICIUM_UEFI.fd` and `BootShim.bin`, and uploads them to Releases.
- **Build iPadOS system image** (`build-system.yml`): installs Darwin cross-toolchains (`Theos` cctools, `iPhoneOS16.5.sdk`, `ipsw`, `ldid`, `7zz`, `clang-19`), fetches `nabu-system-inputs.tar.gz` (`novatek_nt36523_k82_fw01.bin`, `fw/`, optional `uefi/`) from `build-inputs`, downloads the `iPad12,1` (24B119) IPSW from Apple's CDN, builds XNU + userland + Metal + `root26-dsu.apfs` + `system27-ipad.apfs` + `hakios.img`, compresses/splits the system image under the 2 GiB GitHub Release asset limit, and uploads everything with `SHA256SUMS.txt` to Releases.

The system workflow includes Procursus, Sileo, ElleKit and TrollStore by default. Set `bootstrap` to `false` for a system image without these packages. The workflow verifies the packaged apps before compressing the image.

Private vendor blobs stay out of Git branches and live only in the `build-inputs` pre-release of the private repository. For local builds, see the [build guide](building.md) and [UEFI guide](../arch/arm64/boot/uefi/README.md).
