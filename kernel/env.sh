# shellcheck shell=bash
HAKIOS_KERNEL=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
HAKIOS=$(cd "$HAKIOS_KERNEL/.." && pwd)
export HAKIOS_KERNEL HAKIOS
# shellcheck source=UPSTREAM
source "$HAKIOS_KERNEL/UPSTREAM"
BUILD_CONFIG=${BUILD_CONFIG:-build.config.arm64}
# shellcheck disable=SC1090
source "$HAKIOS/$BUILD_CONFIG"
export DARWIN_RENOIR=${DARWIN_RENOIR:-$(cd "$HAKIOS/.." && pwd)/darwin-renoir}
if [ -z "${THEOS:-}" ]; then
	THEOS=$HOME/theos
	[ -d "$THEOS/toolchain/linux/iphone" ] || THEOS=$DARWIN_RENOIR/build-tools/theos
fi
export THEOS
export XNU_SRC=${XNU_SRC:-$(cd "$HAKIOS/.." && pwd)/${UPSTREAM_TAG%%.*}-hakios}
export XNUDEPS=${XNUDEPS:-$XNU_SRC-deps}
export PATH=$XNUDEPS/host/bin:$PATH
export XNU_SDK_PATH=$XNUDEPS/sdk/iPhoneOS16.5.xnu.sdk
export XNU_SDK_VERSION
export XNU_PLATFORM_PATH=$XNUDEPS/sdk/Platforms/iPhoneOS.platform
export XNU_ARCH
