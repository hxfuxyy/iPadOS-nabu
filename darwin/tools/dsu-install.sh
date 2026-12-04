#!/bin/bash
set -euo pipefail
usage() {
	cat <<'EOF'
Usage: darwin/tools/dsu-install.sh [--update] IMAGE

Installs the system APFS image as an Android DSU via adb (requires root).
With --update, writes IMAGE in-place into the existing system_gsi extents
without wiping userdata_gsi (requires IMAGE size <= existing system_gsi size).
EOF
}

UPDATE=0
while [ $# -gt 0 ]; do
	case "$1" in
		-h|--help) usage; exit 0 ;;
		--update) UPDATE=1; shift ;;
		--) shift; break ;;
		-*) usage >&2; exit 1 ;;
		*) break ;;
	esac
done

[ $# = 1 ] && [ -f "$1" ] || { usage >&2; exit 1; }
IMAGE=$1
SIZE=$(stat -c %s "$IMAGE")
[ "$SIZE" -gt 0 ] && [ $((SIZE % 4096)) = 0 ] || { echo "dsu-install.sh: $IMAGE is not whole 4096-byte blocks" >&2; exit 1; }
TMP=/data/local/tmp/darwin-dsu.apfs
su() { adb shell "su -c '$1'"; }

if [ "$UPDATE" = 1 ]; then
	command -v python3 >/dev/null || { echo "dsu-install.sh: python3 is required for --update" >&2; exit 1; }
	su "gsi_tool status" | grep -q "^installed" || {
		echo "dsu-install.sh: no existing DSU installation found; run without --update for a full install" >&2
		exit 1
	}
	ACTIVE=$(su "cat /metadata/gsi/dsu/active 2>/dev/null || true" | tr -d '\r\n[:space:]')
	if [ -z "$ACTIVE" ]; then
		ACTIVE=$(su "ls -1 /metadata/gsi/dsu/*/lp_metadata 2>/dev/null || true" | tr -d '\r' | sed -n 's|^/metadata/gsi/dsu/\([^/]*\)/lp_metadata$|\1|p')
		[ "$(printf '%s\n' "$ACTIVE" | sed '/^$/d' | wc -l)" = 1 ] || {
			echo "dsu-install.sh: could not determine active DSU slot under /metadata/gsi/dsu" >&2
			exit 1
		}
	fi
	[[ $ACTIVE =~ ^[a-zA-Z0-9._-]+$ ]] || { echo "dsu-install.sh: invalid active DSU slot name: $ACTIVE" >&2; exit 1; }

	LP_TMP=$(mktemp "${TMPDIR:-/tmp}/hakios-lp-metadata.XXXXXXXX")
	trap 'rm -f -- "$LP_TMP"' EXIT
	adb exec-out "su -c 'cat /metadata/gsi/dsu/$ACTIVE/lp_metadata'" > "$LP_TMP"
	[ -s "$LP_TMP" ] || { echo "dsu-install.sh: could not read /metadata/gsi/dsu/$ACTIVE/lp_metadata" >&2; exit 1; }

	PLAN=$(python3 - "$LP_TMP" "$SIZE" <<'PY'
import hashlib
from pathlib import Path
import struct
import sys

def u32(p, at):
    return struct.unpack_from('<I', p, at)[0]

def checked_hash(p, at):
    expected = p[at:at + 32]
    if hashlib.sha256(p[:at] + bytes(32) + p[at + 32:]).digest() != expected:
        raise ValueError('LP checksum mismatch')

lp_path, new_size = sys.argv[1], int(sys.argv[2])
if new_size <= 0 or new_size % 4096 != 0:
    raise SystemExit('dsu-install.sh: image size must be a positive multiple of 4096 bytes')

p = Path(lp_path).read_bytes()
if len(p) < 4224 or u32(p, 0) != 0x616c4467 or u32(p, 4) != 52:
    raise SystemExit('dsu-install.sh: invalid LP geometry')
try:
    checked_hash(p[:52], 8)
    h = p[4096:]
    hs, ts = u32(h, 8), u32(h, 44)
    if u32(h, 0) != 0x414c5030 or hs not in (128, 256) or hs + ts > len(h):
        raise ValueError('invalid LP header or table bounds')
    checked_hash(h[:hs], 12)
    t = h[hs:hs + ts]
    if hashlib.sha256(t).digest() != h[48:80]:
        raise ValueError('LP tables checksum mismatch')
    po, pn, ps = struct.unpack_from('<III', h, 80)
    eo, en, es = struct.unpack_from('<III', h, 92)
    do, dn, ds = struct.unpack_from('<III', h, 116)
    if ps != 52 or es != 24 or ds != 64:
        raise ValueError('unexpected LP descriptor stride')
    if po + pn * ps > ts or eo + en * es > ts or do + dn * ds > ts or dn != 1:
        raise ValueError('invalid LP table bounds or block device count')
    dev = t[do:do + ds]
    first_sector, _, _, dev_size = struct.unpack_from('<QIIQ', dev, 0)
    dev_name = dev[24:60].split(b'\0', 1)[0].decode('ascii')
    if dev_name != 'userdata' or first_sector % 8 != 0 or dev_size % 4096 != 0:
        raise ValueError('unexpected LP block device')
    dev_sectors = dev_size // 512
    all_extents = []
    for j in range(en):
        n, kind, sector, source = struct.unpack_from('<QIQI', t, eo + j * es)
        if n == 0 or n % 8 != 0 or sector % 8 != 0 or kind != 0 or source != 0:
            raise ValueError(f'extent {j} is not 4096-byte aligned linear userdata')
        if sector < first_sector or n > dev_sectors or sector > dev_sectors - n:
            raise ValueError(f'extent {j} out of userdata bounds')
        all_extents.append((sector, n))
    for i in range(len(all_extents)):
        si, ni = all_extents[i]
        for j in range(i):
            sj, nj = all_extents[j]
            if si < sj + nj and sj < si + ni:
                raise ValueError(f'overlapping extents {j} and {i}')
    parts = {}
    for i in range(pn):
        part = t[po + i * ps:po + (i + 1) * ps]
        name = part[:36].split(b'\0', 1)[0].decode('ascii')
        first, count = struct.unpack_from('<II', part, 40)
        if count == 0 or first + count > en or name in parts:
            raise ValueError(f'invalid partition {name!r}')
        parts[name] = [all_extents[j] for j in range(first, first + count)]
except (ValueError, struct.error, UnicodeDecodeError) as exc:
    raise SystemExit(f'dsu-install.sh: invalid lp_metadata: {exc}')

if 'system_gsi' not in parts:
    raise SystemExit('dsu-install.sh: system_gsi not found in lp_metadata')

sys_extents = parts['system_gsi']
data_extents = parts.get('userdata_gsi', [])
for ss, sn in sys_extents:
    for ds_sec, dn_sec in data_extents:
        if ss < ds_sec + dn_sec and ds_sec < ss + sn:
            raise SystemExit('dsu-install.sh: system_gsi overlaps userdata_gsi')

existing_size = sum(n * 512 for _, n in sys_extents)
if new_size > existing_size:
    raise SystemExit(
        f'dsu-install.sh: new image ({new_size} bytes) exceeds existing system_gsi ({existing_size} bytes); '
        'a full reinstall without --update is required'
    )

print(f'META {dev_size} {existing_size}')
rem_blocks = new_size // 4096
src_block = 0
for sector, count in sys_extents:
    if rem_blocks == 0:
        break
    ext_blocks = count // 8
    take = min(rem_blocks, ext_blocks)
    print(f'WRITE {src_block} {sector // 8} {take}')
    src_block += take
    rem_blocks -= take
if rem_blocks != 0:
    raise SystemExit('dsu-install.sh: internal extent accounting error')
PY
)
	DEV_SIZE=$(printf '%s\n' "$PLAN" | awk '$1 == "META" { print $2; exit }')
	EXISTING_SIZE=$(printf '%s\n' "$PLAN" | awk '$1 == "META" { print $3; exit }')
	ACTUAL_DEV_SIZE=$(su "blockdev --getsize64 /dev/block/by-name/userdata" | tr -d '\r\n[:space:]')
	[ "$ACTUAL_DEV_SIZE" = "$DEV_SIZE" ] || {
		echo "dsu-install.sh: userdata size mismatch (device $ACTUAL_DEV_SIZE vs lp_metadata $DEV_SIZE)" >&2
		exit 1
	}

	echo "dsu-install.sh: updating system_gsi in-place ($SIZE <= $EXISTING_SIZE bytes, slot $ACTIVE)"
	adb push "$IMAGE" "$TMP"
	cleanup_remote() {
		su "rm -f $TMP" >/dev/null 2>&1 || true
		rm -f -- "$LP_TMP"
	}
	trap cleanup_remote EXIT
	while read -r tag skip seek count; do
		[ "$tag" = "WRITE" ] || continue
		su "dd if=$TMP of=/dev/block/by-name/userdata bs=4096 skip=$skip seek=$seek count=$count conv=notrunc,fsync" < /dev/null
	done <<< "$PLAN"
	su "rm -f $TMP"
	su "gsi_tool disable" || true
	su "gsi_tool status"
	echo "dsu-install.sh: done (userdata_gsi preserved); boot the loader with ufs=2 and root26-dsu.apfs as the RAM disk"
	exit 0
fi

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
