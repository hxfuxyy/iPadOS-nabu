# shellcheck shell=bash
IOS_REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
# shellcheck source=../../kernel/env.sh
source "$IOS_REPO/kernel/env.sh"
HAKIOS_STAGE=${HAKIOS_STAGE:-all}
case $HAKIOS_STAGE in all | compile | assemble) ;; *) echo "HAKIOS_STAGE must be all, compile or assemble" >&2; exit 1 ;; esac
export HAKIOS_STAGE
if [ "$HAKIOS_STAGE" != assemble ]; then
	[ -x "$XNUDEPS/host/bin/xnu-clang" ] || { echo "the cross compiler is made by kernel/build.sh: build the kernel first" >&2; exit 1; }
fi
US=$IOS_REPO/userland/userland
HAKIOS=${HAKIOS:-$IOS_REPO}
# shellcheck disable=SC1090
source "$IOS_REPO/${DARWIN_BUILD_CONFIG:-build.config.darwin27}"
OBJ=${OBJ:-$IOS/obj}
LDID=${LDID:-$(command -v ldid || echo "$THEOS/toolchain/linux/iphone/bin/ldid")}
if [ -z "${BOARD+set}" ]; then
	BOARD=$(cd "$IOS_REPO" && python3 -c '
import os, sys
sys.path.insert(0, "tools")
import boards
named = os.environ.get("HAKIOS_BOARD")
found = [n for n, b in boards.load()[1].items() if "uefi" in b]
print(named or (found[0] if len(found) == 1 else ""))')
fi
SDK=$THEOS/sdks/iPhoneOS16.5.sdk
DYN="xnu-clang -arch arm64e -isysroot $SDK -O1 -mios-version-min=16.0"
# Apple Account and the App Store: 1: components/apple-id/iauth; unixnu: the older port alone (components/apple-id/unixnu);
# 0: the STOREFRONT and SIGNIN libraries as before
APPLE_ID=${APPLE_ID:-1}
export IOS OBJ BOARD LDID US SDK APPLE_ID
PACSTRIP=${PACSTRIP:-$IOS_REPO/arch/arm64/tools/pacstrip}
if [ "$HAKIOS_STAGE" = assemble ]; then
	[ -x "$PACSTRIP" ] || { echo "the assemble stage needs a built pacstrip (PACSTRIP)" >&2; exit 1; }
elif [ ! -x "$PACSTRIP" ] || [ "$IOS_REPO/arch/arm64/tools/pacstrip.c" -nt "$PACSTRIP" ]; then
	cc -O2 -o "$PACSTRIP" "$IOS_REPO/arch/arm64/tools/pacstrip.c" -lcrypto || { echo "pacstrip did not build (it needs libcrypto)" >&2; exit 1; }
fi
