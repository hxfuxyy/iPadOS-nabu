/* Part of the loader (included by loader.c, not compiled alone): early UEFI A/B one-shot slot restore. */
#ifndef AB_SLOT_H
#include "ab_slot.h"
#endif

static uint8_t ab_pri_hdr_buf[AB_GPT_MAX_BLOCK_SIZE] __attribute__((aligned(4096)));
static uint8_t ab_bak_hdr_buf[AB_GPT_MAX_BLOCK_SIZE] __attribute__((aligned(4096)));
static uint8_t ab_entries_buf[AB_GPT_MAX_TABLE_BYTES] __attribute__((aligned(4096)));
static uint8_t ab_bak_entries_buf[AB_GPT_MAX_TABLE_BYTES] __attribute__((aligned(4096)));

struct ab_gpt_hdr {
	uint32_t header_size;
	uint32_t header_crc32;
	uint64_t my_lba;
	uint64_t alternate_lba;
	uint64_t entries_lba;
	uint32_t entry_count;
	uint32_t entry_size;
	uint32_t entries_crc32;
};

static uint16_t
ab_rd_le16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t
ab_rd_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t
ab_rd_le64(const uint8_t *p)
{
	return (uint64_t)ab_rd_le32(p) | ((uint64_t)ab_rd_le32(p + 4) << 32);
}

static void
ab_wr_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)((v >> 8) & 0xFFu);
	p[2] = (uint8_t)((v >> 16) & 0xFFu);
	p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void
ab_wr_le64(uint8_t *p, uint64_t v)
{
	ab_wr_le32(p, (uint32_t)(v & 0xFFFFFFFFULL));
	ab_wr_le32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t
ab_crc32_update(uint32_t c, const uint8_t *buf, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		c ^= buf[i];
		for (int k = 0; k < 8; k++) {
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
		}
	}
	return c;
}

uint32_t
ab_slot_crc32(const uint8_t *buf, size_t len)
{
	return ~ab_crc32_update(0xFFFFFFFFu, buf, len);
}

static int
ab_parse_header(const uint8_t *blk, uint32_t block_size, uint64_t expected_lba, struct ab_gpt_hdr *hdr)
{
	static const uint8_t zero4[4] = { 0, 0, 0, 0 };
	uint32_t crc;

	if (ab_rd_le64(blk) != AB_GPT_SIGNATURE) {
		return 0;
	}
	hdr->header_size = ab_rd_le32(blk + 12);
	hdr->header_crc32 = ab_rd_le32(blk + 16);
	hdr->my_lba = ab_rd_le64(blk + 24);
	hdr->alternate_lba = ab_rd_le64(blk + 32);
	hdr->entries_lba = ab_rd_le64(blk + 72);
	hdr->entry_count = ab_rd_le32(blk + 80);
	hdr->entry_size = ab_rd_le32(blk + 84);
	hdr->entries_crc32 = ab_rd_le32(blk + 88);

	if (hdr->header_size < AB_GPT_HEADER_MIN_SIZE || hdr->header_size > block_size) {
		return 0;
	}
	if (hdr->my_lba != expected_lba) {
		return 0;
	}
	if (hdr->entry_count == 0 || hdr->entry_size < AB_GPT_ENTRY_MIN_SIZE || hdr->entry_size > 1024u) {
		return 0;
	}
	crc = ab_crc32_update(0xFFFFFFFFu, blk, 16u);
	crc = ab_crc32_update(crc, zero4, 4u);
	crc = ~ab_crc32_update(crc, blk + 20u, hdr->header_size - 20u);
	return crc == hdr->header_crc32;
}

static void
ab_seal_header(uint8_t *blk, uint32_t header_size, uint32_t entries_crc32)
{
	uint32_t hdr_crc;

	ab_wr_le32(blk + 88, entries_crc32);
	ab_wr_le32(blk + 16, 0);
	hdr_crc = ab_slot_crc32(blk, header_size);
	ab_wr_le32(blk + 16, hdr_crc);
}

