#!/bin/bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

usage() {
	cat <<'EOF'
Usage: kernel/syntax-check.sh [--from SRC] [--tree DIR] [--driverkit DIR] [--analyze [--why]] [FILE...]
EOF
}
from=() tree='' driverkit='' analyze=0 why=0
while [ $# -gt 0 ]; do
	case "$1" in
	--from) from=(--from "${2:?--from needs a repository}"); shift ;;
	--tree) tree=${2:?--tree needs a directory}; shift ;;
	--driverkit) driverkit=${2:?--driverkit needs a directory}; shift ;;
	--analyze) analyze=1 ;;
	--why) why=1 ;;
	-h|--help) usage; exit 0 ;;
	-*) die "unknown option $1 (see --help)" ;;
	*) break ;;
	esac
	shift
done
command -v clang > /dev/null || die "needs clang"
[ -z "$driverkit" ] || [ -f "$driverkit/OSObject.h" ] ||
	die "$driverkit has no OSObject.h: give the DriverKit directory of Kernel.framework's Headers"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
if [ -n "$tree" ]; then
	"$KERNEL_DIR/assemble.sh" "${from[@]}" --update "$tree" > /dev/null
else
	tree=$work/xnu
	"$KERNEL_DIR/assemble.sh" "${from[@]}" "$tree" > /dev/null
fi
X=$(cd "$tree" && pwd)

gen=$work/gen
for header in debug.h mach_assert.h mach_ldebug.h mach/clock.h mach/clock_priv.h mach/clock_reply_server.h \
	mach/exc_server.h mach/host_priv.h mach/host_security.h mach/mach_exc_server.h mach/mach_host.h \
	mach/mach_port.h mach/notify_server.h mach/processor.h mach/processor_set.h mach/task.h mach/thread_act.h \
	mach/upl.h mach/vm_map.h san/kasan.h san/kcov_data.h security/_label.h sys/sysproto.h; do
	mkdir -p "$gen/$(dirname "$header")"
	: > "$gen/$header"
done
[ -z "$driverkit" ] || ln -s "$(cd "$driverkit" && pwd)" "$gen/DriverKit"
nt36523_stub > "$gen/nt36523_fw.h"
if [ -x "$KERNEL_DIR/../tools/boards.py" ]; then
	"$KERNEL_DIR/../tools/boards.py" gen --out "$gen" > /dev/null
fi

export IPHONEOS_DEPLOYMENT_TARGET=16.5
flags=(--target=arm64-apple-darwin -fsyntax-only -ferror-limit=5 -nostdinc
	-isystem "$(clang -print-resource-dir)/include"
	-include "$KERNEL_DIR/deps/hostinc/xnu_clang_compat.h" -mkernel
	-DKERNEL -DKERNEL_PRIVATE -DXNU_KERNEL_PRIVATE -DBSD_KERNEL_PRIVATE -DPRIVATE -D__arm64__
	-DARM64_BOARD_CONFIG_BCM2837 -DAPPLE -DNeXT -DCONFIG_DTRACE=0
	-I"$gen" -I"$X/bsd" -I"$X/osfmk" -I"$X/osfmk/libsa" -I"$X/libkern" -I"$X/iokit" -I"$X/pexpert"
	-I"$X/EXTERNAL_HEADERS" -I"$X/security" -I"$X/san/memory")

compile() {
	local language=(-std=gnu11)
	case "$1" in *.cpp) language=(-x c++ -std=gnu++20 -fno-exceptions -fno-rtti -fapple-kext) ;; esac
	if [ "$analyze" = 1 ]; then
		(cd "$X" && clang "${flags[@]/-fsyntax-only/--analyze}" -Xanalyzer -analyzer-output=text -w "${language[@]}" "$1" \
			-o /dev/null 2>&1) | grep -E ": warning: $([ "$why" = 1 ] && echo '|: note: ')" | sed "s|^$X/||" |
			grep -F -f "$work/ours" || true
		return 0
	fi
	(cd "$X" && clang "${flags[@]}" -w "${language[@]}" "$1" 2>&1) || return 1
	(cd "$X" && clang "${flags[@]}" -Wno-everything -Wformat -Werror=format "${language[@]}" "$1" 2>&1)
}

skipped() {
	awk -v file="$1" '!/^[[:space:]]*(#|$)/ && $1 == file { found = 1 } END { exit !found }' "$KERNEL_DIR/syntax-check.skip"
}

if [ $# -gt 0 ]; then
	files=("$@")
else
	mapfile -t files < <(overlay_files | cut -f2 | grep -E '\.(c|cpp)$' | sort)
fi

overlay_files | cut -f2 | sed 's|$|:|' > "$work/ours"

mkdir "$work/out"
jobs=$(getconf _NPROCESSORS_ONLN 2> /dev/null || echo 2)
running=0
for i in "${!files[@]}"; do
	[ -f "$X/${files[$i]}" ] || die "${files[$i]} is not a file of the tree (a path as in kernel/overlay)"
	(compile "${files[$i]}" > "$work/out/$i" || echo failed >> "$work/out/$i") &
	running=$((running + 1))
	if [ "$running" -ge "$jobs" ]; then
		wait -n
		running=$((running - 1))
	fi
done
wait

if [ "$analyze" = 1 ]; then
	if [ "$why" = 1 ]; then
		cat "$work"/out/* 2> /dev/null
	fi
	cat "$work"/out/* 2> /dev/null | grep ': warning: ' | sort -u > "$work/found" || true
	[ "$why" = 1 ] || cat "$work/found"
	log "the static analyzer: $(wc -l < "$work/found") findings in HakiOS' files, of ${#files[@]} files (each for a person to judge)"
	exit 0
fi
compiled=0 left_out=0 without_driverkit=0 failed=0
for i in "${!files[@]}"; do
	file=${files[$i]}
	if [ -z "$driverkit" ] && [ "${file%.cpp}" != "$file" ]; then
		without_driverkit=$((without_driverkit + 1))
	elif skipped "$file"; then
		left_out=$((left_out + 1))
		if [ ! -s "$work/out/$i" ]; then
			echo "$file compiles here: take it off kernel/syntax-check.skip" >&2
			failed=$((failed + 1))
		fi
	elif [ -s "$work/out/$i" ]; then
		failed=$((failed + 1))
		grep -E 'error:|^In file included' "$work/out/$i" | head -8 >&2 || true
	else
		compiled=$((compiled + 1))
	fi
done
[ $failed = 0 ] || die "$failed of ${#files[@]} files failed (above)"
more=
[ $without_driverkit = 0 ] || more="; $without_driverkit C++ files not checked (no --driverkit)"
log "ok: $compiled files compile (syntax, types and formats); $left_out need the real build (kernel/syntax-check.skip)$more"
