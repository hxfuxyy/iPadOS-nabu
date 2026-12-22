#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../fs/fat/fat_core.h"
#include "../fs/fat/fat_nfc.h"

struct mem_vol {
	uint8_t *data;
	size_t size;
	uint32_t sector_size;
	bool unplugged;
	bool read_timeout;
	uint64_t fail_at;
	size_t reads;
};

static int
mem_read(void *ctx, uint64_t off, void *buf, size_t len)
{
	struct mem_vol *m = (struct mem_vol *)ctx;
	if (m->unplugged) return ENXIO;
	m->reads++;
	if (m->read_timeout) return ETIMEDOUT;
	assert((off % m->sector_size) == 0u);
	assert((len % m->sector_size) == 0u);
	if (off > m->size || len > m->size - (size_t)off) return EIO;
	memcpy(buf, m->data + off, len);
	return 0;
}

static int
mem_write(void *ctx, uint64_t off, const void *buf, size_t len)
{
	struct mem_vol *m = (struct mem_vol *)ctx;
	if (m->unplugged) return ENXIO;
	assert((off % m->sector_size) == 0u);
	assert((len % m->sector_size) == 0u);
	if (off > m->size || len > m->size - (size_t)off) return EIO;
	if (m->fail_at && off == m->fail_at) return EIO;
	memcpy(m->data + off, buf, len);
	return 0;
}

static int
mem_sync(void *ctx)
{
	struct mem_vol *m = (struct mem_vol *)ctx;
	return m->unplugged ? ENXIO : 0;
}

static void *
host_alloc(size_t len)
{
	return calloc(1u, len ? len : 1u);
}

static void
host_free(void *ptr, size_t len)
{
	(void)len;
	free(ptr);
}

static void
put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)(v >> 8);
}

static void
put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void
put64(uint8_t *p, uint64_t v)
{
	put32(p, (uint32_t)(v & 0xffffffffu));
	put32(p + 4u, (uint32_t)(v >> 32));
}

struct list_ctx {
	char names[16][128];
	size_t count;
};

static int
collect_names(void *ctx, const char *name, size_t name_len, const struct fat_node_info *info)
{
	(void)info;
	struct list_ctx *lc = (struct list_ctx *)ctx;
	if (lc->count < 16u) {
		size_t n = name_len < 127u ? name_len : 127u;
		memcpy(lc->names[lc->count], name, n);
		lc->names[lc->count][n] = '\0';
		lc->count++;
	}
	return 0;
}

static bool
list_has(const struct list_ctx *lc, const char *name)
{
	for (size_t i = 0u; i < lc->count; i++) {
		if (strcmp(lc->names[i], name) == 0) return true;
	}
	return false;
}

static uint8_t *
make_fat32_image(size_t *out_size)
{
	const uint32_t bps = 512u;
	const uint32_t spc = 1u;
	const uint32_t rsvd = 32u;
	const uint32_t nfats = 2u;
	const uint32_t clusters = 65600u;
	const uint32_t fat_secs = ((clusters + 2u) * 4u + bps - 1u) / bps;
	const uint32_t tot_secs = rsvd + nfats * fat_secs + clusters * spc;
	size_t sz = (size_t)tot_secs * bps;
	uint8_t *img = (uint8_t *)calloc(1u, sz);
	assert(img != NULL);

	img[0] = 0xebu; img[1] = 0x58u; img[2] = 0x90u;
	memcpy(img + 3u, "MSDOS5.0", 8u);
	put16(img + 11u, (uint16_t)bps);
	img[13] = (uint8_t)spc;
	put16(img + 14u, (uint16_t)rsvd);
	img[16] = (uint8_t)nfats;
	put32(img + 32u, tot_secs);
	put32(img + 36u, fat_secs);
	put32(img + 44u, 2u);
	put16(img + 48u, 1u);
	img[66] = 0x29u;
	put32(img + 67u, 0x12345678u);
	memcpy(img + 71u, "TESTFAT32  ", 11u);
	memcpy(img + 82u, "FAT32   ", 8u);
	img[510] = 0x55u; img[511] = 0xaau;

	uint8_t *fsi = img + bps;
	put32(fsi, 0x41615252u);
	put32(fsi + 484u, 0x61417272u);
	put32(fsi + 488u, clusters - 1u);
	put32(fsi + 492u, 3u);
	fsi[510] = 0x55u; fsi[511] = 0xaau;

	for (uint32_t f = 0u; f < nfats; f++) {
		uint8_t *fat = img + (rsvd + f * fat_secs) * bps;
		put32(fat + 0u, 0x0ffffff8u);
		put32(fat + 4u, 0x0fffffffu);
		put32(fat + 8u, 0x0fffffffu);
	}

	*out_size = sz;
	return img;
}

