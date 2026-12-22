#ifdef KERNEL
#include <libkern/libkern.h>
#include <sys/errno.h>
#else
#include <errno.h>
#include <string.h>
#endif

#include "fat_core.h"

#define FAT_DIRENT_SIZE         32u
#define FAT_ROOT_CACHE_SIZE     65536u
#define FAT_MAX_CLUSTER_SIZE    (32u * 1024u * 1024u)
#define FAT_MAX_DIR_ENTRIES     65536u
#define EXFAT_MAX_DIR_ENTRIES   (1u << 23)
#define FAT_EPOCH_OFFSET        315532800LL

static inline uint16_t
le16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t
le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t
le64(const uint8_t *p)
{
	return (uint64_t)le32(p) | ((uint64_t)le32(p + 4u) << 32);
}

static inline void
put_le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static inline void
put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline void
put_le64(uint8_t *p, uint64_t v)
{
	put_le32(p, (uint32_t)(v & 0xffffffffu));
	put_le32(p + 4u, (uint32_t)(v >> 32));
}

static inline bool
is_pow2_u32(uint32_t v)
{
	return v != 0u && (v & (v - 1u)) == 0u;
}

static inline uint16_t
utf16_upcase(uint16_t c)
{
	if (c >= 'a' && c <= 'z') {
		return (uint16_t)(c - 'a' + 'A');
	}
	if (c >= 0x00e0u && c <= 0x00feu && c != 0x00f7u) {
		return (uint16_t)(c - 0x20u);
	}
	if (c >= 0x0430u && c <= 0x044fu) {
		return (uint16_t)(c - 0x20u);
	}
	return c;
}

static size_t
utf8_to_utf16(const char *src, size_t src_len, uint16_t *dst, size_t dst_cap)
{
	if (src_len > FAT_MAX_NAME_UTF8) return 0u;
	size_t i = 0u, out = 0u;
	while (i < src_len && out < dst_cap) {
		size_t start = i;
		uint8_t b0 = (uint8_t)src[i];
		uint32_t cp = 0u;
		if (b0 < 0x80u) {
			cp = b0;
			i += 1u;
		} else if ((b0 & 0xe0u) == 0xc0u && i + 1u < src_len) {
			cp = ((uint32_t)(b0 & 0x1fu) << 6) |
			    ((uint32_t)(uint8_t)src[i + 1u] & 0x3fu);
			i += 2u;
		} else if ((b0 & 0xf0u) == 0xe0u && i + 2u < src_len) {
			cp = ((uint32_t)(b0 & 0x0fu) << 12) |
			    (((uint32_t)(uint8_t)src[i + 1u] & 0x3fu) << 6) |
			    ((uint32_t)(uint8_t)src[i + 2u] & 0x3fu);
			i += 3u;
		} else if ((b0 & 0xf8u) == 0xf0u && i + 3u < src_len) {
			cp = ((uint32_t)(b0 & 0x07u) << 18) |
			    (((uint32_t)(uint8_t)src[i + 1u] & 0x3fu) << 12) |
			    (((uint32_t)(uint8_t)src[i + 2u] & 0x3fu) << 6) |
			    ((uint32_t)(uint8_t)src[i + 3u] & 0x3fu);
			i += 4u;
		} else {
			return 0u;
		}
		for (size_t j = start + 1u; j < i; j++)
			if (((uint8_t)src[j] & 0xc0u) != 0x80u) return 0u;
		if ((i - start == 2u && cp < 0x80u) || (i - start == 3u && cp < 0x800u) ||
		    (i - start == 4u && cp < 0x10000u) || (cp >= 0xd800u && cp <= 0xdfffu) ||
		    cp > 0x10ffffu || (cp > 0xffffu && out + 1u >= dst_cap) ||
		    cp < 32u || cp == 0xffffu || cp == '/' || cp == '\\' || cp == ':' ||
		    cp == '"' || cp == '*' || cp == '?' || cp == '<' || cp == '>' || cp == '|') return 0u;
		if (cp <= 0xffffu) {
			dst[out++] = (uint16_t)cp;
		} else if (cp <= 0x10ffffu && out + 1u < dst_cap) {
			cp -= 0x10000u;
			dst[out++] = (uint16_t)(0xd800u | (cp >> 10));
			dst[out++] = (uint16_t)(0xdc00u | (cp & 0x3ffu));
		}
	}
	if (i != src_len || (out && (dst[out - 1u] == '.' || dst[out - 1u] == ' '))) return 0u;
	return out;
}

static size_t
utf16_to_utf8(const uint16_t *src, size_t src_len, char *dst, size_t dst_cap)
{
	if (dst_cap == 0u) {
		return 0u;
	}
	if (src_len > FAT_MAX_NAME_UTF8) return 0u;
	size_t i = 0u, out = 0u;
	while (i < src_len && src[i] != 0u) {
		uint32_t cp = src[i++];
		if (cp >= 0xd800u && cp <= 0xdbffu && i < src_len &&
		    src[i] >= 0xdc00u && src[i] <= 0xdfffu) {
			cp = 0x10000u + (((cp - 0xd800u) << 10) | (src[i++] - 0xdc00u));
		}
		if (cp < 0x80u) {
			if (out + 1u >= dst_cap) break;
			dst[out++] = (char)cp;
		} else if (cp < 0x800u) {
			if (out + 2u >= dst_cap) break;
			dst[out++] = (char)(0xc0u | (cp >> 6));
			dst[out++] = (char)(0x80u | (cp & 0x3fu));
		} else if (cp < 0x10000u) {
			if (out + 3u >= dst_cap) break;
			dst[out++] = (char)(0xe0u | (cp >> 12));
			dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
			dst[out++] = (char)(0x80u | (cp & 0x3fu));
		} else {
			if (out + 4u >= dst_cap) break;
			dst[out++] = (char)(0xf0u | (cp >> 18));
			dst[out++] = (char)(0x80u | ((cp >> 12) & 0x3fu));
			dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
			dst[out++] = (char)(0x80u | (cp & 0x3fu));
		}
	}
	dst[out] = '\0';
	return out;
}

static bool
utf16_ieq(const struct fat_vol *vol, const uint16_t *a, size_t alen, const uint16_t *b, size_t blen)
{
	if (alen != blen) {
		return false;
	}
	for (size_t i = 0u; i < alen; i++) {
		if (vol->upcase ? vol->upcase[a[i]] != vol->upcase[b[i]] :
		    utf16_upcase(a[i]) != utf16_upcase(b[i])) {
			return false;
		}
	}
	return true;
}

