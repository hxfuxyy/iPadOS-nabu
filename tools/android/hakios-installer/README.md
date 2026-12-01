# HakiOS Installer

A small Java Android app for the Xiaomi Pad 5 (`nabu`), Android 11 or newer,
with Magisk/root. Package: `org.hakios.installer`. It replaces the computer-side
DSU installation step of `darwin/tools/dsu-install.sh`; it does not build HakiOS
or replace the later fastboot step. Pad 5 Pro (`elish`) and other devices are refused.

The app checks `su -c id` with a 15-second timeout and checks
`getprop ro.product.device` before enabling file selection or installation.
Pick a document using Android's system file picker. The app reads and validates
it on a background thread, then shows its name, version and uncompressed size.
The default UI is Ukrainian. English strings are in `res/values-en`.

Supported inputs:

- Raw `.img` or `.apfs`, nonempty and a multiple of 4096 bytes.
- A ZIP containing exactly one `.img` / `.apfs`, or `.img.gz` / `.apfs.gz`,
  plus optional `hakios.json` at the ZIP root. Directory entries are allowed;
  other files and duplicate images/manifests are rejected. Image paths may be nested.
- Gzip uses Java's `GZIPInputStream` and **requires** `hakios.json` with the exact
  uncompressed `size`. A standalone gzip lacks this metadata and is refused.
  XZ is not supported: no external decoder or binary dependency is bundled.

`hakios.json` may contain `name` and `version` strings and an integer `size` in
bytes. It is limited to 64 KiB. The app checks the actual decoded byte count
against `size`, when supplied, before allowing installation. Raw images without
metadata are counted while streaming. This validation adds a full read before
installation, without caching the image in the app's storage. Keep the selected
source accessible and unchanged until installation completes. Size validation is
not an authenticity check; use images from a trusted source.

## Install behavior and writes

The storage step shows available Android space, allocated space from the old DSU
that will be reclaimed, the new system image size, and the Android reserve (at least 5 GiB, or the size of the super partition
when Virtual A/B requires more).
The slider initially selects 16 GiB, or the available maximum if lower. It keeps
the user's choice when recalculating, within the available range of 2 to 512 GiB.
UI sizes labelled GB mean GiB; byte counters and MB/s are explicit.

After confirmation the app reopens the source and checks that the image, minimum
userdata, and Android reserve can fit before removing anything. It then removes
the existing DSU and installs with the chosen userdata size:

```sh
gsi_tool install --no-reboot --gsi-size SIZE --userdata-size BYTES
gsi_tool disable
gsi_tool status
```

The direct path streams the decoded document into gsi_tool through `su`. Both
stdout and stderr are drained concurrently and retained in full; both reader
threads are joined before interpreting the result. A broken stdin pipe is treated
as an early gsi_tool exit, so a late allocation error is still detected. Errors
2 and 3 indicate allocation errors. The app cleans up the partial DSU and
retries at smaller sizes down to 2 GiB.
The current retry and eventual granted size are shown. Exhaustion stops with a
clear failure; it does not fall back to an invalid size.

For other direct-stream failures the app wipes partial DSU content, removes any
stale `/data/local/tmp/hakios.img` with `rm -f`, checks space for an additional
image copy, and streams a fresh temporary image with mode restricted by umask
077. It then sends the file through a pipe to gsi_tool. The app lowers the allocation
if necessary to fit the extra copy, and reuses that copy between size retries. Source read/size errors stop installation instead of using fallback.
The temporary image is deleted on completion, failure, cancellation, or confirmed
removal. No noclobber reservation can block a later attempt.

Cleanup cancels any pending install and removes the DSU through gsid. The
installer checks whether gsid removed it. No physical partition is flashed: only DSU data and the
temporary staging image are written. The app does not alter Android system files.

The progress display names the current phase. Allocation starts indeterminate;
`create userdata N%` records (including carriage-return updates) provide real
allocation percentages. Direct transfer and temporary staging show decoded bytes,
MB/s and ETA. The file-backed install uses gsi_tool system percentages when
available; otherwise it stays indeterminate while gsid writes, rather than
showing the staging copy as a completed installation. Percentages are per phase.
Only successful install, disable and status verification mark the overall task
complete. Details exposes a selectable monospace log of commands and output;
Copy details copies the full log (the onscreen preview shows the last 48,000
characters for responsiveness).

Cancel terminates the active su process and closes the source stream. The worker
then wipes partial DSU content and removes the temporary image, even though the
operation was cancelled. Cleanup failures remain visible. If replacement fails
after removal starts, the app explicitly says the previous image was removed or
partially removed and that no replacement is installed (or no working replacement
was confirmed if cleanup failed). Installation keeps the screen on. Root/status
checks have short timeouts; install commands have a two-hour limit.

Process death, power loss or Android reboot can still interrupt cleanup. Reopen
the app and use the confirmed Remove iPadOS action to remove leftovers. A stale
temporary image no longer prevents fallback. Free-space estimates cannot guarantee
gsid allocation, even with the automatic size reduction.

