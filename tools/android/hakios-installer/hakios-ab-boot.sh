#!/system/bin/sh
set -eu

DRY_RUN=0
DO_REBOOT=1
IMAGE=""

while [ $# -gt 0 ]; do
	case "$1" in
	--dry-run)
		DRY_RUN=1
		shift
		;;
	--no-reboot)
		DO_REBOOT=0
		shift
		;;
	-*)
		printf 'usage: %s [--dry-run] [--no-reboot] <hakios.img>\n' "$0" >&2
		exit 2
		;;
	*)
		if [ -n "$IMAGE" ]; then
			printf 'error: unexpected argument: %s\n' "$1" >&2
			exit 2
		fi
		IMAGE="$1"
		shift
		;;
	esac
done

if [ -z "$IMAGE" ]; then
	printf 'usage: %s [--dry-run] [--no-reboot] <hakios.img>\n' "$0" >&2
	exit 2
fi

if [ "$(id -u)" -ne 0 ]; then
	printf 'error: root privileges required\n' >&2
	exit 1
fi

DEVICE="$(getprop ro.product.device 2>/dev/null || true)"
if [ "$DEVICE" != "nabu" ]; then
	printf 'error: unsupported device "%s" (expected nabu)\n' "$DEVICE" >&2
	exit 1
fi

ACTIVE_SUFFIX="$(getprop ro.boot.slot_suffix 2>/dev/null || true)"
case "$ACTIVE_SUFFIX" in
_a)
	TARGET_SUFFIX="_b"
	;;
_b)
	TARGET_SUFFIX="_a"
	;;
*)
	printf 'error: invalid active slot suffix "%s"\n' "$ACTIVE_SUFFIX" >&2
	exit 1
	;;
esac

if [ "$ACTIVE_SUFFIX" = "$TARGET_SUFFIX" ]; then
	printf 'error: active and target slots match\n' >&2
	exit 1
fi

if [ ! -f "$IMAGE" ] || [ ! -s "$IMAGE" ]; then
	printf 'error: image missing or empty: %s\n' "$IMAGE" >&2
	exit 1
fi

MAGIC="$(dd if="$IMAGE" bs=8 count=1 2>/dev/null | tr -d '\0')"
if [ "$MAGIC" != "ANDROID!" ]; then
	printf 'error: invalid Android boot image magic in %s\n' "$IMAGE" >&2
	exit 1
fi

BY_NAME=""
for dir in /dev/block/by-name /dev/block/bootdevice/by-name /dev/block/platform/soc/1d84000.ufshc/by-name; do
	if [ -b "$dir/boot_a" ] && [ -b "$dir/boot_b" ]; then
		BY_NAME="$dir"
		break
	fi
done
if [ -z "$BY_NAME" ]; then
	printf 'error: boot_a/boot_b block devices not found\n' >&2
	exit 1
fi

ACTIVE_DEV="$(readlink -f "$BY_NAME/boot$ACTIVE_SUFFIX")"
TARGET_DEV="$(readlink -f "$BY_NAME/boot$TARGET_SUFFIX")"
TARGET_XBL="$(readlink -f "$BY_NAME/xbl$TARGET_SUFFIX")"
if [ ! -b "$ACTIVE_DEV" ] || [ ! -b "$TARGET_DEV" ] || [ ! -b "$TARGET_XBL" ]; then
	printf 'error: resolved boot/xbl block device missing\n' >&2
	exit 1
fi
if [ "$ACTIVE_DEV" = "$TARGET_DEV" ]; then
	printf 'error: active and target block devices resolve to the same node: %s\n' "$ACTIVE_DEV" >&2
	exit 1
fi

ACTIVE_LUN="$(printf '%s' "$ACTIVE_DEV" | sed 's/[0-9][0-9]*$//')"
TARGET_LUN="$(printf '%s' "$TARGET_DEV" | sed 's/[0-9][0-9]*$//')"
if [ ! -b "$TARGET_LUN" ] || [ "$ACTIVE_LUN" != "$TARGET_LUN" ]; then
	printf 'error: active (%s) and target (%s) are not on the same UFS LUN\n' "$ACTIVE_DEV" "$TARGET_DEV" >&2
	exit 1
fi

