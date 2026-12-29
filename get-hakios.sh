#!/bin/bash
if [ "$(uname -s)" = Darwin ]; then
	for _brew_prefix in /opt/homebrew /usr/local; do
		if [ -d "$_brew_prefix/opt/coreutils/libexec/gnubin" ]; then
			PATH="$_brew_prefix/opt/coreutils/libexec/gnubin:$PATH"
		fi
		if [ -d "$_brew_prefix/opt/gnu-sed/libexec/gnubin" ]; then
			PATH="$_brew_prefix/opt/gnu-sed/libexec/gnubin:$PATH"
		fi
		if [ -d "$_brew_prefix/bin" ]; then
			PATH="$_brew_prefix/bin:$PATH"
		fi
	done
	export PATH
	if [ "${BASH_VERSINFO[0]:-0}" -lt 4 ]; then
		for _brew_bash in /opt/homebrew/bin/bash /usr/local/bin/bash; do
			if [ -x "$_brew_bash" ]; then
				if [ -n "${BASH_SOURCE[0]:-}" ] && [ -f "${BASH_SOURCE[0]}" ]; then
					_self="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/$(basename "${BASH_SOURCE[0]}")"
					exec "$_brew_bash" "$_self" "$@"
				fi
				printf 'macOS ships bash 3.2; pipe into Homebrew bash instead:\n  curl -fsSL https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu/27.2/get-hakios.sh | %s\n' "$_brew_bash" >&2
				exit 1
			fi
		done
		printf 'macOS needs Homebrew bash and GNU tools first (see guide/English/macos.md):\n  brew install bash coreutils gnu-sed diffutils flock\n' >&2
		exit 1
	fi
fi
set -euo pipefail

host_os=$(uname -s)
repo=https://github.com/hxfuxyy/iPadOS-nabu.git
raw=https://raw.githubusercontent.com/hxfuxyy/iPadOS-nabu
directory=${HAKIOS_DIR:-}
ref=27.2
serial=${ANDROID_SERIAL:-}
container=0 install=0 install_only=0 clean=0 dry=0 jb=1 yes=0 apk=0 package=0 face=-1
[[ $host_os != Darwin ]] || container=1
userdata_gib=
method='' recovery='' boot_mode='' partition_backup='' gpt_primary='' gpt_backup='' system_bytes=''
from_recovery=0
chose=0
usage() {
	cat <<'HELP'
Usage: get-hakios.sh [options]

  --dir PATH         checkout and work directory (default ~/hakios)
  --ref REF          branch or tag to build (default 27.2)
  --serial SERIAL    tablet to install to (adb/fastboot serial)
  --install          install on the tablet without asking
  --no-install       only build, do not offer to install
  --install-only     install what out/ already holds, without building
  --method METHOD    dsu (next to Android), dual (own partitions), replace (instead of Android)
                     or app (next to Android, installed by HakiOS Installer on the tablet)
  --package          make out/hakios.zip for HakiOS Installer; nothing is written to the tablet
  --recovery PATH    TWRP/OrangeFox image for nabu, RAM-booted for dual/replace
  --boot MODE        ram (default) or flash (put HakiOS on the inactive boot slot)
  --backup DIR       where the original partition backup is kept for dual/replace
  --from-recovery    resume a dual/replace install from a running recovery
  --gpt-primary PATH saved primary GPT region for a partition dry run
  --gpt-backup PATH  saved secondary GPT region for a partition dry run
  --system-bytes N   system image size for a partition dry run
  --userdata GIB     HakiOS data size on the tablet (asked when not given; default 24)
  --apk              also build the Android installer app
  --container        build inside Podman or Docker
  --face-unlock      unlocking with the front camera (downloads 4.7 GB more from Apple, once)
  --clean            rebuild every stage
  --no-jb            leave out the jailbreak bootstrap
  --yes              install missing system packages without asking
  --dry-run          only run the checks and show the plan
HELP
}
while (($#)); do
	case "$1" in
		--dir) directory=${2:?}; shift ;;
		--ref) ref=${2:?}; shift ;;
		--serial) serial=${2:?}; shift ;;
		--container) container=1 ;;
		--install) install=1 chose=1 ;;
		--no-install) install=-1 chose=1 ;;
		--install-only) install=1 install_only=1 chose=1 ;;
		--method) method=${2:?}; install=1 chose=1; shift ;;
		--recovery) recovery=${2:?}; shift ;;
		--boot) boot_mode=${2:?}; shift ;;
		--backup) partition_backup=${2:?}; shift ;;
		--from-recovery) from_recovery=1 ;;
		--gpt-primary) gpt_primary=${2:?}; shift ;;
		--gpt-backup) gpt_backup=${2:?}; shift ;;
		--system-bytes) system_bytes=${2:?}; shift ;;
		--userdata) userdata_gib=${2:?}; chose=1; shift ;;
		--apk) apk=1 chose=1 ;;
		--package) package=1 install=-1 chose=1 ;;
		--clean) clean=1 ;;
		--dry-run) dry=1 chose=1 ;;
		--no-jb) jb=0 chose=1 ;;
		--face-unlock) face=1 ;;
		--yes) yes=1 ;;
		-h|--help) usage; exit 0 ;;
		*) printf 'unknown option %s\n' "$1" >&2; usage >&2; exit 1 ;;
	esac
	shift
