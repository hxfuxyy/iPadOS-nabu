#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../arch/arm64/boot/src/ab_slot.h"

struct fake_disk {
	uint8_t *data;
	uint32_t block_size;
	uint64_t total_blocks;
	uint64_t writes;
	uint64_t flushes;
};

static void
wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)((v >> 8) & 0xFFu);
	p[2] = (uint8_t)((v >> 16) & 0xFFu);
	p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void
wr64(uint8_t *p, uint64_t v)
{
	wr32(p, (uint32_t)(v & 0xFFFFFFFFULL));
	wr32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t
rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t
rd64(const uint8_t *p)
{
	return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static int
fake_read(void *ctx, uint64_t lba, uint64_t bytes, void *buf)
{
	struct fake_disk *d = (struct fake_disk *)ctx;

	if (bytes % d->block_size != 0) {
		return -1;
	}
	if (lba + bytes / d->block_size > d->total_blocks) {
		return -1;
	}
	memcpy(buf, d->data + lba * d->block_size, (size_t)bytes);
	return 0;
}

static int
fake_write(void *ctx, uint64_t lba, uint64_t bytes, const void *buf)
{
	struct fake_disk *d = (struct fake_disk *)ctx;

	if (bytes % d->block_size != 0) {
		return -1;
	}
	if (lba + bytes / d->block_size > d->total_blocks) {
		return -1;
	}
	memcpy(d->data + lba * d->block_size, buf, (size_t)bytes);
	d->writes++;
	return 0;
}

static int
fake_flush(void *ctx)
{
	struct fake_disk *d = (struct fake_disk *)ctx;

	d->flushes++;
	return 0;
}

static void
set_entry(uint8_t *table, uint32_t idx, uint32_t entry_size, const char *name,
    uint64_t start_lba, uint64_t end_lba, uint64_t attrs)
{
	uint8_t *e = table + (size_t)idx * entry_size;

	memset(e, 0, entry_size);
	e[0] = 0x11u;
	e[16] = (uint8_t)(idx + 1u);
	wr64(e + 32, start_lba);
	wr64(e + 40, end_lba);
	wr64(e + 48, attrs);
	for (size_t i = 0; name[i] != '\0' && i < 36u; i++) {
		e[56 + i * 2] = (uint8_t)name[i];
		e[56 + i * 2 + 1] = 0;
	}
}

static void
build_gpt_disk(struct fake_disk *d, uint32_t block_size, uint64_t total_blocks,
    uint32_t entry_count, int with_boot_slots, uint64_t attr_a, uint64_t attr_b)
{
	uint32_t entry_size = 128u;
	uint64_t table_bytes = (uint64_t)entry_count * entry_size;
	uint64_t table_blocks = (table_bytes + block_size - 1u) / block_size;
	uint64_t pri_entries_lba = 2u;
	uint64_t bak_hdr_lba = total_blocks - 1u;
	uint64_t bak_entries_lba = bak_hdr_lba - table_blocks;
	uint8_t *pri_hdr, *bak_hdr, *pri_tbl, *bak_tbl;
	uint32_t entries_crc, hdr_crc;

	d->block_size = block_size;
	d->total_blocks = total_blocks;
	d->writes = 0;
	d->flushes = 0;
	d->data = (uint8_t *)calloc((size_t)total_blocks, block_size);
	assert(d->data != NULL);

	pri_tbl = d->data + pri_entries_lba * block_size;
	if (with_boot_slots) {
		set_entry(pri_tbl, 0, entry_size, "abl_a", 10, 15, 0);
		set_entry(pri_tbl, 13, entry_size, "boot_a", 20, 29, attr_a);
		set_entry(pri_tbl, 36, entry_size, "boot_b", 30, 39, attr_b);
	} else {
		set_entry(pri_tbl, 0, entry_size, "xbl_a", 10, 15, 0);
		set_entry(pri_tbl, 1, entry_size, "xbl_b", 16, 21, 0);
	}

	bak_tbl = d->data + bak_entries_lba * block_size;
	memcpy(bak_tbl, pri_tbl, (size_t)table_bytes);
	entries_crc = ab_slot_crc32(pri_tbl, (size_t)table_bytes);

	pri_hdr = d->data + 1u * block_size;
	wr64(pri_hdr + 0, AB_GPT_SIGNATURE);
	wr32(pri_hdr + 8, 0x00010000u);
	wr32(pri_hdr + 12, 92u);
	wr64(pri_hdr + 24, 1u);
	wr64(pri_hdr + 32, bak_hdr_lba);
	wr64(pri_hdr + 40, pri_entries_lba + table_blocks);
	wr64(pri_hdr + 48, bak_entries_lba - 1u);
	wr64(pri_hdr + 72, pri_entries_lba);
	wr32(pri_hdr + 80, entry_count);
	wr32(pri_hdr + 84, entry_size);
	wr32(pri_hdr + 88, entries_crc);
	wr32(pri_hdr + 16, 0u);
	hdr_crc = ab_slot_crc32(pri_hdr, 92u);
	wr32(pri_hdr + 16, hdr_crc);

	bak_hdr = d->data + bak_hdr_lba * block_size;
	memcpy(bak_hdr, pri_hdr, 92u);
	wr64(bak_hdr + 24, bak_hdr_lba);
	wr64(bak_hdr + 32, 1u);
	wr64(bak_hdr + 72, bak_entries_lba);
	wr32(bak_hdr + 16, 0u);
	hdr_crc = ab_slot_crc32(bak_hdr, 92u);
	wr32(bak_hdr + 16, hdr_crc);
}

static void
verify_both_gpts(const struct fake_disk *d, uint32_t entry_count,
    uint64_t expected_a, uint64_t expected_b)
{
	uint32_t entry_size = 128u;
	uint64_t table_bytes = (uint64_t)entry_count * entry_size;
	uint64_t table_blocks = (table_bytes + d->block_size - 1u) / d->block_size;
	uint64_t pri_entries_lba = 2u;
	uint64_t bak_hdr_lba = d->total_blocks - 1u;
	uint64_t bak_entries_lba = bak_hdr_lba - table_blocks;
	const uint8_t *pri_hdr = d->data + 1u * d->block_size;
	const uint8_t *bak_hdr = d->data + bak_hdr_lba * d->block_size;
	const uint8_t *pri_tbl = d->data + pri_entries_lba * d->block_size;
	const uint8_t *bak_tbl = d->data + bak_entries_lba * d->block_size;
	uint8_t tmp[92];
	uint32_t pri_tbl_crc = ab_slot_crc32(pri_tbl, (size_t)table_bytes);
	uint32_t bak_tbl_crc = ab_slot_crc32(bak_tbl, (size_t)table_bytes);

	assert(pri_tbl_crc == bak_tbl_crc);
	assert(memcmp(pri_tbl, bak_tbl, (size_t)table_bytes) == 0);
	assert(rd32(pri_hdr + 88) == pri_tbl_crc);
	assert(rd32(bak_hdr + 88) == bak_tbl_crc);

	memcpy(tmp, pri_hdr, 92u);
	wr32(tmp + 16, 0u);
	assert(ab_slot_crc32(tmp, 92u) == rd32(pri_hdr + 16));

	memcpy(tmp, bak_hdr, 92u);
	wr32(tmp + 16, 0u);
	assert(ab_slot_crc32(tmp, 92u) == rd32(bak_hdr + 16));

	assert(rd64(pri_tbl + 13u * entry_size + 48u) == expected_a);
	assert(rd64(pri_tbl + 36u * entry_size + 48u) == expected_b);
	assert(rd64(bak_tbl + 13u * entry_size + 48u) == expected_a);
	assert(rd64(bak_tbl + 36u * entry_size + 48u) == expected_b);
}

static struct ab_slot_io
disk_io(struct fake_disk *d)
{
	struct ab_slot_io io = { 0 };

	io.ctx = d;
	io.block_size = d->block_size;
	io.last_block = d->total_blocks - 1u;
	io.read_blocks = fake_read;
	io.write_blocks = fake_write;
	io.flush_blocks = fake_flush;
	return io;
}

static void
test_crc_and_attrs(void)
{
	const uint8_t vec[] = "123456789";
	uint64_t base = 0xAA00000000000055ULL;
	uint64_t packed;

	assert(ab_slot_crc32(vec, 9u) == 0xCBF43926u);

	packed = ab_attr_pack(base, 3u, 1u, 7u, 0u, 0u);
	assert((packed & ~AB_ATTR_ALL_MASK) == base);
	assert(((packed >> 48u) & 0xFFu) == 0x3Fu);
	assert(ab_attr_priority(packed) == 3u);
	assert(ab_attr_active(packed) == 1u);
	assert(ab_attr_tries(packed) == 7u);
	assert(ab_attr_successful(packed) == 0u);
	assert(ab_attr_unbootable(packed) == 0u);

	packed = ab_attr_pack(base, 3u, 1u, 1u, 0u, 0u);
	assert(((packed >> 48u) & 0xFFu) == 0x0Fu);

	packed = ab_attr_pack(base, 3u, 1u, 7u, 1u, 0u);
	assert(((packed >> 48u) & 0xFFu) == 0x7Fu);

	packed = ab_attr_pack(base, 0u, 0u, 0u, 0u, 0u);
	assert(((packed >> 48u) & 0xFFu) == 0x00u);
	assert((packed & ~AB_ATTR_ALL_MASK) == base);
}

static void
test_normal_android_noop(uint32_t block_size)
{
	struct fake_disk d;
	struct ab_slot_io io;
	struct ab_slot_result res;
	uint64_t attr_a = ab_attr_pack(0x1000ULL, 3u, 1u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(0x2000ULL, 2u, 0u, 7u, 1u, 0u);

	build_gpt_disk(&d, block_size, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, &res) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	assert(d.flushes == 0);
	verify_both_gpts(&d, 64u, attr_a, attr_b);
	free(d.data);
}

static void
test_oneshot_restore_slot_b_to_a(uint32_t block_size, uint32_t tries)
{
	struct fake_disk d;
	struct ab_slot_io io;
	struct ab_slot_result res;
	uint64_t keep_a = 0xAB00000000000001ULL;
	uint64_t keep_b = 0xCD00000000000002ULL;
	uint64_t attr_a = ab_attr_pack(keep_a, 2u, 0u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(keep_b, 3u, 1u, tries, 0u, 0u);
	uint64_t exp_a = ab_attr_pack(keep_a, 3u, 1u, 7u, 1u, 0u);
	uint64_t exp_b = ab_attr_pack(keep_b, 0u, 0u, 0u, 0u, 0u);

	build_gpt_disk(&d, block_size, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, &res) == AB_SLOT_RESTORED);
	assert(res.restored_slot == 0);
	assert(res.deactivated_slot == 1);
	assert(res.old_attr_a == attr_a);
	assert(res.old_attr_b == attr_b);
	assert(res.new_attr_a == exp_a);
	assert(res.new_attr_b == exp_b);
	assert(d.writes == 4u);
	assert(d.flushes == 1u);
	verify_both_gpts(&d, 64u, exp_a, exp_b);

	d.writes = 0;
	d.flushes = 0;
	assert(ab_slot_restore_on_io(&io, &res) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	free(d.data);
}

static void
test_oneshot_restore_slot_a_to_b(void)
{
	struct fake_disk d;
	struct ab_slot_io io;
	struct ab_slot_result res;
	uint64_t attr_a = ab_attr_pack(0, 3u, 1u, 1u, 0u, 0u);
	uint64_t attr_b = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	uint64_t exp_a = ab_attr_pack(0, 0u, 0u, 0u, 0u, 0u);
	uint64_t exp_b = ab_attr_pack(0, 3u, 1u, 7u, 1u, 0u);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, &res) == AB_SLOT_RESTORED);
	assert(res.restored_slot == 1);
	assert(res.deactivated_slot == 0);
	verify_both_gpts(&d, 64u, exp_a, exp_b);
	free(d.data);
}

static void
test_keep_flashed_slot(uint32_t tries)
{
	struct fake_disk d;
	struct ab_slot_io io;
	struct ab_slot_result res;
	uint64_t attr_a = ab_attr_pack(0x1000ULL, 2u, 0u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(0x2000ULL, 3u, 1u, tries, 0u, 0u);
	uint64_t exp_b = ab_attr_pack(0x2000ULL, 3u, 1u, 7u, 1u, 0u);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_keep_on_io(&io, 0, &res) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	assert(ab_slot_keep_on_io(&io, 1, &res) == AB_SLOT_RESTORED);
	assert(res.restored_slot == 1);
	assert(res.deactivated_slot == -1);
	verify_both_gpts(&d, 64u, attr_a, exp_b);
	d.writes = 0;
	assert(ab_slot_keep_on_io(&io, 1, &res) == AB_SLOT_NOOP);
	assert(ab_slot_restore_on_io(&io, &res) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	free(d.data);
}

static void
test_stale_backup(void)
{
	struct fake_disk d, other;
	struct ab_slot_io io;
	uint64_t attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	uint64_t old_b = ab_attr_pack(0, 3u, 1u, 7u, 0u, 0u);
	uint64_t attr_b = ab_attr_pack(0, 3u, 1u, 5u, 0u, 0u);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, old_b);
	build_gpt_disk(&other, 4096u, 128u, 64u, 1, attr_a, attr_b);
	memcpy(d.data, other.data, 64u * 4096u);
	io = disk_io(&d);
	assert(ab_slot_keep_on_io(&io, 1, NULL) == AB_SLOT_RESTORED);
	verify_both_gpts(&d, 64u, attr_a, ab_attr_pack(0, 3u, 1u, 7u, 1u, 0u));
	free(d.data);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, old_b);
	set_entry(other.data + 2u * 4096u, 36, 128u, "boot_b", 31, 39, attr_b);
	wr32(other.data + 4096u + 88u, ab_slot_crc32(other.data + 2u * 4096u, 64u * 128u));
	wr32(other.data + 4096u + 16u, 0);
	wr32(other.data + 4096u + 16u, ab_slot_crc32(other.data + 4096u, 92u));
	memcpy(d.data, other.data, 64u * 4096u);
	assert(ab_slot_keep_on_io(&io, 1, NULL) == AB_SLOT_ERR_BACKUP_GPT);
	assert(d.writes == 0);
	free(d.data);
	free(other.data);
}

static void
test_guards_and_errors(void)
{
	struct fake_disk d;
	struct ab_slot_io io;
	uint64_t attr_a, attr_b;

	attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	attr_b = ab_attr_pack(0, 3u, 1u, 6u, 0u, 0u);
	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	free(d.data);

	attr_a = ab_attr_pack(0, 2u, 0u, 7u, 0u, 0u);
	attr_b = ab_attr_pack(0, 3u, 1u, 1u, 0u, 0u);
	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	free(d.data);

	attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 1u);
	attr_b = ab_attr_pack(0, 3u, 1u, 1u, 0u, 0u);
	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	free(d.data);

	build_gpt_disk(&d, 4096u, 128u, 64u, 0, 0, 0);
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_NOT_FOUND);
	assert(d.writes == 0);
	free(d.data);

	attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	attr_b = ab_attr_pack(0, 3u, 1u, 1u, 0u, 0u);
	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	d.data[1u * 4096u + 20u] ^= 0xFFu;
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_ERR_GPT);
	assert(d.writes == 0);
	free(d.data);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	d.data[127u * 4096u + 20u] ^= 0xFFu;
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_ERR_BACKUP_GPT);
	assert(d.writes == 0);
	free(d.data);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	d.data[2u * 4096u] ^= 0xFFu;
	io = disk_io(&d);
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_ERR_GPT);
	assert(d.writes == 0);
	free(d.data);
}

