# Booting HakiOS on Nabu

Use an unlocked Xiaomi Pad 5 (`nabu`) with rooted Android and DSU support.
Install the HakiOS system image once using HakiOS Installer. If the DSU is
already installed, keep it and skip installation. For each session, use
**Reboot to fastboot** in the installer and run `fastboot boot hakios.img` from
a computer. A normal restart returns to Android. There is currently no
tablet-only setup that meets that return requirement.

## Nabu boot layout

The saved Android partition listing and XNU device log show the following
layout on the project tablet. Check the actual tablet before drawing conclusions
about another firmware or ROM.

| Partitions | Role |
| --- | --- |
| `abl_a`, `abl_b` | Qualcomm Android Boot Loader copies |
| `boot_a`, `boot_b` | Android slot boot images. The saved listing maps them to `sde14` and `sde37`. |
| `vendor_boot_a/b`, `dtbo_a/b`, `vbmeta_a/b` | Slot-specific vendor boot resources, device tree overlays, and verified boot metadata |
| `super`, `userdata`, `misc` | Android logical partition container, shared data (including the DSU files), and boot/recovery messages |
| `recovery`, `recovery_a/b`, `esp` | Absent from the saved layout |

Nabu recovery can use the Android boot chain, including `vendor_boot` on
AxionAOSP. [AxionAOSP Nabu installation](https://github.com/AxionAOSP/official_devices/blob/main/Wiki/nabu.md)

## Startup options

**Keep the RAM boot.** ABL starts the downloaded Android-format image from
memory. That image carries BootShim, HakiOS's Mu-Silicium firmware, and the
payload. BootShim places the payload in RAM and Mu-Silicium starts
`loader.efi`, which starts XNU. XNU uses the existing DSU storage. Android
applies its own DSU mappings in first-stage init, after ABL has already selected
and loaded the boot image. Placing an EFI file or boot image inside the DSU
does not give ABL a way to execute it. [Android DSU boot sequence](https://source.android.com/docs/core/ota/dynamic-system-updates#multiple-partition-dsu-in-zip-file)

**Flashing an inactive slot risks a soft brick.** `boot_b` is Android's slot
B and can be the running slot or an OTA target. A/B slot activation persists.
ABL can retry the selected slot before falling back, and fallback depends on
the other slot being bootable and marked successful. A hang or rejection may
leave the owner in fastboot or recovery. A reset from HakiOS does not restore
Android slot selection. [Android bootloader slot rules](https://source.android.com/docs/core/architecture/bootloader/updating)

**Downloaded and flashed images have different boot requirements.** The local
`hakios.img` sample uses Android boot header v1. The saved Android `boot_a`
image uses v3. ABL's partition boot can depend on matching vendor boot
resources, DT overlays, and AVB metadata. AVB permits some verification
errors while unlocked, but image parsing and device-specific load requirements
still apply. The successful RAM boot does not establish that this ABL build
can start the same bytes from a partition. [Android Verified Boot](https://android.googlesource.com/platform/external/avb/+/refs/heads/main/README.md#recommended-bootflow)

**Recovery and EFI storage do not supply a stock one-shot entry.** A recovery
request targets Android's configured recovery chain. Reusing `vendor_boot`
could break both Android startup and recovery for that slot. `loader.efi` is
an application for the Mu-Silicium environment in the HakiOS image. A new EFI
partition or a bare EFI file still needs firmware that will load it. Installing
that firmware to an Android slot reintroduces the slot and recovery risks.

## A tablet-only design to validate

Prefer an in-memory handoff from a compatible Android kernel. This avoids
persistent boot selection and gives the next ordinary reset the existing Android
boot path even if HakiOS never starts. The previously tested
`4.14.336_bk-Kernel_17.0-Panz` kernel has `CONFIG_KEXEC` disabled. Root or a
different `CONFIG_KEXEC` result alone cannot establish handoff compatibility.
The Android boot container is input to ABL. A kernel handoff would need to
validate the DSU/image pair, supply the decompressed BootShim and matching FDT
at the required addresses, quiesce Android storage and device state, and
establish a working reset path. Leave boot slots, verified boot metadata, GPT,
and recovery out of that design.

Before enabling a launch action, demonstrate the handoff on the exact target
kernel and firmware with an already recoverable test setup. Exercise a missing
or mismatched DSU, a bad boot package, an early handoff failure, a HakiOS hang,
and a normal HakiOS reboot. In each case verify a normal reset reaches the
same Android slot and Android data, and that recovery still starts. The
existing `--reset-on-return` packer option can test a cold reset after XNU
returns via RAM boot. It cannot start HakiOS from Android or recover an early
hang by itself.

## Owner verification

1. Install the updated installer APK and grant root. Reuse the existing HakiOS
   DSU if present.
2. Open **Check tablet-only boot** and copy the report. On the saved layout
   expect `_a` or `_b`, both boot and vendor boot partitions visible, and
   all three recovery names listed as `not-visible`. An unlocked device
   normally reports AVB state `orange`. Treat `unknown` as missing evidence.
   Verify that opening and copying the report leaves Android running.
3. With the matching `hakios.img` on a computer, perform the usual RAM boot.
   Confirm HakiOS opens the installed system, then restart normally and confirm
   Android returns with the same slot and that the installer still sees the DSU.
