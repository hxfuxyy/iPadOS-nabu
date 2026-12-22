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
prepare_firmware() {
	local dest=$directory/firmware/nabu file
	[[ -d $dest ]] || die "firmware/nabu is missing from the checkout"
	(cd "$dest/fw" && sha256sum -c --quiet SHA256SUMS) || die "firmware/nabu/fw does not match its SHA256SUMS"
	[[ $(stat -c %s "$dest/novatek_nt36523_k82_fw01.bin") == 196608 ]] || die "incorrect touch firmware size"
	for file in SILICIUM_UEFI.fd BootShim.bin device-tree.dtb; do
		[[ -s $dest/uefi/$file ]] || die "missing UEFI input firmware/nabu/uefi/$file"
	done
}