static int
ab_entry_name_eq(const uint8_t *entry, const char *ascii)
{
	const uint8_t *name = entry + 56;
	unsigned i = 0;

	while (ascii[i] != '\0') {
		if (i >= 36u) {
			return 0;
		}
		if (ab_rd_le16(name + i * 2u) != (uint16_t)(uint8_t)ascii[i]) {
			return 0;
		}
		i++;
	}
	if (i < 36u && ab_rd_le16(name + i * 2u) != 0) {
		return 0;
	}
	return 1;
}

static int
ab_same_layout(const uint8_t *a, const uint8_t *b, uint32_t count, uint32_t size)
{
	for (uint32_t i = 0; i < count; i++) {
		for (uint32_t at = 0; at < size; at++) {
			uint32_t byte = i * size + at;

			if (at >= 16u && (at < 48u || at > 55u) && a[byte] != b[byte]) {
				return 0;
			}
		}
	}
	return 1;
}

static uint8_t *
ab_find_entry(uint8_t *table, const struct ab_gpt_hdr *hdr, const char *name)
{
	for (uint32_t i = 0; i < hdr->entry_count; i++) {
		uint8_t *ent = table + (uint64_t)i * hdr->entry_size;

		if (ab_entry_name_eq(ent, name)) {
			return ent;
		}
	}
	return NULL;
}

static int
ab_same_bytes(const uint8_t *a, const uint8_t *b, unsigned len)
{
	for (unsigned i = 0; i < len; i++) {
		if (a[i] != b[i]) {
			return 0;
		}
	}
	return 1;
}

/* XBL starts the abl partition that has the abl type, the one of the other slot has the type of unused partitions. */
static int
ab_slot_has_abl(uint8_t *table, const struct ab_gpt_hdr *hdr, int slot)
{
	static const uint8_t unused[16] = {
		0xd4, 0x6c, 0x03, 0x77, 0xd5, 0x03, 0xbb, 0x42, 0x8e, 0xd1, 0x37, 0xe5, 0xa8, 0x8b, 0xaa, 0x34
	};
	const uint8_t *abl = ab_find_entry(table, hdr, slot ? "abl_b" : "abl_a");

	return abl != NULL && !ab_same_bytes(abl, unused, 16u);
}

static int
ab_is_pair(const uint8_t *a, const uint8_t *b)
{
	unsigned n = 0;

	while (n < 36u && ab_rd_le16(a + 56 + n * 2u) != 0) {
		n++;
	}
	if (n < 3u || ab_rd_le16(a + 56 + (n - 2u) * 2u) != '_' || ab_rd_le16(a + 56 + (n - 1u) * 2u) != 'a' ||
	    ab_rd_le16(b + 56 + (n - 1u) * 2u) != 'b' || (n < 36u && ab_rd_le16(b + 56 + n * 2u) != 0)) {
		return 0;
	}
	return ab_same_bytes(a + 56, b + 56, (n - 1u) * 2u);
}

static void
ab_swap_types(uint8_t *table, const struct ab_gpt_hdr *hdr)
{
	for (uint32_t i = 0; i < hdr->entry_count; i++) {
		uint8_t *a = table + (uint64_t)i * hdr->entry_size;

		for (uint32_t j = 0; j < hdr->entry_count; j++) {
			uint8_t *b = table + (uint64_t)j * hdr->entry_size;

			if (!ab_is_pair(a, b)) {
				continue;
			}
			for (unsigned k = 0; k < 16u; k++) {
				uint8_t t = a[k];

				a[k] = b[k];
				b[k] = t;
			}
			break;
		}
	}
}

static int
ab_is_oneshot(uint64_t attr)
{
	return ab_attr_active(attr) == 1u &&
	    ab_attr_successful(attr) == 0u &&
	    ab_attr_unbootable(attr) == 0u &&
	    ab_attr_tries(attr) <= 1u;
}

static int
ab_is_unconfirmed(uint64_t attr)
{
	return ab_attr_active(attr) == 1u && ab_attr_successful(attr) == 0u && ab_attr_unbootable(attr) == 0u;
}

static int
ab_is_valid_fallback(uint64_t attr)
{
	return ab_attr_active(attr) == 0u &&
	    ab_attr_successful(attr) == 1u &&
	    ab_attr_unbootable(attr) == 0u;
}