static uint8_t *
make_exfat_image(size_t *out_size)
{
	const uint32_t bps = 512u;
	const uint32_t spc = 8u;
	const uint32_t csize = bps * spc;
	const uint32_t fat_off = 24u;
	const uint32_t fat_len = 8u;
	const uint32_t heap_off = 32u;
	const uint32_t clusters = 256u;
	const uint32_t tot_secs = heap_off + clusters * spc;
	size_t sz = (size_t)tot_secs * bps;
	uint8_t *img = (uint8_t *)calloc(1u, sz);
	assert(img != NULL);

	img[0] = 0xebu; img[1] = 0x76u; img[2] = 0x90u;
	memcpy(img + 3u, "EXFAT   ", 8u);
	put64(img + 72u, tot_secs);
	put32(img + 80u, fat_off);
	put32(img + 84u, fat_len);
	put32(img + 88u, heap_off);
	put32(img + 92u, clusters);
	put32(img + 96u, 3u);
	put32(img + 100u, 0x87654321u);
	put16(img + 104u, 0x0100u);
	img[108] = 9u;
	img[109] = 3u;
	img[110] = 1u;
	img[510] = 0x55u; img[511] = 0xaau;

	uint8_t *fat = img + fat_off * bps;
	put32(fat + 0u, 0xfffffff8u);
	put32(fat + 4u, 0xffffffffu);
	put32(fat + 8u, 0xffffffffu);
	put32(fat + 12u, 0xffffffffu);

	uint8_t *bm = img + heap_off * bps;
	bm[0] = 0x07u;
	put32(fat + 16, 0xffffffffu);
	uint8_t *table = bm + 2 * csize;
	for (unsigned i = 0; i < 128; i++)
		put16(table + 2 * i, i >= 'a' && i <= 'z' ? i - 32 : i);
	put16(table + 256, 0xffff);
	put16(table + 258, 65536 - 128);
	uint32_t sum = 0;
	for (unsigned i = 0; i < 260; i++) sum = ((sum >> 1) | (sum << 31)) + table[i];

	uint8_t *root = img + heap_off * bps + csize;
	root[0] = 0x81u;
	root[64] = 0x82;
	put32(root + 68, sum);
	put32(root + 84, 4);
	put64(root + 88, 260);
	sum = 0;
	for (unsigned i = 0; i < 11 * bps; i++)
		if (i != 106 && i != 107 && i != 112) sum = ((sum >> 1) | (sum << 31)) + img[i];
	for (unsigned i = 11 * bps; i < 12 * bps; i += 4) put32(img + i, sum);
	put32(root + 20u, 2u);
	put64(root + 24u, (clusters + 7u) / 8u);

	uint8_t *lbl = root + 32u;
	lbl[0] = 0x83u;
	lbl[1] = 8u;
	const char *name = "EXFATDRV";
	for (unsigned i = 0u; i < 8u; i++) {
		put16(lbl + 2u + i * 2u, (uint16_t)name[i]);
	}

	*out_size = sz;
	return img;
}

struct directory_page {
	uint32_t next;
	unsigned count;
	unsigned total;
};

static int
collect_directory_page(void *ctx, const char *name, size_t len,
    const struct fat_node_info *info)
{
	struct directory_page *page = ctx;
	if (page->count == 7) return EEXIST;
	char expected[16];
	int n = snprintf(expected, sizeof(expected), "F%03u.TXT", page->total);
	assert(n > 0 && len == (size_t)n && memcmp(name, expected, len) == 0);
	page->next = info->lfn_start_index + info->entry_count + 2u;
	page->count++;
	page->total++;
	return 0;
}

