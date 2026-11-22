#!/bin/bash
set -euo pipefail
ROOT=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
mkdir -p "$ROOT/build"
work=$(mktemp -d "$ROOT/build/pci-service.XXXXXX")
trap 'rm -rf "$work"' EXIT
ln -s "$ROOT/kernel/lx/include/lx_os.h" "$work/lx_os.h"
ln -s "$ROOT/kernel/lx/include/lx_pci_service.h" "$work/lx_pci_service.h"
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -O1 -g -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$ROOT/workbench/pci_service_fake" -I"$work" \
    "-DLX_HAKIOS_LX_H=\"$ROOT/include/board/lx.h\"" \
    "$ROOT/kernel/lx/pci-src/lx_pci_service.c" "$ROOT/workbench/pci_service_test.c" \
    -o "$work/test"
ASAN_OPTIONS=detect_leaks=0 "$work/test"
