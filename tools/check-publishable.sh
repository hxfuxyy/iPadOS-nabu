#!/bin/bash
set -uo pipefail
R=$(cd "$(dirname "$0")/.." && pwd)
cd "$R" || exit 1
bad=0
say() { echo "$*"; bad=1; }
list=$(mktemp)
trap 'rm -f "$list"' EXIT
git ls-files -z -co --exclude-standard | while IFS= read -r -d '' f; do
	[ -f "$f" ] && [ ! -L "$f" ] && printf './%s\0' "$f"
done > "$list"
scan() { xargs -0 -r grep "$@" < "$list"; }

while IFS= read -r -d '' f; do
	case "$f" in *.png|*.jpg|*.jpeg) continue ;; esac
	t=$(file -b "$f")
	case "$f" in
	./firmware/nabu/*)
		case "$t" in *Mach-O*|*"compiled Java"*) say "binary: $f ($t)" ;; esac
		continue ;;
	esac
	case "$t" in
	*"Device Tree"*text*) ;;
	*Mach-O*|*ELF*|*"PE32"*|*"Device Tree"*|LLVM*|*"compiled Java"*) say "binary: $f ($t)" ;;
	esac
	case "$f" in
	*/rc.jobs.*|*/rc.*) ;;
	*.bin|*.mbn|*.mdt|*.b[0-9][0-9]|*.fw|*.im4p|*.img4|*.dmg|*.hfs|*.elf|*.efi|*.fd|*.dtb|*.metallib|*.bc|*.air|*.ipsw|*.img|*.apfs|*.apk|*.raw|*_fw.h|*/identity.h) say "firmware/Apple file name: $f" ;;
	esac
done < "$list"
scan -lI -e "/Users/[a-z]" -e "/home/[a-z]" -e "/private/tmp/[a-z]*-[0-9]*/" | grep -vE "^./tools/check-(publishable.sh|history.py)$" | grep -v "^\./components/metal/" | while read -r f; do echo "home path: $f"; done | grep . && bad=1
scan -lIE "(ghp_[A-Za-z0-9]{20}|github_pat_|AKIA[0-9A-Z]{16}|BEGIN (RSA|OPENSSH|EC) PRIVATE KEY)" | grep -vE "^./tools/check-(publishable.sh|history.py)$" | while read -r f; do echo "secret: $f"; done | grep . && bad=1
me=$(git config user.email)
scan -HIoE "[A-Za-z0-9._%+-]+@(gmail|qq|163|outlook|hotmail|icloud|me)\\.com" | grep -v ":$me\$" | while read -r f; do echo "e-mail: $f"; done | grep . && bad=1
scan -lIi "cl[a]ude\\|anthrop[i]c\\|netusd\\|wannqn\\|oodze" | grep -vE "^./tools/check-(publishable.sh|history.py)$" | while read -r f; do echo "disallowed name: $f"; done | grep . && bad=1
scan -lIi --exclude=export.local "hac[k]ios" | while read -r f; do echo "old name: $f"; done | grep . && bad=1
tr '\0' '\n' < "$list" | grep -i "hac[k]ios" | while read -r f; do echo "old name in path: $f"; done | grep . && bad=1
for f in $(scan -lIE "0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x"); do
	n=$(grep -cE "0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x" "$f")
	case "$f" in ./components/metal/plugin/tests/fixtures/*_bc.hpp) continue ;; esac
	[ "$n" -gt 64 ] && say "byte array ($n rows): $f"
done
[ $bad = 0 ] && echo "nothing found"
exit $bad
