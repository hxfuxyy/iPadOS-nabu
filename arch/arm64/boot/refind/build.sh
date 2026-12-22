#!/bin/sh
# Build the standalone ARM64 UEFI chainloader (hakios.efi) for rEFInd.
set -eu
DIR=$(cd "$(dirname "$0")" && pwd)
OUT="${1:-$DIR/hakios.efi}"
OBJ="${OUT%.efi}.obj"

mkdir -p "$(dirname "$OUT")"

clang \
	--target=aarch64-unknown-windows \
	-ffreestanding \
	-fno-builtin \
	-fno-stack-protector \
	-fshort-wchar \
	-mgeneral-regs-only \
	-O2 \
	-Wall -Wextra -Werror \
	-c "$DIR/hakios.c" \
	-o "$OBJ"

lld-link \
	/subsystem:efi_application \
	/entry:efi_main \
	/nodefaultlib \
	/base:0xA1000000 \
	/Brepro \
	"/out:$OUT" \
	"$OBJ"

rm -f "$OBJ"
ls -la "$OUT"
