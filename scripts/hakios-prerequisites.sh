#!/bin/bash
prereq_packages_list() {
	case "$distro" in
		arch)
			pkg_manager=(pacman -S --needed --noconfirm)
			pkg_list=(base-devel clang llvm lld python python-pip meson ninja 7zip android-tools openssl git curl unzip zip zstd nasm acpica dtc cmake cpio libplist)
			;;
		debian)
			pkg_manager=(apt-get install -y)
			pkg_list=(build-essential clang-23 llvm-23 lld-23 gpg python3 python3-venv python3-pip meson ninja-build p7zip-full adb fastboot libssl-dev git curl unzip zip zstd nasm acpica-tools device-tree-compiler cmake flex bison gawk autoconf automake texinfo libuuid1 uuid-dev zlib1g-dev cpio libncurses-dev file)
			;;
		fedora)
			pkg_manager=(dnf install -y)
			pkg_list=(gcc gcc-c++ make clang llvm lld python3 python3-pip meson ninja-build 7zip android-tools openssl-devel git curl unzip zip zstd nasm acpica-tools dtc cmake flex bison gawk autoconf automake texinfo libuuid-devel zlib-devel cpio)
			;;
	esac
}

prereq_absent_packages() {
	local pkg
	case "$distro" in
		arch) pacman -T "${pkg_list[@]}" 2>/dev/null || true ;;
		debian) for pkg in "${pkg_list[@]}"; do dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q 'install ok installed' || printf '%s\n' "$pkg"; done ;;
		fedora) for pkg in "${pkg_list[@]}"; do rpm -q "$pkg" >/dev/null 2>&1 || printf '%s\n' "$pkg"; done ;;
	esac
}

# Ubuntu and Debian have no clang that makes arm64e libraries iPadOS 27 accepts: LLVM's own repository has
prereq_llvm_repository() {
	local codename key
	! apt-cache show clang-23 >/dev/null 2>&1 || return 0
	codename=$(. /etc/os-release && echo "${UBUNTU_CODENAME:-${VERSION_CODENAME:-}}")
	curl -fsSI --max-time 20 "https://apt.llvm.org/$codename/dists/llvm-toolchain-$codename-23/Release" >/dev/null 2>&1 ||
		die "apt.llvm.org has no clang 23 for ${codename:-this system}: use Ubuntu 24.04 or --container"
	command -v gpg >/dev/null || sudo apt-get install -y gpg || return 1
	key=$(mktemp)
	curl -fsSL --retry 3 https://apt.llvm.org/llvm-snapshot.gpg.key -o "$key" || return 1
	[[ $(gpg --batch --show-keys --with-colons "$key" 2>/dev/null | awk -F: '$1 == "fpr" {print $10; exit}') == 6084F3CF814B57C1CF12EFD515CF4D18AF4F7421 ]] ||
		die "the key of apt.llvm.org is not the expected one"
	sudo install -D -m 644 "$key" /etc/apt/keyrings/hakios-llvm.asc
	rm -f "$key"
	echo "deb [signed-by=/etc/apt/keyrings/hakios-llvm.asc] https://apt.llvm.org/$codename/ llvm-toolchain-$codename-23 main" |
		sudo tee /etc/apt/sources.list.d/hakios-llvm.list >/dev/null
	sudo apt-get update
}

prereq_install_packages() {
	local status=0
	((${#pkg_absent[@]})) || return 0
	if [[ $distro == debian ]]; then
		sudo apt-get update
		[[ " ${pkg_absent[*]} " != *" clang-23 "* ]] || prereq_llvm_repository || return 1
	fi
	sudo "${pkg_manager[@]}" "${pkg_absent[@]}" || status=$?
	if ((status)); then
		echo
		echo "Package installation failed. If the errors mention invalid PGP signatures, refresh the keyrings and update the system first:"
		case "$distro" in
			arch) echo "  sudo pacman -Sy archlinux-keyring && sudo pacman -Syu    (CachyOS: also cachyos-keyring)" ;;
			debian) echo "  sudo apt-get update && sudo apt-get upgrade" ;;
			fedora) echo "  sudo dnf upgrade --refresh" ;;
		esac
	fi
	return "$status"
}

