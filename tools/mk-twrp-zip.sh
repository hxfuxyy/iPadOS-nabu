#!/bin/bash
set -euo pipefail

usage() {
	cat <<'EOF'
Usage:
  bash tools/mk-twrp-zip.sh <boot.img> <out.zip>
  bash tools/mk-twrp-zip.sh --restore <out.zip>

Build a brick-safe 2-in-1 TWRP / OrangeFox flashable ZIP for HakiOS on Xiaomi Pad 5 (nabu).

Modes:
  <boot.img> <out.zip>   Pack a 2-in-1 flashable HakiOS ZIP with interactive volume-key
                         mode selection (or filename override: *dualboot* / *standalone*):
                           Vol+ : Dual-Boot (DSU, keeps Android, auto-backs up boot<slot>)
                           Vol- : Standalone iPadOS (flashes system.img to super, prepares
                                  full-size HFS+ userdata, flashes boot.img)
  --restore <out.zip>    Pack a 1-tap restore ZIP that flashes the backed-up
                         Android boot image (/data/media/0/hakios-android-boot<slot>-backup.img)
                         back to the active A/B boot slot.
EOF
}

if [ $# -eq 0 ]; then
	usage >&2
	exit 1
fi

MODE="install"
BOOT_IMG=""
OUT_ZIP=""

case "${1:-}" in
-h|--help)
	usage
	exit 0
	;;