struct mock_bio_wrap {
	efi_block_io bio;
	efi_block_media media;
	struct fake_disk *disk;
};

static struct mock_bio_wrap mock_devs[3];
static int mock_pool_freed;
static efi_mem_cardinfo mock_cardinfo;
static uint32_t mock_boot_lun;

static efi_status EFIAPI
mock_get_boot_lu(efi_mem_cardinfo *self, uint32_t *boot_lu)
{
	(void)self;
	*boot_lu = mock_boot_lun;
	return 0;
}

static efi_status EFIAPI
mock_set_boot_lu(efi_mem_cardinfo *self, uint32_t boot_lu)
{
	(void)self;
	mock_boot_lun = boot_lu;
	return 0;
}

static efi_status EFIAPI
mock_read_blocks(efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buf)
{
	struct mock_bio_wrap *w = (struct mock_bio_wrap *)self;
	(void)media_id;

	return fake_read(w->disk, lba, size, buf) == 0 ? 0 : (EFI_ERROR_BIT | 7u);
}

static efi_status EFIAPI
mock_write_blocks(efi_block_io *self, uint32_t media_id, uint64_t lba, uint64_t size, void *buf)
{
	struct mock_bio_wrap *w = (struct mock_bio_wrap *)self;
	(void)media_id;

	return fake_write(w->disk, lba, size, buf) == 0 ? 0 : (EFI_ERROR_BIT | 7u);
}

