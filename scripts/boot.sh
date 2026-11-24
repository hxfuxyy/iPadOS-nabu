#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)

usage() {
	cat <<'EOF'
Usage: scripts/boot.sh [IMAGE]

Boots hakios.img in RAM on the Xiaomi Pad 5 over fastboot.
If the tablet is in Android (adb), reboots it to bootloader first.
Defaults to build/hakios.img or hakios.img.
EOF
}

if [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
	usage
	exit 0
fi

IMG=${1:-}
if [ -z "$IMG" ]; then
	if [ -f "$REPO/build/hakios.img" ]; then
		IMG="$REPO/build/hakios.img"
	elif [ -f "$REPO/hakios.img" ]; then
		IMG="$REPO/hakios.img"
	else
		echo "boot.sh: hakios.img not found; build it first or pass path" >&2
		exit 1
	fi
fi

[ -f "$IMG" ] || { echo "boot.sh: missing image: $IMG" >&2; exit 1; }

if command -v adb >/dev/null 2>&1 && adb get-state 2>/dev/null | grep -q '^device$'; then
	echo "boot.sh: rebooting tablet from Android to fastboot..."
	adb reboot bootloader
	sleep 4
fi

echo "boot.sh: waiting for fastboot device..."
fastboot wait-for-device
echo "boot.sh: booting $IMG"
exec fastboot boot "$IMG"
