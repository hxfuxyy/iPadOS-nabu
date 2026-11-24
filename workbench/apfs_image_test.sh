#!/bin/bash
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
APFS=$HERE/../tools/apfs
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

if ! printf '#include <zlib.h>\n#include <openssl/sha.h>\n' | cc -E -x c - > /dev/null 2>&1; then
	echo "== (no zlib or OpenSSL headers: the APFS images are not checked)"
	exit 0
fi

"$APFS/build-tool.sh" "$WORK/apfs-tool" > /dev/null 2>&1 || { echo "FAIL: apfs-tool does not build"; exit 1; }
cc -O2 -o "$WORK/fnvsum" "$APFS/fnvsum.c"

in=$WORK/in
mkdir -p "$in/sys/fw" "$in/sys/etc/deep/er" "$in/data" "$in/md0/fw"
python3 - "$in" <<'PY'
import random, sys
root = sys.argv[1]
r = random.Random(12377)
open(f'{root}/sys/fw/a660_zap.mbn', 'wb').write(bytes(r.randrange(256) for _ in range(300000)))
open(f'{root}/sys/etc/big.txt', 'w').write('a line of text that compresses well\n' * 25000)
open(f'{root}/sys/etc/small', 'w').write('small\n')
open(f'{root}/sys/etc/deep/er/random.bin', 'wb').write(bytes(r.randrange(256) for _ in range(70000)))
open(f'{root}/sys/etc/empty', 'w').close()
open(f'{root}/data/x', 'w').write('data\n')
open(f'{root}/md0/fw/a660_zap.mbn', 'wb').write(bytes(r.randrange(256) for _ in range(5000)))
open(f'{root}/md0/fw/only0.bin', 'wb').write(bytes(r.randrange(256) for _ in range(9000)))
PY
ln -s ../etc/small "$in/sys/fw/link"

failed=0
if "$APFS/run-tests.sh" > "$WORK/suite.txt" 2>&1; then
	grep -E "^OK|cases, [0-9]+ failed" "$WORK/suite.txt"
else
	grep -E "^==|FAIL|failed|not build|^  [^o]" "$WORK/suite.txt"
	failed=1
fi
python3 "$APFS/mkapfs.py" -o "$WORK/md1.img" -z --plain fw sys="$in/sys" data="$in/data" > /dev/null
python3 "$APFS/mkapfs.py" -o "$WORK/md0.img" -z --plain fw md0="$in/md0" > /dev/null
check() {
	APFSCK='' APFS_TOOL=$WORK/apfs-tool APFS_FNVSUM=$WORK/fnvsum python3 "$APFS/check-image.py" "$@" |
		grep -v "apfsck: not run" | sed "s|$WORK/||g"
}
check "$WORK/md1.img" "$in/sys" "$in/data" || failed=1
check "$WORK/md0.img" "$in/md0" || failed=1

"$HERE/../tools/kernel-view.sh" "$WORK/kernel"
SRC=$WORK/kernel/bsd
A=$SRC/miscfs/apfs
cc -std=c11 -O2 -w -I"$APFS/host-shim" -c -o "$WORK/deflate.o" "$A/apfs_deflate.c"
if cc -std=gnu11 -D_DEFAULT_SOURCE -O1 -Wall -Wextra -Wno-unused-parameter -pthread -I"$HERE/fakekernel" -I"$SRC/dev" -I"$SRC" \
	"$HERE/fakekernel/fakekernel.c" "$HERE/image_file_test.c" "$A/apfs_lib.c" "$A/apfs_zbitmap.c" "$WORK/deflate.o" \
	-lz -lcrypto -o "$WORK/image_file_test"; then
	"$WORK/image_file_test" "$WORK/md1.img" "$WORK/md0.img" "$in/sys" || failed=1
else
	echo "FAIL: image_file_test does not build"
	failed=1
fi
exit $failed
