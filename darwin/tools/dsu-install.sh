#!/bin/bash
set -euo pipefail
usage() {
	cat <<'EOF'
Usage: darwin/tools/dsu-install.sh IMAGE

Installs the system APFS image as an Android DSU via adb (requires root).
EOF
}
[ $# = 1 ] && [ -f "$1" ] || { usage >&2; exit 1; }
IMAGE=$1
SIZE=$(stat -c %s "$IMAGE")
[ $((SIZE % 4096)) = 0 ] || { echo "dsu-install.sh: $IMAGE is not whole 4096-byte blocks" >&2; exit 1; }
TMP=/data/local/tmp/darwin-dsu.apfs
su() { adb shell "su -c '$1'"; }

echo "dsu-install.sh: copying $IMAGE ($SIZE bytes) to the phone"
adb push "$IMAGE" "$TMP"
su "gsi_tool status" | grep -q "^installed" && { echo "dsu-install.sh: removing the DSU image there"; su "gsi_tool wipe"; }
echo "dsu-install.sh: installing"
su "cat $TMP | gsi_tool install --gsi-size $SIZE --userdata-size 2147483648 > /dev/null; echo gsi_tool: \$?; rm -f $TMP" | tr '\r' '\n' | tail -1
sleep 10
if adb get-state 2>/dev/null | grep -q device; then
	su "gsi_tool disable" || true
	su "gsi_tool status"
else
	echo "dsu-install.sh: the phone is restarting (into the DSU, which fails: it stops in fastboot)"
fi
echo "dsu-install.sh: done; boot the loader with ufs=2 and root26-dsu.apfs as the RAM disk"
