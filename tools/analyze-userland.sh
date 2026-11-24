#!/bin/bash
set -uo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
SDK=${DARWIN_SDK:-${THEOS:-$HOME/theos}/sdks/iPhoneOS16.5.sdk}
[ -d "$SDK" ] || { echo "analyze-userland: no SDK at $SDK (DARWIN_SDK=DIR)" >&2; exit 1; }
why=0
if [ "${1:-}" = --why ]; then
	why=1
	shift
fi
if [ $# -eq 0 ]; then
	mapfile -t files < <(cd "$HERE" && ls userland/userland/src/*.c userland/userland/src/*.m darwin/userland/*.c 2> /dev/null)
else
	files=("$@")
fi
found=0
for f in "${files[@]}"; do
	out=$(cd "$HERE/$(dirname "$f")" && clang -target arm64-apple-ios16.5 -isysroot "$SDK" -I. -I"$HERE/build/boards" \
		-I"$HERE/userland/userland/src" --analyze -Xanalyzer -analyzer-output=text -w "$(basename "$f")" -o /dev/null 2>&1)
	name=$(basename "$f")
	findings=$(grep -E "^$name:[0-9]+:[0-9]+: warning" <<< "$out" | sort -u)
	[ -n "$findings" ] || continue
	found=$((found + $(wc -l <<< "$findings")))
	if [ "$why" = 1 ]; then
		grep -E "^$name:[0-9]+:[0-9]+: (warning|note)" <<< "$out" | sed "s|^|$(dirname "$f")/|"
	else
		while read -r line; do echo "$(dirname "$f")/$line"; done <<< "$findings"
	fi
done
echo "analyze-userland: $found findings in ${#files[@]} files (each for a person to judge)"