static efi_status EFIAPI
mock_flush_blocks(efi_block_io *self)
{
	struct mock_bio_wrap *w = (struct mock_bio_wrap *)self;

	return fake_flush(w->disk) == 0 ? 0 : (EFI_ERROR_BIT | 7u);
}

static efi_status EFIAPI
mock_locate_handles(int type, const efi_guid *guid, void *key, uint64_t *count, efi_handle **buf)
{
	static const efi_guid cardinfo_guid = QCOM_MEM_CARDINFO_GUID;
	efi_handle *arr;
	(void)type;
	(void)key;

	if (memcmp(guid, &cardinfo_guid, sizeof(efi_guid)) == 0) {
		arr = (efi_handle *)malloc(sizeof(efi_handle));
		assert(arr != NULL);
		arr[0] = &mock_cardinfo;
		*count = 1u;
		*buf = arr;
		return 0;
	}

	arr = (efi_handle *)malloc(3u * sizeof(efi_handle));
	assert(arr != NULL);
	arr[0] = &mock_devs[0];
	arr[1] = &mock_devs[1];
	arr[2] = &mock_devs[2];
	*count = 3u;
	*buf = arr;
	return 0;
}

static efi_status EFIAPI
mock_handle_protocol(efi_handle h, const efi_guid *guid, void **iface)
{
	static const efi_guid cardinfo_guid = QCOM_MEM_CARDINFO_GUID;

	if (memcmp(guid, &cardinfo_guid, sizeof(efi_guid)) == 0) {
		*iface = h;
		return 0;
	}
	*iface = &((struct mock_bio_wrap *)h)->bio;
	return 0;
}