static bool
is_leap_year(int y)
{
	return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int64_t
dos_to_unix(uint16_t date, uint16_t time_val)
{
	static const uint16_t mdays[12] = {
		0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
	};
	int year = 1980 + (int)((date >> 9) & 0x7fu);
	int month = (int)((date >> 5) & 0x0fu);
	int day = (int)(date & 0x1fu);
	if (month < 1 || month > 12 || day < 1 || day > 31) {
		return FAT_EPOCH_OFFSET;
	}
	int64_t days = 0;
	for (int y = 1970; y < year; y++) {
		days += is_leap_year(y) ? 366 : 365;
	}
	days += mdays[month - 1] + (day - 1);
	if (month > 2 && is_leap_year(year)) {
		days += 1;
	}
	int hour = (int)((time_val >> 11) & 0x1fu);
	int min = (int)((time_val >> 5) & 0x3fu);
	int sec = (int)((time_val & 0x1fu) * 2u);
	return days * 86400LL + (int64_t)hour * 3600LL + (int64_t)min * 60LL + (int64_t)sec;
}

static void
unix_to_dos(int64_t sec, uint16_t *out_date, uint16_t *out_time)
{
	static const int dim[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (sec > 4354819199LL) sec = 4354819199LL;
	if (sec < FAT_EPOCH_OFFSET) {
		sec = FAT_EPOCH_OFFSET;
	}
	int64_t days = sec / 86400LL;
	int64_t rem = sec % 86400LL;
	int year = 1970;
	while (true) {
		int ydays = is_leap_year(year) ? 366 : 365;
		if (days < ydays || year >= 2107) {
			break;
		}
		days -= ydays;
		year++;
	}
	int month = 0;
	while (month < 11) {
		int md = dim[month] + (month == 1 && is_leap_year(year) ? 1 : 0);
		if (days < md) {
			break;
		}
		days -= md;
		month++;
	}
	int day = (int)days + 1;
	int hour = (int)(rem / 3600LL);
	int min = (int)((rem % 3600LL) / 60LL);
	int s = (int)(rem % 60LL);
	if (out_date != NULL) {
		*out_date = (uint16_t)(((year - 1980) << 9) | ((month + 1) << 5) | day);
	}
	if (out_time != NULL) {
		*out_time = (uint16_t)((hour << 11) | (min << 5) | (s / 2));
	}
}

static uint64_t
make_ino(uint32_t parent_cluster, uint32_t entry_index)
{
	if (parent_cluster == 0u) {
		return (1ULL << 56) | (uint64_t)entry_index;
	}
	return ((uint64_t)parent_cluster << 24) | (uint64_t)(entry_index & 0xffffffu);
}

static uint64_t
cluster_to_offset(const struct fat_vol *vol, uint32_t cluster)
{
	return vol->data_offset + (uint64_t)(cluster - 2u) * (uint64_t)vol->cluster_size;
}

static bool
valid_cluster(const struct fat_vol *vol, uint32_t c)
{
	return c >= 2u && (c - 2u) < vol->cluster_count;
}

static int
device_io(struct fat_vol *vol, bool write, uint64_t off, void *buf, size_t len)
{
	if (vol->io_error) return vol->io_error;
	vol->cache_off = UINT64_MAX;
	if (write) {
		vol->root_cache_entries = 0;
		vol->root_cache_eof = false;
		if (off >= vol->fat_offset && off < vol->fat_offset + vol->fat_size * vol->num_fats)
			vol->cursor_first = 0;
	}
	vol->io_error = write ? vol->io.write(vol->io.ctx, off, buf, len) :
	    vol->io.read(vol->io.ctx, off, buf, len);
	return vol->io_error;
}

static int
vol_read_bytes(struct fat_vol *vol, uint64_t off, void *buf, size_t len)
{
	if (len == 0u) {
		return 0;
	}
	uint32_t bps = vol->bytes_per_sector;
	uint64_t vol_bytes = vol->total_sectors * (uint64_t)bps;
	if (off > vol_bytes || len > vol_bytes - off) {
		return EIO;
	}
	if ((off % bps) == 0u && (len % bps) == 0u) {
		return device_io(vol, false, off, buf, len);
	}
	uint8_t *sec = vol->sector;
	uint8_t *dst = (uint8_t *)buf;
	while (len > 0u) {
		uint64_t s_off = (off / bps) * bps;
		uint32_t in_sec = (uint32_t)(off - s_off);
		size_t take = bps - in_sec;
		if (take > len) {
			take = len;
		}
		if (!vol->scanning || vol->io_error || vol->cache_off != s_off) {
			int err = device_io(vol, false, s_off, sec, bps);
			if (err != 0) return err;
			vol->cache_off = s_off;
		}
		memcpy(dst, sec + in_sec, take);
		dst += take;
		off += take;
		len -= take;
	}
	return 0;
}

static int
flush_device(struct fat_vol *vol)
{
	if (!vol->io_error && vol->io.sync) vol->io_error = vol->io.sync(vol->io.ctx);
	return vol->io_error;
}

static int set_dirty(struct fat_vol *, bool);

static int
vol_write_bytes(struct fat_vol *vol, uint64_t off, const void *buf, size_t len)
{
	if (vol->read_only) {
		return EROFS;
	}
	if (len == 0u) {
		return 0;
	}
	uint32_t bps = vol->bytes_per_sector;
	uint64_t vol_bytes = vol->total_sectors * (uint64_t)bps;
	if (off > vol_bytes || len > vol_bytes - off) {
		return EIO;
	}
	if (!vol->dirty) {
		vol->dirty = true;
		int err = set_dirty(vol, true);
		if (err) return err;
		if (vol->kind != FAT_KIND_FAT12 && flush_device(vol)) return vol->io_error;
	}
	if ((off % bps) == 0u && (len % bps) == 0u) {
		return device_io(vol, true, off, (void *)buf, len);
	}
	uint8_t *sec = vol->sector;
	const uint8_t *src = (const uint8_t *)buf;
	while (len > 0u) {
		uint64_t s_off = (off / bps) * bps;
		uint32_t in_sec = (uint32_t)(off - s_off);
		size_t take = bps - in_sec;
		if (take > len) {
			take = len;
		}
		if (in_sec != 0u || take != bps) {
			int err = device_io(vol, false, s_off, sec, bps);
			if (err != 0) {
				return err;
			}
		}
		memcpy(sec + in_sec, src, take);
		int err = device_io(vol, true, s_off, sec, bps);
		if (err != 0) {
			return err;
		}
		src += take;
		off += take;
		len -= take;
	}
	return 0;
}

static int
set_dirty(struct fat_vol *vol, bool dirty)
{
	if (vol->kind == FAT_KIND_FAT12) return 0;
	for (uint32_t f = 0; f < vol->num_fats; f++) {
		uint64_t off = vol->fat_offset + f * vol->fat_size;
		uint8_t mask = vol->kind == FAT_KIND_FAT16 ? 0x80 : 0x08;
		off += vol->kind == FAT_KIND_FAT16 ? 3 : 7;
		bool set = !dirty;
		if (vol->kind == FAT_KIND_EXFAT) {
			off = 106;
			mask = 2;
			set = dirty;
		}
		uint8_t flags;
		int err = vol_read_bytes(vol, off, &flags, 1);
		if (err) return err;
		flags = set ? flags | mask : flags & ~mask;
		err = vol_write_bytes(vol, off, &flags, 1);
		if (err) return err;
	}
	return 0;
}

static int
vol_zero_cluster(struct fat_vol *vol, uint32_t cluster)
{
	if (!valid_cluster(vol, cluster)) {
		return EIO;
	}
	static const uint8_t zeros[4096];
	uint64_t off = cluster_to_offset(vol, cluster);
	uint32_t rem = vol->cluster_size;
	while (rem > 0u) {
		size_t chunk = rem > sizeof(zeros) ? sizeof(zeros) : rem;
		int err = vol_write_bytes(vol, off, zeros, chunk);
		if (err != 0) {
			return err;
		}
		off += chunk;
		rem -= (uint32_t)chunk;
	}
	return 0;
}

static uint32_t
fat_eof_val(const struct fat_vol *vol)
{
	switch (vol->kind) {
	case FAT_KIND_FAT12: return 0x0fffu;
	case FAT_KIND_FAT16: return 0xffffu;
	case FAT_KIND_FAT32: return 0x0fffffffu;
	case FAT_KIND_EXFAT: return 0xffffffffu;
	default: return 0xffffffffu;
	}
}

static bool
fat_is_eof(const struct fat_vol *vol, uint32_t val)
{
	switch (vol->kind) {
	case FAT_KIND_FAT12: return val >= 0x0ff8u;
	case FAT_KIND_FAT16: return val >= 0xfff8u;
	case FAT_KIND_FAT32: return (val & 0x0fffffffu) >= 0x0ffffff8u;
	case FAT_KIND_EXFAT: return val == 0xffffffffu;
	default: return true;
	}
}

#define FAT_SCAN_READ_SIZE 65536u

static int
read_fat_entry(struct fat_vol *vol, uint64_t off, void *raw, size_t len)
{
	if (!vol->scan_fat || off < vol->fat_offset ||
	    off - vol->fat_offset > vol->fat_size || len > vol->fat_size - (off - vol->fat_offset))
		return vol_read_bytes(vol, off, raw, len);
	uint64_t pos = off - vol->fat_offset;
	uint64_t base = pos / FAT_SCAN_READ_SIZE * FAT_SCAN_READ_SIZE;
	if (len > FAT_SCAN_READ_SIZE - (pos - base))
		return vol_read_bytes(vol, off, raw, len);
	if (vol->scan_fat_off != base) {
		size_t n = vol->fat_size - base < FAT_SCAN_READ_SIZE ?
		    (size_t)(vol->fat_size - base) : FAT_SCAN_READ_SIZE;
		int err = vol_read_bytes(vol, vol->fat_offset + base, vol->scan_fat, n);
		if (err) return err;
		vol->scan_fat_off = base;
	}
	memcpy(raw, vol->scan_fat + (pos - base), len);
	return 0;
}

static int
fat_get_entry(struct fat_vol *vol, uint32_t cluster, uint32_t *out)
{
	if (!valid_cluster(vol, cluster)) {
		return EIO;
	}
	uint8_t raw[4];
	int err;
	switch (vol->kind) {
	case FAT_KIND_FAT12: {
		uint64_t off = vol->fat_offset + (uint64_t)cluster + (uint64_t)(cluster / 2u);
		err = read_fat_entry(vol, off, raw, 2u);
		if (err != 0) return err;
		uint16_t v = le16(raw);
		*out = (cluster & 1u) ? (uint32_t)(v >> 4) : (uint32_t)(v & 0x0fffu);
		return 0;
	}
	case FAT_KIND_FAT16: {
		uint64_t off = vol->fat_offset + (uint64_t)cluster * 2u;
		err = read_fat_entry(vol, off, raw, 2u);
		if (err != 0) return err;
		*out = le16(raw);
		return 0;
	}
	case FAT_KIND_FAT32: {
		uint64_t off = vol->fat_offset + (uint64_t)cluster * 4u;
		err = read_fat_entry(vol, off, raw, 4u);
		if (err != 0) return err;
		*out = le32(raw) & 0x0fffffffu;
		return 0;
	}
	case FAT_KIND_EXFAT: {
		uint64_t off = vol->fat_offset + (uint64_t)cluster * 4u;
		err = read_fat_entry(vol, off, raw, 4u);
		if (err != 0) return err;
		*out = le32(raw);
		return 0;
	}
	default:
		return EINVAL;
	}
}

static int
fat_set_entry(struct fat_vol *vol, uint32_t cluster, uint32_t val)
{
	if (!valid_cluster(vol, cluster)) {
		return EIO;
	}
	uint32_t nfats = vol->num_fats == 0u ? 1u : vol->num_fats;
	for (uint32_t f = 0u; f < nfats; f++) {
		uint64_t base = vol->fat_offset + (uint64_t)f * vol->fat_size;
		uint8_t raw[4];
		int err;
		switch (vol->kind) {
		case FAT_KIND_FAT12: {
			uint64_t off = base + (uint64_t)cluster + (uint64_t)(cluster / 2u);
			err = vol_read_bytes(vol, off, raw, 2u);
			if (err != 0) return err;
			uint16_t cur = le16(raw);
			if (cluster & 1u) {
				cur = (uint16_t)((cur & 0x000fu) | ((val & 0x0fffu) << 4));
			} else {
				cur = (uint16_t)((cur & 0xf000u) | (val & 0x0fffu));
			}
			put_le16(raw, cur);
			err = vol_write_bytes(vol, off, raw, 2u);
			if (err != 0) return err;
			break;
		}
		case FAT_KIND_FAT16: {
			uint64_t off = base + (uint64_t)cluster * 2u;
			put_le16(raw, (uint16_t)(val & 0xffffu));
			err = vol_write_bytes(vol, off, raw, 2u);
			if (err != 0) return err;
			break;
		}
		case FAT_KIND_FAT32: {
			uint64_t off = base + (uint64_t)cluster * 4u;
			err = vol_read_bytes(vol, off, raw, 4u);
			if (err != 0) return err;
			uint32_t cur = le32(raw);
			put_le32(raw, (cur & 0xf0000000u) | (val & 0x0fffffffu));
			err = vol_write_bytes(vol, off, raw, 4u);
			if (err != 0) return err;
			break;
		}
		case FAT_KIND_EXFAT: {
			uint64_t off = base + (uint64_t)cluster * 4u;
			put_le32(raw, val);
			err = vol_write_bytes(vol, off, raw, 4u);
			if (err != 0) return err;
			break;
		}
		default:
			return EINVAL;
		}
	}
	return 0;
}

static bool
exfat_bitmap_get(const struct fat_vol *vol, uint32_t cluster)
{
	if (vol->bitmap == NULL || !valid_cluster(vol, cluster)) {
		return true;
	}
	uint32_t idx = cluster - 2u;
	uint32_t byte_i = idx >> 3;
	if (byte_i >= vol->bitmap_len) {
		return true;
	}
	return (vol->bitmap[byte_i] & (1u << (idx & 7u))) != 0u;
}

static int
exfat_bitmap_set(struct fat_vol *vol, uint32_t cluster, bool used)
{
	if (vol->bitmap == NULL || !valid_cluster(vol, cluster)) {
		return EIO;
	}
	uint32_t idx = cluster - 2u;
	uint32_t byte_i = idx >> 3;
	if (byte_i >= vol->bitmap_len) {
		return EIO;
	}
	uint8_t mask = (uint8_t)(1u << (idx & 7u));
	bool was_used = (vol->bitmap[byte_i] & mask) != 0u;
	if (was_used == used) {
		return 0;
	}
	uint8_t value = used ? vol->bitmap[byte_i] | mask : vol->bitmap[byte_i] & ~mask;
	uint32_t cur = vol->bitmap_cluster;
	for (uint32_t step = 0; step < byte_i / vol->cluster_size; step++) {
		int err = fat_get_entry(vol, cur, &cur);
		if (err) return err;
		if (!valid_cluster(vol, cur)) return EIO;
	}
	uint64_t off = cluster_to_offset(vol, cur) + byte_i % vol->cluster_size;
	int err = vol_write_bytes(vol, off, &value, 1u);
	if (err) return err;
	vol->bitmap[byte_i] = value;
	if (used) vol->free_clusters--;
	else vol->free_clusters++;
	return 0;
}

static int
fat32_update_fsinfo(struct fat_vol *vol)
{
	if (!vol->fsinfo_sector) return 0;
	uint8_t sec[512];
	uint64_t off = (uint64_t)vol->fsinfo_sector * vol->bytes_per_sector;
	int err = vol_read_bytes(vol, off, sec, sizeof(sec));
	if (err) return err;
	if (le32(sec) != 0x41615252u || le32(sec + 484u) != 0x61417272u ||
	    le32(sec + 508u) != 0xaa550000u) return 0;
	put_le32(sec + 488u, vol->free_clusters);
	put_le32(sec + 492u, vol->next_free);
	return vol_write_bytes(vol, off, sec, sizeof(sec));
}

static int
fat_alloc_cluster(struct fat_vol *vol, uint32_t hint, bool write_fat_eof, uint32_t *out)
{
	if (vol->read_only) {
		return EROFS;
	}
	uint32_t start = valid_cluster(vol, hint) ? hint : vol->next_free;
	if (!valid_cluster(vol, start)) {
		start = 2u;
	}
	for (uint32_t i = 0u; i < vol->cluster_count; i++) {
		uint32_t c = 2u + ((start - 2u + i) % vol->cluster_count);
		if (vol->kind == FAT_KIND_EXFAT) {
			if (!exfat_bitmap_get(vol, c)) {
				int err = exfat_bitmap_set(vol, c, true);
				if (err != 0) return err;
				if (write_fat_eof) {
					err = fat_set_entry(vol, c, fat_eof_val(vol));
					if (err != 0) return err;
				}
				vol->next_free = (c - 2u + 1u < vol->cluster_count) ? c + 1u : 2u;
				*out = c;
				return 0;
			}
		} else {
			uint32_t v = 0u;
			int err = fat_get_entry(vol, c, &v);
			if (err != 0) return err;
			if (v == 0u) {
				err = fat_set_entry(vol, c, fat_eof_val(vol));
				if (err != 0) return err;
				if (vol->free_clusters > 0u) vol->free_clusters--;
				vol->next_free = (c - 2u + 1u < vol->cluster_count) ? c + 1u : 2u;
				err = fat32_update_fsinfo(vol);
				if (err) return err;
				*out = c;
				return 0;
			}
		}
	}
	return ENOSPC;
}

static int
fat_free_chain(struct fat_vol *vol, uint32_t first_cluster, bool no_fat_chain, uint32_t count_hint)
{
	if (first_cluster == 0u) {
		return 0;
	}
	if (flush_device(vol)) return vol->io_error;
	if (vol->kind == FAT_KIND_EXFAT && no_fat_chain) {
		if (!valid_cluster(vol, first_cluster) ||
		    count_hint > vol->cluster_count + 2u - first_cluster) return EIO;
		for (uint32_t i = 0u; i < count_hint; i++) {
			uint32_t c = first_cluster + i;
			if (!exfat_bitmap_get(vol, c)) return EIO;
			int err = exfat_bitmap_set(vol, c, false);
			if (err != 0) return err;
		}
		return 0;
	}
	uint32_t cur = first_cluster;
	if (!count_hint || count_hint > vol->cluster_count) return EIO;
	for (uint32_t step = 0u; step < count_hint; step++) {
		uint32_t nxt = 0u;
		int err = fat_get_entry(vol, cur, &nxt);
		if (err != 0) return err;
		if (step + 1 == count_hint ? !fat_is_eof(vol, nxt) : !valid_cluster(vol, nxt)) return EIO;
		if (vol->kind == FAT_KIND_EXFAT) {
			err = exfat_bitmap_set(vol, cur, false);
			if (err != 0) return err;
			err = fat_set_entry(vol, cur, 0u);
			if (err) return err;
		} else {
			err = fat_set_entry(vol, cur, 0u);
			if (err != 0) return err;
			if (vol->free_clusters < vol->cluster_count) vol->free_clusters++;
		}
		cur = nxt;
	}
	if (vol->kind == FAT_KIND_FAT32) {
		return fat32_update_fsinfo(vol);
	}
	return 0;
}

static int
exfat_materialize_chain(struct fat_vol *vol, uint32_t first_cluster, uint32_t num_clusters)
{
	for (uint32_t i = 0u; i < num_clusters; i++) {
		uint32_t c = first_cluster + i;
		uint32_t nxt = (i + 1u < num_clusters) ? (c + 1u) : fat_eof_val(vol);
		int err = fat_set_entry(vol, c, nxt);
		if (err != 0) return err;
	}
	return 0;
}

static int
chain_cluster_at(struct fat_vol *vol, uint32_t first_cluster, bool no_fat_chain,
    uint32_t index, uint32_t *out)
{
	if (!valid_cluster(vol, first_cluster)) {
		return EIO;
	}
	if (vol->kind == FAT_KIND_EXFAT && no_fat_chain) {
		if (index > vol->cluster_count + 1u - first_cluster) return EIO;
		uint32_t c = first_cluster + index;
		if (!valid_cluster(vol, c)) {
			return EIO;
		}
		*out = c;
		return 0;
	}
	uint32_t cur = first_cluster;
	uint32_t limit = vol->cluster_count;
	uint32_t start = 0;
	if (vol->cursor_first == first_cluster && vol->cursor_index <= index) {
		start = vol->cursor_index;
		cur = vol->cursor_cluster;
	}
	for (uint32_t i = start; i < index; i++) {
		if (i >= limit) {
			return EIO;
		}
		uint32_t nxt = 0u;
		int err = fat_get_entry(vol, cur, &nxt);
		if (err != 0) return err;
		if (fat_is_eof(vol, nxt)) return ENOENT;
		if (!valid_cluster(vol, nxt) || nxt == first_cluster || nxt == cur) return EIO;
		cur = nxt;
	}
	vol->cursor_first = first_cluster;
	vol->cursor_index = index;
	vol->cursor_cluster = cur;
	*out = cur;
	return 0;
}

static int
chain_count(struct fat_vol *vol, uint32_t first_cluster, bool no_fat_chain,
    uint64_t byte_size, uint32_t *out_count, uint32_t *out_last)
{
	if (byte_size > (uint64_t)vol->cluster_count * vol->cluster_size) return EIO;
	if (first_cluster && !valid_cluster(vol, first_cluster)) return EIO;
	if (first_cluster == 0u) {
		if (byte_size) return EIO;
		*out_count = 0u;
		if (out_last != NULL) *out_last = 0u;
		return 0;
	}
	if (vol->kind == FAT_KIND_EXFAT && no_fat_chain) {
		uint32_t n = (uint32_t)((byte_size + vol->cluster_size - 1u) / vol->cluster_size);
		if (!n || n > vol->cluster_count + 2u - first_cluster) return EIO;
		for (uint32_t i = 0; i < n; i++)
			if (!exfat_bitmap_get(vol, first_cluster + i)) return EIO;
		*out_count = n;
		if (out_last != NULL) *out_last = first_cluster + n - 1u;
		return 0;
	}
	uint32_t cur = first_cluster;
	uint32_t cnt = 0u;
	uint32_t last = first_cluster;
	uint32_t anchor = cur;
	for (;;) {
		if (!valid_cluster(vol, cur) || cnt >= vol->cluster_count ||
		    (vol->kind == FAT_KIND_EXFAT && !exfat_bitmap_get(vol, cur))) return EIO;
		last = cur;
		cnt++;
		int err = fat_get_entry(vol, cur, &cur);
		if (err) return err;
		if (fat_is_eof(vol, cur)) break;
		if (cur == anchor) return EIO;
		if (is_pow2_u32(cnt)) anchor = cur;
	}
	if ((uint64_t)cnt * vol->cluster_size < byte_size) return EIO;
	*out_count = cnt;
	if (out_last != NULL) *out_last = last;
	return 0;
}

static int
chain_append(struct fat_vol *vol, uint32_t *first_cluster, uint8_t *exfat_flags,
    uint32_t cnt, uint32_t *tail)
{
	bool nfc = vol->kind == FAT_KIND_EXFAT &&
	    ((*exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u);
	if (*first_cluster == 0u) {
		uint32_t c = 0u;
		bool write_eof = !(vol->kind == FAT_KIND_EXFAT);
		int err = fat_alloc_cluster(vol, vol->next_free, write_eof, &c);
		if (err != 0) return err;
		err = vol_zero_cluster(vol, c);
		if (err) return err;
		*first_cluster = c;
		if (vol->kind == FAT_KIND_EXFAT) {
			*exfat_flags = EXFAT_FLAG_ALLOC_POSS | EXFAT_FLAG_NO_FAT_CHAIN;
		}
		*tail = c;
		return 0;
	}
	uint32_t last = *tail;
	int err;

	if (vol->kind == FAT_KIND_EXFAT && nfc) {
		uint32_t next_contig = last + 1u;
		if (valid_cluster(vol, next_contig) && !exfat_bitmap_get(vol, next_contig)) {
			err = exfat_bitmap_set(vol, next_contig, true);
			if (err != 0) return err;
			err = vol_zero_cluster(vol, next_contig);
			if (err) return err;
			*tail = next_contig;
			return 0;
		}
		err = exfat_materialize_chain(vol, *first_cluster, cnt);
		if (err != 0) return err;
		*exfat_flags = EXFAT_FLAG_ALLOC_POSS;
	}

	uint32_t c = 0u;
	err = fat_alloc_cluster(vol, last + 1u, true, &c);
	if (err != 0) return err;
	err = vol_zero_cluster(vol, c);
	if (err) return err;
	err = fat_set_entry(vol, last, c);
	if (err != 0) return err;
	*tail = c;
	return 0;
}

static bool
is_fixed_root(const struct fat_vol *vol, const struct fat_node_info *dir)
{
	return dir->is_root && (vol->kind == FAT_KIND_FAT12 || vol->kind == FAT_KIND_FAT16);
}

static int
dir_entry_offset(struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t entry_index, uint64_t *out_off)
{
	uint64_t byte_off = (uint64_t)entry_index * FAT_DIRENT_SIZE;
	if (is_fixed_root(vol, dir)) {
		if (byte_off + FAT_DIRENT_SIZE > vol->root_dir_bytes) {
			return ENOENT;
		}
		*out_off = vol->root_dir_offset + byte_off;
		return 0;
	}
	uint32_t c_idx = (uint32_t)(byte_off / vol->cluster_size);
	uint32_t c_off = (uint32_t)(byte_off % vol->cluster_size);
	if (vol->kind == FAT_KIND_EXFAT && !dir->is_root && byte_off >= dir->size) return ENOENT;
	bool nfc = (dir->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u;
	uint32_t c = 0u;
	int err = chain_cluster_at(vol, dir->first_cluster, nfc, c_idx, &c);
	if (err != 0) return err;
	*out_off = cluster_to_offset(vol, c) + c_off;
	return 0;
}

static int
dir_read_entry(struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t entry_index, uint8_t out[FAT_DIRENT_SIZE])
{
	if (vol->io_error) return vol->io_error;
	bool cache = dir->is_root && vol->root_cache;
	if (cache && vol->root_cache_eof && entry_index >= vol->root_cache_entries)
		return ENOENT;
	if (cache && entry_index < vol->root_cache_entries) {
		memcpy(out, vol->root_cache + entry_index * FAT_DIRENT_SIZE, FAT_DIRENT_SIZE);
		return 0;
	}
	uint64_t off = 0u;
	int err = dir_entry_offset(vol, dir, entry_index, &off);
	if (err == ENOENT && cache && entry_index == vol->root_cache_entries)
		vol->root_cache_eof = true;
	if (err != 0) return err;
	err = vol_read_bytes(vol, off, out, FAT_DIRENT_SIZE);
	if (!err && cache && entry_index == vol->root_cache_entries &&
	    entry_index < FAT_ROOT_CACHE_SIZE / FAT_DIRENT_SIZE) {
		memcpy(vol->root_cache + entry_index * FAT_DIRENT_SIZE, out, FAT_DIRENT_SIZE);
		vol->root_cache_entries++;
	}
	return err;
}

static int
dir_write_entry(struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t entry_index, const uint8_t in[FAT_DIRENT_SIZE])
{
	uint64_t off = 0u;
	int err = dir_entry_offset(vol, dir, entry_index, &off);
	if (err != 0) return err;
	return vol_write_bytes(vol, off, in, FAT_DIRENT_SIZE);
}

static uint8_t
msdos_short_checksum(const uint8_t shortname[11])
{
	uint8_t sum = 0u;
	for (unsigned i = 0u; i < 11u; i++) {
		sum = (uint8_t)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + shortname[i]);
	}
	return sum;
}

static size_t
msdos_decode_short_name(const uint8_t sname[11], uint8_t ntres, uint16_t *out)
{
	size_t base_len = 8u;
	while (base_len > 0u && sname[base_len - 1u] == ' ') base_len--;
	size_t ext_len = 3u;
	while (ext_len > 0u && sname[8u + ext_len - 1u] == ' ') ext_len--;

	size_t pos = 0u;
	bool lower_base = (ntres & 0x08u) != 0u;
	bool lower_ext = (ntres & 0x10u) != 0u;
	for (size_t i = 0u; i < base_len; i++) {
		uint8_t c = sname[i];
		if (i == 0u && c == 0x05u) c = 0xe5u;
		if (lower_base && c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
		out[pos++] = c;
	}
	if (ext_len > 0u) {
		out[pos++] = '.';
		for (size_t i = 0u; i < ext_len; i++) {
			uint8_t c = sname[8u + i];
			if (lower_ext && c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
			out[pos++] = c;
		}
	}
	return pos;
}

static void
msdos_extract_lfn_chunk(const uint8_t ent[32], uint16_t chunk[13])
{
	for (unsigned i = 0u; i < 5u; i++) chunk[i] = le16(ent + 1u + i * 2u);
	for (unsigned i = 0u; i < 6u; i++) chunk[5u + i] = le16(ent + 14u + i * 2u);
	for (unsigned i = 0u; i < 2u; i++) chunk[11u + i] = le16(ent + 28u + i * 2u);
}

static void
msdos_write_lfn_chunk(uint8_t ent[32], uint8_t seq, uint8_t csum, const uint16_t *chars, size_t total_len)
{
	memset(ent, 0, 32u);
	ent[0] = seq;
	ent[11] = FAT_ATTR_LFN;
	ent[12] = 0u;
	ent[13] = csum;
	ent[26] = 0u;
	ent[27] = 0u;
	uint32_t base = (uint32_t)((seq & 0x1fu) - 1u) * 13u;
	for (unsigned i = 0u; i < 13u; i++) {
		uint16_t ch;
		if (base + i < total_len) {
			ch = chars[base + i];
		} else if (base + i == total_len) {
			ch = 0x0000u;
		} else {
			ch = 0xffffu;
		}
		if (i < 5u) put_le16(ent + 1u + i * 2u, ch);
		else if (i < 11u) put_le16(ent + 14u + (i - 5u) * 2u, ch);
		else put_le16(ent + 28u + (i - 11u) * 2u, ch);
	}
}

static bool
msdos_valid_sfn_char(uint16_t c)
{
	if (c >= 'A' && c <= 'Z') return true;
	if (c >= '0' && c <= '9') return true;
	switch (c) {
	case '$': case '%': case '\'': case '-': case '_': case '@':
	case '~': case '`': case '!': case '(': case ')': case '{':
	case '}': case '^': case '#': case '&':
		return true;
	default:
		return false;
	}
}

static bool
msdos_is_exact_83(const uint16_t *name, size_t len, uint8_t out_sfn[11], uint8_t *out_ntres)
{
	memset(out_sfn, ' ', 11u);
	*out_ntres = 0u;
	if (len == 0u || len > 12u || name[0] == '.' || name[len - 1u] == '.') {
		return false;
	}
	size_t dot = len;
	for (size_t i = 0u; i < len; i++) {
		if (name[i] == '.') {
			if (dot != len) return false;
			dot = i;
		}
	}
	size_t blen = dot;
	size_t elen = (dot < len) ? (len - dot - 1u) : 0u;
	if (blen == 0u || blen > 8u || elen > 3u) {
		return false;
	}
	bool has_up_b = false, has_lo_b = false;
	bool has_up_e = false, has_lo_e = false;
	for (size_t i = 0u; i < blen; i++) {
		uint16_t c = name[i];
		if (c >= 'a' && c <= 'z') {
			has_lo_b = true;
			c = (uint16_t)(c - 'a' + 'A');
		} else if (c >= 'A' && c <= 'Z') {
			has_up_b = true;
		}
		if (!msdos_valid_sfn_char(c)) return false;
		out_sfn[i] = (uint8_t)c;
	}
	for (size_t i = 0u; i < elen; i++) {
		uint16_t c = name[dot + 1u + i];
		if (c >= 'a' && c <= 'z') {
			has_lo_e = true;
			c = (uint16_t)(c - 'a' + 'A');
		} else if (c >= 'A' && c <= 'Z') {
			has_up_e = true;
		}
		if (!msdos_valid_sfn_char(c)) return false;
		out_sfn[8u + i] = (uint8_t)c;
	}
	if ((has_up_b && has_lo_b) || (has_up_e && has_lo_e)) {
		return false;
	}
	if (has_lo_b) *out_ntres |= 0x08u;
	if (has_lo_e) *out_ntres |= 0x10u;
	return true;
}

static void
msdos_make_sfn_candidate(const uint16_t *name, size_t len, uint32_t seq, uint8_t out_sfn[11])
{
	memset(out_sfn, ' ', 11u);
	size_t last_dot = len;
	for (size_t i = len; i > 0u; i--) {
		if (name[i - 1u] == '.') {
			last_dot = i - 1u;
			break;
		}
	}
	uint8_t base[8];
	size_t blen = 0u;
	for (size_t i = 0u; i < last_dot && blen < 8u; i++) {
		uint16_t c = utf16_upcase(name[i]);
		if (c == ' ' || c == '.') continue;
		base[blen++] = msdos_valid_sfn_char(c) ? (uint8_t)c : '_';
	}
	if (blen == 0u) {
		base[blen++] = '_';
	}
	size_t elen = 0u;
	if (last_dot < len) {
		for (size_t i = last_dot + 1u; i < len && elen < 3u; i++) {
			uint16_t c = utf16_upcase(name[i]);
			if (c == ' ' || c == '.') continue;
			out_sfn[8u + elen++] = msdos_valid_sfn_char(c) ? (uint8_t)c : '_';
		}
	}
	char tail[10];
	unsigned tlen = 0u;
	uint32_t n = seq;
	char digits[10];
	unsigned dlen = 0u;
	do {
		digits[dlen++] = (char)('0' + (n % 10u));
		n /= 10u;
	} while (n > 0u && dlen < 8u);
	tail[tlen++] = '~';
	for (unsigned i = 0u; i < dlen; i++) {
		tail[tlen++] = digits[dlen - 1u - i];
	}
	size_t keep = (tlen < 8u) ? (8u - tlen) : 0u;
	if (keep > blen) keep = blen;
	memcpy(out_sfn, base, keep);
	memcpy(out_sfn + keep, tail, tlen);
}

static int
msdos_parse_node(const struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t entry_idx, uint32_t lfn_start, uint32_t entry_cnt,
    const uint8_t ent[32], struct fat_node_info *out)
{
	memset(out, 0, sizeof(*out));
	uint32_t hi = (vol->kind == FAT_KIND_FAT32) ? (uint32_t)le16(ent + 20u) : 0u;
	uint32_t lo = (uint32_t)le16(ent + 26u);
	out->first_cluster = (hi << 16) | lo;
	out->size = le32(ent + 28u);
	out->valid_size = out->size;
	out->attr = ent[11];
	out->is_dir = (ent[11] & FAT_ATTR_DIRECTORY) != 0u;
	out->is_root = false;
	out->parent_cluster = is_fixed_root(vol, dir) ? 0u : dir->first_cluster;
	out->dir_entry_index = entry_idx;
	out->lfn_start_index = lfn_start;
	out->entry_count = entry_cnt;
	out->ino = make_ino(out->parent_cluster, entry_idx);
	out->ctime_sec = dos_to_unix(le16(ent + 16u), le16(ent + 14u));
	out->atime_sec = dos_to_unix(le16(ent + 18u), 0u);
	out->mtime_sec = dos_to_unix(le16(ent + 24u), le16(ent + 22u));
	return 0;
}

static int
msdos_scan_dir(struct fat_vol *vol, const struct fat_node_info *dir,
    const uint16_t *target_u16, size_t target_len,
    struct fat_node_info *found_out, fat_readdir_cb cb, void *cb_ctx,
    const uint8_t *check_sfn, bool *sfn_exists, uint32_t start)
{
	uint16_t lfn_buf[FAT_MAX_NAME_UTF16 + 13u];
	bool lfn_active = false;
	uint8_t lfn_csum = 0u;
	uint8_t lfn_expected_seq = 0u;
	uint32_t lfn_start = 0u;
	uint32_t lfn_entries = 0u;

	for (uint32_t idx = start; idx < FAT_MAX_DIR_ENTRIES; idx++) {
		uint8_t ent[FAT_DIRENT_SIZE];
		int err = dir_read_entry(vol, dir, idx, ent);
		if (err == ENOENT) {
			break;
		}
		if (err != 0) {
			return err;
		}
		if (!dir->is_root && idx < 2u) {
			uint32_t cluster = le16(ent + 26);
			if (vol->kind == FAT_KIND_FAT32) cluster |= (uint32_t)le16(ent + 20) << 16;
			uint32_t parent = dir->parent_cluster == vol->root_cluster ? 0 : dir->parent_cluster;
			if (memcmp(ent, idx ? "..         " : ".          ", 11) ||
			    !(ent[11] & FAT_ATTR_DIRECTORY) || cluster != (idx ? parent : dir->first_cluster))
				return EIO;
			continue;
		}
		if (ent[0] == 0x00u) {
			break;
		}
		if (ent[0] == 0xe5u) {
			lfn_active = false;
			continue;
		}
		if (ent[11] == FAT_ATTR_LFN) {
			uint8_t seq = ent[0];
			uint8_t ord = seq & 0x1fu;
			if (ord == 0u || ord > 20u || (seq & 0xa0u) || ent[12] || le16(ent + 26u)) {
				lfn_active = false;
				continue;
			}
			if ((seq & 0x40u) != 0u) {
				memset(lfn_buf, 0, sizeof(lfn_buf));
				lfn_active = true;
				lfn_csum = ent[13];
				lfn_expected_seq = ord;
				lfn_start = idx;
				lfn_entries = ord;
			} else if (!lfn_active || ord != lfn_expected_seq || ent[13] != lfn_csum) {
				lfn_active = false;
				continue;
			}
			uint16_t chunk[13];
			msdos_extract_lfn_chunk(ent, chunk);
			uint32_t base = (uint32_t)(ord - 1u) * 13u;
			for (unsigned k = 0u; k < 13u && base + k < FAT_MAX_NAME_UTF16 + 13u; k++) {
				lfn_buf[base + k] = chunk[k];
			}
			lfn_expected_seq--;
			continue;
		}
		if ((ent[11] & FAT_ATTR_VOLUME_ID) != 0u) {
			if (!dir->is_root || (ent[11] & FAT_ATTR_DIRECTORY)) return EIO;
			if (dir->is_root && vol->volume_label[0] == '\0') {
				size_t llen = 11u;
				while (llen > 0u && ent[llen - 1u] == ' ') llen--;
				if (llen > 0u && llen < sizeof(vol->volume_label)) {
					memcpy(vol->volume_label, ent, llen);
					vol->volume_label[llen] = '\0';
				}
			}
			lfn_active = false;
			continue;
		}
		if (check_sfn != NULL && memcmp(ent, check_sfn, 11u) == 0) {
			if (sfn_exists != NULL) *sfn_exists = true;
			return 0;
		}
		if (ent[0] == '.') return EIO;

		uint16_t name_u16[FAT_MAX_NAME_UTF16 + 1u];
		size_t name_u16_len = 0u;
		uint32_t start_idx = idx;
		uint32_t total_ents = 1u;

		if (lfn_active && lfn_expected_seq == 0u &&
		    lfn_csum == msdos_short_checksum(ent)) {
			while (name_u16_len < FAT_MAX_NAME_UTF16 &&
			    lfn_buf[name_u16_len] != 0x0000u &&
			    lfn_buf[name_u16_len] != 0xffffu) {
				name_u16[name_u16_len] = lfn_buf[name_u16_len];
				name_u16_len++;
			}
			bool valid = name_u16_len > (lfn_entries - 1u) * 13u;
			for (size_t k = name_u16_len; k < lfn_entries * 13u; k++)
				if (lfn_buf[k] != (k == name_u16_len ? 0u : 0xffffu)) valid = false;
			if (valid) {
				start_idx = lfn_start;
				total_ents = lfn_entries + 1u;
			} else {
				name_u16_len = msdos_decode_short_name(ent, ent[12], name_u16);
			}
		} else {
			name_u16_len = msdos_decode_short_name(ent, ent[12], name_u16);
		}
		lfn_active = false;

		struct fat_node_info info;
		msdos_parse_node(vol, dir, idx, start_idx, total_ents, ent, &info);

		if (target_u16 != NULL) {
			if (utf16_ieq(vol, name_u16, name_u16_len, target_u16, target_len)) {
				if (found_out != NULL) *found_out = info;
				return 0;
			}
			uint16_t sfn_u16[13];
			size_t sfn_len = msdos_decode_short_name(ent, ent[12], sfn_u16);
			if (utf16_ieq(vol, sfn_u16, sfn_len, target_u16, target_len)) {
				if (found_out != NULL) *found_out = info;
				return 0;
			}
		} else if (cb != NULL) {
			char utf8[FAT_MAX_NAME_UTF8];
			size_t u8len = utf16_to_utf8(name_u16, name_u16_len, utf8, sizeof(utf8));
			err = cb(cb_ctx, utf8, u8len, &info);
			if (err != 0) return err;
		}
	}
	if (target_u16 != NULL) {
		return ENOENT;
	}
	return 0;
}

static uint16_t
exfat_entry_set_checksum(const uint8_t *entries, size_t count)
{
	uint16_t sum = 0u;
	size_t total = count * FAT_DIRENT_SIZE;
	for (size_t i = 0u; i < total; i++) {
		if (i == 2u || i == 3u) continue;
		sum = (uint16_t)(((sum & 1u) ? 0x8000u : 0u) + (sum >> 1) + entries[i]);
	}
	return sum;
}

static uint16_t
exfat_name_hash(const struct fat_vol *vol, const uint16_t *name, size_t len)
{
	uint16_t hash = 0u;
	for (size_t i = 0u; i < len; i++) {
		uint16_t uc = vol->upcase[name[i]];
		uint8_t lo = (uint8_t)(uc & 0xffu);
		uint8_t hi = (uint8_t)(uc >> 8);
		hash = (uint16_t)(((hash & 1u) ? 0x8000u : 0u) + (hash >> 1) + lo);
		hash = (uint16_t)(((hash & 1u) ? 0x8000u : 0u) + (hash >> 1) + hi);
	}
	return hash;
}

static int
exfat_scan_dir(struct fat_vol *vol, const struct fat_node_info *dir,
    const uint16_t *target_u16, size_t target_len,
    struct fat_node_info *found_out, fat_readdir_cb cb, void *cb_ctx, uint32_t start)
{
	for (uint32_t idx = start; idx < EXFAT_MAX_DIR_ENTRIES; ) {
		uint8_t ent[FAT_DIRENT_SIZE];
		int err = dir_read_entry(vol, dir, idx, ent);
		if (err == ENOENT) {
			break;
		}
		if (err != 0) {
			return err;
		}
		uint8_t type = ent[0];
		if (type == 0x00u) {
			break;
		}
		if (type == 0x81u && dir->is_root) {
			if (!vol->bitmap) {
				if (ent[1] || vol->bitmap_cluster || !valid_cluster(vol, le32(ent + 20u))) return EIO;
				vol->bitmap_cluster = le32(ent + 20u);
				vol->bitmap_len = le64(ent + 24u);
			}
			idx++;
			continue;
		}
		if (type == 0x82u && dir->is_root) {
			if (!vol->bitmap) {
				if (vol->upcase_cluster || !valid_cluster(vol, le32(ent + 20u)) ||
				    le64(ent + 24u) > 131072u || (ent[24] & 1u)) return EIO;
				vol->upcase_cluster = le32(ent + 20u);
				vol->upcase_len = le32(ent + 24u);
				vol->upcase_sum = le32(ent + 4u);
			}
			idx++;
			continue;
		}
		if (type == 0x83u && dir->is_root) {
			uint8_t chars = ent[1];
			if (chars > 11u) chars = 11u;
			uint16_t lbl[12];
			for (unsigned k = 0u; k < chars; k++) {
				lbl[k] = le16(ent + 2u + k * 2u);
			}
			utf16_to_utf8(lbl, chars, vol->volume_label, sizeof(vol->volume_label));
			idx++;
			continue;
		}
		if (!(type & 0x80u)) {
			idx++;
			continue;
		}
		if (type != 0x85u) return ENOTSUP;
		uint8_t sec_cnt = ent[1];
		if (sec_cnt < 2u || sec_cnt > 18u || idx + sec_cnt >= EXFAT_MAX_DIR_ENTRIES) return EIO;
		uint8_t set[19u * FAT_DIRENT_SIZE];
		memcpy(set, ent, FAT_DIRENT_SIZE);
		for (unsigned i = 1; i <= sec_cnt; i++) {
			uint8_t *part = set + i * FAT_DIRENT_SIZE;
			err = dir_read_entry(vol, dir, idx + i, part);
			if (err) return err == ENOENT ? EIO : err;
			if (part[0] != (i == 1 ? 0xc0u : 0xc1u)) return EIO;
		}
		if (exfat_entry_set_checksum(set, sec_cnt + 1u) != le16(ent + 2u)) return EIO;
		uint8_t *stream = set + FAT_DIRENT_SIZE;
		size_t got_chars = stream[3];
		if (!got_chars || 1u + (got_chars + 14u) / 15u != sec_cnt ||
		    (stream[1] != 1 && stream[1] != 3)) return EIO;
		uint16_t name_u16[FAT_MAX_NAME_UTF16];
		for (size_t i = 0; i < got_chars; i++) {
			name_u16[i] = le16(set + (2 + i / 15) * FAT_DIRENT_SIZE + 2 + i % 15 * 2);
			if (!name_u16[i] || name_u16[i] == '/' || name_u16[i] == 0xffff) return EIO;
		}
		if (vol->upcase && exfat_name_hash(vol, name_u16, got_chars) != le16(stream + 4u)) return EIO;

		struct fat_node_info info;
		memset(&info, 0, sizeof(info));
		uint16_t fattr = le16(ent + 4u);
		info.attr = (uint8_t)(fattr & 0xffu);
		info.is_dir = (fattr & FAT_ATTR_DIRECTORY) != 0u;
		info.is_root = false;
		info.exfat_flags = stream[1];
		info.first_cluster = le32(stream + 20u);
		info.valid_size = le64(stream + 8u);
		info.size = le64(stream + 24u);
		if (info.valid_size > info.size || info.size > (uint64_t)vol->cluster_count * vol->cluster_size ||
		    (info.size ? !valid_cluster(vol, info.first_cluster) : (info.first_cluster || stream[1] != 1)) ||
		    (info.is_dir && (!info.size || info.size % vol->cluster_size || info.size != info.valid_size))) return EIO;
		info.parent_cluster = dir->first_cluster;
		info.parent_exfat_flags = dir->exfat_flags;
		info.parent_size = dir->size;
		info.dir_entry_index = idx;
		info.lfn_start_index = idx;
		info.entry_count = 1u + (uint32_t)sec_cnt;
		info.ino = make_ino(dir->first_cluster, idx);
		info.ctime_sec = dos_to_unix(le16(ent + 10u), le16(ent + 8u));
		info.mtime_sec = dos_to_unix(le16(ent + 14u), le16(ent + 12u));
		info.atime_sec = dos_to_unix(le16(ent + 18u), le16(ent + 16u));

		idx += 1u + (uint32_t)sec_cnt;

		if (target_u16 != NULL) {
			if (utf16_ieq(vol, name_u16, got_chars, target_u16, target_len)) {
				if (found_out != NULL) *found_out = info;
				return 0;
			}
		} else if (cb != NULL) {
			char utf8[FAT_MAX_NAME_UTF8];
			size_t u8len = utf16_to_utf8(name_u16, got_chars, utf8, sizeof(utf8));
			err = cb(cb_ctx, utf8, u8len, &info);
			if (err != 0) return err;
		}
	}
	if (target_u16 != NULL) {
		return ENOENT;
	}
	return 0;
}

static int update_node_dirent(struct fat_vol *, const struct fat_node_info *);

static int
dir_find_free_slots(struct fat_vol *vol, struct fat_node_info *dir,
    uint32_t need, uint32_t *out_start)
{
	uint32_t run_start = 0u;
	uint32_t run_len = 0u;
	bool past_end = false;
	uint32_t limit = vol->kind == FAT_KIND_EXFAT ? EXFAT_MAX_DIR_ENTRIES : FAT_MAX_DIR_ENTRIES;
	for (uint32_t idx = 0u; idx < limit; idx++) {
		uint8_t ent[FAT_DIRENT_SIZE];
		int err = dir_read_entry(vol, dir, idx, ent);
		if (err == ENOENT) {
			if (is_fixed_root(vol, dir)) {
				return ENOSPC;
			}
			uint32_t count, last;
			err = chain_count(vol, dir->first_cluster,
			    (dir->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0,
			    (uint64_t)idx * FAT_DIRENT_SIZE, &count, &last);
			if (err) return err;
			if ((uint64_t)count * vol->cluster_size != (uint64_t)idx * FAT_DIRENT_SIZE) return EIO;
			err = chain_append(vol, &dir->first_cluster, &dir->exfat_flags, count, &last);
			if (err != 0) return err;
			if (vol->kind == FAT_KIND_EXFAT) {
				uint64_t new_dir_sz = ((uint64_t)idx * FAT_DIRENT_SIZE) + vol->cluster_size;
				if (new_dir_sz > dir->size) {
					dir->size = new_dir_sz;
					dir->valid_size = new_dir_sz;
					err = update_node_dirent(vol, dir);
					if (err) return err;
				}
			}
			ent[0] = 0;
		} else if (err) {
			return err;
		}
		if (!ent[0]) past_end = true;
		bool is_free = past_end ||
		    (vol->kind == FAT_KIND_EXFAT ? ((ent[0] & 0x80u) == 0u) : (ent[0] == 0xe5u));
		if (is_free) {
			if (run_len == 0u) run_start = idx;
			run_len++;
			if (run_len >= need) {
				if (past_end) {
					uint8_t end[FAT_DIRENT_SIZE] = {0};
					err = dir_write_entry(vol, dir, idx + 1u, end);
					if (err && err != ENOENT) return err;
				}
				*out_start = run_start;
				return 0;
			}
		} else {
			run_len = 0u;
		}
	}
	return ENOSPC;
}

static int
update_node_dirent(struct fat_vol *vol, const struct fat_node_info *node)
{
	if (node->is_root) {
		return 0;
	}
	struct fat_node_info parent;
	memset(&parent, 0, sizeof(parent));
	parent.is_dir = true;
	parent.is_root = (node->parent_cluster == 0u || node->parent_cluster == vol->root_cluster);
	parent.first_cluster = node->parent_cluster;
	parent.exfat_flags = node->parent_exfat_flags;
	parent.size = node->parent_size;

	if (vol->kind == FAT_KIND_EXFAT) {
		uint8_t set[19u * FAT_DIRENT_SIZE];
		uint32_t cnt = node->entry_count;
		if (cnt < 3u || cnt > 19u) return EIO;
		for (uint32_t i = 0u; i < cnt; i++) {
			int err = dir_read_entry(vol, &parent, node->dir_entry_index + i,
			    set + i * FAT_DIRENT_SIZE);
			if (err != 0) return err;
		}
		if (set[0] != 0x85 || set[1] != cnt - 1 || set[32] != 0xc0 ||
		    le16(set + 2) != exfat_entry_set_checksum(set, cnt)) return EIO;
		put_le16(set + 4, node->attr);
		uint16_t cd, ct;
		unix_to_dos(node->ctime_sec, &cd, &ct);
		put_le16(set + 8, ct);
		put_le16(set + 10, cd);
		uint16_t md = 0u, mt = 0u, ad = 0u, at = 0u;
		unix_to_dos(node->mtime_sec, &md, &mt);
		unix_to_dos(node->atime_sec, &ad, &at);
		put_le16(set + 12u, mt);
		put_le16(set + 14u, md);
		put_le16(set + 16u, at);
		put_le16(set + 18u, ad);
		uint8_t *stream = set + FAT_DIRENT_SIZE;
		stream[1] = node->exfat_flags;
		put_le64(stream + 8u, node->valid_size);
		put_le32(stream + 20u, node->first_cluster);
		put_le64(stream + 24u, node->size);
		uint16_t csum = exfat_entry_set_checksum(set, cnt);
		put_le16(set + 2u, csum);
		uint64_t offset;
		int error = dir_entry_offset(vol, &parent, node->dir_entry_index, &offset);
		if (error) return error;
		if (offset % vol->bytes_per_sector <= vol->bytes_per_sector - 64u)
			return vol_write_bytes(vol, offset, set, 64);
		for (uint32_t i = 2u; i-- > 0;) {
			int err = dir_write_entry(vol, &parent, node->dir_entry_index + i,
			    set + i * FAT_DIRENT_SIZE);
			if (err != 0) return err;
		}
		return 0;
	}

	uint8_t ent[FAT_DIRENT_SIZE];
	int err = dir_read_entry(vol, &parent, node->dir_entry_index, ent);
	if (err != 0) return err;
	if (!ent[0] || ent[0] == 0xe5 || (ent[11] & FAT_ATTR_VOLUME_ID)) return EIO;
	ent[11] = node->attr;
	uint16_t cd, ct;
	unix_to_dos(node->ctime_sec, &cd, &ct);
	put_le16(ent + 14, ct);
	put_le16(ent + 16, cd);
	uint16_t md = 0u, mt = 0u, ad = 0u;
	unix_to_dos(node->mtime_sec, &md, &mt);
	unix_to_dos(node->atime_sec, &ad, NULL);
	put_le16(ent + 18u, ad);
	if (vol->kind == FAT_KIND_FAT32) {
		put_le16(ent + 20u, (uint16_t)(node->first_cluster >> 16));
	}
	put_le16(ent + 22u, mt);
	put_le16(ent + 24u, md);
	put_le16(ent + 26u, (uint16_t)(node->first_cluster & 0xffffu));
	put_le32(ent + 28u, node->is_dir ? 0u : (uint32_t)node->size);
	return dir_write_entry(vol, &parent, node->dir_entry_index, ent);
}

static int
count_free_clusters(struct fat_vol *vol)
{
	uint32_t free_c = 0u;
	if (vol->kind == FAT_KIND_EXFAT) {
		for (uint32_t c = 2u; c < vol->cluster_count + 2u; c++) {
			if (!exfat_bitmap_get(vol, c)) free_c++;
		}
		vol->free_clusters = free_c;
		return 0;
	}
	unsigned width = vol->kind == FAT_KIND_FAT32 ? 4 : vol->kind == FAT_KIND_FAT16 ? 2 : 0;
	uint64_t entries = vol->cluster_count + 2u;
	uint64_t used = width ? entries * width : (entries * 3u + 1u) / 2u;
	uint32_t block = 65536;
	uint8_t *buf = vol->io.alloc(block * 2u);
	if (!buf) return ENOMEM;
	int err = 0;
	for (uint64_t pos = 0; !err && pos < used; pos += block) {
		size_t len = used - pos < block ? (size_t)(used - pos) : block;
		size_t io_len = (len + vol->bytes_per_sector - 1u) & ~(size_t)(vol->bytes_per_sector - 1u);
		err = vol_read_bytes(vol, vol->fat_offset + pos, buf, io_len);
		if (err) break;
		if (!pos && !vol->read_only && ((width == 4 && (buf[7] & 12) != 12) ||
		    (width == 2 && (buf[3] & 192) != 192))) {
			err = EIO;
			break;
		}
		for (uint32_t f = 1; !vol->read_only && f < vol->num_fats; f++) {
			err = vol_read_bytes(vol, vol->fat_offset + f * vol->fat_size + pos, buf + block, io_len);
			if (err) break;
			if (width == 4) {
				for (size_t j = 3; j < len; j += 4) {
					buf[j] &= 15;
					buf[block + j] &= 15;
				}
			}
			if (memcmp(buf, buf + block, len)) {
				err = EIO;
				break;
			}
		}
		if (!width) {
			for (uint32_t c = 2; c < entries; c++) {
				uint16_t pair = le16(buf + c + c / 2);
				if (!(c & 1 ? pair >> 4 : pair & 0xfff)) free_c++;
			}
		} else {
			for (size_t j = pos ? 0 : 2 * width; j < len; j += width) {
				uint32_t val = width == 4 ? le32(buf + j) & 0x0fffffff : le16(buf + j);
				if (!val) free_c++;
			}
		}
	}
	vol->io.free(buf, block * 2u);
	vol->free_clusters = free_c;
	return err;
}

struct dir_queue {
	struct fat_vol *vol;
	uint8_t *seen;
	struct fat_node_info *dirs;
	size_t count;
	size_t capacity;
	uint32_t forbidden;
};

static int
claim_chain(struct dir_queue *q, const struct fat_node_info *node)
{
	struct fat_vol *vol = q->vol;
	uint32_t c = node->first_cluster;
	if (!c) return (node->is_dir || node->size) ? EIO : 0;
	bool contiguous = (node->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0;
	uint64_t bytes = 0;
	uint32_t limit = vol->kind == FAT_KIND_EXFAT ? EXFAT_MAX_DIR_ENTRIES : FAT_MAX_DIR_ENTRIES;
	for (;;) {
		if (!valid_cluster(vol, c) ||
		    (vol->kind == FAT_KIND_EXFAT && !exfat_bitmap_get(vol, c))) return EIO;
		uint32_t byte = (c - 2u) / 8u;
		uint8_t mask = 1u << ((c - 2u) % 8u);
		if (q->seen[byte] & mask) return EIO;
		q->seen[byte] |= mask;
		bytes += vol->cluster_size;
		if (node->is_dir && bytes > (uint64_t)limit * FAT_DIRENT_SIZE) return EFBIG;
		if (contiguous) {
			if (bytes >= node->size) break;
			c++;
		} else {
			int err = fat_get_entry(vol, c, &c);
			if (err) return err;
			if (fat_is_eof(vol, c)) break;
		}
	}
	if (!node->is_root && (!node->is_dir || vol->kind == FAT_KIND_EXFAT) &&
	    (bytes < node->size || bytes - node->size >= vol->cluster_size)) return EIO;
	return 0;
}

static int
queue_node(void *ctx, const char *name, size_t len, const struct fat_node_info *node)
{
	struct dir_queue *q = ctx;
	if (!len || memchr(name, '/', len) || memchr(name, 0, len) ||
	    (name[0] == '.' && (len == 1 || (len == 2 && name[1] == '.')))) return EIO;
	int err = claim_chain(q, node);
	if (err || !node->is_dir) return err;
	if (node->first_cluster == q->forbidden) return EINVAL;
	if (q->count == q->capacity) {
		size_t cap = q->capacity ? 2 * q->capacity : 16;
		if (cap > 65536) return EFBIG;
		struct fat_node_info *dirs = q->vol->io.alloc(cap * sizeof(*dirs));
		if (!dirs) return ENOMEM;
		if (q->dirs) {
			memcpy(dirs, q->dirs, q->count * sizeof(*dirs));
			q->vol->io.free(q->dirs, q->capacity * sizeof(*dirs));
		}
		q->dirs = dirs;
		q->capacity = cap;
	}
	q->dirs[q->count++] = *node;
	return 0;
}

static int
check_tree(struct fat_vol *vol, const struct fat_node_info *root, uint32_t forbidden)
{
	if (!vol->io.alloc || !vol->io.free) return ENOMEM;
	size_t bytes = (vol->cluster_count + 7u) / 8u;
	struct dir_queue q = { .vol = vol, .forbidden = forbidden, .seen = vol->io.alloc(bytes) };
	if (!q.seen) return ENOMEM;
	memset(q.seen, 0, bytes);
	int err = 0;
	if (vol->kind == FAT_KIND_EXFAT && root->is_root) {
		struct fat_node_info file = { .first_cluster = vol->bitmap_cluster, .size = vol->bitmap_len };
		err = claim_chain(&q, &file);
		file.first_cluster = vol->upcase_cluster;
		file.size = vol->upcase_len;
		if (!err) err = claim_chain(&q, &file);
	}
	if (!err && !is_fixed_root(vol, root)) err = claim_chain(&q, root);
	if (!err) err = fat_readdir(vol, root, queue_node, &q);
	while (!err && q.count) {
		struct fat_node_info dir = q.dirs[--q.count];
		err = fat_readdir(vol, &dir, queue_node, &q);
	}
	if (q.dirs) vol->io.free(q.dirs, q.capacity * sizeof(*q.dirs));
	vol->io.free(q.seen, bytes);
	return err;
}

static int
check_boot(struct fat_vol *vol)
{
	uint32_t sum = 0;
	for (unsigned i = 0; i < 12u; i++) {
		int err = vol_read_bytes(vol, (uint64_t)i * vol->bytes_per_sector,
		    vol->sector, vol->bytes_per_sector);
		if (err) return err;
		if (i == 11) {
			for (unsigned j = 0; j < vol->bytes_per_sector; j += 4)
				if (le32(vol->sector + j) != sum) return EINVAL;
			break;
		}
		for (unsigned j = 0; j < vol->bytes_per_sector; j++) {
			if (!i && (j == 106 || j == 107 || j == 112)) continue;
			sum = ((sum >> 1) | (sum << 31)) + vol->sector[j];
		}
	}
	return 0;
}

#define UPCASE_BYTES (65536u * sizeof(uint16_t))

static int
load_upcase(struct fat_vol *vol)
{
	vol->upcase = vol->io.alloc(UPCASE_BYTES);
	if (!vol->upcase) return ENOMEM;
	uint32_t sum = 0, code = 0;
	bool skip = false;
	for (uint32_t i = 0; i < vol->upcase_len; i += 2) {
		uint32_t c;
		int err = chain_cluster_at(vol, vol->upcase_cluster, false, i / vol->cluster_size, &c);
		if (err) return err;
		uint8_t raw[2];
		err = vol_read_bytes(vol, cluster_to_offset(vol, c) + i % vol->cluster_size, raw, 2);
		if (err) return err;
		for (unsigned j = 0; j < 2; j++)
			sum = ((sum >> 1) | (sum << 31)) + raw[j];
		uint16_t val = le16(raw);
		if (code >= 65536u) return EIO;
		if (skip) {
			if (!val || val > 65536u - code) return EIO;
			while (val--) {
				vol->upcase[code] = (uint16_t)code;
				code++;
			}
			skip = false;
		} else if (val == 0xffffu && code != 0xffffu) {
			skip = true;
		} else {
			vol->upcase[code++] = val;
		}
	}
	return code == 65536u && sum == vol->upcase_sum ? 0 : EIO;
}

static int
finish_mount(struct fat_vol *vol)
{
	struct fat_node_info root;
	fat_root_info(vol, &root);
	vol->scanning = true;
	vol->cache_off = UINT64_MAX;
	if (vol->io.alloc && vol->io.free) {
		vol->root_cache = vol->io.alloc(FAT_ROOT_CACHE_SIZE);
		vol->scan_fat = vol->io.alloc(FAT_SCAN_READ_SIZE);
		vol->scan_fat_off = UINT64_MAX;
	}
	int err = check_tree(vol, &root, 0);
	if (vol->scan_fat) {
		vol->io.free(vol->scan_fat, FAT_SCAN_READ_SIZE);
		vol->scan_fat = NULL;
	}
	if (!err) err = count_free_clusters(vol);
	vol->scanning = false;
	vol->cursor_first = 0;
	if (err) fat_unmount(vol);
	return err;
}

int
fat_mount(struct fat_vol *vol, const struct fat_io *io,
    enum fat_kind expected_kind, bool read_only)
{
	if (vol == NULL || io == NULL || io->read == NULL) {
		return EINVAL;
	}
	memset(vol, 0, sizeof(*vol));
	vol->io = *io;
	vol->read_only = read_only || (io->write == NULL);
	vol->bytes_per_sector = 512u;
	vol->total_sectors = 16u;
	vol->next_free = 2u;
	vol->cache_off = UINT64_MAX;

	uint8_t bs[512];
	uint32_t block = io->block_size ? io->block_size : 512u;
	if (!is_pow2_u32(block) || block < 512u || block > sizeof(vol->sector)) return EINVAL;
	int err = io->read(io->ctx, 0u, vol->sector, block);
	if (!err) memcpy(bs, vol->sector, sizeof(bs));
	if (err != 0) {
		return err;
	}
	if (bs[510] != 0x55u || bs[511] != 0xaau) {
		return EINVAL;
	}

	if (memcmp(bs + 3u, "EXFAT   ", 8u) == 0) {
		if (expected_kind != FAT_KIND_ANY && expected_kind != FAT_KIND_EXFAT) {
			return EINVAL;
		}
		uint8_t bps_shift = bs[108];
		uint8_t spc_shift = bs[109];
		if (bps_shift < 9u || bps_shift > 12u || spc_shift > 25u ||
		    bps_shift + spc_shift > 25u) {
			return EINVAL;
		}
		vol->kind = FAT_KIND_EXFAT;
		vol->bytes_per_sector = 1u << bps_shift;
		vol->sectors_per_cluster = 1u << spc_shift;
		vol->cluster_size = vol->bytes_per_sector * vol->sectors_per_cluster;
		vol->total_sectors = le64(bs + 72u);
		uint32_t fat_sec = le32(bs + 80u);
		uint32_t fat_len = le32(bs + 84u);
		uint32_t heap_sec = le32(bs + 88u);
		vol->cluster_count = le32(bs + 92u);
		vol->root_cluster = le32(bs + 96u);
		vol->volume_serial = le32(bs + 100u);
		vol->num_fats = bs[110];
		if (vol->num_fats != 1u || le16(bs + 104u) != 0x100 || (bs[106] & 1u) ||
		    (!vol->read_only && (bs[106] & 6u)) || fat_sec < 24u ||
		    block > vol->bytes_per_sector || (uint64_t)fat_sec + fat_len > heap_sec ||
		    vol->cluster_count > (1u << 27) || vol->total_sectors > ((uint64_t)-1 / vol->bytes_per_sector) ||
		    (io->device_bytes && vol->total_sectors > io->device_bytes / vol->bytes_per_sector) ||
		    ((uint64_t)vol->cluster_count + 2u) * 4u > (uint64_t)fat_len * vol->bytes_per_sector ||
		    vol->cluster_count < 2u || !valid_cluster(vol, vol->root_cluster) ||
		    vol->total_sectors < (uint64_t)heap_sec +
		    (uint64_t)vol->cluster_count * vol->sectors_per_cluster) {
			return EINVAL;
		}
		vol->fat_offset = (uint64_t)fat_sec * vol->bytes_per_sector;
		vol->fat_size = (uint64_t)fat_len * vol->bytes_per_sector;
		vol->data_offset = (uint64_t)heap_sec * vol->bytes_per_sector;

		err = check_boot(vol);
		if (err) return err;
		vol->scanning = true;
		vol->cache_off = UINT64_MAX;
		struct fat_node_info root;
		fat_root_info(vol, &root);
		uint32_t root_count;
		err = chain_count(vol, root.first_cluster, false, root.size, &root_count, NULL);
		if (err) return err;
		if ((uint64_t)root_count * vol->cluster_size > (uint64_t)EXFAT_MAX_DIR_ENTRIES * FAT_DIRENT_SIZE)
			return EFBIG;
		err = exfat_scan_dir(vol, &root, NULL, 0u, NULL, NULL, NULL, 0u);
		if (err != 0) {
			return err;
		}
		if (!valid_cluster(vol, vol->bitmap_cluster) || vol->bitmap_len == 0u) {
			return EINVAL;
		}
		uint64_t need_bytes = ((uint64_t)vol->cluster_count + 7u) / 8u;
		if (!vol->upcase_len || vol->bitmap_len != need_bytes || vol->bitmap_len > (16u * 1024u * 1024u)) {
			return EINVAL;
		}
		if (vol->io.alloc == NULL || vol->io.free == NULL) {
			return ENOMEM;
		}
		vol->bitmap_alloc_len = (size_t)vol->bitmap_len;
		vol->bitmap = (uint8_t *)vol->io.alloc(vol->bitmap_alloc_len);
		if (vol->bitmap == NULL) {
			return ENOMEM;
		}
		uint64_t done = 0u;
		uint32_t c_idx = 0u;

		while (done < vol->bitmap_len) {
			uint32_t c = 0u;
			err = chain_cluster_at(vol, vol->bitmap_cluster, false, c_idx++, &c);
			if (err != 0) {
				fat_unmount(vol);
				return err;
			}
			size_t chunk = (size_t)(vol->bitmap_len - done);
			if (chunk > vol->cluster_size) chunk = vol->cluster_size;
			err = vol_read_bytes(vol, cluster_to_offset(vol, c), vol->bitmap + done, chunk);
			if (err != 0) {
				fat_unmount(vol);
				return err;
			}
			done += chunk;
		}
		err = load_upcase(vol);
		if (err) {
			fat_unmount(vol);
			return err;
		}
		return finish_mount(vol);
	}

	if (expected_kind == FAT_KIND_EXFAT) {
		return EINVAL;
	}
	uint16_t bps = le16(bs + 11u);
	uint8_t spc = bs[13];
	uint16_t rsvd = le16(bs + 14u);
	uint8_t nfats = bs[16];
	uint16_t root_ents = le16(bs + 17u);
	uint32_t tot_sec = le16(bs + 19u);
	uint32_t fat_secs = le16(bs + 22u);
	if (tot_sec == 0u) tot_sec = le32(bs + 32u);
	if (fat_secs == 0u) fat_secs = le32(bs + 36u);
	if (bps < block || (io->device_bytes && tot_sec > io->device_bytes / bps) || bps > 4096u || !is_pow2_u32(bps) ||
	    spc == 0u || !is_pow2_u32(spc) || rsvd == 0u ||
	    nfats == 0u || nfats > 4u || fat_secs == 0u || tot_sec == 0u) {
		return EINVAL;
	}
	uint32_t root_dir_secs = ((uint32_t)root_ents * 32u + bps - 1u) / bps;
	uint64_t first_data_sec = (uint64_t)rsvd + (uint64_t)nfats * fat_secs + root_dir_secs;
	if (first_data_sec >= tot_sec) {
		return EINVAL;
	}
	uint64_t data_secs = tot_sec - first_data_sec;
	uint64_t clusters = data_secs / spc;
	if (clusters < 2u || clusters > 0x0ffffff5ULL) {
		return EINVAL;
	}

	vol->bytes_per_sector = bps;
	vol->sectors_per_cluster = spc;
	vol->cluster_size = (uint32_t)bps * (uint32_t)spc;
	if (vol->cluster_size > FAT_MAX_CLUSTER_SIZE) {
		return EINVAL;
	}
	vol->total_sectors = tot_sec;
	vol->cluster_count = (uint32_t)clusters;
	vol->num_fats = nfats;
	vol->fat_offset = (uint64_t)rsvd * bps;
	vol->fat_size = (uint64_t)fat_secs * bps;
	vol->data_offset = first_data_sec * bps;

	if (clusters < 4085u) {
		vol->kind = FAT_KIND_FAT12;
	} else if (clusters < 65525u) {
		vol->kind = FAT_KIND_FAT16;
	} else {
		vol->kind = FAT_KIND_FAT32;
	}

	if (expected_kind != FAT_KIND_ANY && expected_kind != vol->kind) return EINVAL;
	unsigned bits = vol->kind == FAT_KIND_FAT12 ? 12 : vol->kind == FAT_KIND_FAT16 ? 16 : 32;
	if ((clusters + 2u) * bits > vol->fat_size * 8u ||
	    (bits == 32 ? root_ents || le16(bs + 22u) || le16(bs + 42u) : !root_ents || !le16(bs + 22u))) return EINVAL;
	if ((bits == 12 && clusters + 1 >= 0xff0) || (bits == 16 && clusters + 1 >= 0xfff0) ||
	    (bits == 32 && clusters + 1 >= 0xffffff0)) return EINVAL;
	if (vol->kind == FAT_KIND_FAT32) {
		uint16_t flags = le16(bs + 40u);
		if (flags & 0x80u) {
			if ((flags & 15u) >= nfats) return EINVAL;
			vol->fat_offset += (flags & 15u) * vol->fat_size;
			vol->num_fats = 1;
		}
		vol->root_cluster = le32(bs + 44u);
		vol->fsinfo_sector = le16(bs + 48u);
		if (vol->fsinfo_sector >= rsvd) vol->fsinfo_sector = 0;
		vol->volume_serial = le32(bs + 67u);
		if (!valid_cluster(vol, vol->root_cluster)) {
			return EINVAL;
		}
		if (bs[66] == 0x29u) {
			size_t llen = 11u;
			while (llen > 0u && bs[71u + llen - 1u] == ' ') llen--;
			if (llen > 0u && memcmp(bs + 71u, "NO NAME", 7u) != 0) {
				memcpy(vol->volume_label, bs + 71u, llen);
				vol->volume_label[llen] = '\0';
			}
		}
	} else {
		vol->root_dir_offset = ((uint64_t)rsvd + (uint64_t)nfats * fat_secs) * bps;
		vol->root_dir_bytes = (uint32_t)root_ents * 32u;
		vol->volume_serial = le32(bs + 39u);
		if (bs[38] == 0x29u) {
			size_t llen = 11u;
			while (llen > 0u && bs[43u + llen - 1u] == ' ') llen--;
			if (llen > 0u && memcmp(bs + 43u, "NO NAME", 7u) != 0) {
				memcpy(vol->volume_label, bs + 43u, llen);
				vol->volume_label[llen] = '\0';
			}
		}
	}

	return finish_mount(vol);
}

int
fat_unmount(struct fat_vol *vol)
{
	if (vol == NULL) return EINVAL;
	int error = vol->dirty ? fat_sync(vol) : vol->io_error;
	fat_discard(vol);
	return error;
}

void
fat_discard(struct fat_vol *vol)
{
	if (vol->root_cache) vol->io.free(vol->root_cache, FAT_ROOT_CACHE_SIZE);
	vol->root_cache = NULL;
	vol->root_cache_entries = 0;
	vol->root_cache_eof = false;
	if (vol->upcase) vol->io.free(vol->upcase, UPCASE_BYTES);
	vol->upcase = NULL;
	if (vol->bitmap != NULL && vol->io.free != NULL) {
		vol->io.free(vol->bitmap, vol->bitmap_alloc_len);
	}
	vol->bitmap = NULL;
	vol->bitmap_alloc_len = 0u;
}

void
fat_root_info(const struct fat_vol *vol, struct fat_node_info *out)
{
	memset(out, 0, sizeof(*out));
	out->ino = FAT_ROOT_INO;
	out->first_cluster = (vol->kind == FAT_KIND_FAT32 || vol->kind == FAT_KIND_EXFAT) ?
	    vol->root_cluster : 0u;
	out->size = (vol->kind == FAT_KIND_FAT12 || vol->kind == FAT_KIND_FAT16) ?
	    vol->root_dir_bytes : vol->cluster_size;
	out->valid_size = out->size;
	out->attr = FAT_ATTR_DIRECTORY;
	out->is_dir = true;
	out->is_root = true;
	out->parent_cluster = out->first_cluster;
	out->atime_sec = FAT_EPOCH_OFFSET;
	out->mtime_sec = FAT_EPOCH_OFFSET;
	out->ctime_sec = FAT_EPOCH_OFFSET;
}

int
fat_lookup(struct fat_vol *vol, const struct fat_node_info *dir,
    const char *name, size_t name_len, struct fat_node_info *out)
{
	if (vol == NULL || dir == NULL || !dir->is_dir || name == NULL || name_len == 0u) {
		return EINVAL;
	}
	uint16_t u16[FAT_MAX_NAME_UTF16 + 1u];
	size_t u16_len = utf8_to_utf16(name, name_len, u16, FAT_MAX_NAME_UTF16);
	if (u16_len == 0u) {
		return EINVAL;
	}
	bool scanning = vol->scanning;
	if (!scanning) vol->cache_off = UINT64_MAX;
	vol->scanning = true;
	int error = vol->kind == FAT_KIND_EXFAT ?
	    exfat_scan_dir(vol, dir, u16, u16_len, out, NULL, NULL, 0u) :
	    msdos_scan_dir(vol, dir, u16, u16_len, out, NULL, NULL, NULL, NULL, 0u);
	vol->scanning = scanning;
	return error;
}

int
fat_readdir(struct fat_vol *vol, const struct fat_node_info *dir,
    fat_readdir_cb cb, void *ctx)
{
	return fat_readdir_from(vol, dir, 0u, cb, ctx);
}

int
fat_readdir_from(struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t start, fat_readdir_cb cb, void *ctx)
{
	if (vol == NULL || dir == NULL || !dir->is_dir || cb == NULL) {
		return EINVAL;
	}
	bool scanning = vol->scanning;
	if (!scanning) vol->cache_off = UINT64_MAX;
	vol->scanning = true;
	int error = vol->kind == FAT_KIND_EXFAT ?
	    exfat_scan_dir(vol, dir, NULL, 0u, NULL, cb, ctx, start) :
	    msdos_scan_dir(vol, dir, NULL, 0u, NULL, cb, ctx, NULL, NULL, start);
	vol->scanning = scanning;
	return error;
}

int
fat_read_file(struct fat_vol *vol, const struct fat_node_info *node,
    uint64_t off, void *buf, size_t len, size_t *got)
{
	if (got != NULL) *got = 0u;
	if (vol == NULL || node == NULL || node->is_dir || (len && !buf)) return EINVAL;
	if (vol->io_error) return vol->io_error;
	if (node->size > (uint64_t)vol->cluster_count * vol->cluster_size ||
	    node->valid_size > node->size) return EIO;
	if (off >= node->size || len == 0u) {
		return 0;
	}
	size_t want = len;
	if ((uint64_t)want > node->size - off) {
		want = (size_t)(node->size - off);
	}
	uint8_t *dst = (uint8_t *)buf;
	size_t done = 0u;
	bool nfc = (node->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u;

	while (done < want) {
		uint64_t pos = off + done;
		uint32_t c_idx = (uint32_t)(pos / vol->cluster_size);
		uint32_t c_off = (uint32_t)(pos % vol->cluster_size);
		size_t chunk = vol->cluster_size - c_off;
		if (chunk > want - done) chunk = want - done;

		if (vol->kind == FAT_KIND_EXFAT && pos >= node->valid_size) {
			memset(dst + done, 0, chunk);
			done += chunk;
			continue;
		}
		if (vol->kind == FAT_KIND_EXFAT && pos + chunk > node->valid_size) {
			chunk = (size_t)(node->valid_size - pos);
		}
		uint32_t c = 0u;
		int err = chain_cluster_at(vol, node->first_cluster, nfc, c_idx, &c);
		if (err != 0) return err;
		err = vol_read_bytes(vol, cluster_to_offset(vol, c) + c_off, dst + done, chunk);
		if (err != 0) return err;
		done += chunk;
	}
	if (got != NULL) *got = done;
	return 0;
}

int
fat_write_file(struct fat_vol *vol, struct fat_node_info *node,
    uint64_t off, const void *buf, size_t len, size_t *written, int64_t now_sec)
{
	if (written != NULL) *written = 0u;
	if (len && !buf) return EINVAL;
	if (vol == NULL || node == NULL || node->is_dir) {
		return EINVAL;
	}
	if (vol->read_only) {
		return EROFS;
	}
	if (len == 0u) {
		return 0;
	}
	uint64_t end_off = off + len;
	if (end_off < off) {
		return EFBIG;
	}
	if (node->attr & FAT_ATTR_READ_ONLY) return EACCES;
	if (end_off > (uint64_t)vol->cluster_count * vol->cluster_size ||
	    (vol->kind != FAT_KIND_EXFAT && end_off > 0xffffffffULL)) {
		return EFBIG;
	}

	uint32_t need_clusters = (uint32_t)((end_off + vol->cluster_size - 1u) / vol->cluster_size);
	bool nfc = (node->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u;
	uint32_t cur_clusters = 0u, last;
	int err = chain_count(vol, node->first_cluster, nfc, node->size, &cur_clusters, &last);
	if (err != 0) return err;

	if (need_clusters > cur_clusters && need_clusters - cur_clusters > vol->free_clusters) return ENOSPC;
	struct fat_node_info *original = node, staged = *node;
	node = &staged;
	uint64_t old_alloc = (uint64_t)cur_clusters * vol->cluster_size;
	while (cur_clusters < need_clusters) {
		err = chain_append(vol, &node->first_cluster, &node->exfat_flags, cur_clusters, &last);
		if (err) return err;
		cur_clusters++;
	}

	nfc = (node->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u;
	if (off > node->valid_size) {
		static const uint8_t zeros[4096];
		uint64_t zpos = node->valid_size;
		uint64_t stop = off < old_alloc ? off : old_alloc;
		while (zpos < stop) {
			uint32_t c_idx = (uint32_t)(zpos / vol->cluster_size);
			uint32_t c_off = (uint32_t)(zpos % vol->cluster_size);
			size_t zchunk = vol->cluster_size - c_off;
			if (zchunk > sizeof(zeros)) zchunk = sizeof(zeros);
			if ((uint64_t)zchunk > stop - zpos) zchunk = (size_t)(stop - zpos);
			uint32_t c = 0u;
			err = chain_cluster_at(vol, node->first_cluster, nfc, c_idx, &c);
			if (err != 0) return err;
			err = vol_write_bytes(vol, cluster_to_offset(vol, c) + c_off, zeros, zchunk);
			if (err != 0) return err;
			zpos += zchunk;
		}
	}

	const uint8_t *src = (const uint8_t *)buf;
	size_t done = 0u;
	while (done < len) {
		uint64_t pos = off + done;
		uint32_t c_idx = (uint32_t)(pos / vol->cluster_size);
		uint32_t c_off = (uint32_t)(pos % vol->cluster_size);
		size_t chunk = vol->cluster_size - c_off;
		if (chunk > len - done) chunk = len - done;
		uint32_t c = 0u;
		err = chain_cluster_at(vol, node->first_cluster, nfc, c_idx, &c);
		if (err != 0) return err;
		err = vol_write_bytes(vol, cluster_to_offset(vol, c) + c_off, src + done, chunk);
		if (err != 0) return err;
		done += chunk;
	}

	if (end_off > node->size) {
		node->size = end_off;
	}
	if (end_off > node->valid_size) {
		node->valid_size = end_off;
	}
	node->mtime_sec = now_sec;
	node->atime_sec = now_sec;
	err = update_node_dirent(vol, node);
	if (err != 0) return err;
	*original = staged;
	if (written != NULL) *written = done;
	return 0;
}

int
fat_truncate(struct fat_vol *vol, struct fat_node_info *node,
    uint64_t new_size, int64_t now_sec)
{
	if (vol == NULL || node == NULL || node->is_dir) {
		return EINVAL;
	}
	if (vol->read_only) {
		return EROFS;
	}
	if (node->attr & FAT_ATTR_READ_ONLY) return EACCES;
	if (new_size > node->size) {
		uint8_t zero = 0;
		return fat_write_file(vol, node, new_size - 1, &zero, 1, NULL, now_sec);
	}
	if (new_size == node->size) return 0;
	bool nfc = (node->exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0;
	uint32_t count;
	int err = chain_count(vol, node->first_cluster, nfc, node->size, &count, NULL);
	if (err) return err;
	uint32_t keep = (uint32_t)((new_size + vol->cluster_size - 1u) / vol->cluster_size);
	uint32_t last = 0, drop = node->first_cluster;
	if (keep && keep < count) {
		err = chain_cluster_at(vol, node->first_cluster, nfc, keep - 1u, &last);
		if (err) return err;
		if (nfc) drop = last + 1;
		else {
			err = fat_get_entry(vol, last, &drop);
			if (err) return err;
			if (!valid_cluster(vol, drop)) return EIO;
		}
	}
	struct fat_node_info staged = *node;
	if (!keep) {
		staged.first_cluster = 0;
		if (vol->kind == FAT_KIND_EXFAT) staged.exfat_flags = EXFAT_FLAG_ALLOC_POSS;
	}
	staged.size = new_size;
	if (staged.valid_size > new_size) staged.valid_size = new_size;
	staged.mtime_sec = now_sec;
	err = update_node_dirent(vol, &staged);
	if (err) return err;
	*node = staged;
	if (keep == count) return 0;
	if (keep && !nfc) {
		if (flush_device(vol)) return vol->io_error;
		err = fat_set_entry(vol, last, fat_eof_val(vol));
		if (err) return err;
	}
	return fat_free_chain(vol, drop, nfc, count - keep);
}

static int
msdos_init_subdir(struct fat_vol *vol, uint32_t new_cluster, uint32_t parent_cluster, int64_t now_sec)
{
	uint8_t dot[FAT_DIRENT_SIZE];
	uint16_t d = 0u, t = 0u;
	unix_to_dos(now_sec, &d, &t);

	memset(dot, 0, sizeof(dot));
	memset(dot, ' ', 11u);
	dot[0] = '.';
	dot[11] = FAT_ATTR_DIRECTORY;
	put_le16(dot + 14u, t);
	put_le16(dot + 16u, d);
	put_le16(dot + 18u, d);
	if (vol->kind == FAT_KIND_FAT32) put_le16(dot + 20u, (uint16_t)(new_cluster >> 16));
	put_le16(dot + 22u, t);
	put_le16(dot + 24u, d);
	put_le16(dot + 26u, (uint16_t)(new_cluster & 0xffffu));
	int err = vol_write_bytes(vol, cluster_to_offset(vol, new_cluster), dot, FAT_DIRENT_SIZE);
	if (err != 0) return err;

	dot[1] = '.';
	uint32_t p = (parent_cluster == vol->root_cluster) ? 0u : parent_cluster;
	if (vol->kind == FAT_KIND_FAT32) put_le16(dot + 20u, (uint16_t)(p >> 16));
	put_le16(dot + 26u, (uint16_t)(p & 0xffffu));
	return vol_write_bytes(vol, cluster_to_offset(vol, new_cluster) + FAT_DIRENT_SIZE,
	    dot, FAT_DIRENT_SIZE);
}

int
fat_create(struct fat_vol *vol, struct fat_node_info *dir,
    const char *name, size_t name_len, bool is_dir, int64_t now_sec,
    struct fat_node_info *out)
{
	if (vol == NULL || dir == NULL || !dir->is_dir || name == NULL || name_len == 0u) {
		return EINVAL;
	}
	if (vol->read_only) {
		return EROFS;
	}
	struct fat_node_info existing;
	int lookup_err = fat_lookup(vol, dir, name, name_len, &existing);
	if (!lookup_err) return EEXIST;
	if (lookup_err != ENOENT) return lookup_err;
	uint16_t u16[FAT_MAX_NAME_UTF16 + 1u];
	size_t u16_len = utf8_to_utf16(name, name_len, u16, FAT_MAX_NAME_UTF16);
	if (u16_len == 0u || u16_len > FAT_MAX_NAME_UTF16) {
		return EINVAL;
	}

	uint32_t first_cluster = 0u;
	uint8_t exfat_flags = EXFAT_FLAG_ALLOC_POSS;
	if (is_dir) {
		bool write_eof = !(vol->kind == FAT_KIND_EXFAT);
		int err = fat_alloc_cluster(vol, vol->next_free, write_eof, &first_cluster);
		if (err != 0) return err;
		err = vol_zero_cluster(vol, first_cluster);
		if (err != 0) return err;
		if (vol->kind == FAT_KIND_EXFAT) {
			exfat_flags = EXFAT_FLAG_ALLOC_POSS | EXFAT_FLAG_NO_FAT_CHAIN;
		} else {
			uint32_t pclust = is_fixed_root(vol, dir) ? 0u : dir->first_cluster;
			err = msdos_init_subdir(vol, first_cluster, pclust, now_sec);
			if (err != 0) return err;
		}
	}

	uint16_t d = 0u, t = 0u;
	unix_to_dos(now_sec, &d, &t);

	if (vol->kind == FAT_KIND_EXFAT) {
		uint32_t name_ents = (uint32_t)((u16_len + 14u) / 15u);
		uint32_t total_ents = 2u + name_ents;
		uint32_t start = 0u;
		int err = dir_find_free_slots(vol, dir, total_ents, &start);
		if (err != 0) {
			if (first_cluster != 0u) (void)fat_free_chain(vol, first_cluster, true, 1u);
			return err;
		}
		uint8_t set[19u * FAT_DIRENT_SIZE];
		memset(set, 0, total_ents * FAT_DIRENT_SIZE);

		set[0] = 0x85u;
		set[1] = (uint8_t)(total_ents - 1u);
		put_le16(set + 4u, (uint16_t)(is_dir ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE));
		put_le16(set + 8u, t);
		put_le16(set + 10u, d);
		put_le16(set + 12u, t);
		put_le16(set + 14u, d);
		put_le16(set + 16u, t);
		put_le16(set + 18u, d);

		uint8_t *stream = set + FAT_DIRENT_SIZE;
		stream[0] = 0xc0u;
		stream[1] = exfat_flags;
		stream[3] = (uint8_t)u16_len;
		put_le16(stream + 4u, exfat_name_hash(vol, u16, u16_len));
		uint64_t dir_sz = is_dir ? (uint64_t)vol->cluster_size : 0u;
		put_le64(stream + 8u, dir_sz);
		put_le32(stream + 20u, first_cluster);
		put_le64(stream + 24u, dir_sz);

		for (uint32_t i = 0u; i < name_ents; i++) {
			uint8_t *ne = set + (2u + i) * FAT_DIRENT_SIZE;
			ne[0] = 0xc1u;
			ne[1] = 0u;
			for (unsigned k = 0u; k < 15u; k++) {
				size_t ci = (size_t)i * 15u + k;
				put_le16(ne + 2u + k * 2u, ci < u16_len ? u16[ci] : 0u);
			}
		}
		put_le16(set + 2u, exfat_entry_set_checksum(set, total_ents));

		for (uint32_t i = total_ents; i-- > 0;) {
			err = dir_write_entry(vol, dir, start + i, set + i * FAT_DIRENT_SIZE);
			if (err != 0) return err;
		}

		if (out != NULL) {
			memset(out, 0, sizeof(*out));
			out->ino = make_ino(dir->first_cluster, start);
			out->first_cluster = first_cluster;
			out->size = dir_sz;
			out->valid_size = dir_sz;
			out->attr = is_dir ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE;
			out->exfat_flags = exfat_flags;
			out->is_dir = is_dir;
			out->parent_cluster = dir->first_cluster;
			out->parent_exfat_flags = dir->exfat_flags;
			out->parent_size = dir->size;
			out->dir_entry_index = start;
			out->lfn_start_index = start;
			out->entry_count = total_ents;
			out->ctime_sec = now_sec;
			out->mtime_sec = now_sec;
			out->atime_sec = now_sec;
		}
		return 0;
	}

	uint8_t sfn[11];
	uint8_t ntres = 0u;
	bool need_lfn = !msdos_is_exact_83(u16, u16_len, sfn, &ntres);
	if (need_lfn) {
		ntres = 0u;
		bool unique = false;
		for (uint32_t seq = 1u; seq <= 999999u; seq++) {
			msdos_make_sfn_candidate(u16, u16_len, seq, sfn);
			bool exists = false;
			int err = msdos_scan_dir(vol, dir, NULL, 0u, NULL, NULL, NULL, sfn, &exists, 0u);
			if (err != 0) return err;
			if (!exists) {
				unique = true;
				break;
			}
		}
		if (!unique) {
			if (first_cluster != 0u) (void)fat_free_chain(vol, first_cluster, false, 1u);
			return ENOSPC;
		}
	}

	uint32_t lfn_ents = need_lfn ? (uint32_t)((u16_len + 12u) / 13u) : 0u;
	uint32_t total_ents = lfn_ents + 1u;
	uint32_t start = 0u;
	int err = dir_find_free_slots(vol, dir, total_ents, &start);
	if (err != 0) {
		if (first_cluster != 0u) (void)fat_free_chain(vol, first_cluster, false, 1u);
		return err;
	}

	uint8_t csum = msdos_short_checksum(sfn);
	for (uint32_t i = 0u; i < lfn_ents; i++) {
		uint8_t seq = (uint8_t)(lfn_ents - i);
		if (i == 0u) seq |= 0x40u;
		uint8_t lent[FAT_DIRENT_SIZE];
		msdos_write_lfn_chunk(lent, seq, csum, u16, u16_len);
		err = dir_write_entry(vol, dir, start + i, lent);
		if (err != 0) return err;
	}

	uint8_t ent[FAT_DIRENT_SIZE];
	memset(ent, 0, sizeof(ent));
	memcpy(ent, sfn, 11u);
	ent[11] = is_dir ? FAT_ATTR_DIRECTORY : FAT_ATTR_ARCHIVE;
	ent[12] = ntres;
	put_le16(ent + 14u, t);
	put_le16(ent + 16u, d);
	put_le16(ent + 18u, d);
	if (vol->kind == FAT_KIND_FAT32) {
		put_le16(ent + 20u, (uint16_t)(first_cluster >> 16));
	}
	put_le16(ent + 22u, t);
	put_le16(ent + 24u, d);
	put_le16(ent + 26u, (uint16_t)(first_cluster & 0xffffu));
	put_le32(ent + 28u, 0u);
	err = dir_write_entry(vol, dir, start + lfn_ents, ent);
	if (err != 0) return err;

	if (out != NULL) {
		msdos_parse_node(vol, dir, start + lfn_ents, start, total_ents, ent, out);
	}
	return 0;
}

static int
dir_empty_cb(void *ctx, const char *name, size_t name_len, const struct fat_node_info *info)
{
	(void)name;
	(void)name_len;
	(void)info;
	bool *nonempty = (bool *)ctx;
	*nonempty = true;
	return EEXIST;
}

static int
mark_entries_deleted(struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t start, uint32_t count)
{
	for (uint32_t i = 0u; i < count; i++) {
		uint8_t ent[FAT_DIRENT_SIZE];
		int err = dir_read_entry(vol, dir, start + i, ent);
		if (err != 0) return err;
		if (vol->kind == FAT_KIND_EXFAT) {
			ent[0] &= 0x7fu;
		} else {
			ent[0] = 0xe5u;
		}
		err = dir_write_entry(vol, dir, start + i, ent);
		if (err != 0) return err;
	}
	return 0;
}

int
fat_unlink(struct fat_vol *vol, struct fat_node_info *dir,
    const char *name, size_t name_len, bool is_dir)
{
	if (vol == NULL || dir == NULL || !dir->is_dir || name == NULL || name_len == 0u) {
		return EINVAL;
	}
	if (vol->read_only) {
		return EROFS;
	}
	struct fat_node_info target;
	int err = fat_lookup(vol, dir, name, name_len, &target);
	if (err != 0) return err;
	if (is_dir && !target.is_dir) return ENOTDIR;
	if (!is_dir && target.is_dir) return EISDIR;
	if (is_dir) {
		bool nonempty = false;
		err = fat_readdir(vol, &target, dir_empty_cb, &nonempty);
		if (err != 0 && err != EEXIST) return err;
		if (nonempty) return ENOTEMPTY;
	}
	if (target.attr & FAT_ATTR_READ_ONLY) return EACCES;
	bool nfc = (target.exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u;
	uint32_t cnt;
	err = chain_count(vol, target.first_cluster, nfc, target.size, &cnt, NULL);
	if (err) return err;
	err = mark_entries_deleted(vol, dir, target.lfn_start_index, target.entry_count);
	if (err != 0) return err;
	if (target.first_cluster != 0u) {
		err = fat_free_chain(vol, target.first_cluster, nfc, cnt);
		if (err != 0) return err;
	}
	return 0;
}

int
fat_rename(struct fat_vol *vol, struct fat_node_info *src_dir,
    const char *src_name, size_t src_len, struct fat_node_info *dst_dir,
    const char *dst_name, size_t dst_len, int64_t now_sec)
{
	if (vol == NULL || src_dir == NULL || dst_dir == NULL ||
	    src_name == NULL || dst_name == NULL || src_len == 0u || dst_len == 0u) {
		return EINVAL;
	}
	if (vol->read_only) {
		return EROFS;
	}
	struct fat_node_info src;
	int err = fat_lookup(vol, src_dir, src_name, src_len, &src);
	if (err != 0) return err;

	bool moving = src_dir->first_cluster != dst_dir->first_cluster;
	if (src.is_dir && moving) {
		if (src.first_cluster == dst_dir->first_cluster) return EINVAL;
		err = check_tree(vol, &src, dst_dir->first_cluster);
		if (err) return err;
	}
	struct fat_node_info dst_existing, created;
	err = fat_lookup(vol, dst_dir, dst_name, dst_len, &dst_existing);
	bool replacing = !err;
	uint32_t count = 0;
	bool contiguous = false;
	if (replacing) {
		if (dst_existing.ino == src.ino) return 0;
		if (dst_existing.is_dir != src.is_dir) return dst_existing.is_dir ? EISDIR : ENOTDIR;
		if (dst_existing.attr & FAT_ATTR_READ_ONLY) return EACCES;
		if (dst_existing.is_dir) {
			bool nonempty = false;
			err = fat_readdir(vol, &dst_existing, dir_empty_cb, &nonempty);
			if (nonempty) return ENOTEMPTY;
			if (err) return err;
		}
		contiguous = (dst_existing.exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0;
		err = chain_count(vol, dst_existing.first_cluster, contiguous, dst_existing.size, &count, NULL);
		if (err) return err;
		created = dst_existing;
	} else {
		if (err != ENOENT) return err;
		err = fat_create(vol, dst_dir, dst_name, dst_len, false, now_sec, &created);
		if (err) return err;
	}

	created.first_cluster = src.first_cluster;
	created.size = src.size;
	created.valid_size = src.valid_size;
	created.attr = src.attr;
	created.exfat_flags = src.exfat_flags;
	created.is_dir = src.is_dir;
	created.ctime_sec = src.ctime_sec;
	created.mtime_sec = src.mtime_sec;
	created.atime_sec = src.atime_sec;

	err = update_node_dirent(vol, &created);
	if (err != 0) return err;

	if (src.is_dir && vol->kind != FAT_KIND_EXFAT && src.first_cluster != 0u &&
	    src_dir->first_cluster != dst_dir->first_cluster) {
		uint8_t dotdot[FAT_DIRENT_SIZE];
		uint64_t off = cluster_to_offset(vol, src.first_cluster) + FAT_DIRENT_SIZE;
		err = vol_read_bytes(vol, off, dotdot, FAT_DIRENT_SIZE);
		if (err) return err;
		if (memcmp(dotdot, "..         ", 11) || !(dotdot[11] & FAT_ATTR_DIRECTORY))
			return vol->io_error = EIO;
		uint32_t p = dst_dir->is_root ? 0u : dst_dir->first_cluster;
		if (vol->kind == FAT_KIND_FAT32) put_le16(dotdot + 20u, (uint16_t)(p >> 16));
		put_le16(dotdot + 26u, (uint16_t)p);
		err = vol_write_bytes(vol, off, dotdot, FAT_DIRENT_SIZE);
		if (err) return err;
	}
	if (flush_device(vol)) return vol->io_error;
	err = mark_entries_deleted(vol, src_dir, src.lfn_start_index, src.entry_count);
	if (err) return err;
	if (replacing && count) return fat_free_chain(vol, dst_existing.first_cluster, contiguous, count);
	return 0;
}

int
fat_set_times(struct fat_vol *vol, struct fat_node_info *node,
    int64_t mtime_sec, int64_t atime_sec)
{
	if (vol == NULL || node == NULL) {
		return EINVAL;
	}
	if (vol->read_only) {
		return EROFS;
	}
	struct fat_node_info staged = *node;
	if (mtime_sec > 0) staged.mtime_sec = mtime_sec;
	if (atime_sec > 0) staged.atime_sec = atime_sec;
	int err = update_node_dirent(vol, &staged);
	if (!err) *node = staged;
	return err;
}

int
fat_sync(struct fat_vol *vol)
{
	if (vol == NULL) return EINVAL;
	if (flush_device(vol)) return vol->io_error;
	if (vol->dirty) {
		int err = set_dirty(vol, false);
		if (err) return err;
		if (flush_device(vol)) return vol->io_error;
		vol->dirty = false;
	}
	return 0;
}