static void
test_populated_mount_reads(bool exfat)
{
	size_t size;
	uint8_t *img = exfat ? make_exfat_image(&size) : make_fat32_image(&size);
	struct mem_vol mv = { .data = img, .size = size, .sector_size = 512u };
	struct fat_io io = {
		.ctx = &mv, .read = mem_read, .write = mem_write, .sync = mem_sync,
		.alloc = host_alloc, .free = host_free,
	};
	struct fat_vol vol;
	struct fat_node_info root, file;
	assert(fat_mount(&vol, &io, FAT_KIND_ANY, false) == 0);
	fat_root_info(&vol, &root);
	unsigned total = exfat ? 81u : 80u;
	for (unsigned i = 0; i < total; i++) {
		char name[16];
		int len = snprintf(name, sizeof(name), "F%03u.TXT", i);
		assert(fat_create(&vol, &root, name, (size_t)len, false, 1700000000, &file) == 0);
		size_t written;
		assert(fat_write_file(&vol, &file, 0, "x", 1, &written, 1700000000) == 0);
		assert(written == 1);
	}
	assert(fat_unmount(&vol) == 0);
	mv.reads = 0;
	assert(fat_mount(&vol, &io, FAT_KIND_ANY, false) == 0);
	assert(mv.reads < 80);
	fat_root_info(&vol, &root);
	mv.reads = 0;
	assert(fat_lookup(&vol, &root, "F079.TXT", 8, &file) == 0);
	assert(file.size == 1);
	assert(mv.reads == 0);
	mv.reads = 0;
	struct directory_page page = {0};
	int error;
	do {
		page.count = 0;
		uint32_t start = page.next;
		error = fat_readdir_from(&vol, &root, start > 2 ? start - 2 : 0,
		    collect_directory_page, &page);
		assert(page.count && page.next > start && page.total <= total);
	} while (error == EEXIST);
	assert(error == 0 && page.total == total);
	assert(mv.reads == 0);
	assert(fat_unlink(&vol, &root, "F079.TXT", 8, false) == 0);
	assert(fat_lookup(&vol, &root, "F079.TXT", 8, &file) == ENOENT);
	assert(fat_unmount(&vol) == 0);
	free(img);
}

static void
test_fat32_roundtrip(void)
{
	size_t img_size = 0u;
	uint8_t *img = make_fat32_image(&img_size);
	struct mem_vol mv = { .data = img, .size = img_size, .sector_size = 512u, .unplugged = false };
	struct fat_io io = {
		.ctx = &mv, .read = mem_read, .write = mem_write, .sync = mem_sync,
		.alloc = host_alloc, .free = host_free,
	};

	struct fat_vol vol;
	assert(fat_mount(&vol, &io, FAT_KIND_ANY, false) == 0);
	assert(vol.kind == FAT_KIND_FAT32);
	assert(strcmp(vol.volume_label, "TESTFAT32") == 0);

	struct fat_node_info root;
	fat_root_info(&vol, &root);

	struct fat_node_info f1;
	assert(fat_create(&vol, &root, "hello.txt", 9u, false, 1700000000LL, &f1) == 0);
	uint8_t payload[2000];
	for (size_t i = 0u; i < sizeof(payload); i++) payload[i] = (uint8_t)(i * 37u + 13u);
	size_t written = 0u;
	assert(fat_write_file(&vol, &f1, 0u, payload, sizeof(payload), &written, 1700000005LL) == 0);
	assert(written == sizeof(payload));
	assert(f1.size == sizeof(payload));

	uint8_t rd[2000];
	size_t got = 0u;
	assert(fat_read_file(&vol, &f1, 0u, rd, sizeof(rd), &got) == 0);
	assert(got == sizeof(payload));
	assert(memcmp(rd, payload, sizeof(payload)) == 0);

	const char *lfn = "Long File Name 2026.txt";
	struct fat_node_info f2;
	assert(fat_create(&vol, &root, lfn, strlen(lfn), false, 1700000010LL, &f2) == 0);
	assert(fat_write_file(&vol, &f2, 0u, "abc", 3u, &written, 1700000010LL) == 0);

	struct fat_node_info looked;
	assert(fat_lookup(&vol, &root, "long file name 2026.txt", strlen(lfn), &looked) == 0);
	assert(looked.size == 3u);

	struct list_ctx lc = { .count = 0u };
	assert(fat_readdir(&vol, &root, collect_names, &lc) == 0);
	assert(list_has(&lc, "hello.txt"));
	assert(list_has(&lc, lfn));

	uint32_t free_before = vol.free_clusters;
	assert(fat_truncate(&vol, &f1, 100u, 1700000020LL) == 0);
	assert(f1.size == 100u);
	assert(vol.free_clusters > free_before);

	struct fat_node_info sub;
	assert(fat_create(&vol, &root, "SubFolder", 9u, true, 1700000030LL, &sub) == 0);
	assert(fat_rename(&vol, &root, "hello.txt", 9u, &sub, "moved.txt", 9u, 1700000035LL) == 0);
	assert(fat_lookup(&vol, &root, "hello.txt", 9u, &looked) == ENOENT);
	assert(fat_lookup(&vol, &sub, "moved.txt", 9u, &looked) == 0);
	assert(looked.size == 100u);

	assert(fat_unlink(&vol, &root, "SubFolder", 9u, true) == ENOTEMPTY);
	assert(fat_unlink(&vol, &sub, "moved.txt", 9u, false) == 0);
	assert(fat_unlink(&vol, &root, "SubFolder", 9u, true) == 0);

	fat_unmount(&vol);

	struct fat_vol vol2;
	assert(fat_mount(&vol2, &io, FAT_KIND_ANY, false) == 0);
	fat_root_info(&vol2, &root);
	assert(fat_lookup(&vol2, &root, lfn, strlen(lfn), &looked) == 0);
	char small[8] = { 0 };
	assert(fat_read_file(&vol2, &looked, 0u, small, 3u, &got) == 0);
	assert(got == 3u && memcmp(small, "abc", 3u) == 0);

	mv.unplugged = true;
	assert(fat_read_file(&vol2, &looked, 0u, small, 3u, &got) == ENXIO);
	fat_unmount(&vol2);
	free(img);
}

