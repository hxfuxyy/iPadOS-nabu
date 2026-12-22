# Licences and third-party notices

## Our work

- `kernel/overlay/`, `kernel/patches/` and the parts of the kernel's tree kept at the top (`arch/arm64/kernel/`, `arch/arm64/include/`, `arch/arm64/configs/xnu/`, `crypto/`, `fs/`, `security/`; `kernel/lib.sh` lists them) modify and extend Apple's xnu, published under the Apple Public Source
  License 2.0, and are distributed under the same licence (`LICENSES/other/APSL-2.0`).
- `userland/` is HakiOS (hakios-xnu-kernel; the user space has since moved into it) with our changes; it keeps HakiOS's
  licence (`LICENSES/other/APSL-2.0`). So do `arch/arm64/boot/` and `kernel/deps/`, which were HakiOS's `xnuloader/` and
  `xnu-deps/`.
- `components/`: each file keeps the licence of where it came from. What came from `userland/` and `darwin/`
  (the Metal device and its compiler's tests, the camera's capture device, the audio plug-in, the libraries put
  into Darwin's programs) keeps HakiOS's, as above; `components/metal/plugin/` (hakios-metal) and the files with an
  `SPDX-License-Identifier` say their own.
- `tools/`, `workbench/`, `devices/`, `build.config.*` of this repository and the documentation written
  for it: MIT (`LICENSES/preferred/MIT`).

## Files inside the kernel overlay that keep their own licence

- `fs/apfs/libdeflate/` (the tree's `bsd/miscfs/apfs/libdeflate/`), `apfs_deflate.c`: libdeflate, MIT (Eric Biggers; Google LLC)
- `fs/apfs/libzbitmap/`, `apfs_zbitmap.c`: libzbitmap, GPL-2.0+ OR MIT, taken under MIT (Corellium LLC)

## Linux

Our drivers (`bsd/dev/board/*.c`, `BoardGPU.cpp`, ...) name the Linux drivers whose register layouts and bring-up
order they follow (msm/adreno, qcom clocks and PHYs, cs35l41, spi-geni, ...). They are written for xnu, not copied.
The Xiaomi Pad 5 uses the native WCN3990 driver in `drivers/board/`.

The Qualcomm Bluetooth driver follows the EDL wire protocol and register definitions documented by Linux's
`btqca.c` and the SM8150 vendor clock driver. The Darwin H4 bridge is adapted from HakiOS's local Git history
(`aed987e8`). Its interface and HCI quirks credit the HakiOS MediaTek port and the OnePlus Nord 2 port
(`frxncyyy/ios-denniz`, APSL 2.0).

## Excluded from this repository

Firmware and binaries of others are not repository content; `tools/check-publishable.sh` looks for them:
Apple's Darwin files and shaders, Qualcomm/Xiaomi firmware (ADSP, GPU, Wi-Fi, Bluetooth, touch), device trees,
prebuilt UEFI drivers, and the touch firmware header `nt36523_fw.h`
(make it from your own tablet with `tools/mk-nt36523-fw.py`).

The Nabu source snapshot is based on HakiOS xnu-kernel-qcom revision `e468db28`.
Upstream copyright and license notices remain in the sources.

## Local build inputs

This repository distributes open-source project code. Apple software (including
IPSW contents, system images, SDKs and Apple binaries) and proprietary device
firmware are not distributed. Users obtain firmware from their own device or
official Xiaomi ROM and download the IPSW from Apple's public CDN for local
builds. Keep the inputs and derived images private.
