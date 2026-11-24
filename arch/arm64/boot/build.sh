#!/bin/bash
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../../.." && pwd)
DT=${IDENTITY:-${IOS:-$TOP/../ios27}/DeviceTree.bin}
cd "$HERE"
if [ -s "$DT" ]; then
	python3 mkidentity.py "$DT" > identity.h.new
elif [ ! -f identity.h ] || grep -q -- '--placeholder' identity.h; then
	python3 mkidentity.py --placeholder > identity.h.new
	echo "build.sh: no iPad device tree ($DT): the loader is built with a placeholder identity, and Darwin will not start" >&2
fi
if [ -f identity.h.new ]; then
	if cmp -s identity.h.new identity.h; then rm identity.h.new; else mv identity.h.new identity.h; fi
fi
"$TOP/tools/boards.py" gen
clang --target=aarch64-unknown-windows -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar \
  -mgeneral-regs-only -O1 -Wall -Wextra -Wno-unused-parameter -I"$TOP/build/boards" ${LOADER_CFLAGS:-} \
  ${LOADER_IDENTITY:+-DLOADER_IDENTITY="\"$(realpath "$LOADER_IDENTITY")\""} -c loader.c -o loader.obj
lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib /base:0xA1000000 /Brepro /out:loader.efi loader.obj
ls -la loader.efi