--restore)
	MODE="restore"
	if [ $# -ne 2 ]; then
		usage >&2
		exit 1
	fi
	OUT_ZIP="$2"
	;;
*)
	if [ $# -ne 2 ]; then
		usage >&2
		exit 1
	fi
	BOOT_IMG="$1"
	OUT_ZIP="$2"
	;;
esac

if [ "$MODE" = "install" ]; then
	if [ ! -f "$BOOT_IMG" ] || [ ! -s "$BOOT_IMG" ]; then
		echo "mk-twrp-zip: boot image not found or empty: $BOOT_IMG" >&2
		exit 1
	fi
	magic=$(LC_ALL=C head -c 8 "$BOOT_IMG" | tr -d '\0')
	if [ "$magic" != "ANDROID!" ]; then
		echo "mk-twrp-zip: $BOOT_IMG does not look like an Android boot image (missing ANDROID! magic)" >&2
		exit 1
	fi
fi

if ! command -v python3 > /dev/null 2>&1; then
	echo "mk-twrp-zip: python3 is required to pack the ZIP archive" >&2
	exit 1
fi

TMPDIR=$(mktemp -d)
trap 'rm -rf "$TMPDIR"' EXIT

mkdir -p "$TMPDIR/META-INF/com/google/android"

cat > "$TMPDIR/META-INF/com/google/android/updater-script" <<'EOF'
# HakiOS TWRP/OrangeFox flashable ZIP (executed via update-binary)
EOF

if [ "$MODE" = "install" ]; then
	cp "$BOOT_IMG" "$TMPDIR/boot.img"
	BOOT_SHA=$(sha256sum "$TMPDIR/boot.img" | awk '{print $1}')
	printf '%s  boot.img\n' "$BOOT_SHA" > "$TMPDIR/boot.img.sha256"

	cat > "$TMPDIR/META-INF/com/google/android/update-binary" <<'UPDATE_BINARY_EOF'
#!/sbin/sh
# HakiOS 2-in-1 TWRP / OrangeFox flasher for Xiaomi Pad 5 (nabu)
#   Vol+ : Dual-Boot (DSU, keeps Android)
#   Vol- : Standalone iPadOS (super + full-size HFS+ userdata, replaces Android)

OUTFD="$2"
ZIPFILE="$3"
WORKDIR="/tmp/hakios-twrp-$$"
MOUNTED_METADATA=0

ui_print() {
	if [ -n "$OUTFD" ] && [ -e "/proc/self/fd/$OUTFD" ]; then
		printf 'ui_print %s\nui_print\n' "$1" > "/proc/self/fd/$OUTFD"
	else
		printf '%s\n' "$1"
	fi
}

cleanup() {
	if [ "$MOUNTED_METADATA" = "1" ]; then
		umount /metadata 2>/dev/null || true
		MOUNTED_METADATA=0
	fi
	rm -rf "$WORKDIR"
}

abort() {
	ui_print "! ERROR: $1"
	ui_print "! Installation aborted."
	cleanup
	exit 1
}

trap 'cleanup' EXIT

find_sha256() {
	if command -v sha256sum >/dev/null 2>&1; then
		echo "sha256sum"
	elif command -v busybox >/dev/null 2>&1 && busybox sha256sum </dev/null >/dev/null 2>&1; then
		echo "busybox sha256sum"
	else
		echo ""
	fi
}

hash_file() {
	$SHA256_BIN "$1" | while IFS= read -r line; do
		set -- $line
		printf '%s\n' "$1"
		break
	done
}

hash_device_bytes() {
	_dev="$1"
	_len="$2"
	if head -c 1 /dev/zero >/dev/null 2>&1; then
		head -c "$_len" "$_dev" | $SHA256_BIN | while IFS= read -r line; do
			set -- $line
			printf '%s\n' "$1"
			break
		done
	else
		_blocks=$(( _len / 4096 ))
		_rem=$(( _len % 4096 ))
		(
			if [ "$_blocks" -gt 0 ]; then
				dd if="$_dev" bs=4096 count="$_blocks" 2>/dev/null
			fi
			if [ "$_rem" -gt 0 ]; then
				dd if="$_dev" bs=1 skip=$(( _blocks * 4096 )) count="$_rem" 2>/dev/null
			fi
		) | $SHA256_BIN | while IFS= read -r line; do
			set -- $line
			printf '%s\n' "$1"
			break
		done
	fi
}

read_vol_key() {
	if ! command -v getevent >/dev/null 2>&1; then
		echo "unavailable"
		return 1
	fi
	_tmpkey="$WORKDIR/volkey.out"
	while true; do
		rm -f "$_tmpkey"
		getevent -lc 1 2>/dev/null > "$_tmpkey" || {
			echo "unavailable"
			return 1
		}
		if grep -qE 'KEY_VOLUMEUP.*DOWN|0001 0073 00000001' "$_tmpkey"; then
			echo "up"
			return 0
		elif grep -qE 'KEY_VOLUMEDOWN.*DOWN|0001 0072 00000001' "$_tmpkey"; then
			echo "down"
			return 0
		fi
	done
}

check_device_nabu() {
	_p_dev=$(getprop ro.product.device 2>/dev/null || true)
	_p_prod=$(getprop ro.build.product 2>/dev/null || true)
	_p_vdev=$(getprop ro.product.vendor.device 2>/dev/null || true)
	_dt_model=""
	if [ -r /proc/device-tree/model ]; then
		_dt_model=$(tr -d '\0' < /proc/device-tree/model 2>/dev/null || true)
	fi

	ui_print "- Device props: device=${_p_dev:-<unset>} product=${_p_prod:-<unset>} vendor=${_p_vdev:-<unset>}"
	if [ -n "$_dt_model" ]; then
		ui_print "- Device tree model: $_dt_model"
	fi

	for _val in "$_p_dev" "$_p_prod" "$_p_vdev" "$_dt_model"; do
		case "$_val" in
		*[Ee]lish*|*[Ee]numa*|*[Dd]agu*|*[Pp]ipa*)
			abort "Unsupported device detected ($_val). This package is ONLY for Xiaomi Pad 5 (nabu)!"
			;;
		esac
	done

	_matched=0
	for _prop in "$_p_dev" "$_p_prod" "$_p_vdev"; do
		if [ -n "$_prop" ]; then
			case "$_prop" in
			nabu|NABU)
				_matched=1
				;;
			*)
				abort "Unsupported device '$_prop'. This package is ONLY for Xiaomi Pad 5 (nabu)!"
				;;
			esac
		fi
	done

	if [ "$_matched" = "0" ]; then
		case "$_dt_model" in
		*[Nn]abu*)
			_matched=1
			;;
		esac
	fi

	if [ "$_matched" != "1" ]; then
		abort "Could not verify device is Xiaomi Pad 5 (nabu). Refusing to flash."
	fi
	ui_print "- Device verified: Xiaomi Pad 5 (nabu)"
}