After success, reboot to fastboot and use a computer:

```sh
fastboot boot hakios.img
```

Android stays as it was; a normal restart brings it back. The app offers a
confirmed `reboot bootloader` button and a confirmed `gsi_tool wipe` button.
It never runs either reboot or removal without the corresponding confirmation.
The app has no network permission and requests no broad storage permission.

## One-time startup without a computer

Nabu's bootloader loads its Android boot image before Android's first-stage
`init` applies any DSU partition mappings. Adding a UEFI file to the DSU can
store it, but cannot make the stock bootloader run it. The HakiOS boot image
already contains BootShim and UEFI. The tested Android kernel
`4.14.336_bk-Kernel_17.0-Panz` has `CONFIG_KEXEC` disabled.
[Android DSU boot order](https://source.android.com/docs/core/ota/dynamic-system-updates#multiple-partition-dsu-in-zip-file)

A separate boot selector would need to default to Android, find a validated
HakiOS boot image, and consume a one-time request before starting BootShim.
The request should be tied to the installed DSU, so a canceled or replaced
installation cannot leave an armed boot. Failure to read or clear the request,
a missing image, or an invalid image should return to Android. Stock A/B slot
activation persists across restarts and is not a one-time selector.
[Android A/B bootloader behavior](https://source.android.com/docs/core/ota/ab/ab_implement#kernel-slot-arguments)

For testing the return path, `darwin/tools/mk-hakios-img.py --reset-on-return`
packs a RAM boot image that starts XNU once and requests a cold reset when XNU
returns. Pass a short `--return-after` budget to ask XNU for an orderly return
while testing. Resident USB diagnostics and USB networking are unavailable in
this mode. The stock Nabu path still uses fastboot to start the image.

A kernel-based alternative would first need a compatible Android kernel with
`kexec`, an ARM64 handoff that preserves the addresses expected by BootShim,
and a shutdown path that releases Android's device state. Test that handoff
with a RAM boot before exposing it in the installer.

Different Android versions and ROMs could share the same installer workflow.
The boot capability would be matched to the device, kernel and bootloader.
The installer would validate the selected boot package against the installed
DSU and show one of the available launch methods: one-time boot through an
installed device-specific selector, a compatible kernel handoff, or fastboot.

A one-time request should be consumed before control passes to HakiOS. The
next normal power-on then takes the Android path. Store the request where the
selector can access it before Android decrypts shared storage. A first Nabu
prototype can keep its image and request in RAM and test BootShim's
decompressed entry and matching device tree. The existing `ANDROID!`
container alone is input for fastboot, so a kernel handoff needs its own
verified format and placement.

## Build without Gradle

Requirements: JDK 11 or newer (`javac`, `keytool`), `zip`, and Android SDK
build-tools **36.0.0** with platform **android-35**. No Gradle, AndroidX, Kotlin,
or downloaded Java dependencies are used.

From the repository root:

```sh
# Defaults to $HOME/Android/Sdk if ANDROID_HOME is unset.
ANDROID_HOME="$HOME/Android/Sdk" tools/android/hakios-installer/build.sh
```

The script runs aapt2 compile/link, `javac --release 11`, d8 (min API 30),
zipalign, and apksigner. It generates a debug keystore on first build in
`build/debug.keystore`, preserves it for future builds, and verifies APK alignment
and signature. The ignored `build/` and `out/` directories contain all generated
files. Output: `out/hakios-installer.apk`. The manifest targets API 35.

This is a debug-signed APK. Install it using Android's package installer and
grant Magisk's root request when opening the app. No device access is needed to build.

## Make a package

With `IOS` pointing at the directory containing `system27-ipad-metal.apfs`, run:

```sh
mkdir -p hakios-package
python3 - "$IOS/system27-ipad-metal.apfs" <<'PY'
import json
import os
import sys
from pathlib import Path
size = os.stat(sys.argv[1]).st_size
assert size > 0 and size % 4096 == 0, 'Image must contain whole 4096-byte blocks'
Path('hakios-package/hakios.json').write_text(json.dumps({
    'name': 'HakiOS', 'version': '27', 'size': size
}) + '\n', encoding='utf-8')
PY
# Start with a new ZIP so an old image cannot remain as an extra member.
rm -f hakios-package/hakios27.zip
zip -0 -j hakios-package/hakios27.zip \
    hakios-package/hakios.json "$IOS/system27-ipad-metal.apfs"
```

ZIP deflate compression is also supported (omit `-0`). Alternatively gzip the
image and package the `.apfs.gz` with the same JSON containing the **original**
size, not the gzip file's size. ZIP's own compression does not require JSON for
a raw image member because the app counts that member's decoded bytes.

Build/signature verification does not test Magisk, gsid, SELinux, cancellation,
space allocation, Android's possible automatic reboot, or booting HakiOS.
These need testing on an actual rooted `nabu`; this app has not been run on a device.
