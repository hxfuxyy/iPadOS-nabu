#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
cd "$REPO"

usage() {
	cat <<'EOF'
Usage: scripts/build-all.sh [OPTIONS]

Unified builder for iPadOS 27 on Xiaomi Pad 5 (nabu).
If no target flag is given, runs --fetch-ipsw --kernel --apfs --boot-img.

Targets:
  --all            Fetch IPSW, build kernel, APFS images, boot image (and APK if SDK exists)
  --fetch-ipsw     Download iPad12,1 24B119 IPSW from Apple CDN if missing
  --kernel         Assemble XNU, embed TOUCH_FW if set, and build kernel
  --apfs           Unpack IPSW, apply pacstrip/fips26, build userland/Metal, root26-dsu.apfs and system27-ipad.apfs
  --boot-img       Build loader.efi and pack build/hakios.img
  --apk            Build tools/android/hakios-installer/out/hakios-installer.apk
  --uefi           Build Mu-Silicium UEFI and BootShim (requires UEFI_INPUTS=/path/to/uefi-overlay)

Options:
  -j, --jobs N     Parallel make jobs (default: nproc)
  -h, --help       Show this help

Environment variables:
  IOS              Working directory for IPSW and extracted Darwin files (default: ../ios27)
  XNU_SRC          Assembled XNU source tree (default: ../xnu-12377-hakios)
  TOUCH_FW         Path to novatek_nt36523_k82_fw01.bin (optional; stubbed if omitted)
  TOOLCHAIN        cctools (default if theos exists) or llvm
  WALLPAPER        Wallpaper selection for mkimage26.py (default: yellow)
  IDENTITY_SEED    16-hex-digit seed for hakios.img (auto-saved in build/nabu-identity)
  UEFI_INPUTS      Local vendor UEFI driver overlay directory (for --uefi)
EOF
}

DO_FETCH=0 DO_KERNEL=0 DO_APFS=0 DO_BOOT=0 DO_APK=0 DO_UEFI=0
JOBS=$(nproc)

if [ $# -eq 0 ]; then
	DO_FETCH=1 DO_KERNEL=1 DO_APFS=1 DO_BOOT=1
fi

while [ $# -gt 0 ]; do
	case "$1" in
	--all) DO_FETCH=1 DO_KERNEL=1 DO_APFS=1 DO_BOOT=1 DO_APK=1 ;;
	--fetch-ipsw) DO_FETCH=1 ;;
	--kernel) DO_KERNEL=1 ;;
	--apfs) DO_APFS=1 ;;
	--boot-img) DO_BOOT=1 ;;
	--apk) DO_APK=1 ;;
	--uefi) DO_UEFI=1 ;;
	-j|--jobs) JOBS=${2:?--jobs needs a number}; shift ;;
	-h|--help) usage; exit 0 ;;
	*) echo "build-all.sh: unknown option: $1" >&2; usage >&2; exit 1 ;;
	esac
	shift
done

export BOARD=nabu
export IOS=${IOS:-$(cd "$REPO/.." && pwd)/ios27}
mkdir -p "$REPO/build" "$IOS"

if [ "$DO_UEFI" -eq 1 ]; then
	: "${UEFI_INPUTS:?Set UEFI_INPUTS to your local Mu-Silicium driver overlay directory}"
	bash "$REPO/arch/arm64/boot/uefi/apply.sh" "$UEFI_INPUTS"
	(
		cd "$REPO/arch/arm64/boot/Mu-Silicium"
		[ -d .venv ] || python3 -m venv .venv
		source .venv/bin/activate
		python3 -m pip install -q -r pip-requirements.txt
		python3 build_uefi.py -d nabu -r RELEASE
		make -B -C BootShim REQUIRES_KERNEL_HEADER=1 FD_BASE=0x9FC00000 FD_SIZE=0x300000 \
			CFLAGS='--target=aarch64-linux-gnu -DPAYLOAD_BASE=0xF0000000'
		mkdir -p "$REPO/firmware/nabu/uefi"
		cp Build/nabuPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd BootShim/BootShim.bin "$REPO/firmware/nabu/uefi/"
	)
fi

