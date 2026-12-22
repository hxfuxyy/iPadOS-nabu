#!/bin/bash
install_dsu() {
	select_device
	local image=$directory/out/system27-ipad.apfs size active metadata id remote
	size=$(stat -c %s "$image")
	((size > 0 && size % 4096 == 0)) || die "invalid system image size"
	remote=/data/local/tmp/hakios-dsu.apfs
	log "Installing DSU on $serial (24 GiB userdata)"
	"${adb_cmd[@]}" push "$image" "$remote"
	if ! root_read "cat $remote | gsi_tool install --no-reboot --gsi-size $size --userdata-size 25769803776"; then
		root_read "rm -f $remote" || true
		die "DSU installation failed"
	fi
	root_read "rm -f $remote"
	root_read 'gsi_tool disable'
	root_read 'gsi_tool status' | grep -q '^installed' || die "DSU installation was not reported as installed"
	active=$(root_read 'cat /metadata/gsi/dsu/active' | tr -d '\r\n')
	[[ $active =~ ^[a-zA-Z0-9._-]+$ && $active != . && $active != .. ]] || die "invalid DSU active slot"
	metadata=.hakios/lp_metadata
	root_read "cat /metadata/gsi/dsu/$active/lp_metadata" > "$metadata"
	id=$(python3 tools/dsudata-lp-id.py "$metadata")
	id=${id%%$'\n'*}
	[[ $id =~ ^dsudata_id=[0-9a-f]{64}$ ]] || die "invalid DSU identity"
	local pack=(python3 darwin/tools/mk-hakios-img.py --identity "$(cat build/nabu-identity)" --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837" --root "$IOS/root26-dsu.apfs" --boot-arg dsudata=1 --boot-arg "$id")
	"${pack[@]}" -o out/hakios.img
	"${pack[@]}" --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img
	"${adb_cmd[@]}" reboot bootloader
	fastboot -s "$serial" boot out/hakios-wipe.img
	log "First boot started; use out/hakios.img for subsequent RAM boots"
}
