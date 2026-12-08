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
	assert(strcmp(buf, "/dev/usb_disk0") == 0);
	assert(usb_mount_format_dev(0u, true, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/rusb_disk0") == 0);
	assert(usb_mount_format_dev(1u, false, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/usb_disk0s1") == 0);
	assert(usb_mount_format_dev(USB_PART_MAX, true, buf, sizeof(buf)));
	assert(strcmp(buf, "/dev/rusb_disk0s8") == 0);
	assert(!usb_mount_format_dev(USB_PART_MAX + 1u, false, buf, sizeof(buf)));

	enum usb_fs_kind order[4];
	assert(usb_mount_plan_fs_order(USB_FS_HFS, order) == 1u);
	assert(order[0] == USB_FS_HFS);
	assert(usb_mount_plan_fs_order(USB_FS_UNKNOWN, order) == 4u);
	assert(order[0] == USB_FS_HFS);
	assert(order[1] == USB_FS_APFS);
	assert(order[2] == USB_FS_MSDOS);
	assert(order[3] == USB_FS_EXFAT);
}

static void
test_hotplug_state_machine(void)
{
	struct usb_mount_state st = {0};

	assert(usb_mount_poll_action(&st, false, 0u, 0u, true, false) == USB_MOUNT_ACTION_NONE);
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, false) == USB_MOUNT_ACTION_ATTACH);

	st.attached = true;
	st.dev_ino = 100u;
	st.dev_rdev = 0x0e00u;
	st.active_mounts = 1u;
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, false) == USB_MOUNT_ACTION_NONE);

	assert(usb_mount_poll_action(&st, true, 101u, 0x0e00u, true, false) == USB_MOUNT_ACTION_REATTACH);
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e01u, true, false) == USB_MOUNT_ACTION_REATTACH);
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, false, false) == USB_MOUNT_ACTION_REATTACH);
	assert(usb_mount_poll_action(&st, false, 0u, 0u, false, false) == USB_MOUNT_ACTION_DETACH);

	st.active_mounts = 0u;
	st.retry_ticks = 0u;
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, false) == USB_MOUNT_ACTION_NONE);
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, false) == USB_MOUNT_ACTION_NONE);
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, true) == USB_MOUNT_ACTION_ATTACH);
	st.retry_ticks = 0u;
	for (int i = 0; i < 4; i++) {
		assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, false) == USB_MOUNT_ACTION_NONE);
	}
	assert(usb_mount_poll_action(&st, true, 100u, 0x0e00u, true, false) == USB_MOUNT_ACTION_ATTACH);
}

int
main(void)
{
	test_mbr_parsing();
	test_superfloppy_not_mbr();
	test_gpt_scan_block_size(512u);
	test_gpt_scan_block_size(4096u);
	test_fs_detection();
	test_mount_path_logic();
	test_hotplug_state_machine();
	puts("usb_automount_test: ok");
	return 0;
}