done
[[ $ref != -* && $ref =~ ^[A-Za-z0-9._/-]+$ ]] || { echo "invalid branch or tag" >&2; exit 1; }

here=
if [[ -n ${BASH_SOURCE[0]:-} && -f ${BASH_SOURCE[0]} ]]; then
	here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
fi
if [[ -n $here && -f $here/scripts/hakios-ui.sh ]]; then
	# shellcheck source=scripts/hakios-ui.sh
	source "$here/scripts/hakios-ui.sh"
else
	ui_lib=$(mktemp)
	trap 'rm -f "$ui_lib"' EXIT
	curl -fsSL "$raw/$ref/scripts/hakios-ui.sh" -o "$ui_lib" || { echo "cannot download the installer UI from GitHub" >&2; exit 1; }
	# shellcheck disable=SC1090
	source "$ui_lib"
fi
die() { ui_die "$*"; }
log() { ui_info "$*"; }
first_start=("First start:  2-3 minutes, about one of them black or frozen."
	"              Do not turn the tablet off."
	"Still slow?   bash scripts/logs.sh --check")
app_steps=("On the tablet: open HakiOS Installer and allow root"
	"              choose hakios.zip, press Install, then Start iPadOS")
next_boots() {
	if compgen -G "$directory/.hakios/partition-backups/*/flashed-slot" >/dev/null; then
		printf 'Next boots:   turn the tablet on: HakiOS starts by itself'
	else
		printf 'Next boots:   fastboot boot %s/out/hakios.img' "$directory"
	fi
}
install_summary() {
	if [[ $method == app ]]; then
		ui_summary "Finish on the tablet" "${app_steps[@]}" "Logs          $logs"
	else
		ui_summary "HakiOS is starting on the tablet" "${first_start[@]}" "$(next_boots)" "Logs          $logs"
	fi
}
same_repo() {
	local url
	url=$(git -C "$1" remote get-url origin 2>/dev/null) || return 1
	url=${url%.git}
	url=${url%/}
	case "$url" in
		https://github.com/hxfuxyy/iPadOS-nabu | git@github.com:hxfuxyy/iPadOS-nabu | ssh://git@github.com/hxfuxyy/iPadOS-nabu) return 0 ;;
	esac
	return 1
}

if [[ -z $directory ]]; then
	if [[ -n $here && -e $here/.git ]] && same_repo "$here"; then
		directory=$here
	else
		directory=$HOME/hakios
	fi
fi
if [[ $host_os == Darwin ]]; then
	realpath -m /tmp >/dev/null 2>&1 || die "install GNU tools first: brew install bash coreutils gnu-sed diffutils flock"
fi
directory=$(realpath -m "$directory")
[[ $directory != / && $directory != "$HOME" ]] || die "choose a dedicated checkout directory with --dir"
arch=$(uname -m)
logs=$directory/.hakios/logs

case $method in ''|dsu|dual|replace|app) ;; *) die "choose --method dsu, dual, replace, or app" ;; esac
case $boot_mode in ''|ram|flash) ;; *) die "choose --boot ram or flash" ;; esac
for option in recovery partition_backup gpt_primary gpt_backup; do
	if [[ -n ${!option} ]]; then printf -v "$option" '%s' "$(realpath -m -- "${!option}")"; fi
done
((!from_recovery || install_only)) || die "--from-recovery requires --install-only"
[[ $method != dsu && $method != app ]] || ((!from_recovery)) || die "--from-recovery requires --method dual or replace"

