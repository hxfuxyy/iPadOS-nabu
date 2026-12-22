#ifndef HAKIOS_FAT_CORE_H
#define HAKIOS_FAT_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FAT_ROOT_INO            2ULL
#define FAT_MAX_NAME_UTF8       768u
#define FAT_MAX_NAME_UTF16      255u

#define FAT_ATTR_READ_ONLY      0x01u
#define FAT_ATTR_HIDDEN         0x02u
#define FAT_ATTR_SYSTEM         0x04u
#define FAT_ATTR_VOLUME_ID      0x08u
#define FAT_ATTR_DIRECTORY      0x10u
#define FAT_ATTR_ARCHIVE        0x20u
#define FAT_ATTR_LFN            0x0fu

#define EXFAT_FLAG_ALLOC_POSS   0x01u
#define EXFAT_FLAG_NO_FAT_CHAIN 0x02u

enum fat_kind {
	FAT_KIND_ANY   = 0,
	FAT_KIND_FAT12 = 1,
	FAT_KIND_FAT16 = 2,
	FAT_KIND_FAT32 = 3,
	FAT_KIND_EXFAT = 4,
};

struct fat_io {
	void *ctx;
	int (*read)(void *ctx, uint64_t off, void *buf, size_t len);
	int (*write)(void *ctx, uint64_t off, const void *buf, size_t len);
	int (*sync)(void *ctx);
	void *(*alloc)(size_t len);
	void (*free)(void *ptr, size_t len);
	uint32_t block_size;
	uint64_t device_bytes;
};

#define FAT_DIRENT_SIZE         32u
#define FAT_ROOT_CACHE_SIZE     65536u

struct fat_vol {
	struct fat_io io;
	enum fat_kind kind;
	bool read_only;
	uint32_t bytes_per_sector;
	uint32_t sectors_per_cluster;
	uint32_t cluster_size;
	uint64_t total_sectors;
	uint32_t cluster_count;
	uint64_t fat_offset;
	uint64_t fat_size;
	uint32_t num_fats;
	uint64_t data_offset;
	uint64_t root_dir_offset;
	uint32_t root_dir_bytes;
	uint32_t root_cluster;
	uint32_t fsinfo_sector;
	_Atomic(uint32_t) free_clusters;
	uint32_t next_free;
	uint32_t bitmap_cluster;
	uint64_t bitmap_len;
	uint32_t upcase_cluster;
	uint32_t upcase_len;
	uint32_t upcase_sum;
	uint16_t *upcase;
	int io_error;
	bool scanning;
	bool dirty;
	uint64_t cache_off;
	uint64_t scan_fat_off;
	uint8_t *scan_fat;
	uint8_t *root_cache;
	uint32_t root_cache_entries;
	bool root_cache_eof;
	uint8_t sector[4096];
	uint32_t cursor_first;
	uint32_t cursor_index;
	uint32_t cursor_cluster;
	uint8_t *bitmap;
	size_t bitmap_alloc_len;
	uint32_t volume_serial;
	char volume_label[128];
};

struct fat_node_info {
	uint64_t ino;
	uint32_t first_cluster;
	uint64_t size;
	uint64_t valid_size;
	uint8_t attr;
	uint8_t exfat_flags;
	bool is_dir;
	bool is_root;
	uint32_t parent_cluster;
	uint8_t parent_exfat_flags;
	uint64_t parent_size;
	uint32_t dir_entry_index;
	uint32_t lfn_start_index;
	uint32_t entry_count;
	int64_t atime_sec;
	int64_t mtime_sec;
	int64_t ctime_sec;
};

typedef int (*fat_readdir_cb)(void *ctx, const char *name, size_t name_len,
    const struct fat_node_info *info);

int fat_mount(struct fat_vol *vol, const struct fat_io *io,
    enum fat_kind expected_kind, bool read_only);
void fat_discard(struct fat_vol *vol);
int fat_unmount(struct fat_vol *vol);
void fat_root_info(const struct fat_vol *vol, struct fat_node_info *out);
int fat_lookup(struct fat_vol *vol, const struct fat_node_info *dir,
    const char *name, size_t name_len, struct fat_node_info *out);
int fat_readdir(struct fat_vol *vol, const struct fat_node_info *dir,
    fat_readdir_cb cb, void *ctx);
int fat_readdir_from(struct fat_vol *vol, const struct fat_node_info *dir,
    uint32_t start, fat_readdir_cb cb, void *ctx);
int fat_read_file(struct fat_vol *vol, const struct fat_node_info *node,
    uint64_t off, void *buf, size_t len, size_t *got);
int fat_write_file(struct fat_vol *vol, struct fat_node_info *node,
    uint64_t off, const void *buf, size_t len, size_t *written, int64_t now_sec);
int fat_truncate(struct fat_vol *vol, struct fat_node_info *node,
    uint64_t new_size, int64_t now_sec);
int fat_create(struct fat_vol *vol, struct fat_node_info *dir,
    const char *name, size_t name_len, bool is_dir, int64_t now_sec,
    struct fat_node_info *out);
int fat_unlink(struct fat_vol *vol, struct fat_node_info *dir,
    const char *name, size_t name_len, bool is_dir);
int fat_rename(struct fat_vol *vol, struct fat_node_info *src_dir,
    const char *src_name, size_t src_len, struct fat_node_info *dst_dir,
    const char *dst_name, size_t dst_len, int64_t now_sec);
int fat_set_times(struct fat_vol *vol, struct fat_node_info *node,
    int64_t mtime_sec, int64_t atime_sec);
int fat_sync(struct fat_vol *vol);

#endif
