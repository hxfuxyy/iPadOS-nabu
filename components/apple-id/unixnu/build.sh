#!/bin/bash
# Apple Account, iCloud and the App Store: the library that goes into Apple's daemons and the two local servers it asks.
#   $OBJ/libhakios-appleauth.dylib                          root26-darwin.sh puts it in the small image and in inject.conf
#   $OBJ/system-extra/usr/local/libexec/unixnu-anisetted    device headers for a sign-in, 127.0.0.1:6969
#   $OBJ/system-extra/usr/local/libexec/unixnu-sapd         request signatures, 127.0.0.1:8099
#   $OBJ/system-extra/usr/local/share/fp-engines            the files of Apple's that unixnu-sapd runs
# mkimage26.py copies system-extra over the system image. Run after inj26.sh, before root26-darwin.sh.
#   APPLE_MUSIC_APK=PATH   your copy of Apple Music for Android (arm64-v8a), an APK or a directory of split APKs; without it the App Store's requests go unsigned.
#                          Default: .hakios/apple-music, when it is there
#   APPLE_ID_CACHE=DIR     downloads and their build directories
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=../../../darwin/userland/env.sh
source "$HERE/../../../darwin/userland/env.sh"
CACHE=${APPLE_ID_CACHE:-$XNUDEPS/apple-id}
EXTRA=$OBJ/system-extra
ENGINES=$EXTRA/usr/local/share/fp-engines
CLANG=${XNU_CLANG_DIR:-/usr/bin}
[ -n "${APPLE_MUSIC_APK:-}" ] || [ ! -d "$HAKIOS/.hakios/apple-music" ] || APPLE_MUSIC_APK=$HAKIOS/.hakios/apple-music

APPLE_AUTH_URL=https://github.com/apple-auth/apple-auth.git
APPLE_AUTH_COMMIT=98c862f7bebc8283a9b87f1578e703f0765dc81d
UNICORN_URL=https://github.com/unicorn-engine/unicorn.git
UNICORN_COMMIT=d568885d64c89db5b9a722f0c1bef05aa92f84ca
MBEDTLS_URL=https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.2/mbedtls-3.6.2.tar.bz2
MBEDTLS_SHA256=8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca

die() { echo "apple-id/build.sh: $*" >&2; exit 1; }
for tool in git curl cmake ninja python3 llvm-ar llvm-ranlib llvm-install-name-tool; do
	command -v "$tool" > /dev/null || die "no $tool on PATH"
done
[ -d "$SDK/usr/include" ] || die "no iPhoneOS SDK at $SDK"
mkdir -p "$CACHE" "$OBJ" "$EXTRA/usr/local/libexec" "$ENGINES"

fetch_commit() {
	local url=$1 commit=$2 dir=$3
	rm -rf "$dir"
	git init -q "$dir"
	git -C "$dir" fetch -q --depth 1 "$url" "$commit" || die "could not fetch $commit from $url"
	git -C "$dir" -c advice.detachedHead=false checkout -q "$commit"
}
pacstrip_file() {
	"$PACSTRIP" macho "$1" "$1.strip" > /dev/null
	mv "$1.strip" "$1"
}
stamp_of() { { printf '%s\n' "$SDK" "$1"; shift; cat "$@"; } | sha256sum | cut -d' ' -f1; }

# DYN is a command with its options (env.sh)
read -ra ARM64E <<< "$DYN"
ARM64E_CXX=("xnu-clang++" "${ARM64E[@]:1}")

# --- the library in Apple's daemons ---
"${ARM64E_CXX[@]}" -std=c++17 -O2 -fobjc-arc -fblocks -dynamiclib -install_name /hakios/lib/libhakios-appleauth.dylib \
	-I"$HERE/shim" -framework Foundation -framework Security -lobjc -lMobileGestalt \
	-o "$OBJ/libhakios-appleauth.dylib" "$HERE/compat/AppleAuthStoreCompat.mm" "$HERE/shim/libnetwork.tbd"
pacstrip_file "$OBJ/libhakios-appleauth.dylib"
"$LDID" -S "$OBJ/libhakios-appleauth.dylib"
[ "${APPLE_ID_LIBRARY_ONLY:-0}" != 1 ] || exit 0

