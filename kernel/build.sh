#!/bin/bash
set -e -o pipefail
source "$(dirname "${BASH_SOURCE[0]}")/env.sh"
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
K=$HAKIOS_KERNEL
BD=$K/deps
JOBS=$(nproc)
log() { echo "build.sh: $*"; }
die() { echo "build.sh: $*" >&2; exit 1; }
link() { [ "$(readlink "$2" 2>/dev/null)" = "$1" ] || ln -sfn "$1" "$2"; }
update() { cat > "$1.new"; if cmp -s "$1.new" "$1"; then rm "$1.new"; else mv "$1.new" "$1"; fi; }

if [ ! -e "$XNU_SRC" ]; then
	"$K/assemble.sh" "$XNU_SRC"
elif git -C "$XNU_SRC" rev-parse -q --verify refs/tags/upstream > /dev/null 2>&1; then
	"$K/assemble.sh" --update "$XNU_SRC"
else
	die "$XNU_SRC is not a tree made by kernel/assemble.sh (one of the old apply.sh, perhaps): move it away or set XNU_SRC"
fi
FW=$XNU_SRC/bsd/dev/board/nt36523_fw.h
if [ ! -f "$FW" ]; then
	log "stub $FW (no NT36523 firmware)"
	nt36523_stub > "$FW"
fi
mkdir -p "$XNUDEPS/boards"
"$HAKIOS/tools/boards.py" gen --out "$XNUDEPS/boards" | sed 's/^/build.sh: boards: /'
update "$XNU_SRC/bsd/dev/board/board_table.h" < "$XNUDEPS/boards/board_table.h"

RD=$DARWIN_RENOIR/xnu-deps
if [ ! -x "$RD/host/bin/migcom" ] || [ ! -x "$RD/host/bin/tcsh" ] || [ ! -d "$RD/libdispatch" ]; then
	RD=$XNUDEPS/stage1
	"$BD/stage1.sh" "$RD"
fi
CCTOOLS=$THEOS/toolchain/linux/iphone/bin
DARWIN_SDK=${DARWIN_SDK:-$THEOS/sdks/iPhoneOS16.5.sdk}
export XNU_CLANG_DIR=${XNU_CLANG_DIR:-/usr/bin}
if [ -z "${TOOLCHAIN:-}" ]; then
	if [ -x "$CCTOOLS/ld" ]; then
		TOOLCHAIN=cctools
	elif [ -x "$XNU_CLANG_DIR/ld64.lld" ]; then
		TOOLCHAIN=llvm
	fi
