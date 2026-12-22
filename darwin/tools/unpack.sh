#!/bin/bash
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
usage() {
	cat <<'EOF'
Usage:
  darwin/tools/unpack.sh [--consume] IPSW [DIR]
  darwin/tools/unpack.sh --fetch [DIR]

Extracts rootfs, cryptexes, dyld cache, var.skel and DeviceTree.bin into DIR.
With --fetch, downloads the official iPad12,1 22G100 IPSW from Apple CDN first.
Use --consume with a disposable IPSW to remove it after staging all required members.
EOF
}
consume=0
if [ "${1:-}" = "--consume" ]; then
	consume=1
	shift
fi
if [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
	usage
	exit 0
fi
[ $# -ge 1 ] && [ $# -le 2 ] || { usage >&2; exit 1; }
if [ "$1" = "--fetch" ]; then
	[ "$consume" = 0 ] || { usage >&2; exit 1; }
	OUT=${2:-${IOS:-$REPO/../ios18}}
	mkdir -p "$OUT"
	IPSW=$("$HERE/fetch-ipsw.sh" "$OUT" | tail -n 1)
else
	IPSW=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
	[ -f "$IPSW" ] || { echo "unpack.sh: $1: no such file" >&2; exit 1; }
	OUT=${2:-$(dirname "$IPSW")}
fi
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
for tool in unzip 7z ipsw cc python3; do
	command -v $tool > /dev/null || { echo "unpack.sh: $tool is not installed" >&2; exit 1; }
done
WORK=$OUT/unpack.tmp
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT
UNZBM=$WORK/unzbm
cc -O2 -w -o "$UNZBM" "$REPO/kernel/deps/build/lzbitmap/unzbm.c" "$REPO/kernel/deps/build/lzbitmap/libzbitmap.c"

unzip -o -q "$IPSW" BuildManifest.plist -d "$OUT"
python3 - "$OUT/BuildManifest.plist" > "$WORK/parts" <<'PY'
import plistlib, sys
manifest = plistlib.load(open(sys.argv[1], 'rb'))
identity = manifest['BuildIdentities'][0]['Manifest']
print('version', manifest['ProductVersion'], manifest['ProductBuildVersion'])
for key, name in (('OS', 'rootfs'), ('Cryptex1,SystemOS', 'cryptex/os'), ('Cryptex1,AppOS', 'cryptex/app'),
                  ('DeviceTree', 'devicetree')):
    if key in identity:
        print(name, identity[key]['Info']['Path'])
PY
read -r _ version build < <(grep '^version ' "$WORK/parts")
echo "unpack.sh: iOS $version ($build) into $OUT"

links() {
	python3 - "$1" "$2" <<'PY'
import os, sys
root, made = sys.argv[1], 0
for line in open(sys.argv[2], errors='replace'):
    if 'link' not in line or 'was ignored : ' not in line:
        continue
    path, target = line.split('was ignored : ', 1)[1].rstrip('\n').split(' : ', 1)
    place = os.path.join(root, path)
    if os.path.lexists(place):
        if os.path.islink(place) or not os.path.isfile(place) or os.path.getsize(place) != 0:
            sys.exit(f'unpack.sh: {place} is not the empty file 7z leaves for a link')
        os.unlink(place)
    os.makedirs(os.path.dirname(place), exist_ok=True)
    os.symlink(target, place)
    made += 1
if made:
    print(f'unpack.sh: {made} links made in {root}')
base, mended = os.path.abspath(root) + '/', 0
for dp, dn, fns in os.walk(root):
    for name in dn + fns:
        place = os.path.join(dp, name)
        if os.path.islink(place) and os.readlink(place).startswith(base):
            target = os.readlink(place)[len(base) - 1:]
            os.unlink(place)
            os.symlink(target, place)
            mended += 1
if mended:
    print(f'unpack.sh: {mended} absolute links in {root} given back their own targets')
PY
}

extract_part() {
	if [ "$consume" = 0 ]; then
		unzip -o -q -j "$IPSW" "$1" -d "$WORK"
	fi
}

if [ "$consume" = 1 ]; then
	while read -r name path; do
		case "$name" in
		rootfs | cryptex/os | cryptex/app | devicetree)
			unzip -o -q -j "$IPSW" "$path" -d "$WORK" ;;
		esac
	done < "$WORK/parts"
	rm -- "$IPSW"
fi

image() {
	local image
	image=$WORK/$(basename "$1")
	extract_part "$1"
	if [ "${image%.aea}" != "$image" ]; then
		(cd "$WORK" && ipsw fw aea "$image" -o "$WORK" > /dev/null 2>&1)
		rm "$image"
		image=${image%.aea}
	fi
	echo "$image"
}

var_skel() {
	7z l -slt "$1" > "$WORK/listing" 2> /dev/null || true
	python3 "$HERE/mkvarskel.py" "$WORK/listing" > "$OUT/var.skel"
	rm "$WORK/listing"
	echo "unpack.sh: var.skel: $(grep -c . "$OUT/var.skel") entries"
}

unpack() {
	local dir=$OUT/$1 image
	if [ -f "$dir/.done" ]; then
		echo "unpack.sh: $1: there already ($dir/.done)"
		if [ "$1" = rootfs ] && [ ! -s "$OUT/var.skel" ]; then
			image=$(image "$2")
			var_skel "$image"
			rm "$image"
		fi
		return
	fi
	rm -rf "$dir"
	echo "unpack.sh: $1: $2"
	image=$(image "$2")
	7z x -y -snl "$image" -o"$dir" > "$WORK/7z.log" 2>&1 || true
	[ "$1" = rootfs ] && var_skel "$image"
	rm "$image"
	if ! grep -q '^Everything is Ok' "$WORK/7z.log"; then
		if grep -E '^ERROR' "$WORK/7z.log" | grep -v -e 'link .*was ignored' -e 'Unsupported Method' | grep -q .; then
			grep -E '^ERROR' "$WORK/7z.log" | grep -v -e 'link .*was ignored' -e 'Unsupported Method' | head >&2
			echo "unpack.sh: $1: 7z failed (its log: $WORK/7z.log)" >&2
			trap - EXIT
			exit 1
		fi
	fi
	find "$dir" -type f -name '*:com.apple.decmpfs' -print0 | sed -z 's/:com\.apple\.decmpfs$//' |
		xargs -0 -r -n 200 "$UNZBM"
	local left
	left=$(find "$dir" -name '*:com.apple.*' | wc -l)
	[ "$left" -eq 0 ] || { echo "unpack.sh: $1: $left files are still compressed" >&2; exit 1; }
	links "$dir" "$WORK/7z.log"
	touch "$dir/.done"
	echo "unpack.sh: $1: $(du -sh "$dir" | cut -f1)"
}

while read -r name path; do
	case "$name" in
	rootfs | cryptex/os | cryptex/app) unpack "$name" "$path" ;;
	devicetree)
		extract_part "$path"
		ipsw img4 im4p extract "$WORK/$(basename "$path")" -o "$OUT/DeviceTree.bin" > /dev/null 2>&1
		echo "unpack.sh: the device tree: $(basename "$path")" ;;
	esac
done < "$WORK/parts"
ln -sfn cryptex/os/System/Library/Caches/com.apple.dyld "$OUT/dyld"
echo "unpack.sh: done: iOS $version ($build) in $OUT"