static void
test_exfat_roundtrip(void)
{
	size_t img_size = 0u;
	uint8_t *img = make_exfat_image(&img_size);
	struct mem_vol mv = { .data = img, .size = img_size, .sector_size = 512u, .unplugged = false };
	struct fat_io io = {
		.ctx = &mv, .read = mem_read, .write = mem_write, .sync = mem_sync,
		.alloc = host_alloc, .free = host_free,
	};

	struct fat_vol vol;
	assert(fat_mount(&vol, &io, FAT_KIND_EXFAT, false) == 0);
	assert(vol.kind == FAT_KIND_EXFAT);
	assert(strcmp(vol.volume_label, "EXFATDRV") == 0);

	struct fat_node_info root;
	fat_root_info(&vol, &root);

	struct fat_node_info f1, f2;
	const char *n1 = "Photos 2026 Vacation.jpg";
	assert(fat_create(&vol, &root, n1, strlen(n1), false, 1700001000LL, &f1) == 0);
	uint8_t blk1[4096];
	memset(blk1, 0x5au, sizeof(blk1));
	size_t written = 0u;
	assert(fat_write_file(&vol, &f1, 0u, blk1, sizeof(blk1), &written, 1700001001LL) == 0);
	assert((f1.exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) != 0u);

	assert(fat_create(&vol, &root, "blocker.bin", 11u, false, 1700001002LL, &f2) == 0);
	assert(fat_write_file(&vol, &f2, 0u, blk1, sizeof(blk1), &written, 1700001002LL) == 0);

	uint8_t blk2[6000];
	for (size_t i = 0u; i < sizeof(blk2); i++) blk2[i] = (uint8_t)(i ^ 0xa5u);
	assert(fat_write_file(&vol, &f1, sizeof(blk1), blk2, sizeof(blk2), &written, 1700001005LL) == 0);
	assert((f1.exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN) == 0u);
	assert(f1.size == sizeof(blk1) + sizeof(blk2));

	uint8_t check[10096];
	size_t got = 0u;
	assert(fat_read_file(&vol, &f1, 0u, check, sizeof(check), &got) == 0);
	assert(got == sizeof(check));
	assert(memcmp(check, blk1, sizeof(blk1)) == 0);
	assert(memcmp(check + sizeof(blk1), blk2, sizeof(blk2)) == 0);

	struct fat_node_info dir;
	assert(fat_create(&vol, &root, "Videos", 6u, true, 1700001010LL, &dir) == 0);
	assert(fat_rename(&vol, &root, "blocker.bin", 11u, &dir, "moved.bin", 9u, 1700001015LL) == 0);
	assert(fat_unlink(&vol, &root, "Videos", 6u, true) == ENOTEMPTY);
	assert(fat_unlink(&vol, &dir, "moved.bin", 9u, false) == 0);
	assert(fat_unlink(&vol, &root, "Videos", 6u, true) == 0);

	fat_unmount(&vol);

	struct fat_vol ro_vol;
	assert(fat_mount(&ro_vol, &io, FAT_KIND_EXFAT, true) == 0);
	fat_root_info(&ro_vol, &root);
	struct fat_node_info looked;
	assert(fat_lookup(&ro_vol, &root, "photos 2026 vacation.jpg", strlen(n1), &looked) == 0);
	assert(looked.size == sizeof(check));
	assert(fat_create(&ro_vol, &root, "nope.txt", 8u, false, 1700001020LL, NULL) == EROFS);
	fat_unmount(&ro_vol);
	free(img);
}

