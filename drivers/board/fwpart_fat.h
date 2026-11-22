/* Read-only FAT volume reader. The caller supplies a byte reader and a VFAT name comparator. */
#ifndef HAKIOS_FWPART_FAT_H
#define HAKIOS_FWPART_FAT_H

#define FAT_CACHE_SIZE 4096u
#define FAT_NAME_MAX   255u
#define FAT_EOC        0u

struct fat_volume {
	int (*read)(void *context, uint64_t offset, void *dst, size_t size);
	void *context;
	uint64_t bytes, fat, root, data;
	uint64_t cache_at;
	size_t cache_len;
	uint32_t cluster_size, clusters, root_cluster, root_entries;
	unsigned type;
	uint8_t cache[FAT_CACHE_SIZE];
};

struct fat_entry {
	uint32_t cluster, size;
};

static uint16_t
fat_le16(const uint8_t *p)
{
	return p[0] | (uint16_t)p[1] << 8;
}

static uint32_t
fat_le32(const uint8_t *p)
{
	return fat_le16(p) | (uint32_t)fat_le16(p + 2) << 16;
}

static bool
fat_cluster_valid(const struct fat_volume *v, uint32_t cluster)
{
	return cluster >= 2 && cluster - 2 < v->clusters &&
	       cluster < (1u << (v->type == 32 ? 28 : v->type)) - 16;
}

static int
fat_mount(struct fat_volume *v, uint64_t partition_bytes)
{
	uint8_t *b = v->cache;
	uint32_t sector, per_cluster, reserved, fats, sectors, fat_sectors, root_sectors;
	uint16_t fat16, flags;
	uint64_t first_data, entries;
	unsigned active = 0;

	v->cache_at = 0;
	v->cache_len = 0;
	if (partition_bytes < 512) {
		return EINVAL;
	}
	int error = v->read(v->context, 0, b, 512);
	if (error) {
		return error;
	}
	sector = fat_le16(b + 11);
	per_cluster = b[13];
	reserved = fat_le16(b + 14);
	fats = b[16];
	v->root_entries = fat_le16(b + 17);
	sectors = fat_le16(b + 19);
	if (!sectors) {
		sectors = fat_le32(b + 32);
	}
	fat16 = fat_le16(b + 22);
	fat_sectors = fat16 ? fat16 : fat_le32(b + 36);
	if (fat_le16(b + 510) != 0xaa55 || sector < 512 || sector > 4096 || (sector & (sector - 1)) ||
	    !per_cluster || per_cluster > 128 || (per_cluster & (per_cluster - 1)) ||
	    !reserved || !fats || !fat_sectors || sectors > partition_bytes / sector) {
		return EINVAL;
	}
	root_sectors = (v->root_entries * 32 + sector - 1) / sector;
	first_data = reserved + (uint64_t)fats * fat_sectors + root_sectors;
	if (first_data >= sectors) {
		return EINVAL;
	}
	v->clusters = (uint32_t)((sectors - first_data) / per_cluster);
	v->type = v->clusters < 4085 ? 12 : v->clusters < 65525 ? 16 : 32;
	if (!v->clusters || v->clusters > 0x0fffffee || ((v->type == 32) != (fat16 == 0)) ||
	    ((v->type == 32) != (v->root_entries == 0))) {
		return EINVAL;
	}
	entries = (uint64_t)v->clusters + 2;
	if ((entries * v->type + 7) / 8 > (uint64_t)fat_sectors * sector) {
		return EINVAL;
	}
	v->root_cluster = 0;  /* fixed root directory on FAT12/16 */
	if (v->type == 32) {
		flags = fat_le16(b + 40);
		active = flags & 0x80 ? flags & 0x0f : 0;
		v->root_cluster = fat_le32(b + 44);
		if (active >= fats || fat_le16(b + 42) != 0 || !fat_cluster_valid(v, v->root_cluster)) {
			return EINVAL;
		}
	}
	v->bytes = (uint64_t)sectors * sector;
	v->fat = (reserved + (uint64_t)active * fat_sectors) * sector;
	v->root = (first_data - root_sectors) * sector;
	v->data = first_data * sector;
	v->cluster_size = sector * per_cluster;
	return 0;
}

