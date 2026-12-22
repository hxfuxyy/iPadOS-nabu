#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
IMAGE_NAME=system27-ipad.apfs
ARCHIVE=$IMAGE_NAME.zst
MANIFEST=SHA256SUMS.txt

usage() {
	cat <<'EOF'
Usage: scripts/install-dsu.sh [--update] [FOLDER | IMAGE]

Installs the iPadOS APFS system image onto the connected Xiaomi Pad 5 via DSU (adb root required).
With --update, updates system_gsi in-place without wiping userdata_gsi.
A local archive folder must contain
SHA256SUMS.txt and the listed system image assets. Archive inputs require sha256sum and zstd.
IMAGE may be a joined .apfs or .apfs.zst file.
Defaults to build/system27-ipad.apfs or system27-ipad.apfs.
EOF
}

fail() {
	printf 'install-dsu.sh: %s\n' "$1" >&2
	exit 1
}

stream_verified() {
	local folder=$1 line digest asset path actual expected count=0 whole=0
	local checksum_line='^([0-9a-f]{64}) [ *]([a-zA-Z0-9_.-]+)$'
	while IFS= read -r line || [ -n "$line" ]; do
		[[ $line =~ $checksum_line ]] || fail "invalid entry in $folder/$MANIFEST"
		digest=${BASH_REMATCH[1]}
		asset=${BASH_REMATCH[2]}
		case "$asset" in
			"$ARCHIVE")
				[ "$count" = 0 ] || fail "conflicting system image entries in $MANIFEST"
				whole=1
				;;
			"$ARCHIVE".part*)
				printf -v expected '%s.part%02d' "$ARCHIVE" "$count"
				[ "$whole" = 0 ] && [ "$asset" = "$expected" ] ||
					fail "unexpected system image part $asset in $MANIFEST"
				;;
			*) continue ;;
		esac
		count=$((count + 1))
		path=$folder/$asset
		[ -f "$path" ] || fail "missing $path"
		actual=$(sha256sum < "$path") || fail "could not hash $path"
		[ "${actual%% *}" = "$digest" ] || fail "SHA-256 mismatch for $asset"
		printf 'install-dsu.sh: verified %s\n' "$asset" >&2
		cat -- "$path" || fail "could not read $path"
	done < "$folder/$MANIFEST"
	[ "$count" -gt 0 ] || fail "no system image entries in $folder/$MANIFEST"
}

installer_args=()
while [ "$#" -gt 0 ]; do
	case "$1" in
		-h|--help)
			usage
			exit 0
			;;
		--update)
			installer_args+=(--update)
			shift
			;;
		--)
			shift
			break
			;;
		-*)
			fail "unknown option: $1"
			;;
		*)
			break
			;;
	esac
done

[ "$#" -le 1 ] || { usage >&2; exit 1; }
source_path=${1:-}
if [ -z "$source_path" ]; then
	if [ -f "$REPO/build/$IMAGE_NAME" ]; then
		source_path=$REPO/build/$IMAGE_NAME
	elif [ -f "$REPO/$IMAGE_NAME" ]; then
		source_path=$REPO/$IMAGE_NAME
	else
		fail "$IMAGE_NAME not found; pass a folder or image"
	fi
fi

installer=$REPO/darwin/tools/dsu-install.sh
folder=
if [ -d "$source_path" ]; then
	if [ -f "$source_path/$MANIFEST" ]; then
		folder=$source_path
	elif [ -f "$source_path/$IMAGE_NAME" ]; then
		source_path=$source_path/$IMAGE_NAME
	elif [ -f "$source_path/$ARCHIVE" ]; then
		source_path=$source_path/$ARCHIVE
	else
		fail "missing $MANIFEST in $source_path"
	fi
elif [ ! -f "$source_path" ]; then
	fail "input path not found: $source_path"
fi

if [ -z "$folder" ] && [[ $source_path != *.zst ]]; then
	[[ $source_path != *.zst.part* ]] || fail "pass the folder containing $MANIFEST and all parts"
	exec bash "$installer" ${installer_args[@]+"${installer_args[@]}"} "$source_path"
fi

command -v zstd >/dev/null || fail "zstd is required"
if [ -n "$folder" ]; then
	command -v sha256sum >/dev/null || fail "sha256sum is required"
fi

scratch=$(mktemp -d "${TMPDIR:-/tmp}/hakios-dsu.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
image=$scratch/$IMAGE_NAME


if [ -n "$folder" ]; then
	stream_verified "$folder" | zstd -dc > "$image" || fail "could not assemble the system image"
else
	zstd -dc -- "$source_path" > "$image" || fail "could not decompress $source_path"
fi

[ -s "$image" ] || fail "the system image is empty"
bash "$installer" ${installer_args[@]+"${installer_args[@]}"} "$image"