static efi_status EFIAPI
mock_free_pool(void *buf)
{
	free(buf);
	mock_pool_freed++;
	return 0;
}

static void
test_uefi_scan(void)
{
	struct fake_disk d_log, d_lun0, d_lun4;
	efi_boot_services bs;
	struct ab_slot_result res;
	uint64_t attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(0, 3u, 1u, 1u, 0u, 0u);
	uint64_t exp_a = ab_attr_pack(0, 3u, 1u, 7u, 1u, 0u);
	uint64_t exp_b = ab_attr_pack(0, 0u, 0u, 0u, 0u, 0u);

	build_gpt_disk(&d_log, 4096u, 128u, 64u, 1, attr_a, attr_b);
	build_gpt_disk(&d_lun0, 4096u, 128u, 64u, 0, 0, 0);
	build_gpt_disk(&d_lun4, 4096u, 128u, 64u, 1, attr_a, attr_b);

	memset(mock_devs, 0, sizeof(mock_devs));
	for (int i = 0; i < 3; i++) {
		struct fake_disk *d = i == 0 ? &d_log : (i == 1 ? &d_lun0 : &d_lun4);

		mock_devs[i].disk = d;
		mock_devs[i].media.media_id = (uint32_t)(i + 1);
		mock_devs[i].media.present = 1u;
		mock_devs[i].media.logical = (i == 0) ? 1u : 0u;
		mock_devs[i].media.read_only = 0u;
		mock_devs[i].media.block_size = d->block_size;
		mock_devs[i].media.last_block = d->total_blocks - 1u;
		mock_devs[i].bio.media = &mock_devs[i].media;
		mock_devs[i].bio.read_blocks = mock_read_blocks;
		mock_devs[i].bio.write_blocks = mock_write_blocks;
		mock_devs[i].bio.flush_blocks = mock_flush_blocks;
	}

	memset(&bs, 0, sizeof(bs));
	bs.locate_handle_buffer = mock_locate_handles;
	bs.handle_protocol = mock_handle_protocol;
	bs.free_pool = mock_free_pool;
	mock_pool_freed = 0;

	memset(&mock_cardinfo, 0, sizeof(mock_cardinfo));
	mock_cardinfo.revision = 0x00010003ULL;
	mock_cardinfo.get_boot_lu = mock_get_boot_lu;
	mock_cardinfo.set_boot_lu = mock_set_boot_lu;
	mock_boot_lun = AB_BOOT_LUN_B;

	assert(ab_slot_restore_if_oneshot(&bs, &res) == AB_SLOT_RESTORED);
	assert(mock_pool_freed == 2);
	assert(d_log.writes == 0);
	assert(d_lun0.writes == 0);
	assert(d_lun4.writes == 4u);
	assert(res.restored_slot == 0);
	assert(res.deactivated_slot == 1);
	assert(res.boot_lun == AB_BOOT_LUN_A);
	assert(mock_boot_lun == AB_BOOT_LUN_A);
	verify_both_gpts(&d_lun4, 64u, exp_a, exp_b);

	free(d_log.data);
	free(d_lun0.data);
	free(d_lun4.data);
}

