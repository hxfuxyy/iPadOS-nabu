#!/bin/bash
select_device() {
	if [[ -z $serial ]]; then
		mapfile -t devices < <(adb devices | awk '$2 == "device" {print $1}')
		[[ ${#devices[@]} == 1 ]] || die "connect exactly one authorized tablet or pass --serial"
		serial=${devices[0]}
	fi
	adb_cmd=(adb -s "$serial")
	[[ $("${adb_cmd[@]}" shell getprop ro.product.device | tr -d '\r') == nabu ]] || die "expected a nabu tablet"
	[[ $("${adb_cmd[@]}" shell su -c id | tr -d '\r') == uid=0* ]] || die "Android root is required"
}
root_read() { "${adb_cmd[@]}" exec-out "su -c '$1'"; }
collect_files() {
	local source=$1 destination=$2 file
	mkdir -p "$destination"
	while IFS= read -r -d '' file; do
		cp -L -- "$file" "$destination/"
	done < <(find -L "$source" -type f \( -name 'a630_sqe.fw' -o -name 'a640_gmu.bin' -o -name 'a640_zap.*' -o -name 'crbtfw*.tlv' -o -name 'crnv*.bin' -o -name 'adsp.*' -o -name 'slpi.*' -o -name 'slpi_nb.*' \) -print0)
}
prepare_firmware() {
	local dest=$directory/firmware/nabu source file part super raw modem_dir
	mkdir -p "$dest"/{fw,uefi,modem}
	if [[ -n $firmware ]]; then
		[[ -d $firmware ]] || die "firmware directory missing"
		if [[ $(realpath "$firmware") != "$dest" ]]; then cp -a "$firmware/." "$dest/"; fi
	elif [[ -n $rom ]]; then
		[[ -f $rom ]] || die "ROM archive missing"
		source=$directory/.hakios/rom
		mkdir -p "$source"
		tar -xf "$rom" -C "$source" --no-same-owner --no-same-permissions
		super=$(find "$source" -type f -name super.img -print -quit)
		if [[ -n $super ]] && command -v lpunpack >/dev/null; then
			raw=$super
			if [[ $(od -An -tx1 -N4 "$super" | tr -d ' \n') == 3aff26ed ]]; then
				command -v simg2img >/dev/null || die "simg2img is required for the sparse super image"
				raw=$source/super.raw
				simg2img "$super" "$raw"
			fi
			mkdir -p "$source/partitions"
			lpunpack "$raw" "$source/partitions"
		fi
		while IFS= read -r -d '' file; do
			7z x -y "-o$source/extracted/$(basename "$file")" "$file" >/dev/null || true
		done < <(find "$source" -type f \( -name vendor.img -o -name vendor_a.img -o -name vendor_b.img -o -name modem.img -o -name NON-HLOS.bin -o -name dsp.img -o -name bluetooth.img \) -print0)
		collect_files "$source" "$dest/fw"
		modem_dir=$(find "$source" -type f -name modem.mdt -printf '%h\n' -quit)
		if [[ -n $modem_dir ]]; then
			mkdir -p "$dest/modem/image"
			cp -a "$modem_dir/." "$dest/modem/image/"
		fi
		while IFS= read -r -d '' file; do
			cp "$file" "$dest/"
		done < <(find "$source" -name novatek_nt36523_k82_fw01.bin -print0)
		printf 'ROM unpacked locally. Sparse vendor/super images may require extraction with simg2img/lpunpack; see build guide.\n'
	elif [[ ! -s $dest/novatek_nt36523_k82_fw01.bin ]]; then
		select_device
		source=$directory/.hakios/device
		mkdir -p "$source"
		root_read 'tar -h -C / -cf - vendor/firmware vendor/firmware_mnt' > "$source/firmware.tar"
		tar -xf "$source/firmware.tar" -C "$source" --no-same-owner --no-same-permissions
		collect_files "$source/vendor" "$dest/fw"
		if [[ -d $source/vendor/firmware_mnt/image ]]; then
			cp -a "$source/vendor/firmware_mnt/image" "$dest/modem/"
			find "$source/vendor/firmware" -type f -name 'yupik_ipa_fws.*' -exec cp {} "$dest/modem/image/" \;
		fi
		while IFS= read -r -d '' file; do cp "$file" "$dest/"; done < <(find "$source/vendor" -name novatek_nt36523_k82_fw01.bin -print0)
		for part in modem dsp bluetooth xbl xbl_config; do
			root_read "p=/dev/block/by-name/$part; if [ ! -b \"\$p\" ]; then p=\$p\$(getprop ro.boot.slot_suffix); fi; if [ -b \"\$p\" ]; then cat \"\$p\"; fi" > "$source/$part.partition"
		done
		if [[ ! -s $dest/uefi/device-tree.dtb ]]; then
			root_read 'if [ -r /sys/firmware/fdt ]; then cat /sys/firmware/fdt; fi' > "$dest/uefi/device-tree.dtb"
		fi
		root_read 'if [ -d /persist/sensors ]; then tar -C /persist -cf - sensors; elif [ -d /mnt/vendor/persist/sensors ]; then tar -C /mnt/vendor/persist -cf - sensors; fi' > "$source/sensors.tar"
		if [[ -s $source/sensors.tar ]]; then tar -xf "$source/sensors.tar" -C "$dest" --no-same-owner --no-same-permissions; fi
	fi
	[[ -f $dest/novatek_nt36523_k82_fw01.bin ]] || die "missing touch firmware; see guide/English/building.md"
	[[ $(stat -c %s "$dest/novatek_nt36523_k82_fw01.bin") == 196608 ]] || die "incorrect touch firmware size"
	for file in a630_sqe.fw a640_gmu.bin a640_zap.mdt a640_zap.b02; do
		[[ -s $dest/fw/$file ]] || die "missing GPU firmware: $file"
	done
	[[ $(stat -c %s "$dest/fw/a640_zap.b02") == 1968 ]] || die "incorrect GPU ZAP firmware size"
	[[ -s $dest/uefi/device-tree.dtb ]] || die "provide stock device-tree.dtb in firmware/nabu/uefi (see UEFI README)"
	python3 - "$dest/uefi/device-tree.dtb" <<'PY_DTB'
import struct
import sys
from pathlib import Path

data = Path(sys.argv[1]).read_bytes()
if len(data) < 40 or data[:4] != b"\xd0\x0d\xfe\xed" or struct.unpack_from(">I", data, 4)[0] > len(data):
    sys.exit("Invalid stock device tree")
PY_DTB
}