static enum ab_slot_status
ab_slot_apply(const struct ab_slot_io *io, int switch_to, struct ab_slot_result *out)
{
	struct ab_gpt_hdr pri, bak;
	uint64_t table_bytes, table_blocks, table_io_bytes;
	int idx_a = -1, idx_b = -1;
	uint64_t attr_a, attr_b, new_a, new_b;
	uint32_t new_entries_crc;
	int restored = -1, deactivated = -1;

	if (io == NULL || io->read_blocks == NULL || io->write_blocks == NULL) {
		return AB_SLOT_ERR_IO;
	}
	if (io->block_size < 512u || io->block_size > AB_GPT_MAX_BLOCK_SIZE ||
	    (io->block_size & (io->block_size - 1u)) != 0 || io->last_block < 3u) {
		return AB_SLOT_ERR_GPT;
	}

	if (io->read_blocks(io->ctx, 1, io->block_size, ab_pri_hdr_buf) != 0) {
		return AB_SLOT_ERR_IO;
	}
	if (!ab_parse_header(ab_pri_hdr_buf, io->block_size, 1, &pri)) {
		return AB_SLOT_ERR_GPT;
	}

	table_bytes = (uint64_t)pri.entry_count * (uint64_t)pri.entry_size;
	if (table_bytes == 0 || table_bytes > AB_GPT_MAX_TABLE_BYTES) {
		return AB_SLOT_ERR_GPT;
	}
	table_blocks = (table_bytes + io->block_size - 1u) / io->block_size;
	table_io_bytes = table_blocks * io->block_size;
	if (table_io_bytes > AB_GPT_MAX_TABLE_BYTES) {
		return AB_SLOT_ERR_GPT;
	}
	if (pri.entries_lba < 2u || pri.entries_lba > io->last_block ||
	    table_blocks > io->last_block - pri.entries_lba + 1u) {
		return AB_SLOT_ERR_GPT;
	}

	if (pri.alternate_lba <= 1u || pri.alternate_lba > io->last_block) {
		return AB_SLOT_ERR_BACKUP_GPT;
	}
	if (io->read_blocks(io->ctx, pri.alternate_lba, io->block_size, ab_bak_hdr_buf) != 0) {
		return AB_SLOT_ERR_IO;
	}
	if (!ab_parse_header(ab_bak_hdr_buf, io->block_size, pri.alternate_lba, &bak) ||
	    bak.alternate_lba != 1u ||
	    bak.entry_count != pri.entry_count ||
	    bak.entry_size != pri.entry_size ||
	    bak.entries_lba < 2u || bak.entries_lba > io->last_block ||
	    table_blocks > io->last_block - bak.entries_lba + 1u) {
		return AB_SLOT_ERR_BACKUP_GPT;
	}

	if (io->read_blocks(io->ctx, bak.entries_lba, table_io_bytes, ab_bak_entries_buf) != 0) {
		return AB_SLOT_ERR_IO;
	}
	if (ab_slot_crc32(ab_bak_entries_buf, (size_t)table_bytes) != bak.entries_crc32) {
		return AB_SLOT_ERR_BACKUP_GPT;
	}

	if (io->read_blocks(io->ctx, pri.entries_lba, table_io_bytes, ab_entries_buf) != 0) {
		return AB_SLOT_ERR_IO;
	}
	if (ab_slot_crc32(ab_entries_buf, (size_t)table_bytes) != pri.entries_crc32) {
		return AB_SLOT_ERR_GPT;
	}

	if (!ab_same_layout(ab_entries_buf, ab_bak_entries_buf, pri.entry_count, pri.entry_size)) {
		return AB_SLOT_ERR_BACKUP_GPT;
	}

	for (uint32_t i = 0; i < pri.entry_count; i++) {
		const uint8_t *ent = ab_entries_buf + (uint64_t)i * pri.entry_size;

		if (ab_entry_name_eq(ent, "boot_a")) {
			idx_a = (int)i;
		} else if (ab_entry_name_eq(ent, "boot_b")) {
			idx_b = (int)i;
		}
	}
	if (idx_a < 0 || idx_b < 0) {
		return AB_SLOT_NOT_FOUND;
	}

	attr_a = ab_rd_le64(ab_entries_buf + (uint64_t)idx_a * pri.entry_size + 48u);
	attr_b = ab_rd_le64(ab_entries_buf + (uint64_t)idx_b * pri.entry_size + 48u);
	new_a = attr_a;
	new_b = attr_b;

	if (switch_to == 0 && ab_attr_active(attr_b) == 1u && ab_attr_active(attr_a) == 0u &&
	    ab_attr_unbootable(attr_a) == 0u) {
		new_a = ab_attr_pack(attr_a, AB_PRIORITY_MAX, 1u, AB_TRIES_MAX, 1u, 0u);
		new_b = ab_attr_pack(attr_b, AB_PRIORITY_FALLBACK, 0u, ab_attr_tries(attr_b), ab_attr_successful(attr_b), 0u);
		restored = 0;
		deactivated = 1;
	} else if (switch_to == 1 && ab_attr_active(attr_a) == 1u && ab_attr_active(attr_b) == 0u &&
	    ab_attr_unbootable(attr_b) == 0u) {
		new_b = ab_attr_pack(attr_b, AB_PRIORITY_MAX, 1u, AB_TRIES_MAX, 1u, 0u);
		new_a = ab_attr_pack(attr_a, AB_PRIORITY_FALLBACK, 0u, ab_attr_tries(attr_a), ab_attr_successful(attr_a), 0u);
		restored = 1;
		deactivated = 0;
	} else if (switch_to >= AB_SLOT_KEEP && ab_is_unconfirmed(switch_to == AB_SLOT_KEEP ? attr_a : attr_b)) {
		uint64_t *kept = switch_to == AB_SLOT_KEEP ? &new_a : &new_b;

		*kept = ab_attr_pack(*kept, AB_PRIORITY_MAX, 1u, AB_TRIES_MAX, 1u, 0u);
		restored = switch_to - AB_SLOT_KEEP;
	} else if (switch_to >= 0) {
		if (out != NULL) {
			out->restored_slot = -1;
			out->deactivated_slot = -1;
			out->boot_lun = 0;
			out->old_attr_a = out->new_attr_a = attr_a;
			out->old_attr_b = out->new_attr_b = attr_b;
		}
		return AB_SLOT_NOOP;
	} else if (ab_is_oneshot(attr_a) && ab_is_valid_fallback(attr_b)) {
		new_b = ab_attr_pack(attr_b, AB_PRIORITY_MAX, 1u, AB_TRIES_MAX, 1u, 0u);
		new_a = ab_attr_pack(attr_a, 0u, 0u, 0u, 0u, 0u);
		restored = 1;
		deactivated = 0;
	} else if (ab_is_oneshot(attr_b) && ab_is_valid_fallback(attr_a)) {
		new_a = ab_attr_pack(attr_a, AB_PRIORITY_MAX, 1u, AB_TRIES_MAX, 1u, 0u);
		new_b = ab_attr_pack(attr_b, 0u, 0u, 0u, 0u, 0u);
		restored = 0;
		deactivated = 1;
	} else {
		if (out != NULL) {
			out->restored_slot = -1;
			out->deactivated_slot = -1;
			out->boot_lun = 0;
			out->old_attr_a = attr_a;
			out->old_attr_b = attr_b;
			out->new_attr_a = attr_a;
			out->new_attr_b = attr_b;
		}
		return AB_SLOT_NOOP;
	}

	ab_wr_le64(ab_entries_buf + (uint64_t)idx_a * pri.entry_size + 48u, new_a);
	ab_wr_le64(ab_entries_buf + (uint64_t)idx_b * pri.entry_size + 48u, new_b);
	if (!ab_slot_has_abl(ab_entries_buf, &pri, restored) && ab_slot_has_abl(ab_entries_buf, &pri, 1 - restored)) {
		ab_swap_types(ab_entries_buf, &pri);
	}
	new_entries_crc = ab_slot_crc32(ab_entries_buf, (size_t)table_bytes);

	/* The boot LUN goes first: without it ABL would refuse the slot, and it still falls back by itself. */
	uint32_t lun = restored == 0 ? AB_BOOT_LUN_A : AB_BOOT_LUN_B;
	if (io->set_boot_lun != NULL && io->set_boot_lun(io->lun_ctx, lun) != lun) {
		return AB_SLOT_ERR_LUN;
	}

	ab_seal_header(ab_bak_hdr_buf, bak.header_size, new_entries_crc);
	if (io->write_blocks(io->ctx, bak.entries_lba, table_io_bytes, ab_entries_buf) != 0 ||
	    io->write_blocks(io->ctx, bak.my_lba, io->block_size, ab_bak_hdr_buf) != 0) {
		if (io->set_boot_lun != NULL && deactivated >= 0) {
			io->set_boot_lun(io->lun_ctx, restored == 0 ? AB_BOOT_LUN_B : AB_BOOT_LUN_A);
		}
		return AB_SLOT_ERR_IO;
	}

	ab_seal_header(ab_pri_hdr_buf, pri.header_size, new_entries_crc);
	if (io->write_blocks(io->ctx, pri.entries_lba, table_io_bytes, ab_entries_buf) != 0 ||
	    io->write_blocks(io->ctx, pri.my_lba, io->block_size, ab_pri_hdr_buf) != 0) {
		return AB_SLOT_ERR_IO;
	}

	if (io->flush_blocks != NULL && io->flush_blocks(io->ctx) != 0) {
		return AB_SLOT_ERR_IO;
	}

	if (out != NULL) {
		out->restored_slot = restored;
		out->deactivated_slot = deactivated;
		out->boot_lun = io->set_boot_lun != NULL ? lun : 0;
		out->old_attr_a = attr_a;
		out->old_attr_b = attr_b;
		out->new_attr_a = new_a;
		out->new_attr_b = new_b;
	}
	return AB_SLOT_RESTORED;
}