static void
test_invalid_images(void)
{
	uint8_t zeros[4096];
	memset(zeros, 0, sizeof(zeros));
	struct mem_vol mv = { .data = zeros, .size = sizeof(zeros), .sector_size = 512u, .unplugged = false };
	struct fat_io io = {
		.ctx = &mv, .read = mem_read, .write = mem_write, .sync = mem_sync,
		.alloc = host_alloc, .free = host_free,
	};
	struct fat_vol vol;
	assert(fat_mount(&vol, &io, FAT_KIND_ANY, false) == EINVAL);
}

static struct fat_io
mem_io(struct mem_vol *mv)
{
	return (struct fat_io){ .ctx = mv, .read = mem_read, .write = mem_write,
	    .sync = mem_sync, .alloc = host_alloc, .free = host_free,
	    .block_size = mv->sector_size, .device_bytes = mv->size };
}

static uint32_t
get32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void
test_corruption(void)
{
	struct mem_vol m = { .sector_size = 512 };
	m.data = make_fat32_image(&m.size);
	struct fat_io io = mem_io(&m);
	struct fat_vol v;
	struct fat_node_info root, x, y;
	uint8_t *fat = m.data + 32 * 512;
	uint32_t fatlen = get32(m.data + 36);
	put32(m.data + 36, 1);
	assert(fat_mount(&v, &io, 0, false) != 0);
	put32(m.data + 36, fatlen);
	put32(fat + 8, 2);
	assert(fat_mount(&v, &io, 0, false) != 0);
	put16(m.data + 40, 0x81);
	put32(m.data + 512 + 488, 1);
	assert(fat_mount(&v, &io, 0, false) == 0);
	assert(v.free_clusters == 65599);
	fat_root_info(&v, &root);
	assert(fat_create(&v, &root, "a", 1, false, 0, &x) == 0);
	assert(fat_write_file(&v, &x, 0, "A", 1, NULL, 0) == 0);
	assert(get32(fat + 12) == 0 && get32(m.data + 512 + 488) == 65598);
	assert(fat_create(&v, &root, "b", 1, false, 0, &y) == 0);
	uint8_t *entry = m.data + v.data_offset;
	memcpy(entry + 32 + 26, entry + 26, 6);
	fat_unmount(&v);
	assert(fat_mount(&v, &io, 0, false) != 0);
	free(m.data);

	m.data = make_exfat_image(&m.size);
	io = mem_io(&m);
	m.data[120] ^= 1;
	assert(fat_mount(&v, &io, 0, false) != 0);
	m.data[120] ^= 1;
	uint8_t *bitmap = m.data + 32 * 512;
	bitmap[0] &= ~2u;
	assert(fat_mount(&v, &io, 0, false) != 0);
	bitmap[0] |= 2;
	assert(!fat_mount(&v, &io, 0, false));
	fat_root_info(&v, &root);
	assert(!fat_create(&v, &root, "dir", 3, true, 0, &x));
	assert(!fat_create(&v, &root, "file", 4, false, 0, &y));
	assert(!fat_write_file(&v, &y, 0, "guard", 5, NULL, 0));
	assert(fat_truncate(&v, &y, UINT64_MAX, 0) == EFBIG);
	assert(fat_write_file(&v, &y, UINT64_MAX, "a", 1, NULL, 0) == EFBIG);
	assert(fat_rename(&v, &root, "dir", 3, &x, "loop", 4, 0) == EINVAL);
	for (int i = 0; i < 50; i++) {
		char name[16];
		int len = snprintf(name, sizeof(name), "item%d", i);
		assert(!fat_create(&v, &x, name, len, false, 0, NULL));
	}
	assert(x.size == 8192 && !(x.exfat_flags & EXFAT_FLAG_NO_FAT_CHAIN));
	uint8_t *primary = bitmap + 4096 + y.dir_entry_index * 32;
	fat_unmount(&v);
	assert(!fat_mount(&v, &io, 0, false));
	char guard[5];
	assert(!fat_read_file(&v, &y, 0, guard, 5, NULL) && !memcmp(guard, "guard", 5));
	m.unplugged = true;
	assert(fat_write_file(&v, &y, 5, "X", 1, NULL, 0) == ENXIO);
	m.unplugged = false;
	assert(fat_sync(&v) == ENXIO && fat_truncate(&v, &y, 0, 0) == ENXIO);
	fat_unmount(&v);
	put64(primary + 40, 1);
	uint16_t checksum = 0;
	for (size_t i = 0; i < 96; i++)
		if (i != 2 && i != 3) checksum = (uint16_t)((checksum >> 1) + ((checksum & 1) << 15) + primary[i]);
	put16(primary + 2, checksum);
	assert(!fat_mount(&v, &io, 0, false));
	assert(!fat_lookup(&v, &root, "file", 4, &y) && y.valid_size == 1);
	assert(!fat_write_file(&v, &y, 4, "X", 1, NULL, 0));
	assert(!fat_read_file(&v, &y, 0, guard, 5, NULL) && !memcmp(guard, "g\0\0\0X", 5));
	assert(!fat_unmount(&v));
	primary[2] ^= 1;
	assert(fat_mount(&v, &io, 0, false) != 0);
	free(m.data);
}

