#!/bin/bash
dsu_remote=/data/local/tmp/hakios-dsu.apfs
dsu_push_progress() {
	local have
	have=$("${adb_cmd[@]}" shell stat -c %s "$dsu_remote" 2>/dev/null | tr -d '\r')
	[[ $have =~ ^[0-9]+$ && $dsu_size -gt 0 ]] && printf '%d' $((have * 100 / dsu_size)) || printf -- '-1'
}
dsu_install_image() {
	if ! root_read "cat $dsu_remote | gsi_tool install --no-reboot --gsi-size $dsu_size --userdata-size 25769803776"; then
		root_read "rm -f $dsu_remote" || true
		echo "gsi_tool install failed" >&2
		return 1
	fi
	root_read "rm -f $dsu_remote"
	root_read 'gsi_tool disable'
	root_read 'gsi_tool status' | tee /dev/stderr | grep -q '^installed'
}
install_dsu() {
	local image=$directory/out/system27-ipad.apfs active metadata id
	select_device
	ui_check ok "Tablet" "$serial ($("${adb_cmd[@]}" shell getprop ro.product.model | tr -d '\r'), rooted)"
	dsu_size=$(stat -c %s "$image")
	((dsu_size > 0 && dsu_size % 4096 == 0)) || die "invalid system image size"
	ui_run "Copying to tablet" "$logs/dsu-push.log" dsu_push_progress "${adb_cmd[@]}" push "$image" "$dsu_remote"
	ui_run "Installing DSU" "$logs/dsu-install.log" "" dsu_install_image
	active=$(root_read 'cat /metadata/gsi/dsu/active' | tr -d '\r\n')
	[[ $active =~ ^[a-zA-Z0-9._-]+$ && $active != . && $active != .. ]] || die "invalid DSU active slot"
	metadata=.hakios/lp_metadata
	root_read "cat /metadata/gsi/dsu/$active/lp_metadata" > "$metadata"
	id=$(python3 tools/dsudata-lp-id.py "$metadata")
	id=${id%%$'\n'*}
	[[ $id =~ ^dsudata_id=[0-9a-f]{64}$ ]] || die "invalid DSU identity"
	ui_check ok "DSU" "system $(ui_bytes "$dsu_size"), 24 GiB userdata, ${id:11:12}…"
	local pack=(python3 darwin/tools/mk-hakios-img.py --identity "$(cat build/nabu-identity)" --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837" --root "$IOS/root26-dsu.apfs" --boot-arg dsudata=1 --boot-arg "$id" --boot-arg venus=2)
	ui_run "Boot images" "$logs/dsu-images.log" "" bash -c '"$@" -o out/hakios.img && "$@" --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img' _ "${pack[@]}"
	"${adb_cmd[@]}" reboot bootloader
	ui_run "Waiting for fastboot" "$logs/dsu-fastboot.log" "" bash -c 'for _ in $(seq 60); do fastboot devices | grep -q "$1" && exit 0; sleep 2; done; exit 1' _ "$serial"
	ui_run "Starting HakiOS" "$logs/dsu-boot.log" "" fastboot -s "$serial" boot out/hakios-wipe.img
	ui_check ok "First boot" "started from out/hakios-wipe.img"
}
