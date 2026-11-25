# shellcheck shell=bash
IOS_REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
# shellcheck source=../../kernel/env.sh
source "$IOS_REPO/kernel/env.sh"
[ -x "$XNUDEPS/host/bin/xnu-clang" ] || { echo "the cross compiler is made by kernel/build.sh: build the kernel first" >&2; exit 1; }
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
export IOS OBJ BOARD LDID US SDK
PACSTRIP=$IOS_REPO/arch/arm64/tools/pacstrip
if [ ! -x "$PACSTRIP" ] || [ "$IOS_REPO/arch/arm64/tools/pacstrip.c" -nt "$PACSTRIP" ]; then
	cc -O2 -o "$PACSTRIP" "$IOS_REPO/arch/arm64/tools/pacstrip.c" -lcrypto || { echo "pacstrip did not build (it needs libcrypto)" >&2; exit 1; }
fi