detect_slot() {
	SLOT=""
	if [ -r /proc/cmdline ]; then
		for _arg in $(cat /proc/cmdline 2>/dev/null); do
			case "$_arg" in
			androidboot.slot_suffix=*)
				SLOT="${_arg#androidboot.slot_suffix=}"
				;;
			esac
		done
	fi
	if [ -z "$SLOT" ]; then
		SLOT=$(getprop ro.boot.slot_suffix 2>/dev/null || true)
	fi
	case "$SLOT" in
	a) SLOT="_a" ;;
	b) SLOT="_b" ;;
	_a|_b) ;;
	*)
		abort "Could not detect active A/B slot (got '${SLOT:-<empty>}')."
		;;
	esac
	ui_print "- Active A/B slot: $SLOT"
}

select_install_mode() {
	_zipbase=$(basename "$ZIPFILE" 2>/dev/null || echo "$ZIPFILE")
	case "$_zipbase" in
	*[Ss][Tt][Aa][Nn][Dd][Aa][Ll][Oo][Nn][Ee]*)
		INSTALL_MODE="standalone"
		ui_print "- Mode override from ZIP filename: Standalone iPadOS"
		return 0
		;;
	*[Dd][Uu][Aa][Ll][Bb][Oo][Oo][Tt]*)
		INSTALL_MODE="dualboot"
		ui_print "- Mode override from ZIP filename: Dual-Boot (DSU)"
		return 0
		;;
	esac

	ui_print " "
	ui_print "------------------------------------------------"
	ui_print " Select HakiOS Installation Mode:"
	ui_print "   [Vol+] Dual-Boot (DSU, keeps Android)"
	ui_print "   [Vol-] Standalone iPadOS (super + userdata,"
	ui_print "          full storage, REPLACES Android)"
	ui_print "------------------------------------------------"
	ui_print " Waiting for volume key..."

	_key=$(read_vol_key || echo "unavailable")
	case "$_key" in
	up)
		INSTALL_MODE="dualboot"
		ui_print "- Selected: Dual-Boot (DSU, keeps Android)"
		;;
	down)
		INSTALL_MODE="standalone"
		ui_print "- Selected: Standalone iPadOS (super + userdata)"
		;;
	*)
		INSTALL_MODE="dualboot"
		ui_print "! getevent unavailable; defaulting safely to Dual-Boot (DSU)."
		;;
	esac
}

