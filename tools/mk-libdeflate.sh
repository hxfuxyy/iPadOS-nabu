#!/bin/bash
set -e
VERSION=1.24
SHA256=a0dda1c4b804742066db07b9510876edd09cc0ca06cdc32c5dfe1b2016a26463
ROOT=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
OUT=$ROOT/fs/apfs/libdeflate
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
curl -sL --fail -o "$TMP/l.tar.gz" \
	https://github.com/ebiggers/libdeflate/releases/download/v$VERSION/libdeflate-$VERSION.tar.gz
echo "$SHA256  $TMP/l.tar.gz" | sha256sum -c --quiet
tar xzf "$TMP/l.tar.gz" -C "$TMP"
S=$TMP/libdeflate-$VERSION
rm -rf "$OUT"
mkdir -p "$OUT/lib/arm"
cp "$S/COPYING" "$S/libdeflate.h" "$S/common_defs.h" "$OUT/"
for f in lib_common.h cpu_features_common.h deflate_constants.h zlib_constants.h \
	decompress_template.h deflate_decompress.c zlib_decompress.c adler32.c; do
	cp "$S/lib/$f" "$OUT/lib/"
done
cp "$S/lib/arm/"*.h "$OUT/lib/arm/"
echo "mk-libdeflate.sh: $OUT ($(du -sk "$OUT" | cut -f1) KB, libdeflate $VERSION)"
