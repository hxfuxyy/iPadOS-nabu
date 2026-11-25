#!/bin/bash
set -e
usage() {
	cat <<'EOF'
Usage:
  darwin/tools/metal-cache-pull.sh ADDRESS
  darwin/tools/metal-cache-pull.sh --usb
EOF
}
[ -n "${1:-}" ] || { usage >&2; exit 2; }
RN=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$RN/userland/env.sh"
KEY=${SSH_KEY:-$(cd "$IOS_REPO/.." && pwd)/ssh/id_phone}
OUT=$OBJ/metal-cache-seed
NEW=$OUT.new
rm -rf "$NEW"
mkdir -p "$NEW" "$OUT"
usb_ok=0
for dir in /private/var/db/hakios-metal-cache /private/var/tmp/hakios-metal-cache; do
	if [ "$1" = --usb ]; then
		if "$RN/tools/pull-dir.sh" "$dir" "$NEW/usb"; then
			usb_ok=1
			find "$NEW/usb" -type f -name '*.stage' -exec cp {} "$NEW/" \;
		fi
		rm -rf "$NEW/usb"
		continue
	fi
	scp -O -q -i "$KEY" -o StrictHostKeyChecking=accept-new "root@$1:$dir/*.stage" "$NEW/" 2> /dev/null && break
done
if [ "$1" = --usb ] && [ "$usb_ok" = 0 ]; then
	rm -rf "$NEW"
	echo "metal-cache-pull: both USB cache pulls failed" >&2
	exit 1
fi
n=$(find "$NEW" -maxdepth 1 -name '*.stage' | wc -l)
cp "$NEW"/*.stage "$OUT/" 2> /dev/null || true
rm -rf "$NEW"
echo "metal-cache-pull: $n stages from the phone; $(find "$OUT" -maxdepth 1 -mindepth 1 | wc -l) in $OUT ($(du -sh "$OUT" | cut -f1)); root26-darwin.sh carries them"
