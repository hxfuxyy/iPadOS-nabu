#!/bin/bash
# The four CPU face models that unlocking with the front camera needs and the iPad's IPSW leaves out, taken from Apple's iOS 16.5 for the iPhone X:
# its root file system image (4.7 GB, one member of the IPSW) is downloaded from Apple, the models (18 MB) are unpacked and
# checked, and the image is deleted. They are Apple's files and never part of this repository.
#   fetch-models.sh DIR      IPSW16=FILE: an iPhone10,3 / 10,6 16.5 (20F66) IPSW already on disk
set -euo pipefail
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
out=${1:?usage: fetch-models.sh DIR}
vision=System/Library/Frameworks/Vision.framework
member=096-04088-077.dmg
names=(facerec_fp3.1.3b_fa1.3.espresso.weights_nonane facerec_fa1.3_lightweight_fp16.espresso.weights_nonane
	landmarksflow-gwkf986dmy_63053_plus_8dtz95rnyx_quantized.espresso.weights faceSemantics_v1_15class_quant.espresso.weights_nonane)
sums=(46d73c78cc8230c132fbcc95daae7161762a6e5809242049fd5d5a80fe3d42c8 fd25ad356b7d03b8613e9d8ac4b851b7d3b604ff5f8ae68bc8cce3e8d9937d4b
	f52f4292b1e8ef16a10fe9a99920baa84fe3ec0ba0f351dd52f386d5461aa401 07274f2906d9d0ec0f61180b1f596407f630a5eb5f48961b87d757ed71809645)
check() {
	local i
	for i in "${!names[@]}"; do
		printf '%s  %s\n' "${sums[i]}" "$out/${names[i]}"
	done | sha256sum -c --quiet - 2>/dev/null
}
mkdir -p "$out"
if check; then echo "face models: already in $out"; exit 0; fi
image=$out/rootfs16.dmg
if [[ ! -f $image ]]; then
	if [[ -n ${IPSW16:-} ]]; then
		unzip -p "$IPSW16" "$member" > "$image.part"
	else
		python3 "$here/fetch-from-ipsw.py" "$member" "$image.part"
	fi
	mv "$image.part" "$image"
fi
rm -rf "$out/unpacked"
7z x -y -o"$out/unpacked" "$image" "${names[@]/#/$vision/}" > "$out/7z.log"
mv "$out/unpacked/$vision"/* "$out/"
rm -rf "$out/unpacked"
check || { echo "fetch-models.sh: the models are not the expected files; delete $out and run again" >&2; exit 1; }
rm -f "$image" "$out/7z.log"
echo "face models: $out"
