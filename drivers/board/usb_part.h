#ifndef HAKIOS_USB_PART_H
#define HAKIOS_USB_PART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_PART_MAX            8u
#define USB_PART_NAME_MAX       36u
#define USB_PART_SCAN_BUF_SIZE  4096u

enum usb_part_scheme {
	USB_PART_NONE = 0,
	USB_PART_MBR  = 1,
	USB_PART_GPT  = 2,
};

enum usb_fs_kind {
	USB_FS_UNKNOWN = 0,
	USB_FS_HFS     = 1,
	USB_FS_APFS    = 2,
	USB_FS_MSDOS   = 3,
	USB_FS_EXFAT   = 4,
};

struct usb_part_entry {
	uint64_t start_lba;
	uint64_t block_count;
	uint8_t mbr_type;
	enum usb_part_scheme scheme;
	char name[USB_PART_NAME_MAX + 1u];
};

struct usb_part_table {
	enum usb_part_scheme scheme;
	uint32_t count;
	struct usb_part_entry entries[USB_PART_MAX];
};

typedef bool (*usb_part_read_fn)(void *ctx, uint64_t byte_offset, uint8_t *buf, size_t len);

static inline uint16_t
usb_part_le16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t
usb_part_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t
usb_part_le64(const uint8_t *p)
{
	return (uint64_t)usb_part_le32(p) | ((uint64_t)usb_part_le32(p + 4u) << 32);
}

static inline bool
usb_part_memeq(const uint8_t *a, const char *b, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		if (a[i] != (uint8_t)b[i]) {
			return false;
		}
	}
	return true;
}

static inline bool
usb_part_is_pow2_u32(uint32_t v)
{
	return v != 0u && (v & (v - 1u)) == 0u;
}

static inline enum usb_fs_kind
usb_part_detect_fs(const uint8_t *head, size_t len)
{
	if (head == NULL) {
		return USB_FS_UNKNOWN;
	}
	if (len >= 36u && usb_part_memeq(head + 32u, "NXSB", 4u)) {
		return USB_FS_APFS;
	}
	if (len >= 1026u && head[1024] == 'H' && (head[1025] == '+' || head[1025] == 'X')) {
		return USB_FS_HFS;
	}
	if (len >= 512u && head[510] == 0x55u && head[511] == 0xaau) {
		if (usb_part_memeq(head + 3u, "EXFAT   ", 8u)) {
			return USB_FS_EXFAT;
		}
		if (head[0] == 0xebu || head[0] == 0xe9u) {
			uint16_t bps = usb_part_le16(head + 11u);
			uint8_t spc = head[13];
			uint8_t fats = head[16];
			if (bps >= 512u && bps <= 4096u && usb_part_is_pow2_u32(bps) &&
			    spc >= 1u && spc <= 128u && usb_part_is_pow2_u32(spc) &&
			    fats >= 1u && fats <= 4u) {
				if (usb_part_memeq(head + 82u, "FAT32", 5u) ||
				    usb_part_memeq(head + 54u, "FAT16", 5u) ||
				    usb_part_memeq(head + 54u, "FAT12", 5u) ||
				    usb_part_memeq(head + 54u, "FAT  ", 5u)) {
					return USB_FS_MSDOS;
				}
			}
		}
	}
	return USB_FS_UNKNOWN;
}

static inline const char *
usb_fs_kind_name(enum usb_fs_kind kind)
{
	switch (kind) {
	case USB_FS_HFS:   return "hfs";
	case USB_FS_APFS:  return "apfs";
	case USB_FS_MSDOS: return "msdos";
	case USB_FS_EXFAT: return "exfat";
	default:           return "unknown";
	}
}

static inline bool
usb_part_parse_mbr(const uint8_t sector0[512], uint64_t total_blocks,
    struct usb_part_table *out, bool *is_protective_gpt)
{
	if (sector0 == NULL || out == NULL || total_blocks == 0u) {
		return false;
	}
	out->scheme = USB_PART_NONE;
	out->count = 0u;
	if (is_protective_gpt != NULL) {
		*is_protective_gpt = false;
	}
	if (sector0[510] != 0x55u || sector0[511] != 0xaau) {
		return false;
	}
	if (usb_part_detect_fs(sector0, 512u) != USB_FS_UNKNOWN) {
		return false;
	}

	bool saw_protective = false;
	for (uint32_t i = 0; i < 4u; i++) {
		const uint8_t *e = sector0 + 446u + i * 16u;
		uint8_t status = e[0];
		uint8_t ptype = e[4];
		uint32_t start = usb_part_le32(e + 8u);
		uint32_t count = usb_part_le32(e + 12u);

		if (status != 0x00u && status != 0x80u) {
			out->count = 0u;
			return false;
		}
		if (ptype == 0x00u || count == 0u) {
			continue;
		}
		if (ptype == 0xeeu) {
			saw_protective = true;
			continue;
		}
		if (ptype == 0x05u || ptype == 0x0fu || ptype == 0x85u) {
			continue;
		}
		if (start == 0u || (uint64_t)start >= total_blocks ||
		    (uint64_t)count > total_blocks - (uint64_t)start) {
			continue;
		}
		if (out->count < USB_PART_MAX) {
			struct usb_part_entry *dst = &out->entries[out->count++];
			dst->start_lba = start;
			dst->block_count = count;
			dst->mbr_type = ptype;
			dst->scheme = USB_PART_MBR;
			dst->name[0] = '\0';
		}
	}
	if (saw_protective) {
		if (is_protective_gpt != NULL) {
			*is_protective_gpt = true;
		}
		out->count = 0u;
		return true;
	}
	if (out->count > 0u) {
		out->scheme = USB_PART_MBR;
		return true;
	}
	return false;
}

