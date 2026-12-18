#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../darwin/userland/usb_automount_logic.h"

struct mem_disk {
	uint8_t *data;
	size_t size;
};

static bool
mem_disk_read(void *ctx, uint64_t byte_offset, uint8_t *buf, size_t len)
{
	struct mem_disk *d = (struct mem_disk *)ctx;
	if (byte_offset > d->size || len > d->size - (size_t)byte_offset) {
		return false;
	}
	memcpy(buf, d->data + byte_offset, len);
	return true;
}

static void
put_le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void
put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void
put_le64(uint8_t *p, uint64_t v)
{
	put_le32(p, (uint32_t)(v & 0xffffffffu));
	put_le32(p + 4u, (uint32_t)(v >> 32));
}

static void
write_mbr_entry(uint8_t sector0[512], unsigned idx, uint8_t status, uint8_t ptype,
    uint32_t start, uint32_t count)
{
	uint8_t *e = sector0 + 446u + idx * 16u;
	memset(e, 0, 16u);
	e[0] = status;
	e[4] = ptype;
	put_le32(e + 8u, start);
	put_le32(e + 12u, count);
}

static void
write_gpt_entry(uint8_t *e, uint8_t type_tag, uint64_t first_lba, uint64_t last_lba,
    const char *ascii_name)
{
	memset(e, 0, 128u);
	e[0] = type_tag;
	e[15] = type_tag;
	put_le64(e + 32u, first_lba);
	put_le64(e + 40u, last_lba);
	if (ascii_name != NULL) {
		for (size_t i = 0; ascii_name[i] != '\0' && i < USB_PART_NAME_MAX; i++) {
			put_le16(e + 56u + i * 2u, (uint16_t)(unsigned char)ascii_name[i]);
		}
	}
}

static void
test_mbr_parsing(void)
{
	uint8_t sec[512];
	struct usb_part_table tbl;
	bool prot = false;

	memset(sec, 0, sizeof(sec));
	assert(!usb_part_parse_mbr(sec, 100000u, &tbl, &prot));

	sec[510] = 0x55u;
	sec[511] = 0xaau;
	write_mbr_entry(sec, 0, 0x80u, 0x0cu, 2048u, 65536u);
	write_mbr_entry(sec, 1, 0x00u, 0x0fu, 67584u, 10000u);
	write_mbr_entry(sec, 2, 0x00u, 0xafu, 80000u, 10000u);
	write_mbr_entry(sec, 3, 0x00u, 0x0cu, 95000u, 10000u);

	assert(usb_part_parse_mbr(sec, 100000u, &tbl, &prot));
	assert(!prot);
	assert(tbl.scheme == USB_PART_MBR);
	assert(tbl.count == 2u);
	assert(tbl.entries[0].start_lba == 2048u);
	assert(tbl.entries[0].block_count == 65536u);
	assert(tbl.entries[0].mbr_type == 0x0cu);
	assert(tbl.entries[1].start_lba == 80000u);
	assert(tbl.entries[1].block_count == 10000u);
	assert(tbl.entries[1].mbr_type == 0xafu);

	sec[446] = 0x42u;
	assert(!usb_part_parse_mbr(sec, 100000u, &tbl, &prot));
}

static void
test_superfloppy_not_mbr(void)
{
	uint8_t vbr[512];
	struct usb_part_table tbl;
	bool prot = false;

	memset(vbr, 0, sizeof(vbr));
	vbr[0] = 0xebu;
	vbr[1] = 0x58u;
	vbr[2] = 0x90u;
	put_le16(vbr + 11u, 512u);
	vbr[13] = 8u;
	vbr[16] = 2u;
	memcpy(vbr + 82u, "FAT32   ", 8u);
	vbr[510] = 0x55u;
	vbr[511] = 0xaau;

	assert(usb_part_detect_fs(vbr, sizeof(vbr)) == USB_FS_MSDOS);
	assert(!usb_part_parse_mbr(vbr, 100000u, &tbl, &prot));
}