static int
fat_cached(struct fat_volume *v, uint64_t offset, uint8_t *dst, size_t size)
{
	if (offset > v->bytes || size > v->bytes - offset) {
		return EINVAL;
	}
	while (size) {
		uint64_t at = offset & ~(uint64_t)(FAT_CACHE_SIZE - 1);
		size_t skip = (size_t)(offset - at);

		if (at != v->cache_at || !v->cache_len) {
			size_t len = v->bytes - at < FAT_CACHE_SIZE ? (size_t)(v->bytes - at) : FAT_CACHE_SIZE;
			int error = v->read(v->context, at, v->cache, len);

			v->cache_len = 0;
			if (error) {
				return error;
			}
			v->cache_at = at;
			v->cache_len = len;
		}
		size_t len = v->cache_len - skip;
		if (len > size) {
			len = size;
		}
		memcpy(dst, v->cache + skip, len);
		offset += len;
		dst += len;
		size -= len;
	}
	return 0;
}

static uint64_t
fat_cluster_offset(const struct fat_volume *v, uint32_t cluster)
{
	return v->data + (uint64_t)(cluster - 2) * v->cluster_size;
}

static int
fat_next(struct fat_volume *v, uint32_t cluster, uint32_t *next)
{
	uint8_t b[4];
	unsigned width = v->type == 32 ? 4 : 2;
	uint64_t at = v->type == 12 ? cluster + cluster / 2 : (uint64_t)cluster * width;
	int error = fat_cached(v, v->fat + at, b, width);

	if (error) {
		return error;
	}
	uint32_t value = width == 4 ? fat_le32(b) : fat_le16(b);
	uint32_t mask = (1u << (v->type == 32 ? 28 : v->type)) - 1;
	if (v->type == 12 && (cluster & 1)) {
		value >>= 4;
	}
	value &= mask;
	if (value < mask - 7 && !fat_cluster_valid(v, value)) {
		return EINVAL;
	}
	*next = value >= mask - 7 ? FAT_EOC : value;
	return 0;
}

struct fat_lfn {
	uint16_t name[260];   /* 20 directory slots, 13 UTF-16 code units each */
	unsigned slots, next;
	uint8_t checksum;
};

static void
fat_lfn_slot(struct fat_lfn *lfn, const uint8_t *entry)
{
	static const uint8_t offsets[] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
	unsigned order = entry[0] & 0x1f;

	if (entry[0] & 0x40) {
		lfn->slots = lfn->next = order;
		lfn->checksum = entry[13];
	}
	if (!order || order > 20 || order != lfn->next || (entry[0] & 0xa0) ||
	    entry[12] || fat_le16(entry + 26) || entry[13] != lfn->checksum) {
		lfn->slots = lfn->next = 0;
		return;
	}
	lfn->next--;
	for (unsigned i = 0; i < sizeof(offsets); i++) {
		lfn->name[(order - 1) * 13 + i] = fat_le16(entry + offsets[i]);
	}
}

static bool
fat_lfn_match(const struct fat_lfn *lfn, const uint8_t *entry, const char *name, size_t len)
{
	if (!lfn->slots || lfn->next) {
		return false;
	}
	uint8_t sum = 0;
	for (unsigned i = 0; i < 11; i++) {
		sum = (uint8_t)((sum >> 1 | sum << 7) + entry[i]);
	}
	if (sum != lfn->checksum) {
		return false;
	}
	size_t units = 0, capacity = lfn->slots * 13;
	while (units < capacity && lfn->name[units] && lfn->name[units] != 0xffff) {
		units++;
	}
	if (!units || units <= capacity - 13 || units > FAT_NAME_MAX) {
		return false;
	}
	if (units < capacity) {
		if (lfn->name[units] != 0) {
			return false;
		}
		for (size_t i = units + 1; i < capacity; i++) {
			if (lfn->name[i] != 0xffff) {
				return false;
			}
		}
	}
	return fat_name_equal(lfn->name, units, name, len);
}

static unsigned
fat_ascii_fold(unsigned ch)
{
	return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}

