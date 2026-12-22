#!/bin/bash
set -euo pipefail

usage() {
	cat <<'EOF'
Usage: darwin/tools/fetch-ipsw.sh [OUT_DIR]

Downloads the official iPadOS 18.6.2 (22G100) IPSW for iPad12,1 directly from Apple's CDN.
Environment overrides:
  IPSW_DEVICE  Apple device identifier (default: iPad12,1)
  IPSW_BUILD   iPadOS build version (default: 22G100)
  IPSW_OUT     Destination directory (default: OUT_DIR or $IOS or ../ios18)
EOF
}

if [ "${1:-}" = "-h" ] || [ "${1:-}" = "--help" ]; then
	usage
	exit 0
fi

HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
DEVICE=${IPSW_DEVICE:-iPad12,1}
BUILD=${IPSW_BUILD:-22G100}
OUT_DIR=${1:-${IPSW_OUT:-${IOS:-$REPO/../ios18}}}

for tool in curl python3 sha1sum; do
	command -v "$tool" > /dev/null || { echo "fetch-ipsw.sh: missing required tool: $tool" >&2; exit 1; }
done

mkdir -p "$OUT_DIR"
OUT_DIR=$(cd "$OUT_DIR" && pwd)

META=$(python3 - "$DEVICE" "$BUILD" <<'PY'
import json
import sys
import urllib.parse
import urllib.request

device, build = sys.argv[1], sys.argv[2]
url = f"https://api.ipsw.me/v4/ipsw/{urllib.parse.quote(device)}/{urllib.parse.quote(build)}"
req = urllib.request.Request(url, headers={"Accept": "application/json", "User-Agent": "iPadOS-nabu-fetch/1.0"})
with urllib.request.urlopen(req, timeout=30) as resp:
    data = json.load(resp)

dl_url = data.get("url", "")
parsed = urllib.parse.urlparse(dl_url)
if parsed.scheme != "https" or not (parsed.netloc.endswith(".apple.com") or parsed.netloc.endswith(".cdn-apple.com")):
    raise SystemExit(f"fetch-ipsw.sh: refusing non-Apple download URL: {dl_url}")

filename = data.get("filename") or parsed.path.rsplit("/", 1)[-1]
sha1 = data.get("sha1sum", "")
filesize = int(data.get("filesize") or 0)
if not filename or not sha1:
    raise SystemExit("fetch-ipsw.sh: incomplete metadata from api.ipsw.me")

print(f"{dl_url}\t{filename}\t{sha1}\t{filesize}")
PY
)

IFS=$'\t' read -r DL_URL FILENAME SHA1 FILESIZE <<< "$META"
TARGET="$OUT_DIR/$FILENAME"

if [ -f "$TARGET" ]; then
	ACTUAL_SIZE=$(stat -c %s "$TARGET")
	if [ "$FILESIZE" -gt 0 ] && [ "$ACTUAL_SIZE" -eq "$FILESIZE" ]; then
		STAMP="$SHA1 $ACTUAL_SIZE $(stat -c %Y "$TARGET")"
		if [ -f "$TARGET.verified" ] && [ "$(cat "$TARGET.verified")" = "$STAMP" ]; then
			echo "fetch-ipsw.sh: $TARGET already verified"
			printf '%s\n' "$TARGET"
			exit 0
		fi
		if printf '%s  %s\n' "$SHA1" "$TARGET" | sha1sum -c --status; then
			printf '%s\n' "$STAMP" > "$TARGET.verified"
			echo "fetch-ipsw.sh: verified existing $TARGET"
			printf '%s\n' "$TARGET"
			exit 0
		fi
	fi
fi

echo "fetch-ipsw.sh: downloading $FILENAME ($DEVICE $BUILD) from Apple CDN..." >&2
printf '%s\n' "$FILESIZE" > "$TARGET.part.size"
curl -L --fail --retry 3 --retry-delay 5 -C - -o "$TARGET.part" "$DL_URL"
rm -f "$TARGET.part.size"
echo "fetch-ipsw.sh: verifying SHA-1 ($SHA1)..." >&2
if ! printf '%s  %s\n' "$SHA1" "$TARGET.part" | sha1sum -c --status; then
	echo "fetch-ipsw.sh: SHA-1 checksum mismatch for $TARGET.part" >&2
	exit 1
fi
mv -f "$TARGET.part" "$TARGET"
printf '%s %s %s\n' "$SHA1" "$(stat -c %s "$TARGET")" "$(stat -c %Y "$TARGET")" > "$TARGET.verified"
echo "fetch-ipsw.sh: saved $TARGET" >&2
printf '%s\n' "$TARGET"
