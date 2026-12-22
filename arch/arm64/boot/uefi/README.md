# Nabu UEFI inputs

The boot image packer takes the following local files from `firmware/nabu/uefi/`.

| File | Input |
| --- | --- |
| `SILICIUM_UEFI.fd` | Patched Mu-Silicium release build for `nabu` |
| `BootShim.bin` | Patched BootShim built with Nabu's firmware address and payload address |
| `device-tree.dtb` | The matching Nabu boot DTB from the tablet's stock firmware |

The pinned [Project Silicium](https://github.com/Project-Silicium/Mu-Silicium) revision is in `BASE`. Its Xiaomi `nabuPkg` supplies the EDK2 platform configuration. Follow the upstream platform instructions for the matching UEFI drivers from the tablet's stock firmware. Keep the extracted drivers in a local directory laid out for the Mu-Silicium tree, then apply this repository's loader integration.

```bash
bash arch/arm64/boot/uefi/apply.sh /path/to/local-uefi-input-tree
cd arch/arm64/boot/Mu-Silicium
python3 -m venv .venv
. .venv/bin/activate
pip install -r pip-requirements.txt
python3 build_uefi.py -d nabu -r RELEASE
```

Build the shim from the same Mu-Silicium checkout.

```bash
make -B -C BootShim REQUIRES_KERNEL_HEADER=1 FD_BASE=0x9FC00000 FD_SIZE=0x300000 \
  CFLAGS='--target=aarch64-linux-gnu -DPAYLOAD_BASE=0xF0000000'
```

Copy the generated `BootShim/BootShim.bin`, `Build/nabuPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd` and your Nabu DTB to the packer's input directory. The packer checks the shim against the [board configuration](../../../../devices/nabu/board.dts).

The vendor drivers, resulting UEFI binary and compiled DTB stay on your machine.

The local builder reads the live device tree from rooted Android when available and saves stock XBL inputs under the private work directory. Prepare the driver overlay using the upstream platform instructions and place it at `firmware/nabu/uefi-overlay/` (or provide the complete firmware layout with `--firmware-dir`). The builder invokes the UEFI stage for this overlay.