static void
test_random(bool exfat)
{
	struct mem_vol m = { .sector_size = 512 };
	m.data = exfat ? make_exfat_image(&m.size) : make_fat32_image(&m.size);
	struct fat_io io = mem_io(&m);
	struct fat_vol v;
	struct fat_node_info root, x;
	assert(!fat_mount(&v, &io, 0, false));
	fat_root_info(&v, &root);
	enum { N = 8, CAP = 12288 };
	struct model { bool present; size_t len; uint8_t bytes[CAP]; } files[N] = {0};
	uint32_t seed = 171;
	uint32_t initial = v.free_clusters;
	for (unsigned step = 0; step < 800; step++) {
		seed = seed * 1664525u + 1013904223u;
		unsigned i = (seed >> 9) % N;
		char name = 'a' + i;
		struct model *f = files + i;
		size_t pos = (seed >> 12) % CAP;
		if (!f->present) {
			assert(!fat_create(&v, &root, &name, 1, false, 0, &x));
			f->present = true;
		} else {
			assert(!fat_lookup(&v, &root, &name, 1, &x));
			switch (seed >> 29) {
			case 0:
				assert(!fat_unlink(&v, &root, &name, 1, false));
				memset(f, 0, sizeof(*f));
				break;
			case 1: {
				unsigned j = (i + 1) % N;
				char dest = 'a' + j;
				assert(!fat_rename(&v, &root, &name, 1, &root, &dest, 1, 0));
				files[j] = *f;
				memset(f, 0, sizeof(*f));
				break;
			}
			case 2: case 3: case 4:
				assert(!fat_truncate(&v, &x, pos, 0));
				if (pos < f->len) memset(f->bytes + pos, 0, f->len - pos);
				f->len = pos;
				break;
			default:
				f->bytes[pos] = (uint8_t)seed;
				assert(!fat_write_file(&v, &x, pos, f->bytes + pos, 1, NULL, 0));
				if (f->len <= pos) f->len = pos + 1;
			}
		}
		if (step % 20 != 19) continue;
		assert(!fat_sync(&v));
		fat_unmount(&v);
		assert(!fat_mount(&v, &io, 0, false));
		fat_root_info(&v, &root);
		uint32_t used = 0;
		for (unsigned j = 0; j < N; j++) {
			char key = 'a' + j;
			int err = fat_lookup(&v, &root, &key, 1, &x);
			assert(err == (files[j].present ? 0 : ENOENT));
			if (err) continue;
			uint8_t data[CAP];
			size_t got;
			assert(x.size == files[j].len);
			assert(!fat_read_file(&v, &x, 0, data, CAP, &got));
			assert(got == x.size && !memcmp(data, files[j].bytes, got));
			used += (got + v.cluster_size - 1) / v.cluster_size;
		}
		assert(initial == v.free_clusters + used);
		if (!exfat) {
			assert(!memcmp(m.data + v.fat_offset, m.data + v.fat_offset + v.fat_size, v.fat_size));
			assert(get32(m.data + 512 + 488) == v.free_clusters);
		}
	}
	fat_unmount(&v);
	free(m.data);
}

