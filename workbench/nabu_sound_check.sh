#!/bin/bash
# Offline, no kernel assembly/linking; writes only a temporary worktree directory.
# XNU_SRC=... DRIVERKIT=... workbench/nabu_sound_check.sh
set -euo pipefail
cd "$(dirname "$0")/.."
X=${XNU_SRC:?set XNU_SRC to the existing XNU headers}
: "${DRIVERKIT:?set DRIVERKIT to Kernel.framework/Headers/DriverKit}"
W=$(mktemp -d "$PWD/.nabu-sound-check.XXXXXX")
trap 'rm -rf "$W"' EXIT
export ASAN_OPTIONS=detect_leaks=0
python3 tools/boards.py check
python3 -B workbench/boards_test.py
tools/kernel-view.sh "$W/view"
tools/boards.py --devices workbench/devices gen --out "$W/boards"
for name in sound_driver_test audio_device_test; do
 "${CC:-clang}" -std=gnu11 -Wall -Wextra -Wno-unknown-pragmas -Wno-unused-parameter -O1 -pthread \
  -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined \
  -Iworkbench -Iworkbench/fakekernel -I"$W/view/bsd/dev" -I"$W/view/bsd" -I"$W/boards" \
  workbench/fakekernel/fakekernel.c "workbench/$name.c" -o "$W/$name"
 scenarios=$("$W/$name")
 [ -n "$scenarios" ]
 for scenario in $scenarios; do timeout 120 "$W/$name" "$scenario"; done
done
tools/boards.py gen --out "$W/boards"
mkdir -p "$W/gen"
for header in debug.h mach_assert.h mach_ldebug.h mach/clock.h mach/clock_priv.h mach/clock_reply_server.h mach/exc_server.h mach/host_priv.h mach/host_security.h mach/mach_exc_server.h mach/mach_host.h mach/mach_port.h mach/notify_server.h mach/processor.h mach/processor_set.h mach/task.h mach/thread_act.h mach/upl.h mach/vm_map.h san/kasan.h san/kcov_data.h security/_label.h sys/sysproto.h; do
 mkdir -p "$W/gen/$(dirname "$header")"
 : > "$W/gen/$header"
done
ln -s "$DRIVERKIT" "$W/gen/DriverKit"
flags=(--target=arm64-apple-darwin -fsyntax-only -ferror-limit=5 -nostdinc -isystem "$(clang -print-resource-dir)/include" -include "$PWD/kernel/deps/hostinc/xnu_clang_compat.h" -mkernel -DKERNEL -DKERNEL_PRIVATE -DXNU_KERNEL_PRIVATE -DBSD_KERNEL_PRIVATE -DPRIVATE -D__arm64__ -DARM64_BOARD_CONFIG_BCM2837 -DAPPLE -DNeXT -DCONFIG_DTRACE=0 -I"$W/gen" -I"$W/boards" -I"$W/view/bsd" -I"$X/bsd" -I"$X/osfmk" -I"$X/osfmk/libsa" -I"$X/libkern" -I"$X/iokit" -I"$X/pexpert" -I"$X/EXTERNAL_HEADERS" -I"$X/security" -I"$X/san/memory")
for file in bsd/dev/board/adsp.c bsd/dev/board/sound.c bsd/dev/board/board.c; do
 echo "Checking $file"
 clang "${flags[@]}" -Wno-everything -Wformat -Werror=format -std=gnu11 "$W/view/$file"
done
