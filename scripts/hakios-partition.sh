#!/bin/bash
hp_disk=/dev/block/sda
hp_byname=/dev/block/by-name

hp_print() {
	printf '%q ' "$@" >&2
	printf '\n' >&2
}

hp_run() {
	if ((dry)); then hp_print "$@"; else "$@"; fi
}

hp_capture() {
	local file=$1
	shift
	if ((dry)); then
		printf '%q ' "$@" >&2
		printf '> %q\n' "$file" >&2
	else
		"$@" > "$file"
	fi
}

hp_input() {
	local file=$1
	shift
	if ((dry)); then
		printf '%q ' "$@" >&2
		printf '< %q\n' "$file" >&2
	else
		"$@" < "$file"
	fi
}

hp_confirm() {
	local answer
	printf '%s\n' "$*" >&2
	((dry || yes)) && return 0
	printf 'Type yes to continue: ' >&2
	read -r answer </dev/tty && [[ $answer == yes ]] || die "cancelled"
}

hp_bind() {
	[[ $serial =~ ^[a-zA-Z0-9][a-zA-Z0-9.:-]*$ ]] || die "invalid tablet serial"
	hp_adb=(adb -s "$serial")
	hp_fastboot=(fastboot -s "$serial")
}

hp_ask_recovery() {
	if [[ -z $recovery ]] && (( !dry && !from_recovery )); then
		printf 'Path to a TWRP or OrangeFox recovery image for nabu: ' >&2
		read -r recovery </dev/tty || die "pass --recovery with a local recovery image for nabu"
	fi
	recovery=${recovery:-nabu-recovery.img}
	if ((!dry && !from_recovery)); then
		recovery=$(realpath -e -- "$recovery") || die "cannot find the recovery image"
		[[ -f $recovery && $(head -c 8 "$recovery") == 'ANDROID!' ]] ||
			die "expected an Android boot image containing nabu recovery"
	fi
}

hp_ask_boot() {
	if [[ -z $boot_mode ]] && ((!dry)) && hp_flashed_backup >/dev/null; then boot_mode=flash; fi
	if [[ -z $boot_mode ]] && ((!yes && !dry)) && ui_can_ask; then
		ui_choose "How should HakiOS boot?" 1 \
			"RAM-boot HakiOS once" \
			"Overwrite the inactive Android boot partition and make that slot active"
		[[ $ui_choice == 1 ]] || boot_mode=flash
	fi
	boot_mode=${boot_mode:-ram}
}

hp_shell() {
	local cmd=$1
	if [[ $hp_environment == android ]]; then cmd="su -c '$cmd'"; fi
	hp_run "${hp_adb[@]}" shell -T "$cmd"
}

hp_android_dump() {
	hp_capture "$1" "${hp_adb[@]}" shell -T "su -c '$2'"
}

hp_recovery_dump() {
	hp_capture "$1" "${hp_adb[@]}" shell -T "$2"
}

hp_dump_gpt() {
	local where=$1 read_copy=hp_recovery_dump
	[[ $hp_environment != android ]] || read_copy=hp_android_dump
	"$read_copy" "$where/primary.gpt" "dd if=$hp_disk bs=4096 count=6"
	"$read_copy" "$where/backup.gpt" "dd if=$hp_disk bs=4096 skip=$((hp_sectors - 6)) count=6"
}

hp_gpt() {
	local action=$1 path=$2
	shift 2
	local inputs=("$path/primary.gpt" --backup "$path/backup.gpt")
	if ((dry)); then hp_print python3 "$hp_tool" "$action" "${inputs[@]}" "$@"; fi
	if ((dry)); then inputs=("${hp_fixture[@]}"); fi
	python3 "$hp_tool" "$action" "${inputs[@]}" "$@"
}

hp_read_geometry() {
	local geometry bytes sector
	geometry=$(hp_shell "blockdev --getss $hp_disk && blockdev --getsize64 $hp_disk")
	read -r sector bytes <<< "${geometry//$'\n'/ }"
	[[ $sector == 4096 && $bytes =~ ^[1-9][0-9]{0,14}$ && $((bytes % 4096)) == 0 ]] ||
		die "expected a 4096-byte-sector LUN0"
	hp_sectors=$((bytes / 4096))
}