static void
test_fixed_root(bool fat12)
{
	uint32_t clusters = fat12 ? 500 : 5000;
	uint32_t sectors = fat12 ? 2 : 20;
	struct mem_vol m = { .sector_size = 512, .size = (clusters + 2 * sectors + 2) * 512 };
	m.data = calloc(1, m.size);
	assert(m.data);
	uint8_t *bs = m.data;
	bs[0] = 0xeb;
	put16(bs + 11, 512);
	bs[13] = 1;
	put16(bs + 14, 1);
	bs[16] = 2;
	put16(bs + 17, 16);
	put16(bs + 19, m.size / 512);
	bs[21] = 0xf8;
	put16(bs + 22, sectors);
	put16(bs + 510, 0xaa55);
	uint8_t *fat = bs + 512;
	put32(fat, fat12 ? 0xfffff8 : 0xfffffff8);
	memcpy(fat + sectors * 512, fat, sectors * 512);
	struct fat_io io = mem_io(&m);
	struct fat_vol v;
	struct fat_node_info root, x;
	assert(!fat_mount(&v, &io, fat12 ? FAT_KIND_FAT12 : FAT_KIND_FAT16, false));
	fat_root_info(&v, &root);
	v.next_free = 340;
	assert(!fat_create(&v, &root, "one", 3, false, 0, &x));
	assert(!fat_write_file(&v, &x, 1024, "x", 1, NULL, 0));
	assert(x.first_cluster == 340 && v.free_clusters == clusters - 3);
	if (fat12) {
		assert(fat[510] == 0x55 && fat[511] == 0x61 && fat[512] == 0x15);
	}
	assert(!memcmp(fat, fat + sectors * 512, sectors * 512));
	assert(fat_truncate(&v, &x, clusters * 512u + 1u, 0) == EFBIG);
	assert(!fat_create(&v, &root, "two", 3, false, 0, NULL));
	assert(!fat_lookup(&v, &root, "two", 3, &x));
	assert(fat_truncate(&v, &x, clusters * 512u, 0) == ENOSPC);
	assert(!x.first_cluster && v.free_clusters == clusters - 3);
	for (char c = 'a'; c < 'o'; c++)
		assert(!fat_create(&v, &root, &c, 1, false, 0, NULL));
	assert(fat_create(&v, &root, "full", 4, true, 0, NULL) == ENOSPC);
	assert(v.free_clusters == clusters - 3);
	assert(!fat_rename(&v, &root, "one", 3, &root, "two", 3, 0));
	assert(!fat_sync(&v));
	fat_unmount(&v);
	assert(!fat_mount(&v, &io, 0, false));
	fat_root_info(&v, &root);
	assert(!fat_lookup(&v, &root, "two", 3, &x));
	assert(x.size == 1025);
	assert(!fat_unlink(&v, &root, "two", 3, false));
	assert(v.free_clusters == clusters);
	fat_unmount(&v);
	fat[20] ^= 1;
	assert(fat_mount(&v, &io, 0, false) == EIO);
	free(m.data);
}

static void
test_forced_detach(void)
{
	struct mem_vol m = { .sector_size = 512 };
	m.data = make_exfat_image(&m.size);
	struct fat_io io = mem_io(&m);
	struct fat_vol v;
	struct fat_node_info root, x;
	assert(!fat_mount(&v, &io, 0, false));
	fat_root_info(&v, &root);
	assert(!fat_create(&v, &root, "data", 4, false, 0, &x));
	assert(v.dirty && v.bitmap && v.upcase);
	v.io.read = NULL;
	v.io.write = NULL;
	v.io.sync = NULL;
	fat_discard(&v);
	assert(!v.bitmap && !v.upcase && (m.data[106] & 2));
	free(m.data);
}

static void
test_write_fault(void)
{
	struct mem_vol m = { .sector_size = 512 };
	m.data = make_fat32_image(&m.size);
	struct fat_io io = mem_io(&m);
	struct fat_vol v;
	struct fat_node_info root, x;
	assert(!fat_mount(&v, &io, 0, false));
	fat_root_info(&v, &root);
	assert(!fat_create(&v, &root, "Long file name", 14, false, 0, &x));
	assert(!fat_write_file(&v, &x, 0, "data", 4, NULL, 0));
	assert(!(m.data[v.fat_offset + 7] & 8));
	assert(!fat_sync(&v));
	assert(m.data[v.fat_offset + 7] & 8);
	uint8_t *lfn = m.data + v.data_offset;
	lfn[13] ^= 1;
	assert(fat_lookup(&v, &root, "Long file name", 14, NULL) == ENOENT);
	lfn[13] ^= 1;
	m.fail_at = v.data_offset;
	assert(fat_truncate(&v, &x, 0, 0) == EIO);
	assert(x.size == 4 && get32(m.data + v.fat_offset + x.first_cluster * 4) == 0x0fffffff);
	assert(fat_sync(&v) == EIO);
	assert(fat_unmount(&v) == EIO);
	assert(fat_mount(&v, &io, 0, false) == EIO);
	assert(!fat_mount(&v, &io, 0, true));
	fat_root_info(&v, &root);
	assert(!fat_lookup(&v, &root, "Long file name", 14, &x) && x.size == 4);
	fat_unmount(&v);
	free(m.data);
}

