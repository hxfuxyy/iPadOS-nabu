#!/bin/bash
# Apple Account, iCloud and the App Store, from iauth: the library for the account and store processes and its two servers.
#   $OBJ/libhakios-iauth.dylib         into the processes named in root26-darwin.sh
#   $OBJ/libhakios-appleauth.dylib     ../unixnu's library, for the other daemons
#   $OBJ/apple-id/hakios-anisetted     device headers, App Store signatures, 127.0.0.1:6969
#   $OBJ/apple-id/hakios-nacd          the signature of an iCloud sign-in, 127.0.0.1:19836
#   $OBJ/apple-id/AppleAccount_26A434  Apple's file that hakios-nacd runs, fetched from Apple; without it the tablet fetches it
# All of it goes into the small image. Run after inj26.sh, before root26-darwin.sh.
#   APPLE_ID_CACHE=DIR     downloads and their build directories
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=../../../darwin/userland/env.sh
source "$HERE/../../../darwin/userland/env.sh"
BASE=${APPLE_ID_CACHE:-$XNUDEPS/apple-id}
CACHE=$BASE/iauth
OUT=$OBJ/apple-id
CLANG=${XNU_CLANG_DIR:-/usr/bin}
JOBS=${JOBS_BUILD:-$(nproc)}

APPLE_AUTH_URL=https://github.com/apple-auth/apple-auth.git
APPLE_AUTH_COMMIT=98c862f7bebc8283a9b87f1578e703f0765dc81d
IOSSTORE_URL=https://github.com/WindySha/iOSStore.git
IOSSTORE_COMMIT=9883225cbacb7af257477d009eaa2ef1dda2abba
UNICORN_URL=https://github.com/unicorn-engine/unicorn.git
UNICORN_COMMIT=d568885d64c89db5b9a722f0c1bef05aa92f84ca
MBEDTLS_URL=https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.2/mbedtls-3.6.2.tar.bz2
MBEDTLS_SHA256=8b54fb9bcf4d5a7078028e0520acddefb7900b3e66fec7f7175bb5b7d85ccdca
APPLEACCOUNT_SHA256=3ce4f8abcfadbd1728983b7f55b23098ef2ac14a3ea6f821d43e47dd79bbd145

die() { echo "apple-id/iauth/build.sh: $*" >&2; exit 1; }
for tool in git curl cmake ninja python3 llvm-ar llvm-ranlib llvm-install-name-tool; do
	command -v "$tool" > /dev/null || die "no $tool on PATH"
done
[ -d "$SDK/usr/include" ] || die "no iPhoneOS SDK at $SDK"
mkdir -p "$CACHE" "$OUT"

fetch_commit() {
	local url=$1 commit=$2 dir=$3
	rm -rf "$dir"
	git init -q "$dir"
	git -C "$dir" fetch -q --depth 1 "$url" "$commit" || die "could not fetch $commit from $url"
	git -C "$dir" -c advice.detachedHead=false checkout -q "$commit"
}
stamp_of() { { printf '%s\n' "$SDK" "$1"; shift; cat "$@"; } | sha256sum | cut -d' ' -f1; }
fresh() { [ "$(cat "$CACHE/$1.stamp" 2> /dev/null)" = "$2" ]; }
# compile_all OBJDIR SOURCEDIR COMMAND...: the files named on stdin, relative to SOURCEDIR, in parallel
compile_all() {
	local objs=$1 src=$2; shift 2
	rm -rf "$objs"; mkdir -p "$objs"
	# shellcheck disable=SC2016
	SRC=$src OBJS=$objs xargs -P "$JOBS" -I{} bash -c 'f=$1; shift; o=${f//\//_}; exec "$@" -c "$SRC/$f" -o "$OBJS/${o%.*}.o"' _ {} "$@"
}
pacstrip_file() {
	"$PACSTRIP" macho "$1" "$1.strip" > /dev/null
	mv "$1.strip" "$1"
}

read -ra ARM64E <<< "$DYN"
ARM64E_CXX=("xnu-clang++" "${ARM64E[@]:1}")

# --- the libraries in Apple's processes ---
APPLE_ID_LIBRARY_ONLY=1 bash "$HERE/../unixnu/build.sh"
"${ARM64E_CXX[@]}" -std=c++20 -O2 -fobjc-arc -fblocks -Wall -dynamiclib -install_name /hakios/lib/libhakios-iauth.dylib \
	-framework Foundation -framework CoreFoundation -framework Security -lobjc -o "$OBJ/libhakios-iauth.dylib" \
	"$HERE/auth_compat.mm" "$HERE/interpose.mm" "$HERE/../unixnu/shim/libnetwork.tbd"
pacstrip_file "$OBJ/libhakios-iauth.dylib"
"$LDID" -S "$OBJ/libhakios-iauth.dylib"

