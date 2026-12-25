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

## Apple Account and the App Store

`components/apple-id/unixnu/` comes from [AppleAuthStore](https://github.com/UniXNU/AppleAuthStore) at `f10880f`, itself based on
[nx789j-hakios-ios26](https://github.com/GIT-LINCC/nx789j-hakios-ios26), under the Mozilla Public License 2.0 (`LICENSE` there; files
with an `SPDX-License-Identifier` say their own). Its FairPlay decryption was left out. Its build fetches apple-auth (MIT), Mbed TLS
(Apache-2.0 OR GPL-2.0-or-later) and Unicorn (GPL-2.0). The files of Apple's it runs are fetched or supplied at build time and are not
part of this repository.

## Linux

Our drivers (`bsd/dev/board/*.c`, `BoardGPU.cpp`, ...) name the Linux drivers whose register layouts and bring-up
order they follow (msm/adreno, qcom clocks and PHYs, cs35l41, spi-geni, ...). They are written for xnu, not copied.
The Xiaomi Pad 5 uses the native WCN3990 driver in `drivers/board/`.

The Qualcomm Bluetooth driver follows the EDL wire protocol and register definitions documented by Linux's
`btqca.c` and the SM8150 vendor clock driver. The Darwin H4 bridge is adapted from HakiOS's local Git history
(`aed987e8`). Its interface and HCI quirks credit the HakiOS MediaTek port and the OnePlus Nord 2 port
(`frxncyyy/ios-denniz`, APSL 2.0).

## ios-hyper

From [ios-hyper](https://github.com/melvincarroz/ios-hyper) (melvincarroz), HakiOS's port to the Xiaomi 17 Pro Max, under
APSL-2.0: `components/power/sb_lowpower.c` (Low Power Mode) and `components/passcode/passcode.m` (the screen lock's passcode,
which follows FakePass by alexia, MIT), `components/storage/storage_sizes.c`
(iPad Storage, found by [iDroid](https://github.com/tiann/iDroid)), `components/bluetooth/sb_bluetooth.c`, `components/photos/photos_save.c` (screen recordings into Photos) and
`components/faceunlock/` (unlocking with the front camera). `drivers/board/thermal.c` takes the sysctl `kern.hakios.low_power` from it.

## Device firmware

`firmware/nabu/` contains the Xiaomi Pad 5's own firmware (Qualcomm GPU, DSP, Wi-Fi and Bluetooth images, the
Novatek touch firmware, the sensor configuration, the stock device tree and the UEFI build for `nabu`). These
files belong to their vendors and are included only so the port can be built; they are not covered by this
repository's licences.

## Excluded from this repository

Apple's software is never repository content: no IPSW, Darwin files, shaders, SDKs or images built from them.
`tools/check-publishable.sh` looks for them. The build downloads the IPSW from Apple's CDN on your machine. Keep the
IPSW and the images built from it private.

The Nabu source snapshot is based on HakiOS xnu-kernel-qcom revision `e468db28`.
Upstream copyright and license notices remain in the sources.
