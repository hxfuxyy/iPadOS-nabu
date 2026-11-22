#!/bin/bash
# Offline host tests and isolated C compilation. Never assembles or links XNU.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
WORK=$(mktemp -d "$ROOT/.dsudata-check.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
python3 tools/boards.py --devices workbench/devices gen --out "$WORK/boards"
tools/kernel-view.sh "$WORK/kernel"
mkdir -p "$WORK/identity"
python3 arch/arm64/boot/mkidentity.py --placeholder > "$WORK/identity/identity.h"
FLAGS=(-std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-unknown-pragmas -O1 -g -pthread
 -Iworkbench -Iworkbench/fakekernel -I"$WORK/kernel/bsd/dev" -I"$WORK/kernel/bsd" -I"$WORK/boards" -Iarch/arm64/boot)
# Compile the actual local HEAD implementation alongside the working-tree code.
# Symbol renaming only: acceptance and selection logic remain HEAD's own.
python3 - "$WORK/dsu_head_reference.h" <<'REF'
import pathlib, re, subprocess, sys
base = 'arch/arm64/boot/src/'
s = subprocess.check_output(['git', 'show', 'HEAD:' + base + 'dsu_extents.c'], text=True)
sha = subprocess.check_output(['git', 'show', 'HEAD:' + base + 'dsu_sha256.c'], text=True)
s = s.replace('#include "dsu_sha256.c"', sha.rstrip())
s = re.sub(r'static efi_status dsu_read[^;]*;', '', s)
s = re.sub(r'^#define (?:DSU_MAX_EXTENTS|LP_GEOMETRY_MAGIC|LP_HEADER_MAGIC).*$', '', s, flags=re.M)
s += subprocess.check_output(['git', 'show', 'HEAD:' + base + 'dsu_legacy.c'], text=True)
s = re.sub(r'\bdsu_([a-z_0-9]+)\b', r'head_dsu_\1', s)
pathlib.Path(sys.argv[1]).write_text(s)
REF
FLAGS+=(-I"$WORK" -DDSU_HEAD_REFERENCE)
export ASAN_OPTIONS=detect_leaks=0
for test in loader_dsu_test ufs_driver_test; do
 "${CC:-cc}" "${FLAGS[@]}" -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie workbench/fakekernel/fakekernel.c "workbench/$test.c" -o "$WORK/$test"
 for scenario in $("$WORK/$test"); do "$WORK/$test" "$scenario"; done
 if [ "$test" = loader_dsu_test ]; then
  expected=$("$WORK/$test" --export-fixture "$WORK/lp_metadata")
  python3 tools/dsudata-lp-id.py "$WORK/lp_metadata" > "$WORK/lp_identity"
  IFS= read -r actual < "$WORK/lp_identity"
  [ "$actual" = "dsudata_id=$expected" ]
  echo "Python/C export identity cross-check: PASS"
  package_id=$("$WORK/$test" --hfs-id)
  python3 workbench/hfs_image.py "$WORK/hfs-package" --bytes 8388608 --dsudata-id "$package_id"
  "$WORK/$test" --hfs-install "$WORK/hfs-package"
  echo "HFSX loader package checks: PASS"
 fi
 if command -v aarch64-linux-gnu-gcc >/dev/null && command -v qemu-aarch64 >/dev/null; then
  aarch64-linux-gnu-gcc -static "${FLAGS[@]}" workbench/fakekernel/fakekernel.c "workbench/$test.c" -o "$WORK/$test.a64"
  for scenario in $(qemu-aarch64 "$WORK/$test.a64"); do qemu-aarch64 "$WORK/$test.a64" "$scenario"; done
 else
  echo "SKIP aarch64/qemu: compiler or emulator unavailable"
 fi
done
clang --target=aarch64-unknown-windows -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar -mgeneral-regs-only -O1 -Wall -Wextra -Werror -Wno-unused-parameter -I"$WORK/boards" -DLOADER_IDENTITY='"'"$WORK/identity/identity.h"'"' -c arch/arm64/boot/loader.c -o "$WORK/loader.obj"
echo "Loader AArch64 C compilation: PASS"
X=${XNU_TREE:-$ROOT/../../xnu-src}
G=$WORK/gen
mkdir -p "$G"
for header in debug.h mach_assert.h mach_ldebug.h mach/clock.h mach/clock_priv.h mach/clock_reply_server.h mach/exc_server.h mach/host_priv.h mach/host_security.h mach/mach_exc_server.h mach/mach_host.h mach/mach_port.h mach/notify_server.h mach/processor.h mach/processor_set.h mach/task.h mach/thread_act.h mach/upl.h mach/vm_map.h san/kasan.h san/kcov_data.h security/_label.h sys/sysproto.h; do
 mkdir -p "$G/$(dirname "$header")"
 : > "$G/$header"
done
clang --target=arm64-apple-darwin -fsyntax-only -ferror-limit=5 -nostdinc -isystem "$(clang -print-resource-dir)/include" -include "$ROOT/kernel/deps/hostinc/xnu_clang_compat.h" -mkernel -DKERNEL -DKERNEL_PRIVATE -DXNU_KERNEL_PRIVATE -DBSD_KERNEL_PRIVATE -DPRIVATE -D__arm64__ -DARM64_BOARD_CONFIG_BCM2837 -DAPPLE -DNeXT -DCONFIG_DTRACE=0 -I"$G" -I"$WORK/boards" -I"$WORK/kernel/bsd" -I"$X/bsd" -I"$X/osfmk" -I"$X/osfmk/libsa" -I"$X/libkern" -I"$X/iokit" -I"$X/pexpert" -I"$X/EXTERNAL_HEADERS" -I"$X/security" -I"$X/san/memory" -std=gnu11 -Wno-everything -Wformat -Werror=format "$ROOT/drivers/board/ufs.c"
echo "Kernel arm64 syntax/types/formats: PASS (headers: $X)"
