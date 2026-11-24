#!/bin/bash
set -euo pipefail
VERSION=25.0.7
SHA256=592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
: "${XNUDEPS:?set XNUDEPS (source kernel/env.sh)}"
: "${THEOS:?set THEOS (source kernel/env.sh)}"
IOS_ARCH=${IOS_ARCH:-arm64e}
CC=$XNUDEPS/host/bin/xnu-clang
SDK=$THEOS/sdks/iPhoneOS16.5.sdk
[ -x "$CC" ] || { echo "mk-mesa.sh: no $CC: build the kernel first (kernel/build.sh)" >&2; exit 1; }
[ -d "$SDK" ] || { echo "mk-mesa.sh: no $SDK" >&2; exit 1; }
B=$XNUDEPS/build/mesa
mkdir -p "$B"
cd "$B"

PATCHES=(air-frontend.patch air-ir3.patch freedreno-darwin.patch ir3-round-default.patch ir3-shift-split.patch
	ir3-ssbo-subdword.patch ir3-glass-pressure.patch)
STAMP=$(cd "$HERE/mesa" && cat "${PATCHES[@]}" | sha256sum | cut -d' ' -f1)
if [ ! -d mesa-$VERSION ] || [ "$(cat mesa-$VERSION/.hakios-patches 2>/dev/null)" != "$STAMP" ]; then
	[ -f mesa-$VERSION.tar.xz ] || curl -sL --fail -o mesa-$VERSION.tar.xz https://archive.mesa3d.org/mesa-$VERSION.tar.xz
	echo "$SHA256  mesa-$VERSION.tar.xz" | sha256sum -c --quiet
	rm -rf mesa-$VERSION build-*
	tar --no-same-owner -xJf mesa-$VERSION.tar.xz
	for p in "${PATCHES[@]}"; do
		patch -s --no-backup-if-mismatch -d mesa-$VERSION -p1 < "$HERE/mesa/$p"
	done
	echo "$STAMP" > mesa-$VERSION/.hakios-patches
fi
rm -rf mesa-$VERSION/src/compiler/air mesa-$VERSION/src/hakios-drm
cp -r "$HERE/mesa/air" mesa-$VERSION/src/compiler/air
cp -r "$HERE/mesa/hakios-drm" mesa-$VERSION/src/hakios-drm

if [ ! -x venv/bin/python3 ]; then
	python3 -m venv venv
	venv/bin/pip -q install mako pyyaml packaging
fi
export PATH=$B/venv/bin:$PATH
cat > cross-$IOS_ARCH.ini <<INI
[binaries]
c = ['$CC', '-arch', '$IOS_ARCH', '-isysroot', '$SDK']
cpp = ['$CC++', '-arch', '$IOS_ARCH', '-isysroot', '$SDK', '-fuse-cxa-atexit']
objc = ['$CC', '-arch', '$IOS_ARCH', '-isysroot', '$SDK']
ar = 'llvm-ar'
ranlib = 'llvm-ranlib'
strip = 'llvm-strip'
pkg-config = 'false'

[host_machine]
system = 'darwin'
subsystem = 'ios'
cpu_family = 'aarch64'
cpu = '$IOS_ARCH'
endian = 'little'

[properties]
needs_exe_wrapper = true
INI
BUILD=build-$IOS_ARCH
[ -f $BUILD/build.ninja ] || meson setup $BUILD mesa-$VERSION --cross-file cross-$IOS_ARCH.ini --wrap-mode=nofallback \
	--prefix=/hakios --libdir=lib --buildtype=release -Db_ndebug=true \
	-Dplatforms= -Dgallium-drivers=softpipe,freedreno -Dfreedreno-kmds=msm -Dvulkan-drivers= -Dglx=disabled \
	-Degl=disabled -Dgbm=disabled -Dosmesa=true -Dllvm=disabled -Dshared-glapi=enabled -Dgles1=disabled \
	-Dgles2=enabled -Dopengl=true -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dshader-cache=disabled \
	-Dvalgrind=disabled -Dlibunwind=disabled -Dglvnd=disabled -Dvideo-codecs= -Dtools= -Dgallium-vdpau=disabled \
	-Dgallium-va=disabled -Dgallium-xa=disabled -Dlmsensors=disabled -Dbuild-tests=false > meson-setup-$IOS_ARCH.log
ARCHIVES="src/compiler/air/libair.a $(awk '/^MESA_ARCHIVE_PATHS *=/ { on = 1; next }
	on { line = $0; more = line ~ /\\[ \t]*$/; sub(/\\[ \t]*$/, "", line); print line; if (!more) exit }' \
	"$HERE/kernels.mk" | tr -s ' \t\n' ' ')"
ninja -C $BUILD $ARCHIVES > ninja-$IOS_ARCH.log
for a in $ARCHIVES; do
	[ -s $BUILD/$a ] || { echo "mk-mesa.sh: $BUILD/$a was not made (ninja-$IOS_ARCH.log)" >&2; exit 1; }
done
echo "mk-mesa.sh: Mesa $VERSION's compiler for $IOS_ARCH iOS: $(echo $ARCHIVES | wc -w) archives in $B/$BUILD"
