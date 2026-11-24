#!/bin/bash

set -u
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../../userland" && pwd)
IMAGE=${1:-${APFS_IMAGE:-}}
APFS_SUBTREE=${APFS_SUBTREE:-}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
fail=0

. "$HERE/apfs-src.sh"
HDR_DIR=$(apfs_src_find "$ROOT") || exit 1

echo "== 1. apfs_format.h ($HDR_DIR) against the offsets apfs.py reads at"
cc -std=c11 -Wall -Wextra -I"$HDR_DIR" -o "$TMP/fmt_check" "$HERE/fmt_check.c" || exit 1
"$TMP/fmt_check" > "$TMP/fmt.txt" || exit 1
python3 "$HERE/test_format.py" "$TMP/fmt.txt" || fail=1
echo

echo "== 1b. hole handling, on made-up extent lists (the image has no sparse file)"
python3 "$HERE/test_sparse.py" || fail=1
echo

echo "== 1c. the C that reads file contents without the lock, on made-up runs (holes, ends inside blocks)"
if cc -std=c11 -O2 -w -I"$HERE/host-shim" -c -o "$TMP/deflate.o" "$HDR_DIR/apfs_deflate.c" &&
	cc -std=c11 -D_DEFAULT_SOURCE -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
	-I"$HDR_DIR" -o "$TMP/test_fetch" "$HERE/test_fetch.c" "$HDR_DIR/apfs_zbitmap.c" "$TMP/deflate.o" -lz -lcrypto -pthread; then
	"$TMP/test_fetch" || fail=1
else
	echo "   would not build"
	fail=1
fi
echo

echo "== 2. the UDIF reader on darwin165/rootfs.dmg"
if [ -f "$ROOT/darwin165/rootfs.dmg" ]; then
	python3 "$HERE/dmg.py" info "$ROOT/darwin165/rootfs.dmg" | tail -n 14 || fail=1
else
	echo "   skipped: darwin165/rootfs.dmg is not here (run darwin165/fetch.sh with KEEP=1)"
fi
echo

if [ -z "$IMAGE" ] || [ ! -f "$IMAGE" ]; then
	echo "== 3, 4. skipped: no APFS image given"
	echo "   unpack one with: tools/apfs/dmg.py extract darwin165/rootfs.dmg OUT.apfs --apfs"
	exit $fail
fi

echo "== 3. every entry in the volume against 7-Zip's listing"
if [ -f "$ROOT/darwin165/rootfs.slt" ]; then
	python3 "$HERE/verify.py" listing "$IMAGE" "$ROOT/darwin165/rootfs.slt" || fail=1
else
	echo "   skipped: darwin165/rootfs.slt is not here"
fi
echo

echo "== 4. file contents against what 7-Zip extracted"
if [ -d "$ROOT/darwin165/rootfs" ]; then
	python3 "$HERE/verify.py" sample "$IMAGE" "$ROOT/darwin165/rootfs" || fail=1
	echo "   (that is a sample of every kind; --all compares all of them)"
else
	echo "   skipped: darwin165/rootfs is not here"
fi
echo

echo "== 5. the kernel's C against apfs.py${APFS_SUBTREE:+ over $APFS_SUBTREE}"
if "$HERE/build-tool.sh" "$TMP/apfs-tool" > /dev/null; then
	"$TMP/apfs-tool" census "$IMAGE" ${APFS_SUBTREE:+"$APFS_SUBTREE"} 2>/dev/null |
		sort > "$TMP/c.txt"
	python3 "$HERE/verify.py" clines "$IMAGE" ${APFS_SUBTREE:+"$APFS_SUBTREE"} |
		sort > "$TMP/py.txt"
	if diff "$TMP/c.txt" "$TMP/py.txt" > "$TMP/d.txt"; then
		echo "   $(wc -l < "$TMP/c.txt") entries, identical in both readers"
	else
		echo "   $(grep -c '^[<>]' "$TMP/d.txt") differing lines of $(wc -l < "$TMP/py.txt"):"
		head -10 "$TMP/d.txt"
		fail=1
	fi
else
	echo "   skipped: the tool would not build"
	fail=1
fi
echo

echo "== 6. the hash in directory records, as the lookup works it out"
python3 "$HERE/test_namehash.py" "$IMAGE" || fail=1
echo

echo "== 7. every name in the volume looked up by name (and with \"#\" after it, not found)"
if [ -x "$TMP/apfs-tool" ]; then
	"$TMP/apfs-tool" lookups "$IMAGE" || fail=1
else
	echo "   skipped: the tool would not build"
	fail=1
fi

exit $fail
