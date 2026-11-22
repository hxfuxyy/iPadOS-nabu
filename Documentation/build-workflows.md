# Build workflows

**Build Android installer** runs on GitHub-hosted Linux. It uploads the debug-signed `hakios-installer.apk` as a workflow artifact.

**Build Nabu UEFI** and **Build iPadOS system image** run manually from the default branch on a Linux x64 self-hosted runner labelled `nabu-build`. Configure the repository variable `NABU_BUILD_ROOT` as an absolute local path without spaces. Install the toolchains and dependencies from the [build guide](building.md) and [UEFI guide](../arch/arm64/boot/uefi/README.md) on that runner.

Place these inputs under `$NABU_BUILD_ROOT/inputs/`.

| Workflow | Inputs |
| --- | --- |
| UEFI | `uefi-overlay/` with the local vendor inputs arranged for Mu-Silicium, and `device-tree.dtb` from the tablet |
| iPadOS system | `iPad12,1_27.2_24B119_Restore.ipsw`, `novatek_nt36523_k82_fw01.bin` and the local GPU/DSP firmware directory `fw/` |

The workflows write UEFI files and APFS images into `$NABU_BUILD_ROOT/output/` on the runner. Use those outputs in the [local packing and boot steps](building.md#ipados-system-image-and-boot-image).
