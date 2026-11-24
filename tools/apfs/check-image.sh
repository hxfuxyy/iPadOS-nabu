#!/bin/bash
set -eu
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd "$HERE/../../userland" && pwd)
APFSPROGS=$ROOT/xnu-deps/build/apfsprogs
APFSPROGS_URL=https://github.com/linux-apfs/apfsprogs.git
APFSPROGS_COMMIT=1bd1c1c2140d13d1b6d2e03379316572bee70aa3

usage() {
	cat <<'EOF'
Usage: tools/apfs/check-image.sh IMAGE [VOLUME=]DIR[,manifest=FILE] ...
EOF
}
[ $# -ge 2 ] || { usage; exit 2; }

if [ ! -x "$APFSPROGS/apfsck/apfsck" ]; then
	if [ ! -d "$APFSPROGS/.git" ]; then
		mkdir -p "$(dirname "$APFSPROGS")"
		git clone -q "$APFSPROGS_URL" "$APFSPROGS"
	fi
	git -C "$APFSPROGS" checkout -q "$APFSPROGS_COMMIT"
	make -C "$APFSPROGS/apfsck" --silent --no-print-directory > /dev/null
fi

TOOL=$ROOT/apfs-work/apfs-tool
stale=""
[ -x "$TOOL" ] || stale=1
. "$HERE/apfs-src.sh"
SRC=$(apfs_src_find "$ROOT")
for f in "$HERE/apfs-tool.c" "$HERE/build-tool.sh" "$SRC"/*.[ch] "$SRC"/libzbitmap/*.[ch]; do
	[ -n "$stale" ] && break
	[ "$f" -nt "$TOOL" ] && stale=1
done
[ -z "$stale" ] || "$HERE/build-tool.sh" "$TOOL" > /dev/null

exec python3 "$HERE/check-image.py" "$@"