static void
test_nfc_compose(void)
{
	char out[64];
	size_t n = 0u;
	const char *nfd_yi = "\xd0\xb8\xcc\x86" "a\xd1\x96\xcc\x88";
	assert(fat_nfc_compose(nfd_yi, strlen(nfd_yi), out, sizeof(out), &n));
	assert(n == 5u && strcmp(out, "\xd0\xb9" "a\xd1\x97") == 0);
	const char *nfd_e = "Cafe\xcc\x81.txt";
	assert(fat_nfc_compose(nfd_e, strlen(nfd_e), out, sizeof(out), &n));
	assert(strcmp(out, "Caf\xc3\xa9.txt") == 0);
	const char *nfd_viet = "e\xcc\xa3\xcc\x82";
	assert(fat_nfc_compose(nfd_viet, strlen(nfd_viet), out, sizeof(out), &n));
	assert(strcmp(out, "\xe1\xbb\x87") == 0);
	const char *nfd_yo = "\xd0\x95\xcc\x88";
	assert(fat_nfc_compose(nfd_yo, strlen(nfd_yo), out, sizeof(out), &n));
	assert(strcmp(out, "\xd0\x81") == 0);
	assert(!fat_nfc_compose("plain.txt", 9u, out, sizeof(out), &n));
	assert(!fat_nfc_compose("\xd0\xb9", 2u, out, sizeof(out), &n));
	assert(!fat_nfc_compose("\xcc\x81x", 3u, out, sizeof(out), &n));
	assert(!fat_nfc_compose("q\xcc\x81", 3u, out, sizeof(out), &n));
	assert(!fat_nfc_compose("e\xcc", 2u, out, sizeof(out), &n));
	assert(!fat_nfc_compose(nfd_e, strlen(nfd_e), out, 4u, &n));
	const char *mixed = "\xd0\xb8\xcc\x86\xcc\x81";
	assert(fat_nfc_compose(mixed, strlen(mixed), out, sizeof(out), &n));
	assert(strcmp(out, "\xd0\xb9\xcc\x81") == 0);
	for (size_t i = 1u; i < sizeof(fat_nfc_pairs) / sizeof(fat_nfc_pairs[0]); i++) {
		uint32_t a = ((uint32_t)fat_nfc_pairs[i - 1u].base << 16) | fat_nfc_pairs[i - 1u].mark;
		uint32_t b = ((uint32_t)fat_nfc_pairs[i].base << 16) | fat_nfc_pairs[i].mark;
		assert(a < b);
	}
}

static void
test_formatted_volume(const char *path)
{
	FILE *fp = fopen(path, "rb");
	assert(fp);
	assert(fseek(fp, 0, SEEK_END) == 0);
	long size = ftell(fp);
	assert(size > 0 && fseek(fp, 0, SEEK_SET) == 0);
	struct mem_vol mv = { .size = (size_t)size, .sector_size = 512u };
	mv.data = malloc(mv.size);
	assert(mv.data && fread(mv.data, 1, mv.size, fp) == mv.size);
	assert(fclose(fp) == 0);
	struct fat_io io = mem_io(&mv);
	struct fat_vol vol;
	struct fat_node_info root;
	assert(fat_mount(&vol, &io, FAT_KIND_FAT32, true) == 0);
	fat_root_info(&vol, &root);
	assert(vol.cluster_size == 512u);
	for (unsigned pass = 0; pass < 2; pass++) {
		mv.reads = 0;
		mv.read_timeout = pass != 0;
		struct directory_page page = {0};
		int error;
		unsigned calls = 0;
		do {
			page.count = 0;
			uint32_t start = page.next;
			error = fat_readdir_from(&vol, &root, start > 2 ? start - 2 : 0,
			    collect_directory_page, &page);
			assert(page.count && page.next > start);
			assert(++calls <= 12);
		} while (error == EEXIST);
		printf("formatted FAT32%s: %u entries, %u pages, %zu device reads\n",
		    mv.read_timeout ? " (read timeout injected)" : "",
		    page.total, calls, mv.reads);
		assert(error == 0 && page.total == 81 && mv.reads == 0);
	}
	assert(fat_unmount(&vol) == 0);
	free(mv.data);
}

int
main(int argc, char **argv)
{
	if (argc == 2) {
		test_formatted_volume(argv[1]);
		puts("fat_fs_test: formatted FAT32 bulk enumeration ok");
		return 0;
	}
	assert(argc == 1);
	test_invalid_images();
	test_fixed_root(true);
	test_fixed_root(false);
	test_forced_detach();
	test_write_fault();
	test_corruption();
	test_random(false);
	test_random(true);
	test_populated_mount_reads(false);
	test_populated_mount_reads(true);
	test_fat32_roundtrip();
	test_exfat_roundtrip();
	test_nfc_compose();
	puts("fat_fs_test: ok");
	return 0;
}