# --- unixnu-anisetted: apple-auth and Mbed TLS ---
AA=$CACHE/apple-auth
MB=$CACHE/mbedtls
stamp=$(stamp_of "$APPLE_AUTH_COMMIT $MBEDTLS_SHA256" "$HERE/anisetted/apple-auth-store-v1-md.patch" "$HERE/build.sh")
if [ "$(cat "$CACHE/anisetted.stamp" 2> /dev/null)" != "$stamp" ]; then
	rm -f "$CACHE/anisetted.stamp"
	fetch_commit "$APPLE_AUTH_URL" "$APPLE_AUTH_COMMIT" "$AA"
	git -C "$AA" apply "$HERE/anisetted/apple-auth-store-v1-md.patch"
	tarball=$CACHE/mbedtls-3.6.2.tar.bz2
	if ! echo "$MBEDTLS_SHA256  $tarball" | sha256sum -c --quiet - 2> /dev/null; then
		curl -fsSL --retry 3 -o "$tarball" "$MBEDTLS_URL"
		echo "$MBEDTLS_SHA256  $tarball" | sha256sum -c --quiet - || die "$MBEDTLS_URL: wrong SHA-256"
	fi
	rm -rf "$MB" "$CACHE/obj"
	mkdir -p "$MB" "$CACHE/obj/mbedtls" "$CACHE/obj/apple-auth" "$CACHE/include/apple_auth"
	tar -xjf "$tarball" -C "$MB" --strip-components=1
	cat > "$CACHE/include/apple_auth/export.h" <<'EXPORT'