static void
test_gpt_scan_block_size(uint32_t block_size)
{
	uint64_t total_blocks = 2048u;
	size_t img_size = (size_t)(total_blocks * block_size);
	uint8_t *img = (uint8_t *)calloc(1u, img_size);
	assert(img != NULL);

	img[510] = 0x55u;
	img[511] = 0xaau;
	write_mbr_entry(img, 0, 0x00u, 0xeeu, 1u, (uint32_t)(total_blocks - 1u));

	uint8_t *hdr = img + block_size;
	memcpy(hdr, "EFI PART", 8u);
	put_le32(hdr + 12u, 92u);
	put_le64(hdr + 72u, 2u);
	put_le32(hdr + 80u, 128u);
	put_le32(hdr + 84u, 128u);

	uint8_t *ents = img + 2u * block_size;
	write_gpt_entry(ents + 0u * 128u, 0x11u, 64u, 511u, "EFI");
	write_gpt_entry(ents + 2u * 128u, 0x22u, 512u, 1535u, "MyUSB");
	write_gpt_entry(ents + 3u * 128u, 0x33u, 1900u, 3000u, "OutOfBounds");

	struct mem_disk disk = { .data = img, .size = img_size };
	struct usb_part_table tbl;
	assert(usb_part_scan(mem_disk_read, &disk, block_size, total_blocks, &tbl));
	assert(tbl.scheme == USB_PART_GPT);
	assert(tbl.count == 2u);
	assert(tbl.entries[0].start_lba == 64u);
	assert(tbl.entries[0].block_count == 448u);
	assert(strcmp(tbl.entries[0].name, "EFI") == 0);
	assert(tbl.entries[1].start_lba == 512u);
	assert(tbl.entries[1].block_count == 1024u);
	assert(strcmp(tbl.entries[1].name, "MyUSB") == 0);

	free(img);
}

static void
test_fs_detection(void)
{
	uint8_t buf[2048];

	memset(buf, 0, sizeof(buf));
	assert(usb_part_detect_fs(buf, sizeof(buf)) == USB_FS_UNKNOWN);

	buf[1024] = 'H';
	buf[1025] = '+';
	assert(usb_part_detect_fs(buf, sizeof(buf)) == USB_FS_HFS);
	buf[1025] = 'X';
	assert(usb_part_detect_fs(buf, sizeof(buf)) == USB_FS_HFS);

	memset(buf, 0, sizeof(buf));
	memcpy(buf + 32u, "NXSB", 4u);
	assert(usb_part_detect_fs(buf, sizeof(buf)) == USB_FS_APFS);

	memset(buf, 0, sizeof(buf));
	memcpy(buf + 3u, "EXFAT   ", 8u);
	buf[510] = 0x55u;
	buf[511] = 0xaau;
	assert(usb_part_detect_fs(buf, sizeof(buf)) == USB_FS_EXFAT);

	memset(buf, 0, sizeof(buf));
	buf[0] = 0xe9u;
	put_le16(buf + 11u, 512u);
	buf[13] = 4u;
	buf[16] = 2u;
	memcpy(buf + 54u, "FAT16   ", 8u);
	buf[510] = 0x55u;
	buf[511] = 0xaau;
	assert(usb_part_detect_fs(buf, sizeof(buf)) == USB_FS_MSDOS);
}