enum ab_slot_status
ab_slot_restore_on_io(const struct ab_slot_io *io, struct ab_slot_result *out)
{
	return ab_slot_apply(io, -1, out);
}

enum ab_slot_status
ab_slot_switch_on_io(const struct ab_slot_io *io, int slot, struct ab_slot_result *out)
{
	return slot == 0 || slot == 1 ? ab_slot_apply(io, slot, out) : AB_SLOT_ERR_IO;
}

enum ab_slot_status
ab_slot_keep_on_io(const struct ab_slot_io *io, int slot, struct ab_slot_result *out)
{
	return slot == 0 || slot == 1 ? ab_slot_apply(io, AB_SLOT_KEEP + slot, out) : AB_SLOT_ERR_IO;
}

static uint32_t
ab_slot_set_boot_lun(void *ctx, uint32_t target_lun)
{
	efi_boot_services *bs = ctx;
	static const efi_guid cardinfo_guid = QCOM_MEM_CARDINFO_GUID;
	efi_handle *handles = NULL;
	uint64_t count = 0;
	uint32_t restored = 0;

	if (bs == NULL || bs->locate_handle_buffer == NULL || bs->handle_protocol == NULL) {
		return 0;
	}
	if (EFI_ERROR(bs->locate_handle_buffer(ByProtocol, &cardinfo_guid, NULL, &count, &handles)) ||
	    handles == NULL) {
		return 0;
	}

	for (uint64_t i = 0; i < count; i++) {
		efi_mem_cardinfo *ci = NULL;
		uint32_t cur_lun = 0;

		if (EFI_ERROR(bs->handle_protocol(handles[i], &cardinfo_guid, (void **)&ci)) ||
		    ci == NULL || ci->revision <= AB_MEM_CARDINFO_MIN_REV || ci->set_boot_lu == NULL) {
			continue;
		}
		if (ci->get_boot_lu != NULL && !EFI_ERROR(ci->get_boot_lu(ci, &cur_lun)) &&
		    cur_lun == target_lun) {
			restored = target_lun;
			break;
		}
		if (!EFI_ERROR(ci->set_boot_lu(ci, target_lun))) {
			restored = target_lun;
			break;
		}
	}

	if (bs->free_pool != NULL) {
		bs->free_pool(handles);
	}
	return restored;
}

