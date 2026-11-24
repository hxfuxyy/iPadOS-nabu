#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)

usage() {
	cat <<'EOF'
Usage: scripts/usb-internet.sh [--uplink IFACE] [--tap NAME] [--serial SERIAL]

Shares the Linux host's internet connection with the Xiaomi Pad 5 over USB
using the xnuloader usbnet bridge (temporary workaround while Wi-Fi join is WIP).

Options:
  --uplink IFACE   Host network interface with internet (auto-detected if omitted)
  --tap NAME       TAP interface name on host (default: hkusb0)
  --serial SERIAL  USB loader serial (default: xnuloader)
  -h, --help       Show this help
EOF
}

UPLINK=""
TAP="hkusb0"
SERIAL="xnuloader"
ORIG_ARGS=("$@")

while [ $# -gt 0 ]; do
	case "$1" in
	--uplink) UPLINK=${2:?--uplink needs an interface name}; shift ;;
	--tap) TAP=${2:?--tap needs an interface name}; shift ;;
	--serial) SERIAL=${2:?--serial needs a serial string}; shift ;;
	-h|--help) usage; exit 0 ;;
	*) echo "usb-internet.sh: unknown option: $1" >&2; usage >&2; exit 1 ;;
	esac
	shift
done

if [ -z "$UPLINK" ]; then
	UPLINK=$(ip route get 1.1.1.1 2>/dev/null | awk '{for(i=1;i<=NF;i++) if($i=="dev"){print $(i+1); exit}}' || true)
fi

if [ -z "$UPLINK" ]; then
	echo "usb-internet.sh: could not detect default internet interface; pass --uplink IFACE" >&2
	exit 1
fi

for cmd in python3 ip iptables; do
	command -v "$cmd" > /dev/null || { echo "usb-internet.sh: missing required command: $cmd" >&2; exit 1; }
done

if ! python3 -c "import usb.core" 2>/dev/null; then
	echo "usb-internet.sh: Python module 'pyusb' is missing (install python-pyusb or python3-usb)" >&2
	exit 1
fi

if [ ! -e /dev/net/tun ]; then
	echo "usb-internet.sh: /dev/net/tun is missing (try: sudo modprobe tun)" >&2
	exit 1
fi

if [ "$(id -u)" -ne 0 ]; then
	exec sudo "$0" --uplink "$UPLINK" --tap "$TAP" --serial "$SERIAL"
fi

echo "usb-internet.sh: starting USB bridge (uplink=$UPLINK, tap=$TAP, serial=$SERIAL)"
echo "usb-internet.sh: press Ctrl+C to stop before running fastboot commands"
exec python3 -u "$REPO/darwin/tools/usbnet-host.py" --uplink "$UPLINK" --tap "$TAP" --serial "$SERIAL"