IMG_SIZE="$(wc -c < "$IMAGE" | tr -d '[:space:]')"
PART_SIZE="$(blockdev --getsize64 "$TARGET_DEV")"
if [ "$IMG_SIZE" -le 0 ] || [ "$IMG_SIZE" -gt "$PART_SIZE" ]; then
	printf 'error: image size %s exceeds target partition size %s\n' "$IMG_SIZE" "$PART_SIZE" >&2
	exit 1
fi

printf 'device=%s active=boot%s (%s) target=boot%s (%s) lun=%s image=%s (%s/%s bytes)\n' \
	"$DEVICE" "$ACTIVE_SUFFIX" "$ACTIVE_DEV" "$TARGET_SUFFIX" "$TARGET_DEV" "$TARGET_LUN" "$IMAGE" "$IMG_SIZE" "$PART_SIZE"

if [ "$DRY_RUN" -eq 1 ]; then
	printf 'dry-run: verified, no writes performed\n'
	exit 0
fi

if ! command -v python3 >/dev/null 2>&1; then
	printf 'error: python3 required for GPT primary+backup CRC32 update\n' >&2
	exit 1
fi

dd if="$IMAGE" of="$TARGET_DEV" bs=4096 conv=fsync

python3 - "$TARGET_LUN" "$ACTIVE_SUFFIX" "$TARGET_SUFFIX" "$TARGET_XBL" <<'PYEOF'
import fcntl
import os
import re
import struct
import sys
import zlib

lun_path, active_suffix, target_suffix, target_xbl = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
active_name = "boot" + active_suffix
target_name = "boot" + target_suffix
if active_name == target_name or active_suffix not in ("_a", "_b") or target_suffix not in ("_a", "_b"):
    raise SystemExit("invalid slot names")

