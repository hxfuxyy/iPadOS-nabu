#!/bin/bash
set -euo pipefail
RN=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
source "$RN/darwin/userland/env.sh"
mkdir -p "$OBJ"
CC="xnu-clang -arch arm64 -isysroot $SDK -O2 -mios-version-min=16.0"
$CC -fobjc-arc -Wall -Wextra -framework Foundation -larchive -o "$OBJ/trollinstall" "$RN/components/tweaks/trollinstall.m"
"$LDID" -Cadhoc -S"$RN/components/tweaks/trollinstall.entitlements" "$OBJ/trollinstall"
$CC -Wall -Wextra -dynamiclib -install_name /Applications/TrollStore.app/persona.dylib \
    -o "$OBJ/trollstore-persona.dylib" "$RN/components/tweaks/trollstore-persona.c"
"$LDID" -Cadhoc -S "$OBJ/trollstore-persona.dylib"
$CC -fobjc-arc -Wall -Wextra -framework Foundation -o "$OBJ/uicache" "$RN/components/tweaks/uicache.m"
"$LDID" -Cadhoc -S"$RN/components/tweaks/uicache.entitlements" "$OBJ/uicache"
