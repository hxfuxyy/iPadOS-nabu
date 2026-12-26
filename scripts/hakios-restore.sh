#!/bin/bash
if [ "$(uname -s)" = Darwin ]; then
	for _brew_prefix in /opt/homebrew /usr/local; do
		[ -d "$_brew_prefix/opt/coreutils/libexec/gnubin" ] && PATH="$_brew_prefix/opt/coreutils/libexec/gnubin:$PATH"
		[ -d "$_brew_prefix/opt/gnu-sed/libexec/gnubin" ] && PATH="$_brew_prefix/opt/gnu-sed/libexec/gnubin:$PATH"
		[ -d "$_brew_prefix/bin" ] && PATH="$_brew_prefix/bin:$PATH"
	done
	export PATH
	if [ "${BASH_VERSINFO[0]:-0}" -lt 4 ]; then
		for _brew_bash in /opt/homebrew/bin/bash /usr/local/bin/bash; do
			if [ -x "$_brew_bash" ]; then
				_self="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/$(basename "${BASH_SOURCE[0]}")"
				exec "$_brew_bash" "$_self" "$@"
			fi
		done
		printf 'macOS needs Homebrew bash and GNU tools first:\n  brew install bash coreutils gnu-sed diffutils flock\n' >&2
		exit 1
	fi
fi
set -euo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=scripts/hakios-ui.sh
source "$here/scripts/hakios-ui.sh"
# shellcheck source=scripts/hakios-firmware.sh
source "$here/scripts/hakios-firmware.sh"
# shellcheck source=scripts/hakios-partition.sh
source "$here/scripts/hakios-partition.sh"
die() { ui_die "$*"; }

serial=${ANDROID_SERIAL:-}
hp_backup='' recovery='' stock_boot=''
dry=0 yes=0 from_recovery=0 dsu=0
usage() {
	cat <<'HELP'
Usage:
  scripts/hakios-restore.sh --backup DIR --serial SERIAL [--recovery PATH | --from-recovery]
                           [--stock-boot PATH] [--dry-run] [--yes]
  scripts/hakios-restore.sh --dsu [--serial SERIAL] [--dry-run] [--yes]

Start partition restore from bootloader fastboot or an already RAM-booted nabu recovery.
Partition restore removes the HakiOS partitions and formats Android userdata.
--stock-boot writes a ROM-matching, unpatched Android boot image to the original slot.
--dsu removes HakiOS DSU data from rooted Android.
HELP
}
while (($#)); do
	case $1 in
		--backup) hp_backup=${2:?}; shift ;;
		--serial) serial=${2:?}; shift ;;
		--recovery) recovery=${2:?}; shift ;;
		--from-recovery) from_recovery=1 ;;
		--stock-boot) stock_boot=${2:?}; shift ;;
		--dsu) dsu=1 ;;
		--dry-run) dry=1 ;;
		--yes) yes=1 ;;
		-h|--help) usage; exit ;;
		*) die "unknown option $1" ;;
	esac
	shift
done

if ((dsu)); then
	if ((dry)); then serial=${serial:-NABU-SERIAL}; else select_device; fi
	hp_bind
	hp_environment=android
	hp_confirm "Disable and remove the Android DSU installation and erase its data."
	hp_shell 'gsi_tool disable && gsi_tool wipe'
	exit
fi

[[ -n $hp_backup && -n $serial ]] || die "partition restore requires --backup and --serial"
hp_bind
hp_ask_recovery
hp_backup=$(realpath -e -- "$hp_backup") || die "original backup directory not found"
hp_tool=$here/tools/nabu-gpt.py
hp_original=$hp_backup
info=$(python3 "$hp_tool" check "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt")
read -r layout hp_sectors <<< "$info"
[[ $layout == stock ]] || die "expected an original stock GPT backup"
tail_sectors=$(python3 "$hp_tool" reserved "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt")
[[ $tail_sectors == [35] ]] || die "unexpected size of the backup GPT"
if ((dry)); then
	hp_fixture=("$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt")
	hp_work=$hp_backup/recovery-readback
else
	umask 077
	exec {hp_lock}>"$hp_backup.lock"
	flock -n "$hp_lock" || die "another partition operation is using $hp_backup"
	hp_work=$(mktemp -d -- "$(dirname -- "$hp_backup")/.nabu-restore.XXXXXXXX")
	trap 'rm -rf -- "$hp_work"' EXIT
fi
hp_verify_original

slot=$(<"$hp_backup/slot")
[[ $slot == a || $slot == b ]] || die "invalid saved Android slot"
flashed=
if [[ -f $hp_backup/flashed-slot ]]; then
	flashed=$(<"$hp_backup/flashed-slot")
	[[ ( $flashed == a || $flashed == b ) && $flashed != "$slot" ]] || die "invalid saved HakiOS flash slot"
fi
if [[ -n $stock_boot ]] && ((!dry)); then
	[[ -f $stock_boot && $(head -c 8 "$stock_boot") == 'ANDROID!' ]] || die "expected a stock Android boot image"
fi
if ((from_recovery)); then hp_check_recovery; else hp_boot_recovery; fi
hp_check_geometry "$hp_sectors"
hp_dump_gpt "$hp_work"
hp_shell '{ command -v mkfs.f2fs >/dev/null || command -v make_f2fs >/dev/null; } && command -v blockdev >/dev/null' || die "this recovery needs mkfs.f2fs (or make_f2fs) and blockdev"
hp_unmount

live_check=(python3 "$hp_tool" recover "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt"
	"$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt")