prereq_missing_tools() {
	local tool missing=()
	for tool in git curl python3 meson ninja 7z adb fastboot openssl make cc cmake nasm file; do
		command -v "$tool" >/dev/null || missing+=("$tool")
	done
	if [[ $distro == debian && ${HAKIOS_CONTAINER:-0} != 1 ]] && ! compgen -G '/usr/lib/llvm-2[1-9]/bin/clang' >/dev/null; then missing+=(clang-23); fi
	((${#missing[@]} == 0)) || printf '%s\n' "${missing[@]}"
}

prereq_environment() {
	local llvm_dir version v object subtype
	python3 -c 'import sys; assert sys.version_info >= (3,11)' 2>/dev/null || die "Python 3.11+ is required"
	printf '#include <openssl/ssl.h>\n' | cc -E -x c - >/dev/null 2>&1 || die "OpenSSL development headers are required"
	llvm_dir=$(dirname "$(command -v clang-23 || command -v clang-22 || command -v clang-21 || command -v clang-20 || command -v clang-19 || command -v clang)")
	for v in 23 22 21 20 19; do
		if [[ -x /usr/lib/llvm-$v/bin/clang ]]; then
			llvm_dir=/usr/lib/llvm-$v/bin
			break
		fi
	done
	version=$("$llvm_dir/clang" --version | sed -n '1s/.*version \([0-9]*\).*/\1/p')
	[[ $version =~ ^[0-9]+$ && $version -ge 19 ]] || die "clang 19+ is required (found ${version:-none})"
	object=$(mktemp)
	printf 'int x;' | "$llvm_dir/clang" --target=arm64e-apple-ios16.0 -c -x c - -o "$object" 2>/dev/null || true
	subtype=$(od -An -tx1 -j8 -N4 "$object" | tr -d ' \n')
	rm -f "$object"
	[[ $subtype == 02000080 ]] || die "clang $version makes arm64e libraries that iPadOS ignores (the screen restarts in a loop): install clang 23"
	export XNU_CLANG_DIR=$llvm_dir
	mkdir -p "$directory/.hakios/bin"
	export PATH="$directory/.hakios/bin:$llvm_dir:$PATH"
	export THEOS=${THEOS:-$directory/.hakios/theos}
	prereq_clang=$version
}

prereq_fetch_tools() {
	local asset sdk
	if ! command -v ipsw >/dev/null; then
		asset=ipsw_3.1.752_linux_$arch.tar.gz
		[[ $arch != aarch64 ]] || asset=ipsw_3.1.752_linux_arm64.tar.gz
		curl -fL --retry 3 "https://github.com/blacktop/ipsw/releases/download/v3.1.752/$asset" -o .hakios/ipsw.tar.gz
		if [[ $arch == x86_64 ]]; then
			printf '%s  %s\n' aba04831dec476a08354fb317946e8f002d8d05e50eecbfa3a29a146ff34b3de .hakios/ipsw.tar.gz | sha256sum -c
		fi
		tar -xzf .hakios/ipsw.tar.gz -C .hakios/bin ipsw
	fi
	if [[ ! -d $THEOS ]]; then
		git clone --recursive https://github.com/theos/theos.git "$THEOS"
	fi
	if [[ ! -x $THEOS/toolchain/linux/iphone/bin/ld ]]; then
		[[ $arch == x86_64 ]] || { echo "provide native Linux arm64 Theos cctools via THEOS" >&2; return 1; }
		mkdir -p "$THEOS/toolchain"
		curl -fL --retry 3 https://github.com/L1ghtmann/llvm-project/releases/download/test-210562a/iOSToolchain-x86_64.tar.xz -o .hakios/cctools.tar.xz
		tar -xJf .hakios/cctools.tar.xz -C "$THEOS/toolchain"
	fi
	sdk=$THEOS/sdks/iPhoneOS16.5.sdk
	if [[ ! -d $sdk ]]; then
		mkdir -p "$THEOS/sdks"
		curl -fL --retry 3 https://github.com/theos/sdks/releases/download/master-146e41f/iPhoneOS16.5.sdk.tar.xz -o .hakios/sdk.tar.xz
		printf '%s  %s\n' 5e0fd3f01266cce4ce012d4a99b38eb56578fca40d09edc81cd83dee958202fb .hakios/sdk.tar.xz | sha256sum -c
		tar -xJf .hakios/sdk.tar.xz -C "$THEOS/sdks"
	fi
	command -v ldid >/dev/null || [[ -x $THEOS/toolchain/linux/iphone/bin/ldid ]] || { echo "install ldid" >&2; return 1; }
}