static inline bool
usb_part_parse_gpt_header(const uint8_t *lba1, size_t block_size, uint64_t total_blocks,
    uint64_t *entries_lba, uint32_t *num_entries, uint32_t *entry_size)
{
	if (lba1 == NULL || block_size < 512u || total_blocks < 4u ||
	    entries_lba == NULL || num_entries == NULL || entry_size == NULL) {
		return false;
	}
	if (!usb_part_memeq(lba1, "EFI PART", 8u)) {
		return false;
	}
	uint32_t hdr_size = usb_part_le32(lba1 + 12u);
	if (hdr_size < 92u || hdr_size > block_size) {
		return false;
	}
	uint64_t elba = usb_part_le64(lba1 + 72u);
	uint32_t nent = usb_part_le32(lba1 + 80u);
	uint32_t esz = usb_part_le32(lba1 + 84u);
	if (nent == 0u || esz < 128u || esz > 512u || (esz % 8u) != 0u) {
		return false;
	}
	if (elba < 2u || elba >= total_blocks) {
		return false;
	}
	uint64_t table_bytes = (uint64_t)nent * (uint64_t)esz;
	uint64_t table_blocks = (table_bytes + block_size - 1u) / block_size;
	if (table_blocks == 0u || table_blocks > total_blocks - elba) {
		return false;
	}
	*entries_lba = elba;
	*num_entries = nent;
	*entry_size = esz;
	return true;
}

static inline void
usb_part_decode_gpt_name(const uint8_t *utf16, char out[USB_PART_NAME_MAX + 1u])
{
	size_t o = 0u;
	for (size_t i = 0; i < USB_PART_NAME_MAX; i++) {
		uint16_t ch = usb_part_le16(utf16 + i * 2u);
		if (ch == 0u) {
			break;
		}
		out[o++] = (ch >= 0x20u && ch <= 0x7eu) ? (char)ch : '_';
	}
	out[o] = '\0';
}

static inline bool
usb_part_guid_is_zero(const uint8_t guid[16])
{
	for (size_t i = 0; i < 16u; i++) {
		if (guid[i] != 0u) {
			return false;
		}
	}
	return true;
}

static inline void
usb_part_parse_gpt_entries_chunk(const uint8_t *buf, size_t buf_len, uint32_t entry_size,
    uint64_t total_blocks, struct usb_part_table *out)
{
	if (buf == NULL || out == NULL || entry_size < 128u) {
		return;
	}
	for (size_t off = 0; off + entry_size <= buf_len && out->count < USB_PART_MAX;
	    off += entry_size) {
		const uint8_t *e = buf + off;
		if (usb_part_guid_is_zero(e)) {
			continue;
		}
		uint64_t first_lba = usb_part_le64(e + 32u);
		uint64_t last_lba = usb_part_le64(e + 40u);
		if (first_lba == 0u || last_lba < first_lba || last_lba >= total_blocks) {
			continue;
		}
		struct usb_part_entry *dst = &out->entries[out->count++];
		dst->start_lba = first_lba;
		dst->block_count = last_lba - first_lba + 1u;
		dst->mbr_type = 0u;
		dst->scheme = USB_PART_GPT;
		usb_part_decode_gpt_name(e + 56u, dst->name);
	}
}

static inline bool
usb_part_scan(usb_part_read_fn read_fn, void *ctx, uint32_t block_size,
    uint64_t total_blocks, struct usb_part_table *out)
{
	if (read_fn == NULL || out == NULL || block_size < 512u ||
	    block_size > USB_PART_SCAN_BUF_SIZE || total_blocks == 0u) {
		return false;
	}
	out->scheme = USB_PART_NONE;
	out->count = 0u;

	uint8_t buf[USB_PART_SCAN_BUF_SIZE];
	if (!read_fn(ctx, 0u, buf, 512u)) {
		return false;
	}
	bool protective = false;
	if (!usb_part_parse_mbr(buf, total_blocks, out, &protective)) {
		return false;
	}
	if (!protective) {
		return out->count > 0u;
	}
	if (!read_fn(ctx, (uint64_t)block_size, buf, block_size)) {
		return false;
	}
	uint64_t entries_lba = 0u;
	uint32_t num_entries = 0u;
	uint32_t entry_size = 0u;
	if (!usb_part_parse_gpt_header(buf, block_size, total_blocks,
	    &entries_lba, &num_entries, &entry_size)) {
		return false;
	}

	uint32_t max_scan = num_entries > 128u ? 128u : num_entries;
	uint64_t total_bytes = (uint64_t)max_scan * (uint64_t)entry_size;
	uint64_t base_off = entries_lba * (uint64_t)block_size;
	uint64_t done = 0u;
	uint32_t chunk_cap = (USB_PART_SCAN_BUF_SIZE / entry_size) * entry_size;
	if (chunk_cap == 0u) {
		return false;
	}
	while (done < total_bytes && out->count < USB_PART_MAX) {
		size_t want = (size_t)(total_bytes - done);
		if (want > chunk_cap) {
			want = chunk_cap;
		}
		if (!read_fn(ctx, base_off + done, buf, want)) {
			break;
		}
		usb_part_parse_gpt_entries_chunk(buf, want, entry_size, total_blocks, out);
		done += want;
	}
	if (out->count > 0u) {
		out->scheme = USB_PART_GPT;
		return true;
	}
	return false;
}

#endif
