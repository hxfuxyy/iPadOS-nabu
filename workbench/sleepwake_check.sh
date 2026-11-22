#!/bin/bash
# Offline, no kernel assembly/linking; writes only a temporary worktree directory.
# XNU_SRC=... DRIVERKIT=... [IOS_SDK=... XNU_CLANG=...] workbench/sleepwake_check.sh [hall]
set -euo pipefail
cd "$(dirname "$0")/.."
X=${XNU_SRC:?set XNU_SRC to the existing XNU headers}
: "${DRIVERKIT:?set DRIVERKIT to Kernel.framework/Headers/DriverKit}"
W=$(mktemp -d "$PWD/.sleepwake-check.XXXXXX")
trap 'rm -rf "$W"' EXIT
export ASAN_OPTIONS=detect_leaks=0
case ${1:-} in
 "")
  tests=(ktz8866_driver_test backlight_driver_test input_queue_test cpufreq_driver_test buttons_driver_test)
  sources=(bsd/dev/board/backlight.c bsd/dev/board/input.c bsd/dev/board/cpufreq.c
           bsd/dev/board/buttons.c bsd/dev/board/drivers.c iokit/Kernel/MiniIOMobileFramebuffer.cpp)
  python3 workbench/sleepwake_fb_test.py
  ;;
 hall)
  tests=(input_queue_test buttons_driver_test)
  sources=(bsd/dev/board/input.c bsd/dev/board/buttons.c bsd/dev/board/drivers.c)
  ;;
 *) echo "usage: $0 [hall]" >&2; exit 2 ;;
esac
tools/kernel-view.sh "$W/view"
tools/boards.py --devices workbench/devices gen --out "$W/boards"
for name in "${tests[@]}"; do
 cc -std=gnu11 -Wall -Wextra -Wno-unknown-pragmas -Wno-unused-parameter -O1 -pthread \
  -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined \
  -Iworkbench -Iworkbench/fakekernel -I"$W/view/bsd/dev" -I"$W/view/bsd" -I"$W/boards" \
  workbench/fakekernel/fakekernel.c "workbench/$name.c" -o "$W/$name"
 scenarios=$("$W/$name")
 [ -n "$scenarios" ]
 for scenario in $scenarios; do timeout 120 "$W/$name" "$scenario"; done
done
mkdir -p "$W/gen"
for header in debug.h mach_assert.h mach_ldebug.h mach/clock.h mach/clock_priv.h mach/clock_reply_server.h mach/exc_server.h mach/host_priv.h mach/host_security.h mach/mach_exc_server.h mach/mach_host.h mach/mach_port.h mach/notify_server.h mach/processor.h mach/processor_set.h mach/task.h mach/thread_act.h mach/upl.h mach/vm_map.h san/kasan.h san/kcov_data.h security/_label.h sys/sysproto.h; do
 mkdir -p "$W/gen/$(dirname "$header")"
 : > "$W/gen/$header"
done
ln -s "$DRIVERKIT" "$W/gen/DriverKit"
flags=(--target=arm64-apple-darwin -fsyntax-only -ferror-limit=5 -nostdinc -isystem "$(clang -print-resource-dir)/include" -include "$PWD/kernel/deps/hostinc/xnu_clang_compat.h" -mkernel -DKERNEL -DKERNEL_PRIVATE -DXNU_KERNEL_PRIVATE -DBSD_KERNEL_PRIVATE -DPRIVATE -D__arm64__ -DARM64_BOARD_CONFIG_BCM2837 -DAPPLE -DNeXT -DCONFIG_DTRACE=0 -I"$W/gen" -I"$W/boards" -I"$W/view/bsd" -I"$X/bsd" -I"$X/osfmk" -I"$X/osfmk/libsa" -I"$X/libkern" -I"$X/iokit" -I"$X/pexpert" -I"$X/EXTERNAL_HEADERS" -I"$X/security" -I"$X/san/memory")
for file in "${sources[@]}"; do
 lang=(-std=gnu11)
 [[ $file != *.cpp ]] || lang=(-x c++ -std=gnu++20 -fno-exceptions -fno-rtti -fapple-kext)
 echo "Checking $file"
 clang "${flags[@]}" -Wno-everything -Wformat -Werror=format "${lang[@]}" "$W/view/$file"
done

if [ -n "${IOS_SDK:-}" ] && [ -n "${XNU_CLANG:-}" ]; then
 for file in userland/userland/src/inject.c userland/userland/src/inject26.c userland/userland/src/rwtouch.c; do
  echo "Checking $file"
  "$XNU_CLANG" -arch arm64e -isysroot "$IOS_SDK" -mios-version-min=16.0 -fsyntax-only "$file"
 done
else
 echo 'iOS userland syntax checks skipped: set IOS_SDK and XNU_CLANG'
fi