static bool
fat_short_match(const uint8_t *entry, const char *name, size_t len)
{
	unsigned base = 8, ext = 3;

	while (base && entry[base - 1] == ' ') {
		base--;
	}
	while (ext && entry[8 + ext - 1] == ' ') {
		ext--;
	}
	if (len != base + (ext ? ext + 1 : 0)) {
		return false;
	}
	for (unsigned i = 0; i < base; i++) {
		if (fat_ascii_fold(entry[i]) != fat_ascii_fold((uint8_t)name[i])) {
			return false;
		}
	}
	if (ext && name[base] != '.') {
		return false;
	}
	for (unsigned i = 0; i < ext; i++) {
		if (fat_ascii_fold(entry[8 + i]) != fat_ascii_fold((uint8_t)name[base + 1 + i])) {
			return false;
		}
	}
	return true;
}

static int
fat_find(struct fat_volume *v, uint32_t dir, const char *name, size_t len, bool directory, struct fat_entry *file)
{
	struct fat_lfn lfn = { 0 };
	uint32_t checkpoint = dir, span = 1, seen = 0;
	uint8_t entry[32];

	do {
		uint64_t at = dir ? fat_cluster_offset(v, dir) : v->root;
		uint32_t count = dir ? v->cluster_size / sizeof(entry) : v->root_entries;

		for (uint32_t i = 0; i < count; i++, at += sizeof(entry)) {
			int error = fat_cached(v, at, entry, sizeof(entry));
			if (error || entry[0] == 0) {
				return error ? error : ENOENT;
			}
			if (entry[0] != 0xe5) {
				if (entry[11] == 0x0f) {
					fat_lfn_slot(&lfn, entry);
					continue;
				}
				if (!(entry[11] & 8) && !!(entry[11] & 16) == directory &&
				    (fat_short_match(entry, name, len) || fat_lfn_match(&lfn, entry, name, len))) {
					file->cluster = fat_le16(entry + 26);
					if (v->type == 32) {
						file->cluster |= (uint32_t)(fat_le16(entry + 20) & 0x0fff) << 16;
					}
					file->size = fat_le32(entry + 28);
					return fat_cluster_valid(v, file->cluster) || (!directory && !file->size && !file->cluster)
					       ? 0 : EINVAL;
				}
			}
			lfn.slots = lfn.next = 0;
		}
		if (dir) {
			int error = fat_next(v, dir, &dir);
			if (error || dir == checkpoint) {
				return error ? error : EINVAL;
			}
			/* Brent cycle detection, keeping the directory walk in constant space. */
			if (++seen == span) {
				checkpoint = dir;
				span *= 2;
				seen = 0;
			}
		}
	} while (dir);
	return ENOENT;
}

/* Resolve relative paths from /image, including the subdirectories served by TQFTP. */
static int
fat_lookup(struct fat_volume *v, uint32_t dir, const char *path, struct fat_entry *file)
{
	for (;;) {
		const char *end = path;
		while (*end && *end != '/' && *end != '\\') {
			end++;
		}
		size_t len = (size_t)(end - path);
		if (!len || len > FAT_NAME_MAX * 3 || *end == '\\' ||
		    (len == 1 && path[0] == '.') || (len == 2 && path[0] == '.' && path[1] == '.')) {
			return EINVAL;
		}
		int error = fat_find(v, dir, path, len, *end != 0, file);
		if (error || !*end) {
			return error;
		}
		dir = file->cluster;
		path = end + 1;
	}
}

static int
fat_read_file(struct fat_volume *v, const struct fat_entry *file, uint8_t *dst)
{
	uint32_t left = file->size, cluster = file->cluster;

	if (!left) {
		return cluster == FAT_EOC ? 0 : EINVAL;
	}
	if (left > (uint64_t)v->clusters * v->cluster_size || !fat_cluster_valid(v, cluster)) {
		return EINVAL;
	}
	while (left) {
		uint32_t start = cluster, run = 0, next;
		do {
			int error = fat_next(v, cluster, &next);
			if (error) {
				return error;
			}
			uint32_t take = left < v->cluster_size ? left : v->cluster_size;
			run += take;
			left -= take;
			if ((next == FAT_EOC) != (left == 0)) {
				return EINVAL; /* a short, overlong or cyclic chain */
			}
			cluster++;
		} while (left && next == cluster && run < (1u << 20));
		int error = v->read(v->context, fat_cluster_offset(v, start), dst, run);
		if (error) {
			return error;
		}
		dst += run;
		cluster = next;
	}
	return 0;
}

#endif