hp_check_geometry() {
	local expected=$1
	if ((dry)); then
		hp_shell "blockdev --getss $hp_disk && blockdev --getsize64 $hp_disk"
		hp_sectors=$expected
	else
		hp_read_geometry
		[[ $hp_sectors == "$expected" ]] || die "GPT size differs from the actual LUN0 size"
	fi
}

hp_check_bootloader() {
	local output
	if ((dry)); then
		hp_run "${hp_fastboot[@]}" getvar product
		return
	fi
	output=$(timeout 120 "${hp_fastboot[@]}" getvar product 2>&1) || die "fastboot did not respond for $serial"
	[[ $output =~ (^|[[:space:]])product:[[:space:]]+nabu($|[[:space:]]) ]] || die "fastboot did not identify nabu"
}

hp_check_recovery() {
	hp_environment=recovery
	hp_shell 'test "$(id -u)" = 0 &&
		{ test "$(getprop ro.product.device)" = nabu || test "$(getprop ro.build.product)" = nabu; } &&
		{ test -x /sbin/recovery || test -x /system/bin/recovery ||
		  test -n "$(getprop ro.twrp.version)$(getprop ro.orangefox.version)"; }' ||
		die "expected a root nabu recovery shell"
}

hp_wait_recovery() {
	local ready='[ -n "$(getprop twrp.action_complete)" ] || [ "$(cut -d. -f1 /proc/uptime)" -ge 40 ]'
	local tries=0 steady=0
	hp_run timeout 180 "${hp_adb[@]}" wait-for-recovery
	((!dry)) || return 0
	while ((steady < 3)); do
		if timeout 10 "${hp_adb[@]}" shell -T "$ready" >/dev/null 2>&1; then
			steady=$((steady + 1))
		else
			steady=0
		fi
		tries=$((tries + 1))
		((tries < 90)) || die "recovery did not finish starting"
		sleep 1
	done
}

hp_flashed_backup() {
	local dir=${hp_backup:-${partition_backup:-$directory/.hakios/partition-backups/$serial}}
	[[ -f $dir/flashed-slot && -f $dir/slot ]] && printf '%s' "$dir"
}

hp_boot_recovery() {
	local dir slot
	hp_check_bootloader
	if ((!dry)) && dir=$(hp_flashed_backup); then
		slot=$(<"$dir/slot")
		[[ $slot == a || $slot == b ]] || die "invalid saved Android slot"
		hp_run "${hp_fastboot[@]}" set_active "$slot"
		hp_run "${hp_fastboot[@]}" reboot bootloader
		sleep 5
		hp_check_bootloader
	fi
	hp_run "${hp_fastboot[@]}" boot "$recovery"
	hp_wait_recovery
	hp_check_recovery
}

