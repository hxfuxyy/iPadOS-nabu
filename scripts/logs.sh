#!/bin/bash
set -euo pipefail

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/.." && pwd)

usage() {
	cat <<'EOF'
Usage: scripts/logs.sh [--check [FILE] | --log [OUT] | --lastlog [OUT] | --archive FILE [DIR] | --screenshot [OUT] | --reboot | --stop]

Interacts with the running xnuloader USB channel on Xiaomi Pad 5.
  --check [FILE]      Say whether the GPU and the interface came up (from FILE, or the running tablet)
  --log [OUT]         Save current kernel/loader log (default: logs/boot-TIMESTAMP.log)
  --lastlog [OUT]     Save the previous boot from RAM or logdump
  --archive FILE [DIR]  Fetch oslog-N.log or console-N.log (N=1..4, running with pull=1)
  --screenshot [OUT]  Save BGRA 1600x2560 raw framebuffer dump (default: logs/fb-TIMESTAMP.raw)
  --stop              Ask XNU to sync HFS+ and return to loader
  --reboot            Sync HFS+ cleanly and reboot back to Android
EOF
}

fetch_log() {
	mkdir -p "$(dirname "$2")"
	fastboot devices | grep -q '^xnuloader' || { echo "logs.sh: the tablet is not running HakiOS or is not connected" >&2; exit 1; }
	fastboot -s xnuloader oem "$1"
	fastboot -s xnuloader get_staged "$2"
	echo "logs.sh: saved $2"
}

check_log() {
	local log=$1 line
	grep -aq 'Darwin Kernel Version' "$log" || { echo "Kernel:     did not start, or this is not a HakiOS log"; return 1; }
	echo "Kernel:     started"
	if line=$(grep -a -m1 'adreno: THE GPU IS NOT STARTED' "$log"); then
		echo "GPU:        NOT WORKING: ${line#*NOT STARTED: }"
		grep -aE '^adreno: .*(FAILED|unsupported|does not|TrustZone returns -)' "$log" | grep -avE 'NOT STARTED|skipped' | tail -n 5 | sed 's/^/            /' || true
		echo
		echo "Without the GPU the processor draws everything: the wallpaper is black and iPadOS is very slow."
		echo "Start it once more. If it repeats, send this text and $log to https://t.me/ipadosnabu"
		return 1
	fi
	if ! grep -aq 'adreno: THE GPU STAYS ON' "$log"; then
		echo "GPU:        still starting, or its lines are missing: wait a minute and run this again"
		return 1
	fi
	echo "GPU:        working"
	if ! grep -aq 'HakiosMetal\[backboardd [0-9]*\]: device:' "$log"; then
		echo "Interface:  not up yet: wait a minute and run this again"
		return 1
	fi
	echo "Interface:  uses the GPU"
	line=$(grep -aoE 'slow render pipeline: .* [0-9.]+ ms' "$log" | awk '{ sum += $(NF - 1) } END { printf "%d", sum / 1000 }') || true
	((${line:-0} < 5)) || echo "Shaders:    $line s spent compiling: normal on the first start, later starts are faster"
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
--check)
	OUT=${2:-}
	if [ -z "$OUT" ]; then
		OUT=$REPO/logs/boot-$(date +%Y%m%d-%H%M%S).log
		fetch_log log "$OUT"
	fi
	[ -f "$OUT" ] || { echo "logs.sh: no $OUT" >&2; exit 1; }
	check_log "$OUT"
	;;
--log|--lastlog)
	fetch_log "${MODE#--}" "${2:-"$REPO/logs/boot-$(date +%Y%m%d-%H%M%S).log"}"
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