ui_banner
if [[ $method == dual || $method == replace ]] && ((dry || from_recovery)); then
	installer_dir=${here:-$directory}
	# shellcheck source=scripts/hakios-firmware.sh
	source "$installer_dir/scripts/hakios-firmware.sh"
	# shellcheck source=scripts/hakios-partition.sh
	source "$installer_dir/scripts/hakios-partition.sh"
	((dry)) && hp_tool_path=$installer_dir/tools/nabu-gpt.py
	install_partition
	exit
fi
ui_step_total=9

ui_step "Checking this computer"
if [[ $host_os == Darwin ]]; then
	case "$arch" in arm64|x86_64) ui_check ok "Architecture" "$arch (builds in linux/amd64 container)" ;; *) ui_check fail "Architecture" "$arch"; die "unsupported architecture $arch" ;; esac
	distro=macos
	ui_check ok "macOS" "$(sw_vers -productVersion)"
else
	case "$arch" in x86_64|aarch64) ui_check ok "Architecture" "$arch" ;; *) ui_check fail "Architecture" "$arch"; die "unsupported architecture $arch" ;; esac
	# shellcheck disable=SC1091
	source /etc/os-release
	case "${ID:-} ${ID_LIKE:-}" in
		*arch*) distro=arch ;;
		*debian*|*ubuntu*) distro=debian ;;
		*fedora*) distro=fedora ;;
		*) ui_check fail "Linux distribution" "${PRETTY_NAME:-unknown}"; die "supported: Arch, Debian/Ubuntu, Fedora" ;;
	esac
	ui_check ok "Linux distribution" "${PRETTY_NAME:-$distro}"
fi
parent=$directory
while [[ ! -d $parent ]]; do parent=$(dirname "$parent"); done
space=$(df -Pk "$parent" | awk 'NR==2 {print $4}')
space_g=$((space / 1024 / 1024))
if ((space_g >= 50)); then
	ui_check ok "Free disk space" "$space_g GiB on $(df -P "$parent" | awk 'NR==2 {print $6}') (50 GiB needed)"
elif ((space_g >= 30)); then
	ui_check warn "Free disk space" "$space_g GiB: a first build needs about 50 GiB"
else
	ui_check fail "Free disk space" "$space_g GiB: at least 30 GiB needed"
	((dry)) || die "not enough free disk space in $parent"
fi
if [[ $host_os == Darwin ]]; then
	ram=$(sysctl -n hw.memsize)
	ram_g=$(( (ram + 536870912) / 1073741824 ))
	if ((ram_g >= 8)); then ui_check ok "Memory" "$ram_g GiB"; elif ((ram_g >= 4)); then ui_check warn "Memory" "$ram_g GiB: builds will be slow"; else ui_check fail "Memory" "$ram_g GiB"; die "4 GiB RAM or more is required"; fi
	cores=$(sysctl -n hw.ncpu)
	brand=$(sysctl -n machdep.cpu.brand_string 2>/dev/null || true)
	ui_check ok "CPU" "$cores threads${brand:+ · $brand}"
else
	ram=$(awk '/^MemTotal:/ {print $2}' /proc/meminfo)
	ram_g=$(( (ram + 524288) / 1024 / 1024 ))
	if ((ram_g >= 8)); then ui_check ok "Memory" "$ram_g GiB"; elif ((ram_g >= 4)); then ui_check warn "Memory" "$ram_g GiB: builds will be slow"; else ui_check fail "Memory" "$ram_g GiB"; die "4 GiB RAM or more is required"; fi
	cores=$(nproc)
	ui_check ok "CPU" "$cores threads$(grep -m1 'model name' /proc/cpuinfo | sed 's/.*: / · /')"
fi
net_check() {
	local code
	code=$(curl -s -o /dev/null -w '%{http_code}' --max-time 10 -I "$2" 2>/dev/null || true)
	if [[ $code =~ ^[1-5][0-9][0-9]$ ]]; then ui_check ok "$1" "reachable"; else ui_check fail "$1" "no answer from $2"; net_failed=1; fi
}
net_failed=0
net_check "GitHub" https://github.com
net_check "IPSW metadata" https://api.ipsw.me/v4/devices
net_check "Apple CDN" https://updates.cdn-apple.com
((net_failed == 0 || dry)) || die "the build needs internet access to GitHub and Apple's CDN"
if [[ $host_os == Darwin ]]; then
	if command -v docker >/dev/null || command -v podman >/dev/null; then
		ui_check ok "Container engine" "$(command -v docker || command -v podman)"
	else
		ui_check fail "Container engine" "install Docker Desktop or Podman"
		((dry || install_only)) || die "macOS builds require Docker Desktop or Podman (see guide/English/macos.md)"
	fi