if ((dry)); then
	hp_print "${live_check[@]}"
	hp_confirm "Restore the original GPT on $hp_disk and delete the HakiOS partitions."
	printf '%s\n' 'If HakiOS partitions are present in both valid GPT copies, clear their first 16 MiB.' >&2
else
	"${live_check[@]}" >/dev/null
	hp_confirm "Restore the original GPT on $hp_disk and delete the HakiOS partitions."
	if info=$(hp_gpt check "$hp_work"); then
		read -r layout _ <<< "$info"
		if [[ $layout != stock ]]; then
			hp_gpt compare "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt"
			for name in hakios_system hakios_data; do
				node=$(hp_partition_node "$name" "$hp_work")
				hp_wipe_head "$node" "$name"
			done
		fi
	else
		printf '%s\n' 'Restoring from a verified original backup using the surviving live GPT copy for disk identity.' >&2
	fi
fi

restore_range() {
	local file=$1 skip=$2 count=$3 seek=$4
	local read=(dd "if=$file" bs=4096 "skip=$skip" "count=$count")
	local write=("${hp_adb[@]}" exec-in "dd of=$hp_disk bs=4096 seek=$seek conv=notrunc,fsync")
	if ((dry)); then
		printf '%q ' "${read[@]}" >&2
		printf '| ' >&2
		hp_print "${write[@]}"
	else
		local part
		part=$(mktemp)
		"${read[@]}" of="$part" 2>/dev/null
		"${hp_adb[@]}" push "$part" /tmp/hakios.range >/dev/null || { rm -f "$part"; die "cannot copy the GPT backup to the tablet"; }
		rm -f "$part"
		hp_shell "dd if=/tmp/hakios.range of=$hp_disk bs=4096 seek=$seek conv=notrunc,fsync 2>/dev/null && rm -f /tmp/hakios.range" ||
			die "writing the GPT backup failed"
	fi
}
restore_range "$hp_backup/backup.gpt" "$((6 - tail_sectors))" "$tail_sectors" "$((hp_sectors - tail_sectors))"
restore_range "$hp_backup/primary.gpt" 0 4 0
verify_gpt() {
	hp_dump_gpt "$hp_work"
	if ((dry)); then
		hp_print python3 "$hp_tool" compare "$hp_backup/primary.gpt" --backup "$hp_backup/backup.gpt" \
			"$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" --exact
	else
		hp_gpt compare "$hp_original" "$hp_work/primary.gpt" --current-backup "$hp_work/backup.gpt" --exact
		cmp -n 16384 "$hp_backup/primary.gpt" "$hp_work/primary.gpt"
		cmp -i "$(((6 - tail_sectors) * 4096))" "$hp_backup/backup.gpt" "$hp_work/backup.gpt"
	fi
}
verify_gpt
if ! hp_shell "blockdev --rereadpt $hp_disk"; then
	((!from_recovery)) || die "re-enter recovery to refresh partition nodes, then rerun restore"
	hp_run "${hp_adb[@]}" reboot bootloader
	hp_boot_recovery
	hp_check_geometry "$hp_sectors"
	verify_gpt
	hp_unmount
fi
if ((dry)); then node=$(hp_partition_node userdata "$hp_original"); else node=$(hp_partition_node userdata "$hp_work"); fi
hp_format_userdata "$node"

restore_boot() {
	local target=$1 file=$2 bytes capacity expected actual
	hp_confirm "Restore Android boot_$target from $file."
	if ((dry)); then
		bytes=BOOT_BYTES
	else
		bytes=$(stat -c %s "$file")
		capacity=$(hp_shell "blockdev --getsize64 $hp_byname/boot_$target")
		[[ $capacity =~ ^[1-9][0-9]{0,9}$ && $bytes -gt 0 && $bytes -le $capacity ]] ||
			die "Android boot image exceeds boot_$target"
		expected=$(sha256sum < "$file")
	fi
	if ((dry)); then
		hp_print "${hp_adb[@]}" push "$file" /tmp/hakios.boot
		hp_print "${hp_adb[@]}" shell -T "dd if=/tmp/hakios.boot of=$hp_byname/boot_$target bs=4096 conv=fsync"
	else
		"${hp_adb[@]}" push "$file" /tmp/hakios.boot >/dev/null || die "cannot copy boot_$target to the tablet"
		hp_shell "dd if=/tmp/hakios.boot of=$hp_byname/boot_$target bs=4096 conv=fsync 2>/dev/null && rm -f /tmp/hakios.boot" ||
			die "writing boot_$target failed"
	fi
	if ((dry)); then
		hp_print "${hp_adb[@]}" shell -T "head -c $bytes $hp_byname/boot_$target | sha256sum"
	else
		actual=$(hp_shell "head -c $bytes $hp_byname/boot_$target | sha256sum" | tr -d '\r')
		actual=${actual%% *} expected=${expected%% *}
		[[ $actual == "$expected" ]] || die "boot_$target SHA-256 mismatch; stay in recovery"
	fi
}
[[ -z $flashed ]] || restore_boot "$flashed" "$hp_backup/boot_$flashed.bin"
[[ -z $stock_boot ]] || restore_boot "$slot" "$stock_boot"

if [[ -n $flashed ]]; then
	hp_run "${hp_adb[@]}" reboot bootloader
	hp_check_bootloader
	hp_confirm "Make the original Android slot $slot active."
	hp_run "${hp_fastboot[@]}" set_active "$slot"
	hp_run rm -f -- "$hp_backup/flashed-slot"
	hp_run "${hp_fastboot[@]}" reboot
else
	hp_run "${hp_adb[@]}" reboot
fi
hp_run rm -f -- "$hp_backup/prepared-dual" "$hp_backup/prepared-replace"
