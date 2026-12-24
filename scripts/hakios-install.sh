#!/bin/bash
dsu_remote=/data/local/tmp/hakios-dsu.apfs
dsu_reserve_gib=5
dsu_push_progress() {
	local have
	have=$("${adb_cmd[@]}" shell stat -c %s "$dsu_remote" 2>/dev/null | tr -d '\r')
	[[ $have =~ ^[0-9]+$ && $dsu_size -gt 0 ]] && printf '%d' $((have * 100 / dsu_size)) || printf -- '-1'
}
dsu_install_image() {
	local status
	root_read 'gsi_tool wipe' || true
	if ! root_read "cat $dsu_remote | gsi_tool install --no-reboot --gsi-size $dsu_size --userdata-size $dsu_userdata_bytes"; then
		root_read "rm -f $dsu_remote" || true
		echo "gsi_tool install failed" >&2
		return 1
	fi
	root_read "rm -f $dsu_remote"
	root_read 'gsi_tool disable'
	status=$(root_read 'gsi_tool status')
	printf '%s\n' "$status"
	[[ $status == installed* ]]
}
dsu_free_bytes() {
	local kib
	kib=$(root_read 'df -k /data' | awk 'NR==2 {print $4}' | tr -d '\r')
	[[ $kib =~ ^[0-9]+$ ]] || return 1
	printf '%s' $((kib * 1024))
}
dsu_old_bytes() {
	local bytes=0 size
	while read -r size; do
		[[ $size =~ ^[0-9]+$ ]] && bytes=$((bytes + size))
	done < <(root_read 'find /data/gsi/dsu -type f -name "*.img.[0-9]*" -exec stat -c %s {} \;' 2>/dev/null | tr -d '\r')
	printf '%s' "$bytes"
}
dsu_choose_userdata() {
	local free old room max_gib answer gib=$1
	free=$(dsu_free_bytes) || die "cannot read free space on the tablet"
	old=$(dsu_old_bytes)
	room=$((free + old - dsu_size - dsu_reserve_gib * 1024 * 1024 * 1024))
	max_gib=$((room / 1024 / 1024 / 1024))
	ui_check ok "Tablet storage" "$(ui_bytes "$free") free$( ((old)) && printf ', %s from the old DSU' "$(ui_bytes "$old")"), $dsu_reserve_gib GiB kept for Android"
	((max_gib >= 4)) || die "not enough space on the tablet: free at least $((4 - max_gib)) GiB more in Android"
	if [[ -z $gib ]]; then
		gib=24
		((gib > max_gib)) && gib=$max_gib
		if ui_can_ask && ((!yes)); then
			ui_ask_number "HakiOS data size in GiB" "$gib" 4 "$max_gib"
			gib=$ui_number
		fi
	fi
	[[ $gib =~ ^[0-9]+$ ]] || die "the data size must be a whole number of GiB"
	((gib >= 4)) || die "the data size must be at least 4 GiB"
	if ((gib > max_gib)); then
		ui_can_ask && ((!yes)) || die "$gib GiB does not fit: at most $max_gib GiB on this tablet"
		ui_warn "$gib GiB does not fit on this tablet"
		ui_ask_number "HakiOS data size in GiB" "$max_gib" 4 "$max_gib"
		gib=$ui_number
	fi
	dsu_userdata_bytes=$((gib * 1024 * 1024 * 1024))
	ui_check ok "HakiOS data" "$gib GiB"
}
install_dsu() {
	local image=$directory/out/system18-ipad.apfs active metadata id
	select_device
	ui_check ok "Tablet" "$serial ($("${adb_cmd[@]}" shell getprop ro.product.model | tr -d '\r'), rooted)"
	dsu_size=$(stat -c %s "$image")
	((dsu_size > 0 && dsu_size % 4096 == 0)) || die "invalid system image size"
	dsu_choose_userdata "${userdata_gib:-}"
	ui_run "Copying to tablet" "$logs/dsu-push.log" dsu_push_progress "${adb_cmd[@]}" push "$image" "$dsu_remote"
	ui_run "Installing DSU" "$logs/dsu-install.log" "" dsu_install_image
	active=$(root_read 'cat /metadata/gsi/dsu/active' | tr -d '\r\n')
	[[ $active =~ ^[a-zA-Z0-9._-]+$ && $active != . && $active != .. ]] || die "invalid DSU active slot"
	metadata=.hakios/lp_metadata
	root_read "cat /metadata/gsi/dsu/$active/lp_metadata" > "$metadata"
	id=$(python3 tools/dsudata-lp-id.py "$metadata")
	id=${id%%$'\n'*}
	[[ $id =~ ^dsudata_id=[0-9a-f]{64}$ ]] || die "invalid DSU identity"
	ui_check ok "DSU" "system $(ui_bytes "$dsu_size"), data $(ui_bytes "$dsu_userdata_bytes"), ${id:11:12}…"
	local pack=(python3 darwin/tools/mk-hakios-img.py --identity "$(cat build/nabu-identity)" --kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837" --root "$IOS/root26-dsu.apfs" --boot-arg dsudata=1 --boot-arg "$id" --boot-arg venus=2)
	ui_run "Boot images" "$logs/dsu-images.log" "" bash -c '"$@" -o out/hakios.img && "$@" --boot-arg hfs_wipe_damaged=1 -o out/hakios-wipe.img' _ "${pack[@]}"
	"${adb_cmd[@]}" reboot bootloader
	ui_run "Waiting for fastboot" "$logs/dsu-fastboot.log" "" bash -c 'for _ in $(seq 60); do fastboot devices | grep -q "$1" && exit 0; sleep 2; done; exit 1' _ "$serial"
	ui_run "Starting HakiOS" "$logs/dsu-boot.log" "" fastboot -s "$serial" boot out/hakios-wipe.img
	ui_check ok "First boot" "started from out/hakios-wipe.img"
}
app_release=https://github.com/hxfuxyy/iPadOS-nabu/releases/latest/download/hakios-installer.apk
app_remote=/sdcard/Download/hakios.zip
make_package() {
	local system=(out/system*-ipad.apfs)
	[[ ${#system[@]} == 1 && -f ${system[0]} ]] || die "one system image is needed in out/"
	ui_run "Boot image" "$logs/package-boot.log" "" python3 darwin/tools/mk-hakios-img.py --identity "$(cat build/nabu-identity)" \
		--kernel "$XNU_SRC/BUILD/obj/mach.development.bcm2837" --root "$IOS/root26-dsu.apfs" --boot-arg venus=2 -o .hakios/hakios-boot.img
	ui_run "Package" "$logs/package.log" "" python3 tools/mk-package.py --system "${system[0]}" --boot .hakios/hakios-boot.img \
		--version "$(sed -n 's/^ui_step "Downloading iPadOS \([0-9.]*\) from Apple"$/\1/p' get-hakios.sh)" -o out/hakios.zip
	ui_check ok "Package" "out/hakios.zip, $(ui_bytes "$(stat -c %s out/hakios.zip)")"
}
app_push_progress() {
	local have
	have=$("${adb_cmd[@]}" shell stat -c %s "$app_remote" 2>/dev/null | tr -d '\r')
	[[ $have =~ ^[0-9]+$ && $app_size -gt 0 ]] && printf '%d' $((have * 100 / app_size)) || printf -- '-1'
}
install_app() {
	local apk=out/hakios-installer.apk free
	select_device
	ui_check ok "Tablet" "$serial"
	make_package
	app_size=$(stat -c %s out/hakios.zip)
	free=$(dsu_free_bytes) || die "cannot read free space on the tablet"
	((free > app_size + 1073741824)) || die "not enough space on the tablet: free at least $(ui_bytes $((app_size + 1073741824 - free))) more in Android"
	if [[ ! -f $apk ]]; then
		ui_run "Installer app" "$logs/app-download.log" "" curl -fL --retry 3 "$app_release" -o "$apk.part"
		mv "$apk.part" "$apk"
	fi
	ui_run "Installing the app" "$logs/app-install.log" "" "${adb_cmd[@]}" install -r "$apk"
	ui_run "Copying the package" "$logs/app-push.log" app_push_progress "${adb_cmd[@]}" push out/hakios.zip "$app_remote"
	"${adb_cmd[@]}" shell am start -n org.hakios.installer/.MainActivity >/dev/null 2>&1 || true
	ui_check ok "Copied" "Downloads/hakios.zip on the tablet"
}
tablet_state() {
	local id
	id=$(adb devices 2>/dev/null | awk '$2 == "device" {print $1}' | head -n1)
	if [[ -n $id ]]; then printf 'android %s' "$id"; return; fi
	id=$(adb devices 2>/dev/null | awk '$2 == "recovery" {print $1}' | head -n1)
	if [[ -n $id ]]; then printf 'recovery %s' "$id"; return; fi
	id=$(adb devices 2>/dev/null | awk '$2 == "unauthorized" {print $1}' | head -n1)
	if [[ -n $id ]]; then printf 'unauthorized %s' "$id"; return; fi
	id=$(fastboot devices 2>/dev/null | awk '{print $1}' | head -n1)
	if [[ $id == xnuloader ]]; then printf 'hakios %s' "$id"; return; fi
	if [[ -n $id ]]; then printf 'fastboot %s' "$id"; return; fi
	printf 'none'
}
saved_partition_method() {
	local backup=$directory/.hakios/partition-backups/$1
	[[ -f $backup/primary.gpt ]] || return 1
	if [[ -f $backup/prepared-dual ]]; then
		printf dual
	elif [[ -f $backup/prepared-replace ]]; then
		printf replace
	else
		return 1
	fi
}
update_partitions() {
	local id=$1
	[[ -z $serial || $serial == "$id" ]] || die "the tablet in fastboot is $id, not $serial"
	serial=$id
	ui_check ok "Tablet" "HakiOS has its own partitions here: updating the system, data is kept"
	hp_ask_recovery
	hp_bind
	hp_boot_recovery
	from_recovery=1
	install_partition
}
wait_for_tablet() {
	local state
	while :; do
		state=$(tablet_state)
		case $state in
			android*) return 0 ;;
			fastboot*) ! saved_partition_method "${state#* }" >/dev/null || return 0 ;;
		esac
		sleep 2
	done
}
install_on_tablet() {
	local state found
	state=$(tablet_state)
	case $state in
		android*) ui_check ok "Tablet" "connected in Android" ;;
		unauthorized*) ui_check warn "Tablet" "allow USB debugging on the tablet's screen" ;;
		hakios*) ui_check warn "Tablet" "running HakiOS: hold Power + Volume Down until it restarts, then let Android start" ;;
		fastboot*)
			saved_partition_method "${state#* }" >/dev/null ||
				ui_check warn "Tablet" "in fastboot: choose Start on the tablet or hold Power to boot Android"
			;;
		recovery*) ui_check warn "Tablet" "in recovery: reboot it to Android" ;;
		*) ui_check info "Tablet" "connect it with USB in Android, with USB debugging on" ;;
	esac
	if [[ $state != fastboot* ]] && compgen -G "$directory/.hakios/partition-backups/*/prepared-*" >/dev/null; then
		ui_check info "Own partitions" "to update them, put the tablet in fastboot (Power + Volume Down)"
	fi
	if [[ $state != android* ]]; then
		ui_run "Waiting for the tablet" "$logs/wait-tablet.log" "" wait_for_tablet
		state=$(tablet_state)
	fi
	if [[ $state == fastboot* ]]; then
		found=$(saved_partition_method "${state#* }") || die "the tablet left Android; start it again and rerun"
		[[ -z $method || $method == "$found" ]] || die "this tablet uses the $found layout; restore it before changing the method"
		method=$found
		update_partitions "${state#* }"
		return
	fi
	[[ -n $serial ]] || serial=$(tablet_state | awk '{print $2}')
	if [[ -z $method ]]; then
		method=dsu
		if ui_can_ask && ((!yes)); then
			ui_choose "How should HakiOS be installed?" 1 \
				"Next to Android (DSU): Android and its data stay, a normal reboot returns to Android" \
				"Dual boot on its own partitions: Android stays, its data is wiped once, needs TWRP/OrangeFox" \
				"Instead of Android: all storage for iPadOS, Android is removed, needs TWRP/OrangeFox" \
				"With the app on the tablet: like the first one, but you finish on the tablet and start iPadOS without a PC"
			case $ui_choice in
				2) method=dual ;;
				3) method=replace ;;
				4) method=app ;;
			esac
		fi
	fi
	if [[ $method == dsu ]]; then
		install_dsu
	elif [[ $method == app ]]; then
		install_app
	else
		local required
		for required in adb fastboot flock python3 sha256sum timeout; do
			command -v "$required" >/dev/null || die "install $required before a partition install"
		done
		install_partition
	fi
}