fi
[ -d "$DARWIN_SDK/usr/include" ] || die "no iPhoneOS16.5.sdk at $DARWIN_SDK (theos' sdks/, or DARWIN_SDK=DIR)"
mkdir -p "$XNUDEPS/host/bin" "$XNUDEPS/build/firehose" "$XNUDEPS/build/pthread" "$XNUDEPS/sdk/Platforms/iPhoneOS.platform"
cd "$XNUDEPS"
for d in AvailabilityVersions libdispatch libpthread MacOSX13.3.sdk; do link "$RD/$d" $d; done
link "$BD/hostinc" hostinc
[ -L iig-impl ] && rm iig-impl
mkdir -p iig-impl
for f in "$BD"/iig-impl/* "$K"/iig-impl/*; do link "$f" "iig-impl/$(basename "$f")"; done
for t in mig migcom tcsh unifdef unzbm; do link "$RD/host/bin/$t" host/bin/$t; done
GAWK=$(command -v gawk) || die "GNU awk (gawk) is needed: the kernel's syscall table is generated with it"
link "$GAWK" host/bin/awk
link tcsh host/bin/csh
for t in codesign install plutil sw_vers xcrun; do link "$BD/host/bin/$t" host/bin/$t; done
chmod +x "$K/host/xnu-clang" "$K/host/iig"
link "$K/host/iig" host/bin/iig
link "$K/host/xnu-clang" host/bin/xnu-clang
link xnu-clang host/bin/xnu-clang++
MACOS26=MacOSX26.5.sdk
if [ ! -d $MACOS26/System/Library/Frameworks/Kernel.framework/Headers/DriverKit ]; then
	log "downloading the macOS 26.5 SDK for its DriverKit headers"
	U=https://github.com/socheatsok78/macos-sdks/releases/download/rolling/$MACOS26.tar.xz
	curl -L --fail --retry 3 -s -o macos26.tar.xz $U || die "download failed: $U"
	echo "e3dfe99521e8587b1eb820c5d8e21fa3721e629c8fe61e9ea4a89315ae249190  macos26.tar.xz" | sha256sum -c --quiet ||
		die "$U: unexpected checksum"
	tar -xJf macos26.tar.xz --wildcards "*$MACOS26/System/Library/Frameworks/Kernel.framework*" || die "cannot unpack $U"
	rm -f macos26.tar.xz
fi
case ${TOOLCHAIN:-} in
cctools)
	[ -x "$CCTOOLS/ld" ] || die "TOOLCHAIN=cctools: no theos toolchain in $THEOS"
	for t in nm otool strip lipo libtool nmedit ctf_insert codesign_allocate install_name_tool; do
		link "$CCTOOLS/$t" host/bin/$t
	done
	link "$CCTOOLS/ld" host/bin/ld64
	;;
llvm)
	[ -x "$XNU_CLANG_DIR/ld64.lld" ] || die "TOOLCHAIN=llvm: no ld64.lld in $XNU_CLANG_DIR (XNU_CLANG_DIR=DIR)"
	log "Mach-O tools: LLVM's, in $XNU_CLANG_DIR"
	log "  (ld64.lld does not implement -image_base, -segaddr and -segment_order: the kernel shows that everything"
	log "   compiles and links, but it is not laid out as cctools' ld64 lays it out. Do not boot it.)"
	for t in nm otool strip lipo install-name-tool; do
		[ -x "$XNU_CLANG_DIR/llvm-$t" ] || die "TOOLCHAIN=llvm: no llvm-$t in $XNU_CLANG_DIR"
		link "$XNU_CLANG_DIR/llvm-$t" "host/bin/${t//-/_}"
	done
	link "$K/host/llvm/libtool" host/bin/libtool
	link "$K/host/llvm/ld" host/bin/ld64
	for t in nmedit ctf_insert codesign_allocate; do link "$K/host/llvm/unused" host/bin/$t; done
	;;
*)
	die "no Mach-O linker: theos' toolchain in $THEOS, or LLVM's (ld64.lld) in XNU_CLANG_DIR; see Documentation/building.md"
	;;
esac
if [ ! -d "$XNU_SDK_PATH/usr/include" ]; then
	log "making the SDK: links to $DARWIN_SDK"
	rm -rf "$XNU_SDK_PATH"
	cp -rs "$(cd "$DARWIN_SDK" && pwd)" "$XNU_SDK_PATH"
fi
SL=$XNU_SDK_PATH/usr/local
mkdir -p $SL/include/kernel/os $SL/include/os $SL/lib/kernel $SL/libexec
update $SL/libexec/availability.pl < AvailabilityVersions/availability.pl
chmod +x $SL/libexec/availability.pl
{ host/bin/unifdef -DOS_FIREHOSE_SPI=1 -DKERNEL=1 libdispatch/os/firehose_buffer_private.h || [ $? -eq 1 ]; } |
	update $SL/include/kernel/os/firehose_buffer_private.h
update $SL/include/kernel/os/firehose_types.defs < libdispatch/src/firehose/firehose_types.defs

OBJECT=mach.${KERNEL_CONFIG,,}.${MACHINE_CONFIG,,}
xnumake() {
	(cd "$XNU_SRC" && make DEFAULT_TARGET=build SDKROOT=iphoneos ARCH_CONFIGS="$ARCH_CONFIG" MACHINE_CONFIGS="$MACHINE_CONFIG" \
		KERNEL_CONFIGS="$KERNEL_CONFIG" ARCH_STRING_FOR_CURRENT_MACHINE_CONFIG=$XNU_ARCH RC_DARWIN_KERNEL_VERSION=${UPSTREAM_TAG#xnu-} \
		BUILD_WERROR="$BUILD_WERROR" BUILD_LTO="$BUILD_LTO" DO_CTFMERGE=0 BUILD_DSYM=0 PLUTIL=plutil \
		HOST_CC="clang -include $XNUDEPS/hostinc/hostcompat.h -I$XNUDEPS/hostinc -Wno-unused-command-line-argument -Wno-error=implicit-function-declaration" \
		HOST_FLEX=flex HOST_BISON=bison HOST_GM4=m4 CC=xnu-clang CXX=xnu-clang++ LOGCOLORS=n "$@")
}

if [ -f "$XNU_SRC/BUILD/obj/hakios-arch" ] && [ "$(cat "$XNU_SRC/BUILD/obj/hakios-arch")" != "$XNU_ARCH" ]; then
	log "architecture changed: discarding BUILD/obj"
	rm -rf "$XNU_SRC/BUILD/obj"
fi
mkdir -p "$XNU_SRC/BUILD/obj" && echo "$XNU_ARCH" > "$XNU_SRC/BUILD/obj/hakios-arch"

LIB=$SL/lib/kernel
want="$XNU_SRC $XNU_ARCH"
if [ ! -f $LIB/libfirehose_kernel.a ] || [ ! -f $LIB/libpthread_kext.a ] || [ "$(cat $LIB/.for 2>/dev/null)" != "$want" ]; then
	rm -f $LIB/libfirehose_kernel.a $LIB/libpthread_kext.a $LIB/.for
	log "exporting the kernel's headers"
	xnumake -j$JOBS exporthdrs > "$XNUDEPS/exporthdrs.log" 2>&1 || die "exporthdrs failed, see $XNUDEPS/exporthdrs.log"
	E=$XNU_SRC/BUILD/obj/EXPORT_HDRS
	[ -d $E/osfmk ] || die "no exported headers in $E"
	log "building libfirehose_kernel.a"
	xnu-clang -arch $XNU_ARCH -c -Os -mkernel -nostdinc -fno-builtin \
		-DKERNEL=1 -DKERNEL_PRIVATE=1 -DPRIVATE=1 -D__DARWIN_64_BIT_INO_T=1 \
		-DDISPATCH_USE_DTRACE=0 -DOS_ATOMIC_CONFIG_MEMORY_ORDER_DEPENDENCY=1 \
		-DOS_ATOMIC_CONFIG_STARVATION_FREE_ONLY=0 -DOS_FIREHOSE_SPI=1 -DARM64_BOARD_CONFIG_BCM2837 \
		-Ilibdispatch -Ilibdispatch/src -Ilibdispatch/src/firehose \
		-I$E/osfmk -I$E/bsd -I$E/libkern -I$E/pexpert -I$E/iokit -I$E/security \
		-I$XNU_SRC/libkern/firehose -I$E/libkern/os -I$XNU_SRC/EXTERNAL_HEADERS -I$SL/include/kernel -I$BD/build/pthread/inc \
		-o build/firehose/firehose_buffer.o libdispatch/src/firehose/firehose_buffer.c
	libtool -static -o $LIB/libfirehose_kernel.a build/firehose/firehose_buffer.o
	log "building libpthread_kext.a"
	P=$XNUDEPS/libpthread
	for f in kern_init kern_support kern_synch; do
		xnu-clang -arch $XNU_ARCH -c -Os -mkernel -nostdinc -fno-builtin -fno-common -Wno-int-conversion \
			-DKERNEL=1 -DKERNEL_PRIVATE=1 -DPRIVATE=1 -D__PTHREAD_EXPOSE_INTERNALS__=1 -Dpthread_kern=pthread_kext_kern \
			-Dcurrent_uthread=pthread_kext_current_uthread -D__DARWIN_64_BIT_INO_T=1 -DARM64_BOARD_CONFIG_BCM2837 \
			-I$BD/build/pthread/inc -I$P -I$E/osfmk -I$E/bsd -I$E/libkern -I$E/pexpert -I$E/iokit -I$E/security \
			-I$XNU_SRC/EXTERNAL_HEADERS -I$P/include -I$P/private -o build/pthread/pthread_$f.o $P/kern/$f.c
	done
	libtool -static -o $LIB/libpthread_kext.a build/pthread/pthread_kern_init.o build/pthread/pthread_kern_support.o \
		build/pthread/pthread_kern_synch.o
	echo "$want" > $LIB/.for
fi

cd "$XNU_SRC"
[ $# -gt 0 ] || set -- -j$JOBS
xnumake "$@" 2>&1 | tee "$XNUDEPS/build.log"
if [ "${XNU_WARNINGS:-0}" = 1 ]; then
	ours=$(cd "$K/overlay" && find . -type f -name '*.[ch]*' | sed "s|^\./|$XNU_SRC/|")
	grep -F -f <(printf '%s:\n' $ours) "$XNUDEPS/build.log" | grep ': warning: ' | sort -u > "$XNUDEPS/warnings-ours.txt" || true
	if [ -s "$XNUDEPS/warnings-ours.txt" ]; then
		log "warnings in HakiOS' files ($(wc -l < "$XNUDEPS/warnings-ours.txt")):"
		sed "s|^$XNU_SRC/|  |" "$XNUDEPS/warnings-ours.txt"
	else
		log "no warning in HakiOS' files (of those this build compiled)"
	fi
fi
KF=$XNU_SRC/BUILD/obj/$OBJECT
[ -f "$KF" ] || die "no $KF"
log "kernel: $KF ($(stat -L -c %s "$KF") bytes), linked with $TOOLCHAIN's tools"
