#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)

usage() {
	cat <<'EOF'
Usage: scripts/logs.sh [--log [OUT] | --lastlog [OUT] | --archive FILE [DIR] | --screenshot [OUT] | --reboot | --stop]

Interacts with the running xnuloader USB channel on Xiaomi Pad 5.
  --log [OUT]         Save current kernel/loader log (default: logs/boot-TIMESTAMP.log)
  --lastlog [OUT]     Save the previous boot from RAM or logdump
  --archive FILE [DIR]  Fetch oslog-N.log or console-N.log (N=1..4, running with pull=1)
  --screenshot [OUT]  Save BGRA 1600x2560 raw framebuffer dump (default: logs/fb-TIMESTAMP.raw)
  --stop              Ask XNU to sync HFS+ and return to loader
  --reboot            Sync HFS+ cleanly and reboot back to Android
EOF
}

MODE="${1:---log}"
case "$MODE" in
-h|--help)
	usage
	exit 0
	;;
--archive)
	case "${2:-}" in
	oslog-[1-4].log|console-[1-4].log) ;;
	*) usage >&2; exit 2 ;;
	esac
	exec "$REPO/darwin/tools/pull-dir.sh" "/private/var/log/hakios/$2" "${3:-$REPO/logs}"
	;;
--log|--lastlog)
	OUT=${2:-"$REPO/logs/boot-$(date +%Y%m%d-%H%M%S).log"}
	mkdir -p "$(dirname "$OUT")"
	fastboot -s xnuloader oem "${MODE#--}"
	fastboot -s xnuloader get_staged "$OUT"
	echo "logs.sh: saved $OUT"
	;;
--screenshot)
	OUT=${2:-"$REPO/logs/fb-$(date +%Y%m%d-%H%M%S).raw"}
	mkdir -p "$(dirname "$OUT")"
	fastboot -s xnuloader oem screenshot
	fastboot -s xnuloader get_staged "$OUT"
	echo "logs.sh: saved $OUT (BGRA 1600x2560, stride 6400)"
	;;
--stop)
	fastboot -s xnuloader oem stop
	;;
--reboot)
	fastboot -s xnuloader reboot
	;;
*)
	echo "logs.sh: unknown option: $MODE" >&2
	usage >&2
	exit 1
	;;
esac
