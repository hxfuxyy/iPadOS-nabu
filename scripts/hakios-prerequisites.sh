#!/bin/bash
setup_prerequisites() {
	local packages=() manager=() llvm_dir tool version sdk answer
	case "$distro" in
		arch)
			manager=(pacman -S --needed --noconfirm)
			packages=(base-devel clang llvm lld python python-pip meson ninja 7zip android-tools openssl git curl unzip zip zstd nasm acpica dtc cmake cpio libplist)
			;;
		debian)
			manager=(apt-get install -y)
			packages=(build-essential clang-19 llvm-19 lld-19 python3 python3-venv python3-pip meson ninja-build p7zip-full adb fastboot libssl-dev git curl unzip zip zstd nasm acpica-tools device-tree-compiler cmake flex bison gawk autoconf automake texinfo libuuid1 uuid-dev zlib1g-dev cpio)
			;;
		fedora)
			manager=(dnf install -y)
			packages=(gcc gcc-c++ make clang llvm lld python3 python3-pip meson ninja-build 7zip android-tools openssl-devel git curl unzip zip zstd nasm acpica-tools dtc cmake flex bison gawk autoconf automake texinfo libuuid-devel zlib-devel cpio)
			;;
	esac
	if [[ ${HAKIOS_CONTAINER:-0} != 1 ]]; then
		printf 'Install/verify system packages with sudo? [y/N] ' >/dev/tty
		read -r answer </dev/tty
		if [[ $answer == [yY] ]]; then
			[[ $distro != debian ]] || sudo apt-get update
			sudo "${manager[@]}" "${packages[@]}"
		fi
	fi
	for tool in git curl python3 meson ninja 7z adb fastboot openssl make cc cmake nasm; do
		command -v "$tool" >/dev/null || die "missing prerequisite: $tool"
	done
	python3 -c 'import sys; assert sys.version_info >= (3,11), "Python 3.11+ required"'
	printf '#include <openssl/ssl.h>\n' | cc -E -x c - >/dev/null || die "OpenSSL development headers are required"
	llvm_dir=$(dirname "$(command -v clang-19 || command -v clang)")
	if [[ -x /usr/lib/llvm-19/bin/clang ]]; then llvm_dir=/usr/lib/llvm-19/bin; fi
	version=$("$llvm_dir/clang" --version | sed -n '1s/.*version \([0-9]*\).*/\1/p')
	[[ $version =~ ^[0-9]+$ && $version -ge 19 ]] || die "clang 19+ required"
	export XNU_CLANG_DIR=$llvm_dir
	mkdir -p "$directory/.hakios/bin"
	export PATH="$directory/.hakios/bin:$llvm_dir:$PATH"
	if ! command -v ipsw >/dev/null; then
		local asset=ipsw_3.1.752_linux_$arch.tar.gz
		[[ $arch != aarch64 ]] || asset=ipsw_3.1.752_linux_arm64.tar.gz
		curl -fL --retry 3 "https://github.com/blacktop/ipsw/releases/download/v3.1.752/$asset" -o .hakios/ipsw.tar.gz
		if [[ $arch == x86_64 ]]; then
			printf '%s  %s\n' aba04831dec476a08354fb317946e8f002d8d05e50eecbfa3a29a146ff34b3de .hakios/ipsw.tar.gz | sha256sum -c
		fi
		tar -xzf .hakios/ipsw.tar.gz -C .hakios/bin ipsw
	fi
	export THEOS=${THEOS:-$directory/.hakios/theos}
	if [[ ! -d $THEOS ]]; then
		git clone --recursive https://github.com/theos/theos.git "$THEOS"
	fi
	if [[ ! -x $THEOS/toolchain/linux/iphone/bin/ld ]]; then
		[[ $arch == x86_64 ]] || die "provide native Linux arm64 Theos cctools via THEOS"
		mkdir -p "$THEOS/toolchain"
		curl -fL --retry 3 https://github.com/L1ghtmann/llvm-project/releases/download/test-210562a/iOSToolchain-x86_64.tar.xz -o .hakios/cctools.tar.xz
		tar -xJf .hakios/cctools.tar.xz -C "$THEOS/toolchain"
	fi
	sdk=$THEOS/sdks/iPhoneOS16.5.sdk
	if [[ ! -d $sdk ]]; then
		mkdir -p "$THEOS/sdks"
		curl -fL --retry 3 https://github.com/theos/sdks/archive/refs/heads/master.tar.gz -o .hakios/sdks.tar.gz
		tar -xzf .hakios/sdks.tar.gz -C "$THEOS/sdks" --strip-components=1 sdks-master/iPhoneOS16.5.sdk
	fi
	command -v ldid >/dev/null || [[ -x $THEOS/toolchain/linux/iphone/bin/ldid ]] || die "install ldid"
}