check_dsu_installed() {
	_dsu_dir="/metadata/gsi/dsu"
	if [ ! -d "$_dsu_dir" ] && [ -d /metadata ]; then
		if ! grep -q ' /metadata ' /proc/mounts 2>/dev/null; then
			if mount -o ro /metadata 2>/dev/null; then
				MOUNTED_METADATA=1
			fi
		fi
	fi

	_has_dsu=0
	if [ -d "$_dsu_dir" ]; then
		for _entry in "$_dsu_dir"/*; do
			if [ -e "$_entry" ]; then
				_has_dsu=1
				break
			fi
		done
	fi

	if [ "$_has_dsu" = "1" ]; then
		ui_print "- DSU installation detected in $_dsu_dir"
	else
		ui_print " "
		ui_print "************************************************"
		ui_print " WARNING: No DSU system.img detected in"
		ui_print "          /metadata/gsi/dsu !"
		ui_print " HakiOS Dual-Boot requires system.img in DSU."
		ui_print " Install system.img using HakiOS Installer APK"
		ui_print " or 'bash scripts/install-dsu.sh' before booting"
		ui_print " HakiOS, or restore Android if needed."
		ui_print "************************************************"
		ui_print " "
	fi
}

flash_and_verify_boot() {
	ui_print "- Flashing HakiOS boot.img ($IMG_SIZE bytes) to boot${SLOT}..."
	dd if="$WORKDIR/boot.img" of="$BOOT_DEV" bs=4096 conv=fsync 2>/dev/null || abort "dd failed while writing $BOOT_DEV!"
	sync

	ui_print "- Verifying flashed bytes on boot${SLOT}..."
	WRITTEN_SHA=$(hash_device_bytes "$BOOT_DEV" "$IMG_SIZE")
	if [ "$WRITTEN_SHA" != "$EXPECTED_SHA" ]; then
		ui_print "! CRITICAL: Post-flash verification FAILED!"
		ui_print "! Expected: $EXPECTED_SHA"
		ui_print "! Readback: $WRITTEN_SHA"
		ui_print "! Do NOT reboot. Flash hakios-restore-android-twrp.zip"
		ui_print "! or restore your stock boot image via fastboot."
		abort "Post-flash SHA-256 verification failed."
	fi
	ui_print "- Post-flash boot${SLOT} verification passed!"
}

locate_system_img() {
	SYSTEM_IMG=""
	if unzip -l "$ZIPFILE" system.img >/dev/null 2>&1; then
		ui_print "- Extracting bundled system.img from ZIP..."
		unzip -o "$ZIPFILE" system.img -d "$WORKDIR" >/dev/null 2>&1 || abort "Failed to extract bundled system.img from ZIP."
		if [ -s "$WORKDIR/system.img" ]; then
			SYSTEM_IMG="$WORKDIR/system.img"
			ui_print "- Using bundled system.img from ZIP"
			return 0
		fi
	fi

	for _cand in \
		/data/media/0/Download/system.img \
		/data/media/0/system.img \
		/sdcard/Download/system.img \
		/sdcard/system.img \
		/external_sd/system.img \
		/usb_otg/system.img; do
		if [ -f "$_cand" ] && [ -s "$_cand" ]; then
			SYSTEM_IMG="$_cand"
			ui_print "- Found system.img: $SYSTEM_IMG"
			return 0
		fi
	done

	ui_print "! Could not find system.img in ZIP or any storage path:"
	ui_print "  /data/media/0/Download/system.img"
	ui_print "  /data/media/0/system.img"
	ui_print "  /sdcard/Download/system.img"
	ui_print "  /sdcard/system.img"
	ui_print "  /external_sd/system.img"
	ui_print "  /usb_otg/system.img"
	abort "system.img not found. No partitions were modified."
}

run_dualboot_install() {
	BACKUP_DIR="/data/media/0"
	BACKUP_PATH="${BACKUP_DIR}/hakios-android-boot${SLOT}-backup.img"
	if [ -d "$BACKUP_DIR" ] && [ -w "$BACKUP_DIR" ]; then
		if [ -s "$BACKUP_PATH" ]; then
			ui_print "- Keeping existing Android boot backup:"
			ui_print "  $BACKUP_PATH"
		else
			ui_print "- Backing up current Android boot${SLOT} to:"
			ui_print "  $BACKUP_PATH"
			if dd if="$BOOT_DEV" of="$BACKUP_PATH" bs=4096 conv=fsync 2>/dev/null; then
				sync
				BACKUP_SHA=$(hash_file "$BACKUP_PATH")
				printf '%s  %s\n' "$BACKUP_SHA" "hakios-android-boot${SLOT}-backup.img" > "${BACKUP_PATH}.sha256"
				ui_print "- Backup complete (SHA-256: $BACKUP_SHA)"
			else
				rm -f "$BACKUP_PATH" "${BACKUP_PATH}.sha256"
				ui_print "! WARNING: Could not back up boot${SLOT} to $BACKUP_PATH (continuing)."
			fi
		fi
	else
		ui_print "! WARNING: $BACKUP_DIR is not mounted/writable."
		ui_print "  Skipping automatic Android boot backup."
	fi

	check_dsu_installed
	flash_and_verify_boot

	ui_print "================================================"
	ui_print "  Done! HakiOS Dual-Boot flashed to boot${SLOT}."
	ui_print "  To revert to Android later, flash"
	ui_print "  hakios-restore-android-twrp.zip in TWRP."
	ui_print "================================================"
}

run_standalone_install() {
	SUPER_DEV="/dev/block/bootdevice/by-name/super"
	USERDATA_DEV="/dev/block/bootdevice/by-name/userdata"

	if [ ! -b "$SUPER_DEV" ] && [ ! -e "$SUPER_DEV" ]; then
		abort "super partition device not found: $SUPER_DEV"
	fi
	if [ ! -b "$USERDATA_DEV" ] && [ ! -e "$USERDATA_DEV" ]; then
		abort "userdata partition device not found: $USERDATA_DEV"
	fi

	locate_system_img

	ui_print "- Verifying APFS container magic (NXSB) in system.img..."
	_apfs_magic=$(dd if="$SYSTEM_IMG" bs=1 skip=32 count=4 2>/dev/null | tr -cd 'A-Za-z0-9')
	if [ "$_apfs_magic" != "NXSB" ]; then
		abort "system.img is not a valid APFS image (expected NXSB at offset 32, got '${_apfs_magic:-<none>}')."
	fi

	SYS_SIZE=$(wc -c < "$SYSTEM_IMG" | tr -d ' ')
	if command -v blockdev >/dev/null 2>&1; then
		SUPER_SIZE=$(blockdev --getsize64 "$SUPER_DEV" 2>/dev/null || echo "")
		if [ -n "$SUPER_SIZE" ] && [ "$SYS_SIZE" -gt "$SUPER_SIZE" ]; then
			abort "system.img ($SYS_SIZE bytes) is larger than super ($SUPER_SIZE bytes)!"
		fi
	fi
	ui_print "- Verified APFS system.img ($SYS_SIZE bytes) fits in super"

	ui_print " "
	ui_print "************************************************"
	ui_print " WARNING: STANDALONE MODE OVERWRITES ANDROID!"
	ui_print "   super      <- system.img (replaces Android)"
	ui_print "   boot${SLOT}     <- HakiOS boot.img"
	ui_print "   userdata   <- full-size HFS+ (wipes Android"
	ui_print "                 data if not already HFS+)"
	ui_print "************************************************"
	ui_print " Press [Vol-] again to CONFIRM, or [Vol+] to CANCEL."

	_confirm=$(read_vol_key || echo "unavailable")
	if [ "$_confirm" != "down" ]; then
		abort "Standalone install cancelled by user (no partitions were modified)."
	fi

	ui_print "- Flashing system.img to super (this may take 1-2 minutes)..."
	dd if="$SYSTEM_IMG" of="$SUPER_DEV" bs=1048576 conv=fsync 2>/dev/null || abort "dd failed while writing $SUPER_DEV!"
	sync
	ui_print "- Finished flashing system.img to super."

	ui_print "- Inspecting userdata for existing HFS+ volume..."
	_hfs_sig=$(dd if="$USERDATA_DEV" bs=1 skip=1024 count=2 2>/dev/null | tr -cd 'A-Za-z0-9+')
	_wipe_userdata=1
	if [ "$_hfs_sig" = "H+" ] || [ "$_hfs_sig" = "HX" ]; then
		ui_print " "
		ui_print "------------------------------------------------"
		ui_print " Existing HFS+ iPadOS userdata detected!"
		ui_print "   [Vol+] Keep existing iPadOS apps & data"
		ui_print "   [Vol-] Wipe userdata (fresh HFS+ volume)"
		ui_print "------------------------------------------------"
		_ud_key=$(read_vol_key || echo "up")
		if [ "$_ud_key" = "down" ]; then
			_wipe_userdata=1
			ui_print "- Selected: Wipe userdata for fresh HFS+ volume"
		else
			_wipe_userdata=0
			ui_print "- Selected: Keeping existing HFS+ iPadOS data"
		fi
	else
		ui_print "- Non-HFS+ userdata detected (Android ext4/f2fs); will initialize for HFS+."
	fi

	if [ "$_wipe_userdata" = "1" ]; then
		umount /sdcard 2>/dev/null || true
		umount /data/media/0 2>/dev/null || true
		umount /data 2>/dev/null || true
		ui_print "- Zeroing first 1 MiB of userdata so UEFI provisions full-size HFS+..."
		dd if=/dev/zero of="$USERDATA_DEV" bs=1048576 count=1 conv=fsync 2>/dev/null || abort "Failed to zero userdata header!"
		sync
	fi

	flash_and_verify_boot

	ui_print "================================================"
	ui_print "  Done! Standalone HakiOS installed!"
	ui_print "  Reboot System to boot straight into iPadOS."
	ui_print "  (First boot formats full-size HFS+ userdata.)"
	ui_print "================================================"
}

ui_print "================================================"
ui_print "  HakiOS 2-in-1 Flasher for Xiaomi Pad 5 (nabu)"
ui_print "================================================"

SHA256_BIN=$(find_sha256)
if [ -z "$SHA256_BIN" ]; then
	abort "sha256sum is not available in this recovery environment."
fi

check_device_nabu
detect_slot

BOOT_DEV="/dev/block/bootdevice/by-name/boot${SLOT}"
if [ ! -b "$BOOT_DEV" ] && [ ! -e "$BOOT_DEV" ]; then
	abort "Boot partition device not found: $BOOT_DEV"
fi
ui_print "- Target boot partition: $BOOT_DEV"

mkdir -p "$WORKDIR" || abort "Failed to create temporary directory $WORKDIR"
ui_print "- Extracting boot.img and checksum..."
unzip -o "$ZIPFILE" boot.img boot.img.sha256 -d "$WORKDIR" >/dev/null 2>&1 || abort "Failed to extract boot.img from ZIP."

if [ ! -s "$WORKDIR/boot.img" ] || [ ! -s "$WORKDIR/boot.img.sha256" ]; then
	abort "Extracted boot.img or boot.img.sha256 is missing or empty."
fi

read -r EXPECTED_SHA _ < "$WORKDIR/boot.img.sha256"
if [ -z "$EXPECTED_SHA" ]; then
	abort "Could not read expected SHA-256 from boot.img.sha256."
fi

ACTUAL_IMG_SHA=$(hash_file "$WORKDIR/boot.img")
if [ "$ACTUAL_IMG_SHA" != "$EXPECTED_SHA" ]; then
	abort "boot.img SHA-256 mismatch! Expected $EXPECTED_SHA, got $ACTUAL_IMG_SHA"
fi
ui_print "- Verified boot.img SHA-256: $EXPECTED_SHA"

IMG_SIZE=$(wc -c < "$WORKDIR/boot.img" | tr -d ' ')
if command -v blockdev >/dev/null 2>&1; then
	PART_SIZE=$(blockdev --getsize64 "$BOOT_DEV" 2>/dev/null || echo "")
	if [ -n "$PART_SIZE" ] && [ "$IMG_SIZE" -gt "$PART_SIZE" ]; then
		abort "boot.img ($IMG_SIZE bytes) is larger than $BOOT_DEV ($PART_SIZE bytes)!"
	fi
fi

select_install_mode

if [ "$INSTALL_MODE" = "standalone" ]; then
	run_standalone_install
else
	run_dualboot_install
fi

exit 0
UPDATE_BINARY_EOF
else
	cat > "$TMPDIR/META-INF/com/google/android/update-binary" <<'RESTORE_BINARY_EOF'
#!/sbin/sh
# HakiOS TWRP / OrangeFox 1-tap Android boot restorer for Xiaomi Pad 5 (nabu)

OUTFD="$2"

ui_print() {
	if [ -n "$OUTFD" ] && [ -e "/proc/self/fd/$OUTFD" ]; then
		printf 'ui_print %s\nui_print\n' "$1" > "/proc/self/fd/$OUTFD"
	else
		printf '%s\n' "$1"
	fi
}

abort() {
	ui_print "! ERROR: $1"
	ui_print "! Restore aborted."
	exit 1
}

find_sha256() {
	if command -v sha256sum >/dev/null 2>&1; then
		echo "sha256sum"
	elif command -v busybox >/dev/null 2>&1 && busybox sha256sum </dev/null >/dev/null 2>&1; then
		echo "busybox sha256sum"
	else
		echo ""
	fi
}

hash_file() {
	$SHA256_BIN "$1" | while IFS= read -r line; do
		set -- $line
		printf '%s\n' "$1"
		break
	done
}

hash_device_bytes() {
	_dev="$1"
	_len="$2"
	if head -c 1 /dev/zero >/dev/null 2>&1; then
		head -c "$_len" "$_dev" | $SHA256_BIN | while IFS= read -r line; do
			set -- $line
			printf '%s\n' "$1"
			break
		done
	else
		_blocks=$(( _len / 4096 ))
		_rem=$(( _len % 4096 ))
		(
			if [ "$_blocks" -gt 0 ]; then
				dd if="$_dev" bs=4096 count="$_blocks" 2>/dev/null
			fi
			if [ "$_rem" -gt 0 ]; then
				dd if="$_dev" bs=1 skip=$(( _blocks * 4096 )) count="$_rem" 2>/dev/null
			fi
		) | $SHA256_BIN | while IFS= read -r line; do
			set -- $line
			printf '%s\n' "$1"
			break
		done
	fi
}

check_device_nabu() {
	_p_dev=$(getprop ro.product.device 2>/dev/null || true)
	_p_prod=$(getprop ro.build.product 2>/dev/null || true)
	_p_vdev=$(getprop ro.product.vendor.device 2>/dev/null || true)
	_dt_model=""
	if [ -r /proc/device-tree/model ]; then
		_dt_model=$(tr -d '\0' < /proc/device-tree/model 2>/dev/null || true)
	fi

	for _val in "$_p_dev" "$_p_prod" "$_p_vdev" "$_dt_model"; do
		case "$_val" in
		*[Ee]lish*|*[Ee]numa*|*[Dd]agu*|*[Pp]ipa*)
			abort "Unsupported device detected ($_val). This package is ONLY for Xiaomi Pad 5 (nabu)!"
			;;
		esac
	done

	_matched=0
	for _prop in "$_p_dev" "$_p_prod" "$_p_vdev"; do
		if [ -n "$_prop" ]; then
			case "$_prop" in
			nabu|NABU)
				_matched=1
				;;
			*)
				abort "Unsupported device '$_prop'. This package is ONLY for Xiaomi Pad 5 (nabu)!"
				;;
			esac
		fi
	done

	if [ "$_matched" = "0" ]; then
		case "$_dt_model" in
		*[Nn]abu*)
			_matched=1
			;;
		esac
	fi

	if [ "$_matched" != "1" ]; then
		abort "Could not verify device is Xiaomi Pad 5 (nabu). Refusing to flash."
	fi
	ui_print "- Device verified: Xiaomi Pad 5 (nabu)"
}

detect_slot() {
	SLOT=""
	if [ -r /proc/cmdline ]; then
		for _arg in $(cat /proc/cmdline 2>/dev/null); do
			case "$_arg" in
			androidboot.slot_suffix=*)
				SLOT="${_arg#androidboot.slot_suffix=}"
				;;
			esac
		done
	fi
	if [ -z "$SLOT" ]; then
		SLOT=$(getprop ro.boot.slot_suffix 2>/dev/null || true)
	fi
	case "$SLOT" in
	a) SLOT="_a" ;;
	b) SLOT="_b" ;;
	_a|_b) ;;
	*)
		abort "Could not detect active A/B slot (got '${SLOT:-<empty>}')."
		;;
	esac
	ui_print "- Active A/B slot: $SLOT"
}

ui_print "================================================"
ui_print "  HakiOS Android Boot Restorer (nabu)"
ui_print "================================================"

SHA256_BIN=$(find_sha256)
if [ -z "$SHA256_BIN" ]; then
	abort "sha256sum is not available in this recovery environment."
fi

check_device_nabu
detect_slot

BOOT_DEV="/dev/block/bootdevice/by-name/boot${SLOT}"
if [ ! -b "$BOOT_DEV" ] && [ ! -e "$BOOT_DEV" ]; then
	abort "Boot partition device not found: $BOOT_DEV"
fi
ui_print "- Target partition: $BOOT_DEV"

BACKUP_PATH="/data/media/0/hakios-android-boot${SLOT}-backup.img"
if [ ! -d /data/media/0 ]; then
	abort "/data/media/0 is not accessible. Decrypt/mount /data in TWRP first."
fi
if [ ! -s "$BACKUP_PATH" ]; then
	abort "Backup not found: $BACKUP_PATH. Flash your Android boot.img via fastboot instead."
fi

BACKUP_SIZE=$(wc -c < "$BACKUP_PATH" | tr -d ' ')
EXPECTED_SHA=$(hash_file "$BACKUP_PATH")
if [ -s "${BACKUP_PATH}.sha256" ]; then
	read -r SAVED_SHA _ < "${BACKUP_PATH}.sha256"
	if [ -n "$SAVED_SHA" ] && [ "$EXPECTED_SHA" != "$SAVED_SHA" ]; then
		abort "Backup file SHA-256 mismatch! Expected $SAVED_SHA, got $EXPECTED_SHA"
	fi
	ui_print "- Verified backup SHA-256: $EXPECTED_SHA"
else
	ui_print "- Backup SHA-256: $EXPECTED_SHA"
fi

if command -v blockdev >/dev/null 2>&1; then
	PART_SIZE=$(blockdev --getsize64 "$BOOT_DEV" 2>/dev/null || echo "")
	if [ -n "$PART_SIZE" ] && [ "$BACKUP_SIZE" -gt "$PART_SIZE" ]; then
		abort "Backup image ($BACKUP_SIZE bytes) is larger than $BOOT_DEV ($PART_SIZE bytes)!"
	fi
fi

ui_print "- Restoring $BACKUP_PATH ($BACKUP_SIZE bytes) to boot${SLOT}..."
dd if="$BACKUP_PATH" of="$BOOT_DEV" bs=4096 conv=fsync 2>/dev/null || abort "dd failed while restoring $BOOT_DEV!"
sync

ui_print "- Verifying restored bytes on boot${SLOT}..."
WRITTEN_SHA=$(hash_device_bytes "$BOOT_DEV" "$BACKUP_SIZE")
if [ "$WRITTEN_SHA" != "$EXPECTED_SHA" ]; then
	abort "Post-restore SHA-256 verification failed! Expected $EXPECTED_SHA, got $WRITTEN_SHA"
fi

ui_print "- Post-restore verification passed!"
ui_print "================================================"
ui_print "  Done! Android boot${SLOT} restored cleanly."
ui_print "  You can now reboot back into Android."
ui_print "================================================"
exit 0
RESTORE_BINARY_EOF
fi

chmod 755 "$TMPDIR/META-INF/com/google/android/update-binary"
chmod 644 "$TMPDIR/META-INF/com/google/android/updater-script"

mkdir -p "$(dirname "$OUT_ZIP")"

python3 - "$TMPDIR" "$OUT_ZIP" <<'PY'
import os
import sys
import zipfile

src_dir = sys.argv[1]
out_zip = sys.argv[2]

entries = []
for root, _, files in os.walk(src_dir):
    for name in files:
        full = os.path.join(root, name)
        rel = os.path.relpath(full, src_dir).replace(os.sep, "/")
        entries.append((rel, full))

entries.sort(key=lambda item: item[0])

with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
    for rel, full in entries:
        info = zipfile.ZipInfo(rel)
        info.date_time = (2025, 1, 1, 0, 0, 0)
        info.create_system = 3  # Unix
        mode = 0o100755 if rel.endswith("/update-binary") else 0o100644
        info.external_attr = mode << 16
        with open(full, "rb") as fh:
            zf.writestr(info, fh.read(), compress_type=zipfile.ZIP_DEFLATED)
PY

echo "mk-twrp-zip: created $OUT_ZIP ($(stat -c %s "$OUT_ZIP") bytes)"