else
	if command -v sudo >/dev/null; then ui_check ok "sudo" "available for package installation"; else ui_check warn "sudo" "not found: install packages yourself"; fi
fi
if ((install >= 0)); then
	if command -v adb >/dev/null && command -v fastboot >/dev/null; then
		devices=$(adb devices 2>/dev/null | awk '$2 == "device" {print $1}' | wc -l)
		if ((devices > 0)); then ui_check ok "Tablet (adb)" "$devices device(s) connected"; else ui_check info "Tablet (adb)" "not connected yet: it is only needed at the end"; fi
	elif [[ $host_os == Darwin ]]; then
		ui_check warn "adb/fastboot" "install with: brew install --cask android-platform-tools"
	else
		ui_check warn "adb/fastboot" "will be installed with the packages"
	fi
fi

if ((dry)); then
	ui_summary "Dry run: nothing was changed" \
		"Checkout      $directory ($ref)" \
		"Steps         source, packages, toolchain, firmware, IPSW, kernel, system image, boot image, tablet" \
		"Container     $( ((container)) && echo yes || echo no )    jailbreak: $( ((jb)) && echo yes || echo no )    clean: $( ((clean)) && echo yes || echo no )" \
		"Output        $directory/out"
	exit 0
fi

ui_step "Getting the source"
if ! command -v git >/dev/null; then
	case "$distro" in
		arch) sudo pacman -S --needed --noconfirm git ;;
		debian) sudo apt-get update && sudo apt-get install -y git ;;
		fedora) sudo dnf install -y git ;;
		macos) die "install git with: xcode-select --install" ;;
	esac
fi
mkdir -p "$(dirname "$directory")"
if [[ ! -d $directory/.git && ! -f $directory/.git ]]; then
	ui_run "Cloning" "/tmp/hakios-clone-$$.log" ui_log_percent git clone --progress --branch "$ref" --single-branch "$repo" "$directory"
elif [[ $directory == "$here" ]]; then
	:
elif [[ ${HAKIOS_CONTAINER:-0} != 1 ]]; then
	same_repo "$directory" || die "$directory is another repository; pass --dir with an empty or HakiOS directory"
	ui_run "Updating" "$logs/fetch.log" ui_log_percent git -C "$directory" fetch --progress origin "$ref"
	git -C "$directory" checkout -q --detach FETCH_HEAD
fi
cd "$directory"
mkdir -p "$logs"
ui_check ok "Revision" "$(git log -1 --format='%h %s' | cut -c1-70)"
# shellcheck source=scripts/hakios-firmware.sh
source scripts/hakios-firmware.sh
# shellcheck source=scripts/hakios-install.sh
source scripts/hakios-install.sh
# shellcheck source=scripts/hakios-partition.sh
source scripts/hakios-partition.sh
if [[ $host_os == Darwin ]] && ((install_only)); then
	export IOS=$directory/.hakios/ios XNU_SRC=$directory/.hakios/xnu
	for f in out/system27-ipad.apfs "$IOS/root26-dsu.apfs" build/nabu-identity "$XNU_SRC/BUILD/obj/mach.development.bcm2837"; do
		[[ -e $f ]] || die "nothing built yet ($f missing): run without --install-only first"
	done
	ui_step_no=$((ui_step_total - 1))
	ui_step "Installing on the tablet"
	install_on_tablet
	install_summary
	exit 0
