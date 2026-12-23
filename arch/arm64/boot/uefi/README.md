# Nabu UEFI inputs

The boot image packer takes these files from `firmware/nabu/uefi/`. They are in the repository, so a normal build does not need the steps below: they are for changing the UEFI itself.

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

`bash scripts/build-all.sh --uefi` does the same with `UEFI_INPUTS` pointing at the local driver tree. Do not commit the extracted vendor drivers.
