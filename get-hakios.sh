#!/bin/bash
set -euo pipefail

repo=https://github.com/hxfuxyy/iPadOS-nabu.git
directory=${HAKIOS_DIR:-$HOME/hakios}
ref=27.2
firmware=
rom=
serial=${ANDROID_SERIAL:-}
container=0 install=0 clean=0 dry=0 jb=1
usage() {
	cat <<'HELP'
Usage: get-hakios.sh [--dir PATH] [--ref BRANCH_OR_TAG]
       [--firmware-dir PATH | --rom FILE] [--serial SERIAL]
       [--container] [--install] [--clean] [--dry-run] [--no-jb]
Downloads and builds locally. --install replaces the DSU and RAM-boots
the initial data-volume setup image. Back up any existing DSU first.
HELP
}
die() { printf 'Error: %s\n' "$*" >&2; exit 1; }
log() { printf '\n==> %s\n' "$*"; }
while (($#)); do
	case "$1" in
		--dir) directory=${2:?}; shift ;;
		--ref) ref=${2:?}; shift ;;
		--firmware-dir) firmware=$(realpath "${2:?}"); shift ;;
		--rom) rom=$(realpath "${2:?}"); shift ;;
		--serial) serial=${2:?}; shift ;;
		--container) container=1 ;;
		--install) install=1 ;;
		--clean) clean=1 ;;
		--dry-run) dry=1 ;;
		--no-jb) jb=0 ;;
		-h|--help) usage; exit 0 ;;
		*) die "unknown option $1" ;;
	esac
	shift
done
[[ -z $firmware || -z $rom ]] || die "choose one firmware source"
directory=$(realpath -m "$directory")
[[ $directory != / && $directory != "$HOME" ]] || die "choose a dedicated checkout directory"
[[ $ref != -* ]] || die "invalid branch or tag"
arch=$(uname -m)
case "$arch" in x86_64|aarch64) ;; *) die "unsupported architecture $arch";; esac
source /etc/os-release
case "${ID:-} ${ID_LIKE:-}" in
	*arch*) distro=arch ;;
	*debian*|*ubuntu*) distro=debian ;;
	*fedora*) distro=fedora ;;
	*) die "unsupported Linux distribution" ;;
esac
parent=$directory
while [[ ! -d $parent ]]; do parent=$(dirname "$parent"); done
space=$(df -Pk "$parent" | awk 'NR==2 {print $4}')
ram=$(awk '/^MemTotal:/ {print $2}' /proc/meminfo)
log "Host: $distro/$arch, $((space/1024/1024)) GiB free, $((ram/1024/1024)) GiB RAM"
((space >= 40*1024*1024)) || printf 'Warning: allow approximately 40 GiB of disk space.\n' >&2
((ram >= 4*1024*1024)) || printf 'Warning: 4 GiB RAM or more is recommended.\n' >&2
log "Checkout: $directory ($ref)"
if ((dry)); then
	printf 'Plan: verify/install prerequisites; acquire local firmware; fetch verified IPSW; build UEFI, kernel, APFS, loader, boot image; APK if SDK available; output in %s/out.\n' "$directory"
	printf 'Container=%s clean=%s jailbreak=%s install=%s\n' "$container" "$clean" "$jb" "$install"
	exit 0
fi

if ! command -v git >/dev/null; then
	printf 'Install Git with sudo? [y/N] ' >/dev/tty
	read -r answer </dev/tty
	[[ $answer == [yY] ]] || die "Git is required"
	case "$distro" in
		arch) sudo pacman -S --needed git ;;
		debian) sudo apt-get update; sudo apt-get install -y git ;;
		fedora) sudo dnf install -y git ;;
	esac
fi
if [[ ! -d $directory/.git && ! -f $directory/.git ]]; then
	git clone --branch "$ref" --single-branch "$repo" "$directory"
elif [[ ${HAKIOS_CONTAINER:-0} != 1 ]]; then
	[[ $(git -C "$directory" remote get-url origin) == "$repo" ]] || die "checkout origin must be $repo"
	git -C "$directory" fetch origin "$ref"
	git -C "$directory" checkout --detach FETCH_HEAD
