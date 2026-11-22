# HakiOS Installer

A small Java Android app for the Xiaomi Pad 5 (`nabu`), Android 11 or newer,
with Magisk/root. Package: `org.hakios.installer`. It replaces the computer-side
DSU installation step of `darwin/tools/dsu-install.sh`; it does not build HakiOS
or replace the later fastboot step. Pad 5 Pro (`elish`) and other devices are refused.

The app checks `su -c id` with a 15-second timeout and checks
`getprop ro.product.device` before enabling file selection or installation.
Pick a document using Android's system file picker. The app reads and validates
it on a background thread, then shows its name, version and uncompressed size.
The default UI is Ukrainian; English is in `res/values-en`. Completion instructions
are always shown in both languages.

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

After confirmation, the app checks for at least image size + 1 GiB free in `/data`,
wipes an existing DSU when `gsi_tool status` starts with `installed`, and runs:

```sh
gsi_tool install --gsi-size SIZE --userdata-size 2147483648
gsi_tool disable
gsi_tool status
```

The app streams the decoded image into `su -c "gsi_tool install ..."` through
stdin. No image is extracted into the app's files. The persistent image and DSU
userdata are files managed by gsid in Android userdata (normally `/data/gsi/dsu/`);
**no physical partition is flashed**. Existing DSU content is replaced.
The 2 GiB DSU userdata allocation is passed exactly as in the shell script;
actual allocation and storage overhead depend on Android's gsid.

SELinux behavior of the direct app-to-su pipe has not been verified on a tablet.
If direct streaming fails, the app wipes the partial DSU, checks space again,
reserves `/data/local/tmp/hakios.img` without overwriting an existing file, copies
through `su -c "cat > ..."`, then installs through
`cat /data/local/tmp/hakios.img | gsi_tool install ...` and deletes the temporary
file. This fallback temporarily needs another image-sized file. The free-space
check is a minimum; it cannot guarantee enough space for every gsid allocation.
The progress bar counts decoded bytes sent to stdin (during fallback, it counts
the staging copy; gsid's subsequent copy may still be running at 100%).

Cancel kills the active su process, then the worker wipes partial DSU content
and removes its temporary file. Command failures and timeouts are reported;
cleanup failures are reported explicitly. Install commands have a two-hour
limit, status/root checks have shorter limits. The screen stays on during install.
Process death, power loss or an automatic Android reboot can prevent final
cleanup or `gsi_tool disable`; reopen the app to remove a leftover DSU. A
fallback temporary file left by process death may need manual root removal;
the app refuses to overwrite an existing file at that path.

After success, reboot to fastboot and use a computer:

```sh
fastboot boot hakios.img
```

Android stays as it was; a normal restart brings it back. The app offers a
confirmed `reboot bootloader` button and a confirmed `gsi_tool wipe` button.
It never runs either reboot or removal without the corresponding confirmation.
The app has no network permission and requests no broad storage permission.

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
