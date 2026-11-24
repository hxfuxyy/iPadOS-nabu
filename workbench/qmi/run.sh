#!/bin/bash
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
B=$(mktemp -d)
trap 'rm -rf "$B"' EXIT
"$HERE/../../tools/kernel-view.sh" "$B/kernel"
K=$B/kernel/bsd
FLAGS=(-std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -pthread)
if [ -n "${ATH11K:-}" ] && [ -f "$ATH11K/qmi.c" ]; then
	"$HERE/extract.py" "$ATH11K" > "$B/tables.inc"
	"${CC:-cc}" "${FLAGS[@]}" -I"$K" -I"$B" -I"$HERE/shim" -I"$ATH11K" -o "$B/test" "$HERE/test_qmi.c" "$K/dev/board/qmi.c"
	echo "qmi: with ath11k's tables from $ATH11K"
else
	echo "qmi: no ath11k sources (ATH11K=DIR): only the tests that need none"
	"${CC:-cc}" "${FLAGS[@]}" -DNO_ATH11K -I"$K" -o "$B/test" "$HERE/test_qmi.c" "$K/dev/board/qmi.c"
fi
"$B/test"