static void
test_mount_path_logic(void)
{
	char buf[256];
	const char *ag = "/private/var/mobile/Containers/Shared/AppGroup/ABCD/File Provider Storage/";

	assert(usb_mount_choose_root(false, ag, buf, sizeof(buf)));
	assert(strcmp(buf, "/private/var/mobile/Containers/Shared/AppGroup/ABCD/File Provider Storage") == 0);

	assert(usb_mount_choose_root(true, ag, buf, sizeof(buf)));
	assert(strcmp(buf, USB_MOUNT_DOCS_ROOT) == 0);

	assert(usb_mount_choose_root(false, NULL, buf, sizeof(buf)));
	assert(strcmp(buf, USB_MOUNT_DOCS_ROOT) == 0);

	assert(!usb_mount_choose_root(false, NULL, buf, 8u));

	assert(usb_mount_format_dir(USB_MOUNT_DOCS_ROOT, 0u, buf, sizeof(buf)));
	assert(strcmp(buf, "/private/var/mobile/Documents/USB") == 0);

	assert(usb_mount_format_dir(USB_MOUNT_DOCS_ROOT, 1u, buf, sizeof(buf)));
	assert(strcmp(buf, "/private/var/mobile/Documents/USB 2") == 0);

	assert(!usb_mount_format_dir("relative/path", 0u, buf, sizeof(buf)));

	assert(usb_mount_format_dev(0u, false, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/usb0") == 0);
	assert(usb_mount_format_dev(0u, true, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/rusb0") == 0);
	assert(usb_mount_format_dev(1u, false, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/usb0s1") == 0);
	assert(usb_mount_format_dev(USB_PART_MAX, true, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/rusb0s8") == 0);
	assert(usb_mount_format_disk_dev(2u, 1u, false, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/usb2s1") == 0);
	assert(!usb_mount_format_disk_dev(USB_MOUNT_MAX_DISKS, 0u, false, buf, sizeof(buf)));
	assert(!usb_mount_format_dev(USB_PART_MAX + 1u, false, buf, sizeof(buf)));

	enum usb_fs_kind order[4];
	assert(usb_mount_plan_fs_order(USB_FS_HFS, order) == 1u);
	assert(order[0] == USB_FS_HFS);
	assert(usb_mount_plan_fs_order(USB_FS_UNKNOWN, order) == 4u);
	assert(order[0] == USB_FS_HFS);
	assert(order[1] == USB_FS_APFS);
	assert(order[2] == USB_FS_MSDOS);
	assert(order[3] == USB_FS_EXFAT);

	const uint8_t plist[] = "bplist00...group.com.apple.FileProvider.LocalStorage...";
	assert(usb_mount_buf_contains(plist, sizeof(plist) - 1u, USB_MOUNT_LOCAL_FP_ID));
	assert(!usb_mount_buf_contains(plist, sizeof(plist) - 1u, "group.other.app"));

	char lbl[48];
	assert(usb_mount_sanitize_label("  MY/DRIVE:1  ", lbl, sizeof(lbl)) > 0u);
	assert(strcmp(lbl, "MYDRIVE1") == 0);
	assert(usb_mount_sanitize_label("NO NAME    ", lbl, sizeof(lbl)) == 0u);

	uint8_t fat32_bs[512];
	memset(fat32_bs, 0, sizeof(fat32_bs));
	fat32_bs[66] = 0x29u;
	memcpy(fat32_bs + 71u, "FLASH32    ", 11u);
	memcpy(fat32_bs + 82u, "FAT32   ", 8u);
	fat32_bs[510] = 0x55u;
	fat32_bs[511] = 0xaau;
	assert(usb_mount_extract_bpb_label(fat32_bs, sizeof(fat32_bs), lbl, sizeof(lbl)) == 7u);
	assert(strcmp(lbl, "FLASH32") == 0);

	assert(usb_mount_format_labeled_dir(USB_MOUNT_DOCS_ROOT, "FLASH32", 0u, buf, sizeof(buf)));
	assert(strcmp(buf, "/private/var/mobile/Documents/FLASH32") == 0);
	assert(usb_mount_format_labeled_dir(USB_MOUNT_DOCS_ROOT, "NO NAME", 0u, buf, sizeof(buf)));
	assert(strcmp(buf, "/private/var/mobile/Documents/USB") == 0);
	assert(usb_mount_format_labeled_dir(USB_MOUNT_DOCS_ROOT, "FLASH32", 1u, buf, sizeof(buf)));
	assert(strcmp(buf, "/private/var/mobile/Documents/FLASH32 2") == 0);
}

static void
test_root_dir_label(void)
{
	uint8_t bs[512];
	struct usb_mount_root_dir span;
	char lbl[48];

	memset(bs, 0, sizeof(bs));
	bs[0] = 0xebu;
	put_le16(bs + 11u, 512u);
	bs[13] = 4u;
	put_le16(bs + 14u, 4u);
	bs[16] = 2u;
	put_le16(bs + 17u, 512u);
	put_le16(bs + 22u, 32u);
	memcpy(bs + 54u, "FAT16   ", 8u);
	bs[510] = 0x55u;
	bs[511] = 0xaau;
	assert(usb_mount_root_dir_span(bs, sizeof(bs), &span));
	assert(!span.exfat);
	assert(span.offset == (4u + 2u * 32u) * 512u);
	assert(span.scan_len == 512u * 32u || span.scan_len == USB_MOUNT_LABEL_SCAN_MAX);
	assert(span.read_len % 512u == 0u && span.read_len <= USB_MOUNT_LABEL_SCAN_MAX);

	memset(bs, 0, sizeof(bs));
	bs[0] = 0xebu;
	put_le16(bs + 11u, 512u);
	bs[13] = 8u;
	put_le16(bs + 14u, 32u);
	bs[16] = 2u;
	put_le32(bs + 36u, 1000u);
	put_le32(bs + 44u, 2u);
	memcpy(bs + 82u, "FAT32   ", 8u);
	bs[510] = 0x55u;
	bs[511] = 0xaau;
	assert(usb_mount_root_dir_span(bs, sizeof(bs), &span));
	assert(span.offset == (32u + 2u * 1000u) * 512u);
	assert(span.read_len == 4096u && span.scan_len == 4096u);
	put_le32(bs + 44u, 5u);
	assert(usb_mount_root_dir_span(bs, sizeof(bs), &span));
	assert(span.offset == (32u + 2u * 1000u) * 512u + 3u * 8u * 512u);
	put_le32(bs + 44u, 1u);
	assert(!usb_mount_root_dir_span(bs, sizeof(bs), &span));

	memset(bs, 0, sizeof(bs));
	memcpy(bs + 3u, "EXFAT   ", 8u);
	put_le32(bs + 88u, 2048u);
	put_le32(bs + 96u, 4u);
	bs[108] = 9u;
	bs[109] = 6u;
	bs[510] = 0x55u;
	bs[511] = 0xaau;
	assert(usb_mount_root_dir_span(bs, sizeof(bs), &span));
	assert(span.exfat);
	assert(span.offset == 2048u * 512u + 2u * 32768u);
	assert(span.read_len == USB_MOUNT_LABEL_SCAN_MAX);
	bs[108] = 13u;
	assert(!usb_mount_root_dir_span(bs, sizeof(bs), &span));
	bs[511] = 0u;
	assert(!usb_mount_root_dir_span(bs, sizeof(bs), &span));

	uint8_t dir[32u * 6u];
	memset(dir, 0, sizeof(dir));
	dir[0] = 0xe5u;
	memcpy(dir, "\xe5OLDLABEL  ", 11u);
	dir[11] = 0x08u;
	memcpy(dir + 32u, "AB         ", 11u);
	dir[32u + 11u] = 0x0fu;
	memcpy(dir + 64u, "FILE    TXT", 11u);
	dir[64u + 11u] = 0x20u;
	memcpy(dir + 96u, "KINGSTON   ", 11u);
	dir[96u + 11u] = 0x08u;
	assert(usb_mount_extract_dir_label(dir, sizeof(dir), false, lbl, sizeof(lbl)) == 8u);
	assert(strcmp(lbl, "KINGSTON") == 0);
	dir[96u + 11u] = 0x18u;
	assert(usb_mount_extract_dir_label(dir, sizeof(dir), false, lbl, sizeof(lbl)) == 0u);
	memcpy(dir + 96u, "NO NAME    ", 11u);
	dir[96u + 11u] = 0x08u;
	assert(usb_mount_extract_dir_label(dir, sizeof(dir), false, lbl, sizeof(lbl)) == 0u);
	memset(dir + 96u, 0, 32u);
	memcpy(dir + 128u, "LATE       ", 11u);
	dir[128u + 11u] = 0x08u;
	assert(usb_mount_extract_dir_label(dir, sizeof(dir), false, lbl, sizeof(lbl)) == 0u);

	memset(dir, 0, sizeof(dir));
	dir[0] = 0x81u;
	dir[32] = 0x83u;
	dir[33] = 5u;
	const uint16_t name[5] = { 0x0424, 0x043b, 0x0435, 0x0448, 0x0031 };
	for (unsigned i = 0u; i < 5u; i++) {
		put_le16(dir + 34u + 2u * i, name[i]);
	}
	assert(usb_mount_extract_dir_label(dir, sizeof(dir), true, lbl, sizeof(lbl)) > 0u);
	assert(strcmp(lbl, "\xd0\xa4\xd0\xbb\xd0\xb5\xd1\x88" "1") == 0);
	dir[33] = 0u;
	assert(usb_mount_extract_dir_label(dir, sizeof(dir), true, lbl, sizeof(lbl)) == 0u);
	dir[32] = 0x85u;
	assert(usb_mount_extract_dir_label(dir, 32u, true, lbl, sizeof(lbl)) == 0u);

	assert(usb_mount_dir_free(false, false, false, false));
	assert(usb_mount_dir_free(true, true, true, true));
	assert(!usb_mount_dir_free(true, true, false, true));
	assert(!usb_mount_dir_free(true, true, true, false));
	assert(!usb_mount_dir_free(true, false, true, true));
}

int
main(void)
{
	assert(usb_mount_retry_deadline(false, 100) == 5000000100ull);
	assert(usb_mount_retry_deadline(true, 100) == UINT64_MAX);
	assert(usb_mount_same_slice(256, 1, 257));
	assert(!usb_mount_same_slice(256, 1, 513));
	assert(!usb_mount_same_slice(256, 1, 266));
	assert(usb_mount_same_slice(265, 8, 273));
	assert(!usb_mount_refresh_due(0, 100));
	assert(!usb_mount_refresh_due(USB_MOUNT_REFRESH_NS, USB_MOUNT_REFRESH_NS - 1));
	assert(usb_mount_refresh_due(USB_MOUNT_REFRESH_NS, USB_MOUNT_REFRESH_NS));
	assert(usb_mount_refresh_due(USB_MOUNT_REFRESH_NS, USB_MOUNT_REFRESH_NS + 1));
	assert(usb_mount_force_detach(true, true, true, false, 257, 0));
	assert(usb_mount_force_detach(true, true, false, true, 257, 513));
	assert(!usb_mount_force_detach(false, true, true, false, 257, 0));
	assert(!usb_mount_force_detach(true, false, true, false, 257, 0));
	assert(!usb_mount_force_detach(true, true, false, true, 257, 257));
	assert(!usb_mount_force_detach(true, true, false, false, 257, 0));
	test_mbr_parsing();
	test_superfloppy_not_mbr();
	test_gpt_scan_block_size(512u);
	test_gpt_scan_block_size(4096u);
	test_fs_detection();
	test_mount_path_logic();
	test_root_dir_label();
	puts("usb_automount_test: ok");
	return 0;
}