if [ "$DO_FETCH" -eq 1 ]; then
	IPSW_PATH=$("$REPO/darwin/tools/fetch-ipsw.sh" "$IOS" | tail -n 1)
	export IPSW_PATH
fi

if [ "$DO_KERNEL" -eq 1 ]; then
	source "$REPO/kernel/env.sh"
	if [ ! -e "$XNU_SRC" ]; then
		"$REPO/kernel/assemble.sh" "$XNU_SRC"
	else
		"$REPO/kernel/assemble.sh" --update "$XNU_SRC"
	fi
	if [ -n "${TOUCH_FW:-}" ]; then
		[ -s "$TOUCH_FW" ] || { echo "build-all.sh: TOUCH_FW not found: $TOUCH_FW" >&2; exit 1; }
		python3 "$REPO/tools/mk-nt36523-fw.py" "$TOUCH_FW" "$XNU_SRC/bsd/dev/board/nt36523_fw.h"
	fi
	"$REPO/kernel/build.sh" "-j$JOBS"
fi

if [ "$DO_APFS" -eq 1 ]; then
	if [ ! -f "$IOS/rootfs/.done" ] || [ ! -s "$IOS/DeviceTree.bin" ]; then
		if [ -n "${IPSW_PATH:-}" ] && [ -f "$IPSW_PATH" ]; then
			"$REPO/darwin/tools/unpack.sh" "$IPSW_PATH" "$IOS"
		else
			"$REPO/darwin/tools/unpack.sh" --fetch "$IOS"
		fi
	fi
	cc -O2 -o "$REPO/arch/arm64/tools/pacstrip" "$REPO/arch/arm64/tools/pacstrip.c" -lcrypto
	"$REPO/arch/arm64/tools/pacstrip" cache "$IOS/dyld-strip" "$IOS"/dyld/dyld_shared_cache_arm64e{,.[0-9]*}
	python3 "$REPO/darwin/tools/fips26.py" "$IOS/dyld-strip" \
		E05C14D4745AA088DBEEEC3C37C0934872C3FC2B009D9856816B3F624CAB637C \
		55F9D1DDDC388A35EEED07734F6BD0310D23E34119D9815DB0CC8F61A08ABABA
	BUILD=24B119 PRODUCT=iPad12,1 bash "$REPO/darwin/userland/inj26.sh"
	bash "$REPO/darwin/userland/metal.sh"
	bash "$REPO/darwin/userland/root26-darwin.sh"
	LAUNCHDAEMONS="$IOS/jobs26" WORK="$IOS/image-tree-ipad" \
		python3 "$REPO/darwin/tools/mkimage26.py" --prune --metal "$REPO/build/system27-ipad.apfs"
fi

if [ "$DO_BOOT" -eq 1 ]; then
	source "$REPO/kernel/env.sh"
	KERNEL_BIN="$XNU_SRC/BUILD/obj/mach.${KERNEL_CONFIG,,}.${MACHINE_CONFIG,,}"
	[ -f "$KERNEL_BIN" ] || { echo "build-all.sh: missing kernel at $KERNEL_BIN (run --kernel first)" >&2; exit 1; }
	[ -f "$IOS/root26-dsu.apfs" ] || { echo "build-all.sh: missing $IOS/root26-dsu.apfs (run --apfs first)" >&2; exit 1; }
	IDENTITY="$IOS/DeviceTree.bin" "$REPO/arch/arm64/boot/build.sh"
	if [ -n "${IDENTITY_SEED:-}" ]; then
		printf '%s\n' "$IDENTITY_SEED" > "$REPO/build/nabu-identity"
	elif [ ! -s "$REPO/build/nabu-identity" ]; then
		openssl rand -hex 8 > "$REPO/build/nabu-identity"
	fi
	python3 "$REPO/darwin/tools/mk-hakios-img.py" \
		--identity "$(cat "$REPO/build/nabu-identity")" \
		--kernel "$KERNEL_BIN" \
		--root "$IOS/root26-dsu.apfs" \
		-o "$REPO/build/hakios.img"
fi

if [ "$DO_APK" -eq 1 ]; then
	bash "$REPO/tools/android/hakios-installer/build.sh"
fi

echo "build-all.sh: finished"