static int
ab_efi_read(void *ctx, uint64_t lba, uint64_t bytes, void *buf)
{
	efi_block_io *bio = (efi_block_io *)ctx;

	return EFI_ERROR(bio->read_blocks(bio, bio->media->media_id, lba, bytes, buf)) ? -1 : 0;
}

static int
ab_efi_write(void *ctx, uint64_t lba, uint64_t bytes, const void *buf)
{
	efi_block_io *bio = (efi_block_io *)ctx;

	return EFI_ERROR(bio->write_blocks(bio, bio->media->media_id, lba, bytes, (void *)buf)) ? -1 : 0;
}

static int
ab_efi_flush(void *ctx)
{
	efi_block_io *bio = (efi_block_io *)ctx;

	if (bio->flush_blocks == NULL) {
		return 0;
	}
	return EFI_ERROR(bio->flush_blocks(bio)) ? -1 : 0;
}

static enum ab_slot_status
ab_slot_on_storage(efi_boot_services *bs, int mode, struct ab_slot_result *out)
{
	static const efi_guid blk_guid = EFI_BLOCK_IO_GUID;
	efi_handle *handles = NULL;
	uint64_t count = 0;
	enum ab_slot_status res = AB_SLOT_NOT_FOUND;
	struct ab_slot_result local_res;

	if (bs == NULL || bs->locate_handle_buffer == NULL || bs->handle_protocol == NULL) {
		return AB_SLOT_ERR_IO;
	}
	if (EFI_ERROR(bs->locate_handle_buffer(ByProtocol, &blk_guid, NULL, &count, &handles)) ||
	    handles == NULL) {
		return AB_SLOT_NOT_FOUND;
	}

	for (uint64_t i = 0; i < count; i++) {
		efi_block_io *bio = NULL;
		struct ab_slot_io io;
		enum ab_slot_status st;

		if (EFI_ERROR(bs->handle_protocol(handles[i], &blk_guid, (void **)&bio)) ||
		    bio == NULL || bio->media == NULL) {
			continue;
		}
		if (!bio->media->present || bio->media->logical || bio->media->read_only ||
		    bio->read_blocks == NULL || bio->write_blocks == NULL) {
			continue;
		}

		io.ctx = bio;
		io.block_size = bio->media->block_size;
		io.last_block = bio->media->last_block;
		io.read_blocks = ab_efi_read;
		io.write_blocks = ab_efi_write;
		io.flush_blocks = ab_efi_flush;
		io.set_boot_lun = ab_slot_set_boot_lun;
		io.lun_ctx = bs;

		st = ab_slot_apply(&io, mode, &local_res);
		if (st == AB_SLOT_RESTORED || st == AB_SLOT_NOOP) {
			if (out != NULL) {
				*out = local_res;
			}
			res = st;
			break;
		}
		if (st == AB_SLOT_ERR_LUN) {
			res = st;
			break;
		}
	}

	if (bs->free_pool != NULL) {
		bs->free_pool(handles);
	}
	return res;
}

enum ab_slot_status
ab_slot_restore_if_oneshot(efi_boot_services *bs, struct ab_slot_result *out)
{
	return ab_slot_on_storage(bs, -1, out);
}

enum ab_slot_status
ab_slot_switch(efi_boot_services *bs, int slot, struct ab_slot_result *out)
{
	return slot == 0 || slot == 1 ? ab_slot_on_storage(bs, slot, out) : AB_SLOT_ERR_IO;
}

enum ab_slot_status
ab_slot_keep(efi_boot_services *bs, int slot, struct ab_slot_result *out)
{
	return slot == 0 || slot == 1 ? ab_slot_on_storage(bs, AB_SLOT_KEEP + slot, out) : AB_SLOT_ERR_IO;
}

int
ab_slot_active(efi_boot_services *bs)
{
	struct ab_slot_result res;

	if (ab_slot_on_storage(bs, 2, &res) != AB_SLOT_NOOP) return -1;
	if (ab_attr_active(res.old_attr_a) && !ab_attr_active(res.old_attr_b)) return 0;
	if (ab_attr_active(res.old_attr_b) && !ab_attr_active(res.old_attr_a)) return 1;
	return -1;
}