fi
if ((container)); then
	((!apk)) || die "--apk builds outside a container only: tools/android/hakios-installer/build.sh"
	ui_step "Building inside a container"
	if [[ $host_os == Darwin ]]; then
		engine=$(command -v docker || command -v podman) || die "install Docker Desktop or Podman"
		"$engine" info >/dev/null 2>&1 || die "start Docker Desktop or Podman before building on macOS"
		if [[ -s .hakios/jb ]] && ((!chose)); then
			jb=$(cat .hakios/jb)
		elif ((!chose)) && ((!yes)) && ui_can_ask; then
			if ui_ask_yes "Include the jailbreak (Sileo, TrollStore)?"; then jb=1; else jb=0; fi
		fi
		mkdir -p .hakios
		printf '%s\n' "$jb" > .hakios/jb
		args=()
		((jb)) || args+=(--no-jb)
		((face < 1)) || args+=(--face-unlock)
		((clean)) && args+=(--clean)
		((yes)) && args+=(--yes)
		[[ -z $serial ]] || args+=(--serial "$serial")
		prepare_firmware
		# ui_run's background job has no stdin
		ui_run "Container image" "$logs/container.log" "" bash -c 'exec "$1" build --platform linux/amd64 -t hakios-local - < Containerfile' _ "$engine"
		volume=${HAKIOS_DOCKER_VOLUME:-hakios-build-work}
		"$engine" volume create "$volume" >/dev/null
		probe=$("$engine" run --rm --platform linux/amd64 -v "$volume:/work" hakios-local bash -c '
			kib=$(df -Pk /work | awk "NR==2 {print \$4}")
			ram_kib=$(awk "/^MemTotal:/ {print \$2}" /proc/meminfo)
			ipsw=0
			compgen -G "/work/repo/.hakios/ios/*.ipsw" >/dev/null && ipsw=1
			printf "%s %s %s %s\n" "$(uname -m)" "$((kib / 1024 / 1024))" "$(( (ram_kib + 524288) / 1024 / 1024 ))" "$ipsw"
		') || die "cannot run a linux/amd64 container (enable Rosetta in Docker Desktop)"
		read -r c_arch c_free c_ram c_ipsw <<< "$probe"
		[[ $c_arch == x86_64 ]] || die "expected x86_64 inside the container, got $c_arch"
		min_disk=50
		((c_ipsw)) && min_disk=35
		((c_free >= min_disk)) || die "only ${c_free} GiB free in container volume $volume (${min_disk} GiB needed; raise Virtual disk limit in Docker Desktop -> Settings -> Resources)"
		((c_ram >= 4)) || die "only ${c_ram} GiB RAM in container (4 GiB minimum, 8 GiB+ recommended; raise Memory limit in Docker Desktop -> Settings -> Resources)"
		ui_check ok "Container" "linux/amd64, ${c_free} GiB free, ${c_ram} GiB RAM (volume $volume)"
		tty_flags=()
		[[ -t 0 && -t 1 ]] && tty_flags=(-it)
		proxy_flags=()
		for pv in http_proxy https_proxy all_proxy HTTP_PROXY HTTPS_PROXY ALL_PROXY no_proxy NO_PROXY; do
			pval=${!pv:-}
			if [[ -n $pval ]]; then
				pval=${pval//127.0.0.1/host.docker.internal}
				pval=${pval//localhost/host.docker.internal}
				proxy_flags+=(-e "$pv=$pval")
			fi
		done
		"$engine" run --rm "${tty_flags[@]}" "${proxy_flags[@]}" \
			--platform linux/amd64 -e HOME=/work/home -e HAKIOS_CONTAINER=1 \
			-v "$volume:/work" -v "$directory:/host-repo" -w /work hakios-local \
			bash -euo pipefail -c '
				mkdir -p /work/home /work/repo
				git config --global --add safe.directory /work/repo
				git config --global --add safe.directory /host-repo
				host_head=$(git -C /host-repo rev-parse HEAD 2>/dev/null || echo unknown)
				synced_head=$(cat /work/repo/.hakios/.synced-head 2>/dev/null || true)
				if [[ ! -d /work/repo/.git || $host_head != "$synced_head" ]]; then
					tar -C /host-repo --exclude=./out --exclude=./build --exclude=./.hakios --exclude=./arch/arm64/boot/loader.efi -cf - . | tar -C /work/repo -xf -
					mkdir -p /work/repo/.hakios
					printf "%s\n" "$host_head" > /work/repo/.hakios/.synced-head
				fi
				copy_logs() {
					printf "\033[?25h"
					if [[ -d /work/repo/.hakios/logs ]]; then
						mkdir -p /host-repo/.hakios/logs
						cp -a /work/repo/.hakios/logs/. /host-repo/.hakios/logs/ 2>/dev/null || true
					fi
				}
				trap copy_logs EXIT
				cd /work/repo
				bash get-hakios.sh "$@"
				mkdir -p /host-repo/out /host-repo/build /host-repo/.hakios/ios /host-repo/.hakios/xnu/BUILD/obj /host-repo/arch/arm64/boot
				cp -f /work/repo/out/* /host-repo/out/
				cp -f /work/repo/build/nabu-identity /host-repo/build/nabu-identity
				cp -f /work/repo/arch/arm64/boot/loader.efi /host-repo/arch/arm64/boot/loader.efi
				cp -f /work/repo/out/root26-dsu.apfs /host-repo/.hakios/ios/root26-dsu.apfs
				cp -f /work/repo/.hakios/xnu/BUILD/obj/mach.development.bcm2837 /host-repo/.hakios/xnu/BUILD/obj/mach.development.bcm2837
			' _ --dir /work/repo --ref "$ref" --no-install --yes "${args[@]}"
		(cd out && sha256sum -c --quiet SHA256SUMS.txt) || die "built outputs failed SHA256SUMS.txt check"
		export IOS=$directory/.hakios/ios XNU_SRC=$directory/.hakios/xnu
		((!package)) || make_package
		installed=0
		if ((install > 0)); then
			ui_step "Installing on the tablet"
			install_on_tablet && installed=1
		elif ((install == 0)) && ui_can_ask && ((!yes)); then
			if ui_ask_yes "Install HakiOS on the tablet now?"; then
				ui_step "Installing on the tablet"
				install_on_tablet && installed=1
			else
				ui_check info "Install" "skipped; run this script again with --install-only to install"
			fi
		fi
		if ((installed)); then
			install_summary
		else
			ui_summary "iPadOS 27 for Xiaomi Pad 5 is ready" "Output        $directory/out" "Install       bash $directory/get-hakios.sh --install-only" "Logs          $logs"
		fi
		exit 0
	fi
	args=()
	((jb)) || args+=(--no-jb)
	((face < 1)) || args+=(--face-unlock)
	((clean)) && args+=(--clean)
	((yes)) && args+=(--yes)
	[[ -z $serial ]] || args+=(--serial "$serial")
	engine=$(command -v podman || command -v docker) || die "install Podman or Docker"
	user_namespace=()
	[[ ${engine##*/} != podman ]] || user_namespace+=(--userns=keep-id)
	prepare_firmware
	mkdir -p .hakios-home
	ui_run "Container image" "$logs/container.log" "" bash -c 'exec "$1" build -t hakios-local - < Containerfile' _ "$engine"
	tty_flag=()
	[[ -t 1 ]] && tty_flag=(-t)
	"$engine" run --rm "${tty_flag[@]}" "${user_namespace[@]}" --user "$(id -u):$(id -g)" -e HOME=/workspace/.hakios-home -e HAKIOS_CONTAINER=1 \
		-v "$directory:/workspace:Z" -w /workspace hakios-local \
		bash get-hakios.sh --dir /workspace --ref "$ref" --yes "${args[@]}"
	export IOS=$directory/.hakios/ios XNU_SRC=$directory/.hakios/xnu
	((!package)) || make_package
	if ((install > 0)); then
		ui_step "Installing on the tablet"
		install_on_tablet
	fi
	exit