#ifndef APPLE_AUTH_EXPORT_H
#define APPLE_AUTH_EXPORT_H
#define APPLE_AUTH_EXPORT
#define APPLE_AUTH_NO_EXPORT
#define APPLE_AUTH_DEPRECATED
#define APPLE_AUTH_DEPRECATED_EXPORT
#define APPLE_AUTH_DEPRECATED_NO_EXPORT
#endif
EXPORT
	for c in "$MB"/library/*.c; do
		"${ARM64E[@]}" -Os -I"$MB/include" -I"$MB/library" -c "$c" -o "$CACHE/obj/mbedtls/$(basename "$c" .c).o"
	done
	for s in adi/core adi/key_derivation adi/file_key/mutation adi/state adi/otp adi/mac adi/android adi/parameters \
	    adi/provisioning adi/provisioning/mixer adi/provisioning/seed crypto/crypto store/core; do
		"${ARM64E_CXX[@]}" -std=c++20 -O2 -DAPPLE_AUTH_STATIC_DEFINE -I"$CACHE/include" -I"$AA/include" -I"$AA/src" \
			-I"$MB/include" -c "$AA/src/$s.cpp" -o "$CACHE/obj/apple-auth/${s//\//_}.o"
	done
	rm -f "$CACHE"/lib{mbedcrypto,apple_auth}.a
	llvm-ar --format=darwin rcs "$CACHE/libmbedcrypto.a" "$CACHE"/obj/mbedtls/*.o
	llvm-ar --format=darwin rcs "$CACHE/libapple_auth.a" "$CACHE"/obj/apple-auth/*.o
	echo "$stamp" > "$CACHE/anisetted.stamp"
fi
out=$EXTRA/usr/local/libexec/unixnu-anisetted
"${ARM64E_CXX[@]}" -std=c++20 -O2 -fobjc-arc -fblocks -DAPPLE_AUTH_STATIC_DEFINE -I"$CACHE/include" -I"$AA/include" \
	-I"$MB/include" -framework Foundation -framework Security -lobjc -o "$out" \
	"$HERE/anisetted/unixnu_anisetted.mm" "$CACHE/libapple_auth.a" "$CACHE/libmbedcrypto.a"
pacstrip_file "$out"
"$LDID" -Cadhoc -S"$HERE/anisetted/entitlements.plist" "$out"
chmod 755 "$out"

# --- unixnu-sapd: plain arm64, Unicorn's generated code has no pointer authentication ---
UC=$CACHE/unicorn
wrap=$CACHE/bin
mkdir -p "$wrap"
for cc in clang clang++; do
	cat > "$wrap/$cc" <<WRAPPER
#!/bin/bash
args=()
while [ \$# -gt 0 ]; do
	case \$1 in -m64 | -mcx16) ;; -arch) shift ;; *) args+=("\$1") ;; esac
	shift
done
exec "$CLANG/$cc" -target arm64-apple-ios16.0 -isysroot "$SDK" -Qunused-arguments --ld-path="$XNUDEPS/host/bin/ld64" "\${args[@]}"
WRAPPER
	chmod +x "$wrap/$cc"
done
stamp=$(stamp_of "$UNICORN_COMMIT" "$HERE/sapd/patch-unicorn.py" "$HERE/build.sh")
if [ "$(cat "$CACHE/unicorn.stamp" 2> /dev/null)" != "$stamp" ]; then
	rm -rf "$CACHE/unicorn.stamp" "$CACHE/unicorn-build"
	fetch_commit "$UNICORN_URL" "$UNICORN_COMMIT" "$UC"
	python3 "$HERE/sapd/patch-unicorn.py" "$UC"
	cmake -S "$UC" -B "$CACHE/unicorn-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Darwin \
		-DCMAKE_SYSTEM_PROCESSOR=arm64 -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 \
		-DCMAKE_OSX_DEPLOYMENT_TARGET=16.0 -DCMAKE_C_COMPILER="$wrap/clang" -DCMAKE_CXX_COMPILER="$wrap/clang++" \
		-DCMAKE_AR="$(command -v llvm-ar)" -DCMAKE_RANLIB="$(command -v llvm-ranlib)" \
		-DCMAKE_INSTALL_NAME_TOOL="$(command -v llvm-install-name-tool)" -DBUILD_SHARED_LIBS=OFF \
		'-DUNICORN_ARCH=aarch64;x86' -DUNICORN_BUILD_TESTS=OFF -DUNICORN_INSTALL=OFF
	grep -q HOST_AARCH64 "$CACHE/unicorn-build/config-host.h" ||
		printf '\n#define HOST_AARCH64 1\n' >> "$CACHE/unicorn-build/config-host.h"
	cmake --build "$CACHE/unicorn-build" --parallel "${JOBS_BUILD:-$(nproc)}"
	echo "$stamp" > "$CACHE/unicorn.stamp"
fi
unicorn=()
for a in unicorn-static unicorn-common aarch64-softmmu x86_64-softmmu; do
	lib=$(find "$CACHE/unicorn-build" -name "lib$a.a" -print -quit)
	[ -z "$lib" ] || unicorn+=("$lib")
done
[ "${#unicorn[@]}" -ge 3 ] || die "Unicorn's libraries are not in $CACHE/unicorn-build"
"$wrap/clang" -std=c11 -O2 -DFUXI_NAC_USE_UNICORN_HEADERS=1 -I"$UC/include" -I"$HERE/sapd" -I"$HERE/anisetted" \
	-c "$HERE/sapd/absinthe_nac.c" -o "$CACHE/absinthe_nac.o"
out=$EXTRA/usr/local/libexec/unixnu-sapd
"$wrap/clang++" -std=c++17 -O2 -fobjc-arc -fblocks -DFUXI_NAC_USE_UNICORN_HEADERS=1 -I"$UC/include" -I"$HERE/sapd" \
	-I"$HERE/anisetted" -framework Foundation -lobjc -lz -o "$out" \
	"$HERE/sapd/unixnu_sapd.mm" "$CACHE/absinthe_nac.o" "${unicorn[@]}"
"$LDID" -Cadhoc -S"$HERE/sapd/entitlements.plist" "$out"
chmod 755 "$out"

# --- the files unixnu-sapd runs; Apple's, never part of this repository ---
python3 "$HERE/sapd/fetch-aoskit.py" --cache-dir "$CACHE/aoskit" --output "$ENGINES"
if [ -n "${APPLE_MUSIC_APK:-}" ]; then
	python3 "$HERE/sapd/extract-fp-engines.py" "$APPLE_MUSIC_APK" "$ENGINES"
elif [ ! -s "$ENGINES/libstoreapi.so" ] || [ ! -s "$ENGINES/libCoreFP.so" ]; then
	echo "apple-id/build.sh: no APPLE_MUSIC_APK: sign-in is built, the App Store's requests will not be signed" >&2
fi
echo "  apple-id: $(du -sh "$EXTRA" | cut -f1) for the system image, libhakios-appleauth.dylib for the small one"
