#!/bin/bash
set -e
cd "$(dirname "$(readlink -f "$0")")"
MU=../Mu-Silicium
git -C $MU rev-parse HEAD > BASE
git -C $MU diff -- BootShim Silicon > mu-silicium.patch
rm -rf files
mkdir -p files/Silicon/Silicium/SiliciumPkg/Library/BootManagerLib
cp $MU/Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/XnuLoader.[ch] files/Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/
if [ $# = 2 ]; then
	maker=${1%%/*} phone=${1##*/} out=$2
	mkdir -p "$out/Platforms/$maker" "$out/Resources/Configs" "$out/Resources/DTBs" "$out/Binaries"
	cp -r "$MU/Platforms/$maker/${phone}Pkg" "$out/Platforms/$maker/"
	cp "$MU/Resources/Configs/$phone.toml" "$out/Resources/Configs/"
	cp "$MU/Resources/DTBs/$phone.dtb" "$out/Resources/DTBs/"
	cp -r "$MU/Binaries/$phone" "$out/Binaries/"
	find "$out" -name __pycache__ -prune -exec rm -rf {} +
fi
echo "uefi/export.sh: base $(cut -c1-12 BASE), patch $(wc -l < mu-silicium.patch) lines${2:+, the platform of the phone in $2}"
