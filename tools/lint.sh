#!/bin/bash
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.." || exit 1
failed=0

while IFS= read -r script; do
	bash -n "$script" || failed=1
done < <(git ls-files '*.sh')

while IFS= read -r script; do
	python3 -c 'import ast, sys; ast.parse(open(sys.argv[1]).read(), sys.argv[1])' "$script" || failed=1
done < <(git ls-files '*.py')

if command -v shellcheck > /dev/null; then
	shellcheck -S warning kernel/*.sh kernel/deps/*.sh kernel/deps/build/*/*.sh arch/arm64/boot/*.sh darwin/tools/*.sh darwin/userland/*.sh \
		scripts/*.sh workbench/*.sh tools/*.sh build.config.* || failed=1
else
	echo "lint: no shellcheck on this machine: only the syntax was checked"
fi

tools/check-links.py || failed=1
tools/components.py check || failed=1

tools/check-publishable.sh > /dev/null || { tools/check-publishable.sh; failed=1; }

names=$(git grep -hoE 'system[0-9]+-ipad\.apfs' -- get-hakios.sh 'scripts/*.sh' 'guide/*.md' | sort -u)
if [ "$(wc -l <<< "$names")" != 1 ]; then
	echo "lint: the scripts and guides name different system images:" $names
	failed=1
fi

seen_by_programs() {
	sed '1,/^ \*\/$/d' "$1" | awk '/^#ifdef KERNEL$/ { skip = 1; next } skip && /^#endif/ { skip = 0; next } !skip'
}
for copy in userland/userland/src/board/*.h; do
	kernel=include/board/$(basename "$copy")
	[ -f "$kernel" ] || continue
	if ! diff -q <(seen_by_programs "$kernel") <(seen_by_programs "$copy") > /dev/null; then
		echo "lint: $copy does not say what $kernel says to programs:"
		diff <(seen_by_programs "$kernel") <(seen_by_programs "$copy") | head -20
		failed=1
	fi
done

[ $failed = 0 ] && echo "lint: ok"
exit $failed
