#!/bin/bash
# Pull a directory's regular files via the resident loader; boot with pull=1.
# FASTBOOT, FASTBOOT_SERIAL, PULL_TIMEOUT (seconds, default 120) may be set.
set -euo pipefail
[ "$#" = 2 ] || { echo "usage: $0 DIR OUTDIR (tablet booted with pull=1)" >&2; exit 2; }
RN=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# Standard fastboot commands are limited to 64 bytes including the terminator.
python3 - "$1" <<'PY'
import os, sys
path = os.fsencode(sys.argv[1])
if not path.startswith(b'/') or len(b'oem pull request ' + path) > 63 or any(c in path for c in (b'\n', b'\r')):
    sys.exit('pull: absolute DIR must fit the 63-byte fastboot command (46 path bytes)')
PY
fb=("${FASTBOOT:-fastboot}" -s "${FASTBOOT_SERIAL:-xnuloader}")
timeout=${PULL_TIMEOUT:-120}
[[ "$timeout" =~ ^[1-9][0-9]*$ ]] || { echo 'pull: invalid PULL_TIMEOUT' >&2; exit 2; }
# A private staging directory prevents a failed transfer from being extracted.
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"${fb[@]}" oem "pull request $1"
deadline=$((SECONDS + timeout))
while :; do
    status=$("${fb[@]}" oem "pull status" 2>&1) || { echo "$status" >&2; exit 1; }
    if [[ "$status" == *ready* ]]; then break; fi
    if [[ "$status" == *error* ]]; then echo "pull: tablet could not pack $1 (see oem log)" >&2; exit 1; fi
    if (( SECONDS >= deadline )); then echo 'pull: timed out waiting for tablet exporter' >&2; exit 1; fi
    sleep 1
done
"${fb[@]}" oem "pull stage"
"${fb[@]}" get_staged "$work/files.hkp"
python3 "$RN/pull-unpack.py" "$work/files.hkp" "$2"