static void
test_switch_to_other_slot(void)
{
	struct fake_disk d;
	struct ab_slot_io io;
	struct ab_slot_result res;
	uint64_t attr_a = ab_attr_pack(0x1000ULL, 3u, 1u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(0x2000ULL, 2u, 0u, 7u, 1u, 0u);

	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_switch_on_io(&io, 0, &res) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	assert(ab_slot_switch_on_io(&io, 2, &res) == AB_SLOT_ERR_IO);
	assert(ab_slot_switch_on_io(&io, 1, &res) == AB_SLOT_RESTORED);
	assert(res.restored_slot == 1 && res.deactivated_slot == 0);
	verify_both_gpts(&d, 64u, ab_attr_pack(0x1000ULL, 2u, 0u, 7u, 1u, 0u), ab_attr_pack(0x2000ULL, 3u, 1u, 7u, 1u, 0u));
	free(d.data);

	attr_b = ab_attr_pack(0x2000ULL, 2u, 0u, 7u, 1u, 1u);
	build_gpt_disk(&d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	io = disk_io(&d);
	assert(ab_slot_switch_on_io(&io, 1, &res) == AB_SLOT_NOOP);
	assert(d.writes == 0);
	free(d.data);
}

static const char *const slot_pairs[] = { "abl", "boot", "vbmeta", "tz" };

/* The stock table: every partition of the active slot has its own type, those of the other slot share one. */
static const uint8_t unused_type[16] = {
	0xd4, 0x6c, 0x03, 0x77, 0xd5, 0x03, 0xbb, 0x42, 0x8e, 0xd1, 0x37, 0xe5, 0xa8, 0x8b, 0xaa, 0x34
};

/* MIXED: abl in one slot and the rest in the other, as Xiaomi's own flashing can leave it. */
#define MIXED 2

static int
typed_slot(uint32_t pair, int types_of)
{
	return (types_of & 1) ^ ((types_of & MIXED) != 0 && pair != 0u);
}

static void
build_typed_disk(struct fake_disk *d, uint64_t attr_a, uint64_t attr_b, int types_of)
{
	uint8_t *pri, *bak;
	uint32_t crc;

	build_gpt_disk(d, 4096u, 128u, 64u, 1, attr_a, attr_b);
	pri = d->data + 2u * 4096u;
	bak = d->data + 125u * 4096u;
	for (uint32_t i = 0; i < 4u; i++) {
		for (int slot = 0; slot < 2; slot++) {
			uint32_t at = i == 1u ? (slot ? 36u : 13u) : 40u + i * 2u + (uint32_t)slot;
			char name[16];

			snprintf(name, sizeof(name), "%s_%c", slot_pairs[i], slot ? 'b' : 'a');
			set_entry(pri, at, 128u, name, 50u + at, 50u + at, i == 1u ? (slot ? attr_b : attr_a) : 0);
			if (slot == typed_slot(i, types_of)) {
				memset(pri + at * 128u, (int)(0x20u + i), 16u);
			} else {
				memcpy(pri + at * 128u, unused_type, 16u);
			}
		}
	}
	memset(pri, 0, 128u);
	memcpy(bak, pri, 64u * 128u);
	crc = ab_slot_crc32(pri, 64u * 128u);
	for (int copy = 0; copy < 2; copy++) {
		uint8_t *hdr = d->data + (copy ? 127u : 1u) * 4096u;

		wr32(hdr + 88, crc);
		wr32(hdr + 16, 0u);
		wr32(hdr + 16, ab_slot_crc32(hdr, 92u));
	}
}

static int
types_belong_to(const struct fake_disk *d, int types_of)
{
	const uint8_t *pri = d->data + 2u * 4096u;

	for (uint32_t i = 0; i < 4u; i++) {
		for (int slot = 0; slot < 2; slot++) {
			uint32_t at = i == 1u ? (slot ? 36u : 13u) : 40u + i * 2u + (uint32_t)slot;

			if (pri[at * 128u] != (slot == typed_slot(i, types_of) ? 0x20u + i : unused_type[0])) {
				return 0;
			}
		}
	}
	return 1;
}

static uint32_t lun_now, lun_works;

static uint32_t
fake_set_lun(void *ctx, uint32_t lun)
{
	(void)ctx;
	if (!lun_works) {
		return 0;
	}
	lun_now = lun;
	return lun;
}

static int
failing_write(void *ctx, uint64_t lba, uint64_t bytes, const void *buf)
{
	(void)ctx;
	(void)lba;
	(void)bytes;
	(void)buf;
	return -1;
}

static void
test_partition_types(void)
{
	struct fake_disk d;
	struct ab_slot_io io;
	struct ab_slot_result res;
	uint64_t attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(0, 3u, 1u, 0u, 0u, 0u);
	uint64_t exp_a = ab_attr_pack(0, 3u, 1u, 7u, 1u, 0u);
	uint64_t exp_b = ab_attr_pack(0, 0u, 0u, 0u, 0u, 0u);

	for (int types_of = 0; types_of < 4; types_of++) {
		build_typed_disk(&d, attr_a, attr_b, types_of);
		io = disk_io(&d);
		assert(types_belong_to(&d, types_of));
		assert(ab_slot_restore_on_io(&io, &res) == AB_SLOT_RESTORED);
		assert(types_belong_to(&d, types_of & MIXED));
		verify_both_gpts(&d, 64u, exp_a, exp_b);
		free(d.data);
	}

	attr_a = ab_attr_pack(0, 3u, 1u, 7u, 1u, 0u);
	attr_b = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	build_typed_disk(&d, attr_a, attr_b, 0);
	io = disk_io(&d);
	assert(ab_slot_switch_on_io(&io, 1, &res) == AB_SLOT_RESTORED);
	assert(types_belong_to(&d, 1));
	assert(ab_slot_switch_on_io(&io, 0, &res) == AB_SLOT_RESTORED);
	assert(types_belong_to(&d, 0));
	free(d.data);
}

static void
test_boot_lun_first(void)
{
	struct fake_disk d;
	struct ab_slot_io io;
	uint64_t attr_a = ab_attr_pack(0, 2u, 0u, 7u, 1u, 0u);
	uint64_t attr_b = ab_attr_pack(0, 3u, 1u, 0u, 0u, 0u);

	build_typed_disk(&d, attr_a, attr_b, 1);
	io = disk_io(&d);
	io.set_boot_lun = fake_set_lun;
	lun_now = AB_BOOT_LUN_B;
	lun_works = 0;
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_ERR_LUN);
	assert(d.writes == 0 && lun_now == AB_BOOT_LUN_B && types_belong_to(&d, 1));
	lun_works = 1;
	io.write_blocks = failing_write;
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_ERR_IO);
	assert(lun_now == AB_BOOT_LUN_B);
	io.write_blocks = fake_write;
	assert(ab_slot_restore_on_io(&io, NULL) == AB_SLOT_RESTORED);
	assert(lun_now == AB_BOOT_LUN_A && types_belong_to(&d, 0));
	free(d.data);
}

int
main(void)
{
	test_partition_types();
	test_boot_lun_first();
	test_crc_and_attrs();
	test_normal_android_noop(512u);
	test_normal_android_noop(4096u);
	test_oneshot_restore_slot_b_to_a(512u, 1u);
	test_oneshot_restore_slot_b_to_a(4096u, 1u);
	test_oneshot_restore_slot_b_to_a(4096u, 0u);
	test_oneshot_restore_slot_a_to_b();
	test_keep_flashed_slot(6u);
	test_keep_flashed_slot(2u);
	test_stale_backup();
	test_guards_and_errors();
	test_uefi_scan();
	test_switch_to_other_slot();
	printf("ab_slot_test: ok\n");
	return 0;
}