fd = os.open(lun_path, os.O_RDWR)
try:
    disk_size = os.lseek(fd, 0, os.SEEK_END)
    block_size = 4096
    os.lseek(fd, block_size, os.SEEK_SET)
    if os.read(fd, 8) != b"EFI PART":
        block_size = 512
        os.lseek(fd, block_size, os.SEEK_SET)
        if os.read(fd, 8) != b"EFI PART":
            raise SystemExit("no GPT header found on " + lun_path)
    last_lba = disk_size // block_size - 1

    def read_blocks(lba, nbytes):
        os.lseek(fd, lba * block_size, os.SEEK_SET)
        data = os.read(fd, nbytes)
        if len(data) != nbytes:
            raise SystemExit("short read")
        return bytearray(data)

    def write_blocks(lba, data):
        os.lseek(fd, lba * block_size, os.SEEK_SET)
        written = os.write(fd, data)
        if written != len(data):
            raise SystemExit("short write")

    def parse_hdr(blk, expected_lba):
        if blk[:8] != b"EFI PART":
            raise SystemExit("bad GPT signature")
        hdr_size, hdr_crc = struct.unpack_from("<II", blk, 12)
        my_lba, alt_lba = struct.unpack_from("<QQ", blk, 24)
        ent_lba, ent_cnt, ent_sz, ent_crc = struct.unpack_from("<QIII", blk, 72)
        if hdr_size < 92 or hdr_size > block_size or my_lba != expected_lba:
            raise SystemExit("bad GPT header geometry")
        chk = bytearray(blk[:hdr_size])
        struct.pack_into("<I", chk, 16, 0)
        if (zlib.crc32(chk) & 0xFFFFFFFF) != hdr_crc:
            raise SystemExit("bad GPT header CRC32")
        return hdr_size, my_lba, alt_lba, ent_lba, ent_cnt, ent_sz, ent_crc

    pri_blk = read_blocks(1, block_size)
    pri_hsz, pri_lba, alt_lba, pri_elba, ent_cnt, ent_sz, pri_ecrc = parse_hdr(pri_blk, 1)
    if alt_lba <= 1 or alt_lba > last_lba:
        raise SystemExit("invalid backup LBA")
    bak_blk = read_blocks(alt_lba, block_size)
    bak_hsz, bak_lba, bak_alt, bak_elba, bak_cnt, bak_sz, bak_ecrc = parse_hdr(bak_blk, alt_lba)
    if bak_alt != 1 or bak_cnt != ent_cnt or bak_sz != ent_sz or bak_ecrc != pri_ecrc:
        raise SystemExit("primary/backup GPT mismatch")

    table_bytes = ent_cnt * ent_sz
    table_io = ((table_bytes + block_size - 1) // block_size) * block_size
    bak_tbl = read_blocks(bak_elba, table_io)
    if (zlib.crc32(bak_tbl[:table_bytes]) & 0xFFFFFFFF) != bak_ecrc:
        raise SystemExit("bad backup GPT entries CRC32")
    pri_tbl = read_blocks(pri_elba, table_io)
    if (zlib.crc32(pri_tbl[:table_bytes]) & 0xFFFFFFFF) != pri_ecrc:
        raise SystemExit("bad primary GPT entries CRC32")

    idx_active = -1
    idx_target = -1
    for i in range(ent_cnt):
        off = i * ent_sz
        raw_name = pri_tbl[off + 56 : off + 128]
        name = raw_name.decode("utf-16le", errors="ignore").split("\x00", 1)[0]
        if name == active_name:
            idx_active = i
        elif name == target_name:
            idx_target = i
    if idx_active < 0 or idx_target < 0:
        raise SystemExit("boot_a/boot_b entries not found")

    all_mask = 0xFF << 48
    def pack_ab(base, prio, active, tries, succ, unboot):
        v = base & ~all_mask
        v |= (prio & 0x3) << 48
        v |= (active & 0x1) << 50
        v |= (tries & 0x7) << 51
        v |= (succ & 0x1) << 54
        v |= (unboot & 0x1) << 55
        return v

    act_off = idx_active * ent_sz + 48
    tgt_off = idx_target * ent_sz + 48
    old_act = struct.unpack_from("<Q", pri_tbl, act_off)[0]
    old_tgt = struct.unpack_from("<Q", pri_tbl, tgt_off)[0]
    if ((old_act >> 54) & 1) != 1 or ((old_act >> 55) & 1) != 0:
        raise SystemExit("refusing to switch: active Android slot is not marked successful+bootable")

    new_act = pack_ab(old_act, 2, 0, 7, 1, 0)
    new_tgt = pack_ab(old_tgt, 3, 1, 1, 0, 0)
    struct.pack_into("<Q", pri_tbl, act_off, new_act)
    struct.pack_into("<Q", pri_tbl, tgt_off, new_tgt)

    new_ecrc = zlib.crc32(pri_tbl[:table_bytes]) & 0xFFFFFFFF

    def seal(blk, hsz, ecrc):
        struct.pack_into("<I", blk, 88, ecrc)
        struct.pack_into("<I", blk, 16, 0)
        hcrc = zlib.crc32(blk[:hsz]) & 0xFFFFFFFF
        struct.pack_into("<I", blk, 16, hcrc)

    seal(bak_blk, bak_hsz, new_ecrc)
    write_blocks(bak_elba, pri_tbl)
    write_blocks(bak_lba, bak_blk)

    seal(pri_blk, pri_hsz, new_ecrc)
    write_blocks(pri_elba, pri_tbl)
    write_blocks(pri_lba, pri_blk)
    os.fsync(fd)

    xbl_blk = os.path.basename(re.sub(r"[0-9]+$", "", target_xbl))
    sg_dir = f"/sys/block/{xbl_blk}/device/scsi_generic"
    sg_nodes = sorted(os.listdir(sg_dir))
    if not sg_nodes:
        raise SystemExit("UFS sg node not found for " + xbl_blk)
    target_boot_lun = 1 if target_suffix == "_a" else 2
    req = bytearray(40)
    struct.pack_into("<IBBH", req, 0, 4, 0, 0, 32)
    req[8] = target_boot_lun
    sg_fd = os.open("/dev/" + sg_nodes[0], os.O_RDWR)
    try:
        fcntl.ioctl(sg_fd, 0x5388, req, True)
    finally:
        os.close(sg_fd)
finally:
    os.close(fd)
PYEOF

sync
printf 'one-shot A/B boot armed on boot%s; Android fallback preserved on boot%s\n' "$TARGET_SUFFIX" "$ACTIVE_SUFFIX"

if [ "$DO_REBOOT" -eq 1 ]; then
	reboot
fi