fi
args=()
((jb)) || args+=(--no-jb)
((face < 1)) || args+=(--face-unlock)
((clean)) && args+=(--clean)
((yes)) && args+=(--yes)
[[ -z $serial ]] || args+=(--serial "$serial")

ui_step "Preparing the toolchain"
# shellcheck source=scripts/hakios-prerequisites.sh
source scripts/hakios-prerequisites.sh
prereq_packages_list
mapfile -t missing < <(prereq_missing_tools)
if ((${#missing[@]})) && [[ ${HAKIOS_CONTAINER:-0} != 1 ]]; then
	ui_check warn "Missing tools" "${missing[*]}"
	mapfile -t pkg_absent < <(prereq_absent_packages)
	((${#pkg_absent[@]})) || die "packages are installed but these tools are not on PATH: ${missing[*]}"
	ui_check info "Packages to install" "${pkg_absent[*]}"
	answer=n
	if ((yes)); then answer=y; else
		printf '  %s?%s Install %d %s package(s) with sudo? [Y/n] ' "$c_cyan" "$c_reset" "${#pkg_absent[@]}" "$distro" >/dev/tty
		read -r answer </dev/tty || answer=n
		[[ -z $answer ]] && answer=y
	fi
	[[ $answer == [yY]* ]] || die "install: ${missing[*]}"
	if ui_can_ask; then sudo -v </dev/tty; fi
	ui_run "System packages" "$logs/packages.log" "" prereq_install_packages
	mapfile -t missing < <(prereq_missing_tools)
	((${#missing[@]} == 0)) || die "still missing: ${missing[*]}"
fi
ui_check ok "Build tools" "git, python, meson, ninja, 7z, adb, fastboot, cmake"
prereq_environment
ui_check ok "Compiler" "clang $prereq_clang ($XNU_CLANG_DIR)"
mkdir -p .hakios
ui_run "ipsw, Theos, SDK" "$logs/toolchain.log" ui_log_percent prereq_fetch_tools
ui_check ok "Theos" "$THEOS"

export IOS=$directory/.hakios/ios XNU_SRC=$directory/.hakios/xnu
if ((install_only)); then
	for f in out/system27-ipad.apfs "$IOS/root26-dsu.apfs" build/nabu-identity "$XNU_SRC/BUILD/obj/mach.development.bcm2837"; do
		[[ -e $f ]] || die "nothing built yet ($f missing): run without --install-only first"
	done
	ui_step_no=$((ui_step_total - 1))
	ui_step "Installing on the tablet"
	install_on_tablet
	install_summary
	exit 0
fi
mkdir -p out .hakios/stages "$IOS"
if [[ -s .hakios/jb ]] && ((!chose)); then
	jb=$(cat .hakios/jb)
elif ((!chose)) && ui_can_ask; then
	if ui_ask_yes "Include the jailbreak (Sileo, TrollStore)?"; then jb=1; else jb=0; fi
fi
printf '%s\n' "$jb" > .hakios/jb
((face >= 0)) || face=$(cat .hakios/face-unlock 2>/dev/null || echo 0)
printf '%s\n' "$face" > .hakios/face-unlock
export JB=$jb HAKIOS_LOCAL_BUILD=1
((clean)) && rm -rf -- .hakios/stages && mkdir -p .hakios/stages

ui_step "Checking the device firmware"
prepare_firmware
ui_check ok "Firmware" "$(find firmware/nabu -type f | wc -l) files, $(du -sh firmware/nabu | cut -f1), checksums match"
export TOUCH_FW=$directory/firmware/nabu/novatek_nt36523_k82_fw01.bin
export UEFI_INPUTS=$directory/firmware/nabu/uefi-overlay
export TOOLCHAIN=cctools
if [[ -f firmware/nabu/modem/image/modem.mdt ]]; then export NABU_MODEM_FW=1; fi
source_tree() {
	git ls-tree -r HEAD | grep -vE $'\t(get-hakios\.sh|scripts/hakios-(ui|install|prerequisites|firmware|partition|restore)\.sh|scripts/logs\.sh|darwin/tools/fetch-ipsw\.sh|tools/nabu-gpt\.py|README\.md|NOTICE\.md|guide/|Documentation/|\.github/)'
}
[[ -n ${APPLE_MUSIC_APK:-} || ! -d .hakios/apple-music ]] || export APPLE_MUSIC_APK=$directory/.hakios/apple-music
key=$( { source_tree; printf '%s\n' "$jb" "clang $prereq_clang"; echo "apple-id ${APPLE_ID:-1}"; [[ -z ${APPLE_MUSIC_APK:-} ]] || find "$APPLE_MUSIC_APK" -type f -print0 | sort -z | xargs -0 -r sha256sum; ((!face)) || echo face-unlock; find firmware/nabu -type f ! -path '*/uefi/SILICIUM_UEFI.fd' ! -path '*/uefi/BootShim.bin' -print0 | sort -z | xargs -0 -r sha256sum; } | sha256sum)
key=$( { printf '%s\n' "$key"; sha256sum firmware/nabu/uefi/{SILICIUM_UEFI.fd,BootShim.bin}; } | sha256sum)

stage_lines() {
	local saved=.hakios/stages/$1.lines
	if [[ -s $saved ]]; then cat "$saved"; else printf '%s' "$2"; fi
}
stage() {
	local name=$1 title=$2 expect=$3 flag=$4
	shift 4
	local stamp=.hakios/stages/$name
	if [[ -f $stamp && $(head -n1 "$stamp") == "$key" ]] && tail -n+2 "$stamp" | sha256sum -c --quiet 2>/dev/null; then
		ui_check ok "$title" "up to date, skipped"
		key=$(sha256sum "$stamp")
		return
	fi
	rm -f "$stamp"
	ui_run "$title" "$logs/$name.log" "lines:$(stage_lines "$name" "$expect")" bash scripts/build-all.sh "$flag"
	wc -l < "$logs/$name.log" > ".hakios/stages/$name.lines"
	{ printf '%s\n' "$key"; sha256sum "$@"; } > "$stamp.tmp"
	mv "$stamp.tmp" "$stamp"
	key=$(sha256sum "$stamp")
}

ui_step "Downloading iPadOS 27.2 from Apple"
ipsw_progress() {
	local part size have
	part=$(find "$IOS" -maxdepth 1 -name '*.ipsw.part' -print -quit 2>/dev/null)
	[[ -n $part && -s $part.size ]] || { printf -- '-1'; return; }
	size=$(cat "$part.size")
	have=$(stat -c %s "$part")
	((size > 0)) && printf '%d' $((have * 100 / size)) || printf -- '-1'
}
ui_run "IPSW (Apple CDN)" "$logs/ipsw.log" ipsw_progress bash darwin/tools/fetch-ipsw.sh "$IOS"
IPSW_PATH=$(tail -n1 "$logs/ipsw.log")
[[ -f $IPSW_PATH ]] || die "the IPSW download did not finish"
export IPSW_PATH
ui_check ok "IPSW" "$(basename "$IPSW_PATH"), $(ui_bytes "$(stat -c %s "$IPSW_PATH")"), SHA-1 verified"
if ((jb)); then
	if [[ ! -x components/tweaks/jb/root/var/jb/usr/bin/uicache ]]; then
		ui_run "Jailbreak bootstrap" "$logs/jb.log" "" bash components/tweaks/tools/mk-jb.sh
	fi
	if [[ ! -s components/tweaks/jb/trollstore/TrollStore.tar ]]; then
		mkdir -p components/tweaks/jb/trollstore
		ui_run "TrollStore" "$logs/trollstore.log" ui_log_percent curl -fL --retry 3 https://github.com/opa334/TrollStore/releases/latest/download/TrollStore.tar -o components/tweaks/jb/trollstore/TrollStore.tar
	fi
	ui_check ok "Jailbreak" "Procursus bootstrap, Sileo, TrollStore"
fi
key=$( { printf '%s\n' "$key"; sha256sum "$IPSW_PATH"; } | sha256sum)

if ((face)); then
	ui_run "Face models (Apple CDN)" "$logs/face-models.log" "" bash components/faceunlock/fetch-models.sh "$directory/.hakios/face-models"
	export FACE_MODELS=$directory/.hakios/face-models
	ui_check ok "Front camera unlock" "4 models, checksums match"
fi

ui_step "Building the kernel"
stage kernel "XNU kernel" 9000 --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837"

ui_step "Building the system image"
stage apfs "iPadOS system" 2600 --apfs "$IOS/root26-dsu.apfs" build/system27-ipad.apfs

ui_step "Building the boot image"
stage boot "Boot image" 60 --boot-img build/hakios.img build/hakios.xnup arch/arm64/boot/loader.efi
rm -f out/hakios-wipe.img
cp --reflink=auto build/hakios.img build/hakios.xnup build/system27-ipad.apfs "$IOS/root26-dsu.apfs" out/
if ((apk)); then
	[[ -x ${ANDROID_HOME:-$HOME/Android/Sdk}/build-tools/36.0.0/aapt2 ]] || die "--apk needs Android SDK build-tools 36.0.0 (ANDROID_HOME)"
	stage apk "Installer APK" 40 --apk tools/android/hakios-installer/out/hakios-installer.apk
	cp tools/android/hakios-installer/out/hakios-installer.apk out/
fi

((!package)) || make_package

ui_step "Installing on the tablet"
installed=0
if ((install > 0)); then
	install_on_tablet && installed=1
elif ((install == 0)) && ui_can_ask && ((!yes)); then
	if ui_ask_yes "Install HakiOS on the tablet now?"; then
		install_on_tablet && installed=1
	else
		ui_check info "Install" "skipped; run this script again to install"
	fi
else
	ui_check info "Install" "skipped"
fi
(cd out && shopt -s nullglob; sha256sum ./*.apfs ./*.img ./*.xnup ./*.apk ./*.zip > SHA256SUMS.txt)

lines=()
for f in out/*.img out/*.apfs out/*.xnup out/*.zip out/*.apk; do
	[[ -f $f ]] && lines+=("$(printf '%-28s %10s' "$(basename "$f")" "$(ui_bytes "$(stat -c %s "$f")")")")
done
lines+=("" "Total time    $(ui_time $((SECONDS - ui_started)))    warnings: $ui_warnings" "Logs          $logs")
if ((installed)) && [[ $method == app ]] || ((package)); then
	lines+=("" "${app_steps[@]}")
elif ((installed)); then
	lines+=("" "${first_start[@]}" "$(next_boots)")
else
	lines+=("" "Install:      run bash $directory/get-hakios.sh again: the build is reused")
fi
ui_summary "iPadOS 27 for Xiaomi Pad 5 is ready" "${lines[@]}"