hp_unmount() {
	hp_shell '
		release() {
			for path in /sdcard /data/media/0 /data/media /data /metadata /cache; do
				while awk -v path="$path" '"'"'$5 == path { found=1 } END { exit !found }'"'"' /proc/self/mountinfo; do
					umount "$path" 2>/dev/null || umount -l "$path" || return 1
				done
			done
			if command -v dmctl >/dev/null && dmctl list devices 2>/dev/null | grep -q "^userdata "; then
				dmctl delete userdata >/dev/null 2>&1 || return 1
			fi
			for dev in /sys/class/block/sda[0-9]*; do
				[ -e "$dev/partition" ] || continue
				[ "$(cat "$dev/partition")" -ge 31 ] || continue
				if awk -v dev="$(cat "$dev/dev")" '"'"'$3 == dev { found=1 } END { exit !found }'"'"' /proc/self/mountinfo; then
					return 1
				fi
				for holder in "$dev"/holders/*; do [ ! -e "$holder" ] || return 1; done
			done
		}
		free=0 tries=0
		while [ "$free" -lt 3 ]; do
			if release; then free=$((free + 1)); else free=0; fi
			tries=$((tries + 1))
			[ "$tries" -lt 40 ] || exit 1
			sleep 1
		done' || die "the partitions from userdata on are in use. Unmount them and remove their mapped devices in recovery"
}

hp_save_original() {
	local path=$1 name size number start sectors active
	local slot_check='getprop ro.boot.slot_suffix'
	if ((dry)); then
		hp_shell "$slot_check"
		hp_slot=a
	else
		active=$(hp_shell "$slot_check")
		[[ $active == _a || $active == _b ]] || die "cannot identify the active Android slot"
		hp_slot=${active#_}
	fi
	for name in devinfo frp misc metadata; do
		read -r number start sectors <<< "$(hp_gpt partition "$path" "$name")"
		[[ $number && $start && $sectors ]] || die "missing $name in the GPT"
		hp_android_dump "$hp_backup/$name.bin" "dd if=$hp_disk bs=4096 skip=$start count=$sectors"
		if ((!dry)); then
			[[ $(stat -c %s "$hp_backup/$name.bin") == "$((sectors * 4096))" ]] ||
				die "incomplete $name backup"
		fi
	done
	for name in a b; do
		if ((!dry)); then
			size=$(hp_shell "blockdev --getsize64 $hp_byname/boot_$name")
			[[ $size =~ ^[1-9][0-9]{0,9}$ ]] || die "cannot read boot_$name size"
		fi
		hp_android_dump "$hp_backup/boot_$name.bin" "dd if=$hp_byname/boot_$name bs=4096"
		if ((!dry)); then
			[[ $(stat -c %s "$hp_backup/boot_$name.bin") == "$size" ]] || die "incomplete boot_$name backup"
		fi
	done
	if ((dry)); then
		printf 'Write slot and SHA256SUMS to %q\n' "$hp_backup" >&2
	else
		printf '%s\n' "$hp_slot" > "$hp_backup/slot"
		(cd "$hp_backup" && sha256sum primary.gpt backup.gpt devinfo.bin frp.bin misc.bin metadata.bin \
			boot_a.bin boot_b.bin slot > SHA256SUMS.tmp && mv SHA256SUMS.tmp SHA256SUMS)
	fi
}

hp_verify_original() {
	if ((dry)); then
		hp_print sha256sum -c "$hp_backup/SHA256SUMS"
	else
		(cd "$hp_backup" && sha256sum -c --quiet SHA256SUMS) || die "original backup is missing or damaged"
	fi
	local info
	info=$(hp_gpt check "$hp_original")
	[[ $info == "stock $hp_sectors" ]] || die "expected an original stock GPT backup for this LUN0"
}

hp_partition_node() {
	local name=$1 path=$2 number start sectors
	read -r number start sectors <<< "$(hp_gpt partition "$path" "$name")"
	[[ $number =~ ^[0-9]+$ && $start =~ ^[0-9]+$ && $sectors =~ ^[0-9]+$ ]] ||
		die "cannot locate $name"
	hp_linux_node "$number" "$start" "$sectors"
}

hp_stream_image() {
	local file=$1 node=$2 chunk=$((256 * 1024 * 1024)) size count index want got tries length
	if [[ -f $file ]]; then size=$(stat -c %s "$file"); else size=${hp_system_bytes:?}; fi
	count=$(( (size + chunk - 1) / chunk ))
	for ((index = 0; index < count; index++)); do
		length=$chunk
		((index == count - 1)) && length=$((size - index * chunk))
		if ((dry)); then
			hp_print "dd if=$file bs=4M skip=$((index * 64)) count=64 | ${hp_adb[*]} exec-in 'cat > /tmp/hakios.chunk'"
			hp_print "${hp_adb[@]}" shell -T "dd if=/tmp/hakios.chunk of=$node bs=4M seek=$((index * 64)) conv=notrunc,fsync"
			continue
		fi
		want=$(dd if="$file" bs=4M skip=$((index * 64)) count=64 2>/dev/null | sha256sum)
		want=${want%% *}
		tries=0
		while :; do
			dd if="$file" bs=4M skip=$((index * 64)) count=64 2>/dev/null | "${hp_adb[@]}" exec-in 'cat > /tmp/hakios.chunk'
			got=$(hp_shell "for i in \$(seq 120); do [ \"\$(stat -c %s /tmp/hakios.chunk 2>/dev/null)\" = $length ] && break; sleep 0.5; done; sleep 1; test \"\$(stat -c %s /tmp/hakios.chunk)\" = $length && sha256sum /tmp/hakios.chunk" | tr -d '\r')
			[[ ${got%% *} == "$want" ]] && break
			tries=$((tries + 1))
			((tries < 4)) || die "the tablet kept receiving a damaged part $((index + 1)) of the system image"
		done
		hp_shell "dd if=/tmp/hakios.chunk of=$node bs=4M seek=$((index * 64)) conv=notrunc,fsync 2>/dev/null && rm -f /tmp/hakios.chunk" ||
			die "writing part $((index + 1)) of the system image failed"
		printf '  system image %d/%d written\n' "$((index + 1))" "$count" >&2
	done
}

hp_write_system() {
	local node=$1 expected actual
	hp_confirm "Write $hp_system to $node (hakios_system) and verify its SHA-256."
	hp_stream_image "$hp_system" "$node"
	if ((dry)); then
		hp_print sha256sum "$hp_system"
		hp_print "${hp_adb[@]}" shell -T "head -c $hp_system_bytes $node | sha256sum"
	else
		expected=$(sha256sum < "$hp_system")
		actual=$(hp_shell "head -c $hp_system_bytes $node | sha256sum" | tr -d '\r')
		actual=${actual%% *} expected=${expected%% *}
		[[ $actual == "$expected" ]] || die "system image SHA-256 mismatch; stay in recovery"
	fi
}

hp_wipe_head() {
	local node=$1 name=$2
	hp_confirm "Clear the first 16 MiB of $name on $node."
	hp_shell "dd if=/dev/zero of=$node bs=4096 count=4096 conv=fsync"
}

hp_format_userdata() {
	local node=$1
	hp_confirm "Format Android userdata as F2FS on $node. All Android data will be lost."
	hp_shell "f2fs=\$(command -v mkfs.f2fs || command -v make_f2fs) && \$f2fs -f -O encrypt,quota,verity $node"
}

hp_finish_boot() {
	local active inactive output saved actual
	hp_run "${hp_adb[@]}" reboot bootloader
	hp_check_bootloader
	if [[ $boot_mode == flash ]]; then
		if ((dry)); then
			hp_run "${hp_fastboot[@]}" getvar current-slot
			active=a
			saved=a
		else
			output=$("${hp_fastboot[@]}" getvar current-slot 2>&1)
			[[ $output =~ current-slot:[[:space:]]+([ab])([[:space:]]|$) ]] || die "cannot determine the current slot"
			active=${BASH_REMATCH[1]}
			saved=$(<"$hp_backup/slot")
		fi
		[[ $active == "$saved" ]] || die "return to the original Android slot ($saved) before flashing"
		if [[ $active == a ]]; then inactive=b; else inactive=a; fi
		if [[ -f $hp_backup/flashed-slot ]]; then
			actual=$(<"$hp_backup/flashed-slot")
			[[ $actual == "$inactive" ]] || die "invalid saved flash slot"
		fi
		hp_confirm "Overwrite boot_$inactive with $hp_boot. Its original Android bytes are backed up."
		if ((dry)); then
			printf 'Record boot_%s in %q\n' "$inactive" "$hp_backup/flashed-slot" >&2
		else
			printf '%s\n' "$inactive" > "$hp_backup/flashed-slot.tmp"
			mv "$hp_backup/flashed-slot.tmp" "$hp_backup/flashed-slot"
		fi
		hp_run "${hp_fastboot[@]}" flash "boot_$inactive" "$hp_boot"
		hp_confirm "Make slot $inactive active and reboot into HakiOS. Android was on slot $active."
		hp_run "${hp_fastboot[@]}" set_active "$inactive"
		hp_run "${hp_fastboot[@]}" reboot
	else
		hp_run "${hp_fastboot[@]}" boot "$hp_boot"
	fi
}

hp_dry_input() {
	hp_fixture=("$gpt_primary")
	if [[ -n $gpt_backup ]]; then hp_fixture+=(--backup "$gpt_backup"); else hp_fixture+=(--primary-only); fi
}

hp_check_images() {
	[[ -f $hp_system && -s $hp_system && -f $hp_boot && -s $hp_boot ]] ||
		die "build HakiOS first; expected $hp_system and $hp_boot"
	if ! python3 - "$hp_system" "$hp_boot" "${hp_tool%/*}" <<'PY'
import re
import struct
import sys
import zlib

sys.path.insert(0, sys.argv[3])
from repack_xnup import parse_xnup

with open(sys.argv[1], "rb") as system, open(sys.argv[2], "rb") as boot:
    system.seek(32)
    if system.read(4) != b"NXSB":
        sys.exit("system image is missing its APFS container header")
    header = boot.read(44)
    if len(header) != 44 or header[:8] != b"ANDROID!":
        sys.exit("boot image is missing its Android header")
    kernel_size, = struct.unpack_from("<I", header, 8)
    page, = struct.unpack_from("<I", header, 36)
    if page not in (2048, 4096, 8192, 16384) or not 0 < kernel_size <= 64 << 20:
        sys.exit("unexpected nabu boot image geometry")
    boot.seek(page)
    unpacker = zlib.decompressobj(31)
    data = unpacker.decompress(boot.read(kernel_size), 128 << 20)
    match = re.search(rb"XNUP.{4}loader\.efi\x00{6}", data, re.DOTALL)
    if not unpacker.eof or match is None:
        sys.exit("cannot find the embedded HakiOS loader")
    entries = parse_xnup(data[match.start():])
    loader = next(content for name, content, _ in entries if name == "loader.efi")
    for name in ("hakios_system", "hakios_data"):
        if name.encode() + b"\0" not in loader and name.encode("utf-16le") + b"\0\0" not in loader:
            sys.exit(f"the embedded loader does not recognize {name}")
PY
	then
		die "use a raw APFS system and a HakiOS boot image with real-partition support"
	fi
	hp_system_bytes=$(stat -c %s "$hp_system")
}

hp_linux_node() {
	local number=$1 start=$2 sectors=$3
	local node=${hp_disk}$number sys=/sys/class/block/sda$number
	hp_shell "test -b $node && test \"\$(cat $sys/start)\" = $((start * 8)) &&
		test \"\$(cat $sys/size)\" = $((sectors * 8))" ||
		die "kernel partition geometry is stale; return to fastboot and RAM-boot recovery again"
	printf '%s\n' "$node"
}

hp_dry_install() {
	local info layout expected plan rows number name start sectors node system_node data_node userdata_node
	[[ -n $gpt_primary && $hp_system_bytes =~ ^[1-9][0-9]*$ ]] ||
		die "partition dry-run needs --gpt-primary and --system-bytes"
	hp_dry_input
	info=$(python3 "$hp_tool" check "${hp_fixture[@]}")
	read -r layout expected <<< "$info"
	[[ $layout == stock ]] || die "use the original stock GPT for an installation dry-run"
	plan=$(python3 "$hp_tool" plan "${hp_fixture[@]}" "${hp_plan_opts[@]}")
	rows=$(python3 "$hp_tool" plan "${hp_fixture[@]}" "${hp_plan_opts[@]}" --rows)
	hp_environment=android
	hp_shell 'getprop ro.product.device && id'
	hp_check_geometry "$expected"
	hp_run mkdir -m 700 -p -- "$hp_backup"
	hp_dump_gpt "$hp_backup"
	hp_print python3 "$hp_tool" check "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt"
	hp_save_original "$hp_backup"
	hp_run "${hp_adb[@]}" reboot bootloader
	hp_boot_recovery
	hp_check_geometry "$expected"
	hp_dump_gpt "$hp_work"
	hp_print python3 "$hp_tool" compare "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt" \
		"$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" --exact
	hp_confirm "Repartition LUN0 for $method. All Android data will be lost."
	hp_unmount
	hp_shell "$plan"
	hp_dump_gpt "$hp_work"
	hp_print python3 "$hp_tool" match "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt" \
		"$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" "${hp_plan_opts[@]}"
	hp_shell "blockdev --rereadpt $hp_disk"
	while read -r number name start sectors; do
		node=$(hp_linux_node "$number" "$start" "$sectors")
		case $name in
			hakios_system) system_node=$node ;;
			hakios_data) data_node=$node ;;
			userdata) userdata_node=$node ;;
		esac
	done <<< "$rows"
	hp_write_system "$system_node"
	hp_wipe_head "$data_node" hakios_data
	[[ $method != dual ]] || hp_format_userdata "$userdata_node"
	hp_finish_boot
}

hp_prepare_install() {
	local info layout expected boot_check boot_digest file_digest slot
	hp_environment=recovery
	if ((from_recovery)); then
		[[ -n $serial ]] || die "--from-recovery needs --serial"
		hp_bind
		hp_check_recovery
	else
		select_device
		hp_bind
		hp_environment=android
	fi
	hp_backup=${partition_backup:-$directory/.hakios/partition-backups/$serial}
	hp_original=$hp_backup
	umask 077
	mkdir -p -- "$(dirname -- "$hp_backup")"
	exec {hp_lock}>"$hp_backup.lock"
	flock -n "$hp_lock" || die "another partition operation is using $hp_backup"
	hp_work=$(mktemp -d -- "$(dirname -- "$hp_backup")/.nabu-work.XXXXXXXX")
	trap 'rm -rf -- "$hp_work"' EXIT
	hp_read_geometry
	hp_dump_gpt "$hp_work"
	info=$(hp_gpt check "$hp_work")
	read -r layout expected <<< "$info"
	[[ $expected == "$hp_sectors" ]] || die "GPT size differs from the actual LUN0 size"
	if [[ ! -e $hp_backup ]]; then
		[[ $hp_environment == android && $layout == stock ]] ||
			die "need the original stock backup before proceeding from recovery or an existing HakiOS layout"
		hp_backup=$hp_work
		hp_save_original "$hp_work"
		hp_backup=$hp_original
		mv -T -- "$hp_work" "$hp_backup"
		hp_work=$(mktemp -d -- "$(dirname -- "$hp_backup")/.nabu-work.XXXXXXXX")
	fi
	printf 'Original tablet backup: %s\n' "$hp_backup" >&2
	hp_verify_original
	if [[ -f $hp_work/primary.gpt ]]; then
		local -a compare_opts=()
		[[ $layout != stock ]] || compare_opts+=(--exact)
		[[ $layout == stock || $layout == "$method" ]] ||
			die "restore the stock partition layout before changing install methods"
		hp_gpt compare "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" "${compare_opts[@]}"
	fi
	if [[ $hp_environment == android ]]; then
		hp_run "${hp_adb[@]}" reboot bootloader
		hp_boot_recovery
		hp_check_geometry "$expected"
		hp_dump_gpt "$hp_work"
	fi
	info=$(hp_gpt check "$hp_work")
	read -r layout expected <<< "$info"
	[[ $expected == "$hp_sectors" ]] || die "recovery GPT size differs from actual LUN0 size"
	if [[ $layout == stock ]]; then
		hp_gpt compare "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" --exact
	else
		[[ $layout == "$method" ]] || die "restore the stock partition layout before changing install methods"
		hp_gpt compare "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt"
		printf 'Updating the existing %s layout at its current partition sizes.\n' "$layout" >&2
	fi
	hp_layout=$layout
	hp_shell 'command -v head >/dev/null && command -v dd >/dev/null && command -v blockdev >/dev/null'
	if [[ $method == dual && ( $layout == stock || ! -f $hp_backup/prepared-dual ) ]]; then
		hp_shell 'command -v mkfs.f2fs >/dev/null || command -v make_f2fs >/dev/null' || die "this recovery needs mkfs.f2fs or make_f2fs"
	fi
	if [[ $boot_mode == flash && ! -f $hp_backup/flashed-slot ]]; then
		slot=$(<"$hp_backup/slot")
		[[ $slot == a || $slot == b ]] || die "invalid saved Android slot"
		if [[ $slot == a ]]; then boot_check=b; else boot_check=a; fi
		boot_digest=$(hp_shell "cat $hp_byname/boot_$boot_check" | sha256sum)
		file_digest=$(sha256sum < "$hp_backup/boot_$boot_check.bin")
		[[ $boot_digest == "$file_digest" ]] || die "inactive Android boot changed since backup; use RAM boot"
	fi
}

hp_split_bar() {
	local total=$1 android=$2 system=$3 data=$4 width=48 a s d
	a=$((android * width / total)); s=$((system * width / total)); ((s < 1)) && s=1
	d=$((width - a - s))
	printf '    %s%s%s%s%s%s%s\n' "$c_g4" "$(ui_repeat "$a" "$b_full")" "$c_yellow" "$(ui_repeat "$s" "$b_full")" "$c_g2" "$(ui_repeat "$d" "$b_full")" "$c_reset" >/dev/tty
	printf '    %s%s%s Android %s   %s%s%s iPadOS system %s   %s%s%s iPadOS data %s\n' \
		"$c_g4" "$b_full" "$c_reset" "$(ui_bytes "$android")" "$c_yellow" "$b_full" "$c_reset" "$(ui_bytes "$system")" \
		"$c_g2" "$b_full" "$c_reset" "$(ui_bytes "$data")" >/dev/tty
}

hp_choose_split() {
	local total system max_data gib data android default
	read -r total system max_data <<< "$(hp_gpt space "$hp_original" --system-bytes "$hp_system_bytes")"
	[[ $max_data =~ ^[0-9]+$ ]] && ((max_data >= 4)) || die "not enough room on LUN0 for dual boot"
	if [[ -z $userdata_gib ]] && ((!yes)) && ui_can_ask; then
		default=$((max_data / 2))
		((default < 4)) && default=4
		printf '\n  %sShare the %s of storage between Android and iPadOS%s\n' "$c_bold" "$(ui_bytes "$total")" "$c_reset" >/dev/tty
		while :; do
			ui_ask_number "iPadOS data in GiB (Android gets the rest, at least 4 GiB)" "$default" 4 "$max_data"
			gib=$ui_number
			data=$((gib * 1024 * 1024 * 1024))
			android=$((total - system - data))
			hp_split_bar "$total" "$android" "$system" "$data"
			ui_ask_yes "Use this split?" && break
			default=$gib
		done
		userdata_gib=$gib
	fi
	userdata_gib=${userdata_gib:-$((max_data / 2))}
	((userdata_gib >= 4 && userdata_gib <= max_data)) || die "iPadOS data must be between 4 and $max_data GiB on this tablet"
	ui_check ok "Partitions" "Android $(ui_bytes $((total - system - userdata_gib * 1073741824))), iPadOS system $(ui_bytes "$system"), iPadOS data ${userdata_gib} GiB"
}

install_partition() (
	local hp_tool=${hp_tool_path:-$directory/tools/nabu-gpt.py} hp_work hp_backup hp_original hp_lock hp_layout
	local hp_sectors hp_slot hp_environment hp_system_bytes=${system_bytes:-}
	local hp_system=$directory/out/system18-ipad.apfs hp_boot=$directory/out/hakios.img
	local -a hp_adb hp_fastboot hp_fixture hp_plan_opts
	local plan node data_node capacity number start
	hp_ask_recovery
	hp_ask_boot
	if ((!dry)); then
		hp_check_images
	elif [[ -z $hp_system_bytes && -f $hp_system ]]; then
		hp_system_bytes=$(stat -c %s "$hp_system")
	fi
	hp_plan_opts=(--mode "$method" --system-bytes "$hp_system_bytes" --data-gib "${userdata_gib:-24}")
	if ((dry)); then
		serial=${serial:-NABU-SERIAL}
		hp_bind
		hp_backup=${partition_backup:-$directory/.hakios/partition-backups/$serial}
		hp_work=$hp_backup/recovery-readback
		hp_dry_install
		exit
	fi
	hp_prepare_install
	if [[ $method == dual && $hp_layout == stock ]]; then
		hp_choose_split
		hp_plan_opts=(--mode "$method" --system-bytes "$hp_system_bytes" --data-gib "$userdata_gib")
	fi
	if [[ $hp_layout == stock ]]; then
		hp_shell 'command -v sgdisk >/dev/null' || die "this recovery needs sgdisk"
		plan=$(hp_gpt plan "$hp_original" "${hp_plan_opts[@]}")
		hp_confirm "Repartition LUN0 for $method. All Android data will be lost. Command: $plan"
		hp_unmount
		rm -f -- "$hp_backup/prepared-$method"
		hp_shell "$plan"
		hp_dump_gpt "$hp_work"
		hp_gpt match "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" "${hp_plan_opts[@]}"
		if ! hp_shell "blockdev --rereadpt $hp_disk"; then
			((!from_recovery)) || die "re-enter recovery to refresh partition nodes, then resume"
			hp_run "${hp_adb[@]}" reboot bootloader
			hp_boot_recovery
			hp_check_geometry "$hp_sectors"
			hp_dump_gpt "$hp_work"
			hp_gpt match "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" "${hp_plan_opts[@]}"
			hp_unmount
		fi
	else
		hp_unmount
	fi
	read -r number start capacity <<< "$(hp_gpt partition "$hp_work" hakios_system)"
	[[ $number && $start && $capacity && $hp_system_bytes -le $((capacity * 4096)) ]] ||
		die "the system image exceeds hakios_system"
	node=$(hp_partition_node hakios_system "$hp_work")
	hp_write_system "$node"
	if [[ ! -f $hp_backup/prepared-$method ]]; then
		data_node=$(hp_partition_node hakios_data "$hp_work")
		hp_wipe_head "$data_node" hakios_data
		if [[ $method == dual ]]; then
			node=$(hp_partition_node userdata "$hp_work")
			hp_format_userdata "$node"
		fi
		touch "$hp_backup/prepared-$method"
	fi
	hp_finish_boot
)
