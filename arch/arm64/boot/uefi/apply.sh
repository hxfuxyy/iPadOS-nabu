#!/bin/bash
set -e
[ $# = 1 ] && [ -d "$1" ] || { echo "usage: uefi/apply.sh PHONE_FILES (a device package's UEFI files/)" >&2; exit 2; }
PHONE=$(cd "$1" && pwd)
cd "$(dirname "$(readlink -f "$0")")"
MU=../Mu-Silicium
[ -e $MU ] && { echo "uefi/apply.sh: $MU already exists"; exit 1; }
git clone https://github.com/Project-Silicium/Mu-Silicium.git $MU
git -C $MU checkout -q "$(cat BASE)"
git -C $MU submodule update --init --recursive
git -C $MU apply --whitespace=nowarn "$PWD/mu-silicium.patch"
cp -r files/. $MU/
python3 branding/banner.py $MU/Silicon/Silicium/SiliciumPkg/Include/Resources
cp -r "$PHONE"/. $MU/
echo "uefi/apply.sh: done; next: the phone's UEFI README"