fi
cd "$directory"
args=()
((jb)) || args+=(--no-jb)
((clean)) && args+=(--clean)
[[ -z $serial ]] || args+=(--serial "$serial")
if ((container)); then
	engine=$(command -v podman || command -v docker) || die "install Podman or Docker"
	user_namespace=()
	[[ ${engine##*/} != podman ]] || user_namespace+=(--userns=keep-id)
	source scripts/hakios-firmware.sh
	prepare_firmware
	mkdir -p .hakios-home
	firmware=$directory/firmware/nabu
	"$engine" build -t hakios-local - < Containerfile
	"$engine" run --rm "${user_namespace[@]}" --user "$(id -u):$(id -g)" -e HOME=/workspace/.hakios-home -e HAKIOS_CONTAINER=1 \
		-v "$directory:/workspace:Z" -w /workspace hakios-local \
		bash get-hakios.sh --dir /workspace --ref "$ref" --firmware-dir /workspace/firmware/nabu "${args[@]}"
	if ((install)); then
		export IOS=$directory/.hakios/ios XNU_SRC=$directory/.hakios/xnu
		source scripts/hakios-install.sh
		install_dsu
		(cd out && shopt -s nullglob; sha256sum ./*.apfs ./*.img ./*.xnup ./*.apk > SHA256SUMS.txt)
	fi
	exit
fi
source scripts/hakios-prerequisites.sh
setup_prerequisites
export IOS=$directory/.hakios/ios XNU_SRC=$directory/.hakios/xnu
export JB=$jb HAKIOS_LOCAL_BUILD=1
mkdir -p out .hakios
if ((clean)); then
	rm -rf -- .hakios/stages
fi
mkdir -p .hakios/stages
source scripts/hakios-firmware.sh
prepare_firmware
export TOUCH_FW=$directory/firmware/nabu/novatek_nt36523_k82_fw01.bin
export UEFI_INPUTS=$directory/firmware/nabu/uefi-overlay
export TOOLCHAIN=cctools
if [[ -f firmware/nabu/modem/image/modem.mdt ]]; then export NABU_MODEM_FW=1; fi
key=$( { git rev-parse HEAD; printf '%s\n' "$jb"; find firmware/nabu -type f ! -path '*/uefi/SILICIUM_UEFI.fd' ! -path '*/uefi/BootShim.bin' -print0 | sort -z | xargs -0 -r sha256sum; } | sha256sum)
stage() {
	local name=$1 flag=$2; shift 2
	local stamp=.hakios/stages/$name
	if [[ -f $stamp && $(head -n1 "$stamp") == "$key" ]] && tail -n+2 "$stamp" | sha256sum -c --quiet; then
		log "$name (verified, skipping)"
		key=$(sha256sum "$stamp")
		return
	fi
	log "$name"
	rm -f "$stamp"
	bash scripts/build-all.sh "$flag"
	{ printf '%s\n' "$key"; sha256sum "$@"; } > "$stamp.tmp"
	mv "$stamp.tmp" "$stamp"
	key=$(sha256sum "$stamp")
}
if [[ ! -s firmware/nabu/uefi/SILICIUM_UEFI.fd || ! -s firmware/nabu/uefi/BootShim.bin || -d $UEFI_INPUTS ]]; then
	[[ -d $UEFI_INPUTS ]] || die "prepare UEFI inputs using arch/arm64/boot/uefi/README.md"
	stage uefi --uefi firmware/nabu/uefi/{SILICIUM_UEFI.fd,BootShim.bin}
else
	key=$( { printf '%s\n' "$key"; sha256sum firmware/nabu/uefi/{SILICIUM_UEFI.fd,BootShim.bin}; } | sha256sum)
fi
log "IPSW"
IPSW_PATH=$(bash darwin/tools/fetch-ipsw.sh "$IOS" | tail -n1)
export IPSW_PATH
if ((jb)) && [[ ! -x components/tweaks/jb/root/var/jb/usr/bin/uicache ]]; then
	bash components/tweaks/tools/mk-jb.sh
fi
if ((jb)) && [[ ! -s components/tweaks/jb/trollstore/TrollStore.tar ]]; then
	mkdir -p components/tweaks/jb/trollstore
	curl -fL --retry 3 https://github.com/opa334/TrollStore/releases/latest/download/TrollStore.tar -o components/tweaks/jb/trollstore/TrollStore.tar
fi
key=$( { printf '%s\n' "$key"; sha256sum "$IPSW_PATH"; } | sha256sum)
stage kernel --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837"
stage apfs --apfs "$IOS/root26-dsu.apfs" build/system27-ipad.apfs
stage boot --boot-img build/hakios.img build/hakios.xnup arch/arm64/boot/loader.efi
rm -f out/hakios-wipe.img
cp --reflink=auto build/hakios.img build/hakios.xnup build/system27-ipad.apfs "$IOS/root26-dsu.apfs" out/
if [[ -x ${ANDROID_HOME:-$HOME/Android/Sdk}/build-tools/36.0.0/aapt2 ]]; then
	stage apk --apk tools/android/hakios-installer/out/hakios-installer.apk
	cp tools/android/hakios-installer/out/hakios-installer.apk out/
fi
if ((install)); then
	source scripts/hakios-install.sh
	install_dsu
fi
(cd out && shopt -s nullglob; sha256sum ./*.apfs ./*.img ./*.xnup ./*.apk > SHA256SUMS.txt)
log "Local outputs"
ls -lh out
printf 'See guide/English/install.md for installation and keep all generated images private.\n'
