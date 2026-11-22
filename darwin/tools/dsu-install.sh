#!/bin/bash
# Install a Darwin system image as the phone's Android DSU image, from Android with root, so that the kernel reads the
# system volume from the storage (boot-arg ufs=2: the loader serves it as the partition "dsu", /dev/ufs_dsu) instead of
# holding all of it in memory. Boot with the small image root26-dsu.apfs (darwin/userland/root26-darwin.sh).
#
#   darwin/tools/dsu-install.sh IMAGE          adb, a phone in Android with su
#
# What it writes: the DSU image Android's gsid keeps in userdata as a file of its own (/data/gsi/dsu/), through gsi_tool.
# No partition is written. The image is copied to /data/local/tmp first and given to gsi_tool through a pipe: gsid may
# not read a file of the shell's (SELinux, shell_data_file), a pipe it may.
# On the Xiaomi Pad 5's Android the phone then restarts by itself into the DSU, which is no Android system: that start
# fails and the phone stops in fastboot -- where the loader is started from (darwin/tools: fastboot boot, ufs=2). The
# next start of Android finds the DSU failed and disables it ("gsi_tool status": installed, disabled): Android keeps
# starting its own system, and only the loader reads the image. If the phone stays in Android, the DSU is disabled here.
# The DSU's own userdata (userdata_gsi) is made small; nothing uses it.
set -euo pipefail
[ $# = 1 ] && [ -f "$1" ] || { sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 1; }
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
	# (gsi_tool leaves it enabled for the next start: Android would start from it)
	su "gsi_tool disable" || true
	su "gsi_tool status"
else
	echo "dsu-install.sh: the phone is restarting (into the DSU, which fails: it stops in fastboot)"
fi
echo "dsu-install.sh: done; boot the loader with ufs=2 and root26-dsu.apfs as the RAM disk"
