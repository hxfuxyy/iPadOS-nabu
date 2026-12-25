# Apple Account and the App Store

**Not tested on the tablet yet.** Apple can lock an account that signs in from unsupported hardware: test with a spare one.

## What to expect

| | |
|---|---|
| Apple Account sign-in, iCloud | The purpose of this port |
| App Store: catalogue, account, downloads | Needs `APPLE_MUSIC_APK` at build time |
| Opening apps from the App Store | No. They are encrypted with FairPlay, which needs Apple's hardware, and this port does not decrypt them |
| Push notifications, iMessage, FaceTime | No. They need a push certificate that this port does not make |

Sileo, TrollStore and unencrypted IPAs work as before.

## How it works

`etc/inject.conf` puts `libhakios-appleauth.dylib` into the account and store daemons. It asks two local servers:
`com.hakios.anisetted` (`127.0.0.1:6969`) for the device headers and `com.hakios.sapd` (`127.0.0.1:8099`) for signatures.
Both live in the system image, the library in the small one: **update both images together**.
Their state is in `/private/var/db/unixnu-auth`, made at the first request.

## Which device Apple sees

- The sign-in itself sends the identity that `unixnu-anisetted` makes at its first request and keeps in
  `/private/var/db/unixnu-auth/adi`. Erasing the data makes the tablet a new device to Apple. Its
  serial number header (`X-Apple-I-SRL-NO`) is `0`; other iCloud requests may carry the system's own, below.
- iPadOS has a serial number, ECID and addresses of its own. The loader makes them from the tablet's chip serial, so they stay the
  same across restarts, updates and builds. `identity=` in the image is used only when the chip serial cannot be read.
- The serial number in Settings > General > About is for display only and is not used for the account.

None of them is a serial number that Apple issued. Do not put a real iPad's here: it belongs to someone's device.

## The App Store's country

Without an account it is the region of Settings > General > Language & Region, or the United States when that has no known store.
For another one write it to `/private/var/db/unixnu-auth/storefront.txt` (`143492-1,29` is Ukraine) and restart. With an account
it is the account's.

## Building

The usual build includes it. The first one downloads apple-auth, Mbed TLS, Unicorn and 12 MB of an OS X 10.9 update from Apple.

- `APPLE_MUSIC_APK=PATH`: your copy of Apple Music for Android, arm64-v8a, an APK, an APKM or a directory of split APKs or
  of `libCoreFP.so` and `libstoreapi.so`; `.hakios/apple-music` by default. Without it App Store requests are not signed. 7.1.0 has
  what `unixnu-sapd` looks for. To take it from an Android device that has it from Google Play:

  ```sh
  mkdir -p ~/apple-music
  adb shell pm path com.apple.android.music | tr -d '\r' | sed 's/^package://' | while read -r f; do adb pull "$f" ~/apple-music/ < /dev/null; done
  ```
- `APPLE_ID=0`: leave all of it out and use the older `STOREFRONT` and `SIGNIN` libraries.

`get-hakios.sh` looks at committed files only: commit, or pass `--clean`, before a build.

## Testing

1. In the boot log, `init: library insertion:` lists `libhakios-appleauth.dylib`.
2. Over SSH, `curl http://127.0.0.1:6969/health` and `curl http://127.0.0.1:8099/health` answer.
3. With Wi-Fi on and the clock right, `curl http://127.0.0.1:6969/` returns headers with `X-Apple-I-MD`.
4. `curl http://127.0.0.1:8099/absinthe-healthz` reports a working signer.
5. The loader prints `identity: serial number`: it is the same after a restart and with another image.
6. Sign in through Settings, restart, and check that the account is still there.
7. Open the App Store, sign in, and download a free app.

If something breaks, create `/private/var/db/unixnu-auth/disable_auth_compat` and restart: the library then does nothing.
