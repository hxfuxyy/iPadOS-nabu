# Apple Account, iCloud and the App Store

From [AppleAuthStore](https://github.com/UniXNU/AppleAuthStore) at `f10880f`. [How it works, building and testing](../../../Documentation/apple-id.md).

- `compat/`: `libhakios-appleauth.dylib`, inserted into Apple's account and store daemons
- `anisetted/`: `unixnu-anisetted`, the device headers of a sign-in, on `127.0.0.1:6969`
- `sapd/`: `unixnu-sapd`, request signatures, on `127.0.0.1:8099`
- `shim/`: the part of `<xpc/xpc.h>` that Theos' SDK lacks
- `build.sh`: builds all of it on Linux

## Differences from upstream

- FairPlay decryption is left out: `fpdec.c`, `kernel-pager/`, the `/v1/fairplay/*` and enrollment endpoints, and the `installd`
  hooks that decrypted apps and accepted failed licence checks.
- The Mac relay and the push certificate scripts are left out.
- iPadOS 18.6.2: a hook for `-[AAURLSessionContext _additionalAbsintheHeadersForData:completion:]`, which has no flow ID there.
- iPadOS 27.2: a hook for `ams_addCookiesForAccount:…:excludeAccountIdentifierCookies:`, which has one argument more.
- A daemon that may not read `anisette_url.txt` uses the default address.
- The App Store opens in the country of Settings > General > Language & Region, not in China's, until somebody signs in.
- The App Store's `.heic` pictures are asked for as PNG or WebP (as [ios-hyper](https://github.com/melvincarroz/ios-hyper) does).
- `kern.exec_inject` inserts the library, so upstream's kernel patches are not needed.