# --- hakios-anisetted: apple-auth and Mbed TLS ---
AA=$CACHE/apple-auth
MB=$CACHE/mbedtls
stamp=$(stamp_of "$APPLE_AUTH_COMMIT $MBEDTLS_SHA256" "$HERE/apple-auth-per-dsid.patch" "$HERE/build.sh")
if ! fresh anisetted "$stamp"; then
	rm -f "$CACHE/anisetted.stamp"
	fetch_commit "$APPLE_AUTH_URL" "$APPLE_AUTH_COMMIT" "$AA"
	git -C "$AA" apply "$HERE/apple-auth-per-dsid.patch"
	tarball=$BASE/mbedtls-3.6.2.tar.bz2
	if ! echo "$MBEDTLS_SHA256  $tarball" | sha256sum -c --quiet - 2> /dev/null; then
		curl -fsSL --retry 3 -o "$tarball" "$MBEDTLS_URL"
		echo "$MBEDTLS_SHA256  $tarball" | sha256sum -c --quiet - || die "$MBEDTLS_URL: wrong SHA-256"
	fi
	rm -rf "$MB"
	mkdir -p "$MB" "$CACHE/include/apple_auth"
	tar -xjf "$tarball" -C "$MB" --strip-components=1
	{
		echo '#pragma once'
		for m in EXPORT NO_EXPORT DEPRECATED DEPRECATED_EXPORT DEPRECATED_NO_EXPORT; do echo "#define APPLE_AUTH_$m"; done
	} > "$CACHE/include/apple_auth/export.h"
	(cd "$MB/library" && printf '%s\n' *.c) | compile_all "$CACHE/obj/mbedtls" "$MB/library" \
		"${ARM64E[@]}" -Os -I"$MB/include" -I"$MB/library"
	printf '%s.cpp\n' adi/{android,core,file_key/mutation,key_derivation,mac,otp,parameters,provisioning,provisioning/mixer,provisioning/seed,state} \
		crypto/{crypto,session_crypto,srp} sap/{certificate,session} store/core |
		compile_all "$CACHE/obj/apple-auth" "$AA/src" "${ARM64E_CXX[@]}" -std=c++20 -O2 -DAPPLE_AUTH_STATIC_DEFINE \
			-I"$CACHE/include" -I"$AA/include" -I"$AA/src" -I"$MB/include"
	rm -f "$CACHE"/lib{mbedcrypto,apple_auth}.a
	llvm-ar --format=darwin rcs "$CACHE/libmbedcrypto.a" "$CACHE"/obj/mbedtls/*.o
	llvm-ar --format=darwin rcs "$CACHE/libapple_auth.a" "$CACHE"/obj/apple-auth/*.o
	echo "$stamp" > "$CACHE/anisetted.stamp"
fi
"${ARM64E_CXX[@]}" -std=c++20 -O2 -fobjc-arc -fblocks -DAPPLE_AUTH_STATIC_DEFINE -I"$CACHE/include" -I"$AA/include" \
	-I"$MB/include" -framework Foundation -framework Security -lobjc -o "$OUT/hakios-anisetted" \
	"$HERE/anisetted.mm" "$CACHE/libapple_auth.a" "$CACHE/libmbedcrypto.a"
pacstrip_file "$OUT/hakios-anisetted"
"$LDID" -Cadhoc -S"$HERE/../unixnu/anisetted/entitlements.plist" "$OUT/hakios-anisetted"

# --- hakios-nacd: plain arm64, Unicorn's generated code has no pointer authentication ---
UC=$CACHE/unicorn
IS=$CACHE/iOSStore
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
exec "$CLANG/$cc" -target arm64-apple-ios16.5 -isysroot "$SDK" -Qunused-arguments --ld-path="$XNUDEPS/host/bin/ld64" "\${args[@]}"
WRAPPER
	chmod +x "$wrap/$cc"
done
stamp=$(stamp_of "$UNICORN_COMMIT" "$HERE/../unixnu/sapd/patch-unicorn.py" "$HERE/build.sh")
if ! fresh unicorn "$stamp"; then
	rm -rf "$CACHE/unicorn.stamp" "$CACHE/unicorn-build"
	fetch_commit "$UNICORN_URL" "$UNICORN_COMMIT" "$UC"
	python3 "$HERE/../unixnu/sapd/patch-unicorn.py" "$UC"
	cmake -S "$UC" -B "$CACHE/unicorn-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Darwin \
		-DCMAKE_SYSTEM_PROCESSOR=arm64 -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 \
		-DCMAKE_OSX_DEPLOYMENT_TARGET=16.5 -DCMAKE_C_COMPILER="$wrap/clang" -DCMAKE_CXX_COMPILER="$wrap/clang++" \
		-DCMAKE_AR="$(command -v llvm-ar)" -DCMAKE_RANLIB="$(command -v llvm-ranlib)" \
		-DCMAKE_INSTALL_NAME_TOOL="$(command -v llvm-install-name-tool)" -DBUILD_SHARED_LIBS=OFF \
		-DUNICORN_ARCH=aarch64 -DUNICORN_BUILD_TESTS=OFF -DUNICORN_INSTALL=OFF > "$CACHE/unicorn.log" 2>&1 ||
		{ tail -n 30 "$CACHE/unicorn.log" >&2; die "Unicorn's cmake failed"; }
	grep -q HOST_AARCH64 "$CACHE/unicorn-build/config-host.h" ||
		printf '\n#define HOST_AARCH64 1\n' >> "$CACHE/unicorn-build/config-host.h"
	cmake --build "$CACHE/unicorn-build" --parallel "$JOBS" >> "$CACHE/unicorn.log" 2>&1 ||
		{ tail -n 30 "$CACHE/unicorn.log" >&2; die "Unicorn did not build"; }
	echo "$stamp" > "$CACHE/unicorn.stamp"
fi
unicorn=()
for a in unicorn-static unicorn-common aarch64-softmmu; do
	[ -f "$CACHE/unicorn-build/lib$a.a" ] || die "no lib$a.a in $CACHE/unicorn-build"
	unicorn+=("$CACHE/unicorn-build/lib$a.a")
done
CORE=(core/{bytes,compress,crypto,crypto_aes,crypto_p256,crypto_rsa,der,error,fmt,fs,http,io,json,log,operation,strings,timeutil,url,zip})
ASSETS=(assets/{apfs,decmpfs,dyld_cache,dyld_export,lzbitmap,lzfse,sap_aea,sap_archive,sap_remote,sap_system_os})
MACHO=(sap/{arm64_compat,machfixups,machimage,sap_images,sap_util})
MACHINE=(emu/unicorn_engine sap/{sap_machine,sap_prelinked,sap_shims})
stamp=$(stamp_of "$IOSSTORE_COMMIT" "$HERE/build.sh")
if ! fresh iosstore "$stamp"; then
	rm -f "$CACHE/iosstore.stamp"
	fetch_commit "$IOSSTORE_URL" "$IOSSTORE_COMMIT" "$IS"
	printf '%s.cpp\n' "${CORE[@]}" "${ASSETS[@]}" "${MACHO[@]}" "${MACHINE[@]}" |
		compile_all "$CACHE/obj/iosstore" "$IS/app/src/main/cpp" "$wrap/clang++" -std=c++20 -O2 \
			-I"$IS/app/src/main/cpp" -I"$UC/include"
	rm -f "$CACHE/libiosstore.a"
	llvm-ar --format=darwin rcs "$CACHE/libiosstore.a" "$CACHE"/obj/iosstore/*.o
	echo "$stamp" > "$CACHE/iosstore.stamp"
fi
"$wrap/clang++" -std=c++20 -O2 -fobjc-arc -fblocks -I"$IS/app/src/main/cpp" -I"$UC/include" -framework Foundation -lobjc -lz \
	-o "$OUT/hakios-nacd" "$HERE/nacd.mm" "$CACHE/libiosstore.a" "${unicorn[@]}"
"$LDID" -Cadhoc -S"$HERE/../unixnu/sapd/entitlements.plist" "$OUT/hakios-nacd"
chmod 755 "$OUT"/hakios-{anisetted,nacd}

# --- the file of Apple's that hakios-nacd runs, never part of this repository ---
image=$CACHE/AppleAccount_26A434
is_image() { echo "$APPLEACCOUNT_SHA256  $1" | sha256sum -c --quiet - > /dev/null 2>&1; }
if ! is_image "$image"; then
	host=(-std=c++20 -O2 -include memory -I"$IS/app/src/main/cpp" -I"$UC/include")
	if printf '%s.cpp\n' "${CORE[@]}" "${ASSETS[@]}" "${MACHO[@]}" "${MACHINE[@]}" platform/host/http_curl |
		compile_all "$CACHE/obj/host" "$IS/app/src/main/cpp" "$CLANG/clang++" "${host[@]}" -ffunction-sections &&
		"$CLANG/clang++" "${host[@]}" -Wl,--gc-sections -o "$CACHE/fetch-appleaccount" "$HERE/fetch_appleaccount.cpp" \
			"$CACHE"/obj/host/{core,assets,platform}_*.o "$CACHE"/obj/host/sap_mach*.o "$CACHE"/obj/host/sap_arm64_compat.o -lcurl -lz -lpthread &&
		"$CACHE/fetch-appleaccount" "$image.new" && is_image "$image.new"; then
		mv "$image.new" "$image"
	else
		rm -f "$image.new" "$OUT/AppleAccount_26A434"
		echo "apple-id/iauth/build.sh: AppleAccount not fetched here (needs libcurl's headers): the tablet will fetch 55 MB itself" >&2
	fi
fi
! is_image "$image" || cp "$image" "$OUT/AppleAccount_26A434"
echo "  apple-id: $(du -sh "$OUT" | cut -f1) for the small image"
