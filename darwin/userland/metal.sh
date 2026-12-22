#!/bin/bash
set -e
RN=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source "$RN/userland/env.sh"
M=$IOS_REPO/components/metal/plugin
export IOS_ARCH=arm64e
mkdir -p "$OBJ"
"$M/tools/mk-mesa.sh" > "$OBJ/mk-mesa.log" 2>&1 || { tail -20 "$OBJ/mk-mesa.log" >&2; exit 1; }
make -s -C "$M" ios MESA=1 IOS_ARCH=$IOS_ARCH XNUDEPS="$XNUDEPS" -j"$(nproc)"
MESA_LIBS=$(make -s -C "$M" -f /dev/stdin IOS_ARCH=$IOS_ARCH XNUDEPS="$XNUDEPS" print <<'MK'
include tools/compiler.mk
print:
	@echo $(HAKIOS_METAL_IOS_MESA_LIBS)
MK
)
M2V_LEFT=
for f in open first_problem status formats variant_hook; do
	M2V_LEFT="$M2V_LEFT -Wl,-U,_native_bridge_metal_$f"
done
$DYN -O2 -bundle -framework Foundation -framework IOKit -framework IOSurface -framework Metal -lobjc \
	-I"$M/include" -I"$M/plugin" -I"$M/out/gen" -o "$OBJ/HakiosMetal" "$M/plugin/HakiosMetalCA.m" "$M/plugin/ca_paths.c" "$M/out/ios/libhakios-metal.a" $MESA_LIBS -lc++ \
	$M2V_LEFT
"$PACSTRIP" macho "$OBJ/HakiosMetal" "$OBJ/HakiosMetal.strip" > /dev/null && mv "$OBJ/HakiosMetal.strip" "$OBJ/HakiosMetal"
"$LDID" -S "$OBJ/HakiosMetal"
echo "  HakiosMetal: $(file -b "$OBJ/HakiosMetal" | cut -c1-60), $(stat -c %s "$OBJ/HakiosMetal") bytes"
