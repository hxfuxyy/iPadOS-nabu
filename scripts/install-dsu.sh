#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)

usage() {
	cat <<'EOF'
Usage: scripts/install-dsu.sh [IMAGE]

Installs the iPadOS APFS system image onto the connected Xiaomi Pad 5 via DSU (adb root required).
Defaults to build/system27-ipad.apfs or system27-ipad.apfs.
EOF
}

if [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
	usage
	exit 0
fi

IMAGE=${1:-}
if [ -z "$IMAGE" ]; then
	if [ -f "$REPO/build/system27-ipad.apfs" ]; then
		IMAGE="$REPO/build/system27-ipad.apfs"
	elif [ -f "$REPO/system27-ipad.apfs" ]; then
		IMAGE="$REPO/system27-ipad.apfs"
	else
		echo "install-dsu.sh: system27-ipad.apfs not found; pass path as argument" >&2
		exit 1
	fi
fi

exec bash "$REPO/darwin/tools/dsu-install.sh" "$IMAGE"
