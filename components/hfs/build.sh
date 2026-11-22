#!/bin/bash
# Object-only build: never assembles, changes, or links the shared XNU tree.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
X=${XNU_SRC:?set XNU_SRC to the existing assembled XNU tree}
OUT=${HFS_OUT:-$ROOT/components/hfs/out}
E=$X/BUILD/obj/EXPORT_HDRS
SDK=${XNU_SDK:-$(dirname "$X")/xnu-deps/MacOSX26.5.sdk}
mkdir -p "$OUT/objects" "$OUT/logs"
flags=(--target=arm64-apple-ios16.5.0 -c -O2 -g -mkernel -ffreestanding -fno-builtin -fno-common -nostdinc
 -isystem "$(clang -print-resource-dir)/include" -include "$ROOT/kernel/deps/hostinc/xnu_clang_compat.h"
 -DXNU_TARGET_OS_IOS -DXNU_PLATFORM_iPhoneOS -DKERNEL -DKERNEL_PRIVATE -DXNU_KERNEL_PRIVATE -DBSD_KERNEL_PRIVATE -DPRIVATE -DAPPLE -DNeXT -D__DARWIN_64_BIT_INO_T=1 -DARM64_BOARD_CONFIG_BCM2837
 -I"$ROOT/components/hfs/core" -I"$ROOT/components/hfs/port"
 -I"$X/BUILD/obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT" -I"$X/bsd" -I"$X/osfmk" -I"$X/libkern" -I"$X/iokit" -I"$X/pexpert" -I"$X/security" -I"$E/bsd" -I"$E/osfmk" -I"$E/libkern" -I"$E/iokit" -I"$E/pexpert" -I"$E/security"
 -I"$X/EXTERNAL_HEADERS" -I"$X/osfmk/libsa"
 -I"$SDK/System/Library/Frameworks/Kernel.framework/Headers"

 -Wno-deprecated-declarations -Wno-unknown-pragmas -Wno-incompatible-pointer-types-discards-qualifiers)
failed=0
objects=()
for src in "$ROOT"/components/hfs/core/*.c "$ROOT"/components/hfs/port/*.c; do
 [ -f "$src" ] || continue
 name=$(basename "$src" .c)
 objects+=("$OUT/objects/$name.o")
 rm -f "$OUT/objects/$name.o"
 echo "CC $name"
 if ! clang "${flags[@]}" "$src" -o "$OUT/objects/$name.o" > "$OUT/logs/$name.log" 2>&1; then
  head -45 "$OUT/logs/$name.log"
  failed=$((failed+1))
 fi
done
[ "$failed" = 0 ] || { echo "$failed translation units failed"; exit 1; }
llvm-ar rcs "$OUT/libhfs.a" "${objects[@]}"
llvm-nm -u "${objects[@]}" | sort -u > "$OUT/undefined.txt"
echo "HFS objects built in $OUT"
