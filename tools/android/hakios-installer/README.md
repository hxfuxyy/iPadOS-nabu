# HakiOS Installer

The Android app that installs, starts, updates and removes iPadOS on the Xiaomi Pad 5 (`nabu`), next to Android. It needs Android 11 or newer and root. How to use it: [With the app on the tablet](../../../guide/English/install-with-app.md).

## What it reads

`hakios.zip`, made by `get-hakios.sh --package` or `tools/mk-package.py`:

| File | What |
|---|---|
| `hakios.json` | `name`, `version` and the exact `size` of the system in bytes |
| `hakios-boot.img` | the boot image, as `darwin/tools/mk-hakios-img.py` makes it |
| one `.apfs` or `.img` | the system; `.gz` is accepted when `hakios.json` has its unpacked size |

A bare `.apfs` or `.img` is accepted too. The app then asks for `hakios.img` when iPadOS is started for the first time.

## What it does

- **Install:** `gsi_tool install` with the system streamed into it. When Android refuses the size, smaller ones are tried down to 2 GB. When the stream fails, a temporary copy in `/data/local/tmp` is used. An installation that fails is removed.
- **Update:** the extents of `system_gsi` are read from `lp_metadata`, checked, and written in place. `userdata_gsi` is not touched.
- **Start:** off until it has been tried on a tablet (`InstallPolicy.SLOT_START`), the app restarts to fastboot instead. `BootImage` puts the identity of the installed DSU (`dsudata_id`) and the current time into the boot image's arguments. The first start after an installation also gets `hfs_wipe_damaged=1`. The image goes to the boot slot Android does not use and is read back. That slot becomes the next one to start with a single try (`AbSlotBoot`): its attributes, the partition types of every `_a`/`_b` pair on that LUN and the UFS boot LUN (`native/bootlun.c`) change together, as the bootloader's own `set_active` does it. Before that the app compares the firmware of both slots, the boot LUN and the partition types, and changes nothing if they do not fit. The loader makes Android's slot the active one again as soon as it runs. If something cannot be written, the previous table and boot LUN are put back.

Everything the app runs is in its log. It has no network permission.

## Build

JDK 11 or newer, `zip`, `clang` with `lld`, and Android SDK build-tools 36.0.0 with platform android-35. No Gradle and no libraries.

```sh
ANDROID_HOME="$HOME/Android/Sdk" bash tools/android/hakios-installer/build.sh
bash tools/android/hakios-installer/tests/run.sh
```

The result is `out/hakios-installer.apk`, signed with the key in `build/debug.keystore`. The key is made at the first build. An app signed with another key has to be uninstalled before this one can be installed; iPadOS stays.
