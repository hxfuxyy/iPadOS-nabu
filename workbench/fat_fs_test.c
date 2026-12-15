#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../fs/fat/fat_core.h"

struct mem_vol {
	uint8_t *data;
	size_t size;
	uint32_t sector_size;
	bool unplugged;
};

static int
mem_read(void *ctx, uint64_t off, void *buf, size_t len)
{
	struct mem_vol *m = (struct mem_vol *)ctx;
	if (m->unplugged) return ENXIO;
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
	bm[0] = 0x03u;

	uint8_t *root = img + heap_off * bps + csize;
	root[0] = 0x81u;
	root[1] = EXFAT_FLAG_ALLOC_POSS | EXFAT_FLAG_NO_FAT_CHAIN;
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

int
main(void)
{
	test_invalid_images();
	test_fat32_roundtrip();
	test_exfat_roundtrip();
	puts("fat_fs_test: ok");
	return 0;
}
