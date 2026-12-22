/*
 * Reading APFS: the part that knows the format and nothing about vnodes.
 *
 * The same file is built into the kernel and, by tools/apfs/build-tool.sh, into
 * tools/apfs/apfs-tool.c on the build machine, which runs it on real images and compares with
 * tools/apfs/apfs.py (itself checked against 7-Zip). The layout is in apfs_format.h.
 *
 * The byte source is the caller's (struct apfs_dev): a block device in the kernel, an image file in
 * the tool. Every structure is checked before use (Fletcher-64, offsets and lengths inside nodes,
 * record lengths), so a damaged or hostile image gives EIO, never a wild pointer. Read only.
 *
 * Supported: unencrypted volumes, sealed or not; the live tree (no snapshots); inodes, directories,
 * symlinks, hard links, xattrs (embedded and streamed), extents and holes, decmpfs (zlib and
 * stored, in the attribute or resource fork). Not supported: encryption, snapshots, Fusion,
 * writing.
 */

#ifndef _MISCFS_APFS_APFS_LIB_H_
#define _MISCFS_APFS_APFS_LIB_H_

#include "apfs_format.h"

/*
 * A clock for the breakdown counters below.  Raw ticks: the kernel's are mach absolute
 * time and are turned into nanoseconds where they are printed, the host's already are
 * nanoseconds.
 */
#ifdef KERNEL
#include <kern/clock.h>
#define apfs_ticks()    mach_absolute_time()
#else
#include <time.h>
static inline uint64_t
apfs_ticks(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#endif

#ifdef KERNEL
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <libkern/libkern.h>
#include <kern/kalloc.h>
#define apfs_alloc(n)        kalloc_data((vm_size_t)(n), Z_WAITOK | Z_ZERO)
#define apfs_free(p, n)      kfree_data((p), (vm_size_t)(n))
#define apfs_log(...)        printf("apfs: " __VA_ARGS__)
#else
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define apfs_alloc(n)        calloc(1, (n))
#define apfs_free(p, n)      ((void)(n), free(p))
#define apfs_log(...)        fprintf(stderr, "apfs: " __VA_ARGS__)
#endif

/*
 * Metadata blocks to keep (8 MB at 4096 bytes a block). From the phone's flash a missed block is a
 * random 4 KB read of 113 us; a whole-root walk read 123940 blocks with 64 kept, 83841 with 512,
 * 63789 with 2048, 61831 with 8192. Looked up by address hash; eviction by clock hand (a block used
 * since the hand last passed gets another round).
 */
#define APFS_CACHE_BLOCKS 2048
#define APFS_CACHE_HASH   4096

/* Room for a symbolic link's target (Darwin's own limit is 1024 bytes; it is kept in an xattr) */
#define APFS_LINK_MAX 4096

/* How many pieces a sequential reader's read-ahead decompresses at a time */
#define APFS_RA_PIECES 7

/*
 * The device. read() fills the whole buffer or fails; offsets and lengths are whole container
 * blocks.
 *
 * read_data() is the same for file contents, read once and not cached: straight into the caller's
 * memory, called without the caller's lock, so it must be thread-safe and touch nothing apfs_lib
 * keeps. NULL: read() is used, still without the lock.
 *
 * write() is for apfs_write.c only: whole blocks of one file's contents (apfs_write_in_place).
 * NULL, as on every mount of this driver, means the device cannot be written.
 */
struct apfs_dev {
	void     *ctx;
	uint64_t  size;
	int     (*read)(void *ctx, uint64_t off, void *buf, size_t len);
	int     (*read_data)(void *ctx, uint64_t off, void *buf, size_t len);
	int     (*write)(void *ctx, uint64_t off, const void *buf, size_t len);
};

/* A cached block's memory, given up while somebody may still be reading it (nx->retired) */
struct apfs_retired {
	struct apfs_retired *next;
	uint64_t             epoch;
	uint8_t             *data;
};

/* One cached block of metadata. */
struct apfs_buf {
	uint64_t  addr;
	int32_t   next;
	bool      ref;
	uint32_t  used;
	bool      checked;
	uint8_t  *data;
};

/*
 * Blocks of metadata are read a few at a time, aligned: the one asked for and its
 * neighbours, which a walk mostly wants next (meta_cluster, boot-arg apfs_meta_cluster,
 * up to APFS_META_CLUSTER).  From the phone's flash, walking the whole root volume: one
 * block a read, 64459 reads and 7294 ms; four, 36086 and 5680 ms; eight, 27918 and
 * 5673 ms; sixteen, 26214 and 6937 ms -- a random read costs about 100 us whatever its
 * size, and then the bytes.  The walk: 46328 / 44701 / 44823 / 45439 ms.
 */
#define APFS_META_CLUSTER         16
#define APFS_META_CLUSTER_DEFAULT 4

/* A block used fewer than this many fetches ago is never given up (see nx_block) */
#define APFS_CACHE_RECENT 64

#define APFS_BUF_EMPTY ((uint64_t)~0ULL)

/* A B-tree, ready to be walked. */
struct apfs_btree {
	struct apfs_nx *nx;
	struct apfs_omap *omap;
	uint64_t  root;
	uint64_t  root_oid;
	uint32_t  flags;
	uint32_t  key_size;
	uint32_t  val_size;
	uint64_t  key_count;
	uint64_t  node_count;
};

/* An object map: it turns an object identifier into a block address. */
struct apfs_omap {
	struct apfs_btree tree;
	bool              ready;
};

/*
 * What the object maps have answered: a B-tree node of the file-system tree is named by
 * a virtual id, and every step down that tree used to be a walk down an object map too.
 * The mount is read-only at one checkpoint, so an answer never goes stale.  One cache
 * for the container's map and its volumes', direct-mapped, made at apfs_nx_open.
 */
#define APFS_OMAP_CACHE 2048

struct apfs_omap_hit {
	uint64_t map;
	uint64_t oid;
	uint64_t xid;
	uint64_t addr;
};

struct apfs_scratch;

/* A mounted container. */
struct apfs_nx {
	struct apfs_dev   dev;
	uint32_t          block_size;
	uint64_t          block_count;
	apfs_xid_t        xid;
	uint64_t          omap_addr;
	apfs_oid_t        fs_oid[APFS_NX_MAX_FILE_SYSTEMS];
	uint32_t          fs_count;
	uint8_t           uuid[16];
	struct apfs_omap  omap;
	/*
	 * The checkpoint rings, as the live superblock names them.  The read path does not
	 * need the data ring at all and reads the descriptor ring only at open; they are kept
	 * so that apfs_write.c can refuse outright a write that would land in either of them
	 * -- the one bound that does not depend on having read any tree correctly.
	 */
	uint64_t          xp_desc_base, xp_data_base;
	uint32_t          xp_desc_blocks, xp_data_blocks;
	/*
	 * The caller's lock round this container, which apfs_lib may let go of while it
	 * does work that touches nothing shared -- reading a file's contents off the device
	 * (dev.read_data), decompressing a piece into a buffer no one else sees -- and take
	 * back afterwards.  Everything else here (the block cache, the cursors, a file's held
	 * piece, the scratch list) is only touched with it held.  NULL for a caller
	 * with no lock, such as the single-threaded program on the build machine.
	 */
	void            (*unlock)(void *ctx);
	void            (*relock)(void *ctx);
	void             *lock_ctx;
	struct apfs_buf  *cache;
	int32_t          *cache_hash;
	uint32_t          hand;
	uint32_t          fetches;
	uint8_t          *cluster;
	/*
	 * With a caller's lock (unlock/relock set), a metadata block missing from the cache is read with
	 * the lock released into memory of its own and inserted afterwards (unless someone inserted it
	 * first). So nobody reads a cached block's memory after it is reused, an evicted block's memory
	 * goes on `retired` tagged with `epoch`, and the slot gets new memory; the caller frees what no
	 * running operation can still see (apfs_nx_reclaim, with the oldest epoch any of its operations
	 * began at).
	 */
	uint64_t          lookups_hashed, lookups_scanned;
	uint64_t          epoch;
	struct apfs_retired *retired;
	uint64_t          retired_now, retired_most, unlocked_fills, fill_races;
	uint32_t          meta_cluster;
	/*
	 * A request to the device costs next to nothing (a disk in memory): no reading pieces
	 * together in batch_group, one block a metadata read.  Set by the caller; from the
	 * phone's memory disk batch_group cost one reader 612 -> 663 ms over the restore
	 * ramdisk, from its flash it saved 52.9 -> 46.3 s over the root volume.
	 */
	bool              cheap_requests;
	uint64_t          prefetched, prefetch_used;
	uint64_t          reads;
	uint64_t          hits;
	/*
	 * Where the time goes, to tell apart waiting for the device from decompressing.
	 * Ticks, not nanoseconds -- see apfs_ticks().
	 */
	uint64_t          dev_calls, dev_ticks, dev_bytes;
	/* the same for file contents, read without the lock (read_data) */
	uint64_t          data_calls, data_ticks, data_bytes;
	/*
	 * The highest block either kind of read has reached.  What it is for: the phone has
	 * no driver for its own storage, so a volume there has to live in a RAM disk, and
	 * that says how much of the front of the image would be enough.
	 */
	uint64_t          max_addr;
	uint64_t          max_data_addr;
	uint64_t          inflate_calls, inflate_ticks, inflate_in, inflate_out;
	uint64_t          inflate_fallbacks;
	/*
	 * Decompressors and buffers for reading compressed pieces, kept from one read to the
	 * next instead of allocated for each; touched only with the lock held.
	 */
	struct apfs_scratch *scratch;
	uint32_t          scratch_kept;
	/*
	 * Several threads for one request: run fn(arg, item, worker) for every item below
	 * `items`, on up to `workers` threads at once, the caller's among them, each with a
	 * worker number below `workers`; return the first error any item gave.  Called
	 * without the lock, and fn takes none.  NULL (the program on the build machine): the
	 * items are done one after another on the caller's thread.
	 */
	int             (*parallel)(void *ctx, uint32_t items, uint32_t workers,
	    int (*fn)(void *arg, uint32_t item, uint32_t worker), void *arg);
	void             *parallel_ctx;
	uint32_t          parallel_max;
	/*
	 * Reads in flight on the container, counted by the caller under the lock. Helper threads from
	 * nx->parallel are split parallel_max / requests each: with four, all to a lone request, two each
	 * to two, none from three up (on the phone four readers were 7% slower with helpers). 0 (the host
	 * program) counts as alone.
	 */
	uint32_t          requests;
	uint64_t          batch_calls, batch_pieces;
	uint64_t          ra_batches, ra_pieces, ra_hits;
	struct apfs_omap_hit *omap_cache;
	uint64_t          omap_hits, omap_misses;
};

/* A volume inside the container. */
struct apfs_vol {
	struct apfs_nx   *nx;
	uint32_t          index;
	apfs_oid_t        oid;
	uint64_t          incompat;
	uint64_t          fs_flags;
	uint16_t          role;
	/*
	 * Whether directory-entry keys carry a name hash. Apple's reference describes both key shapes but
	 * not which a volume uses; the hash only helps case- or normalization-insensitive lookup, and the
	 * Darwin 16.5 volume (normalization-insensitive) has it. So: hashed when either feature is on. A
	 * wrong guess is caught: the name length would not fit the key and the record is refused.
	 */
	bool              hashed_names;
	/*
	 * A sealed volume (the Darwin 16 cryptexes) keeps its files' extents in a tree of their own,
	 * keyed by stream and offset, rather than among the file-system tree's records.
	 */
	struct apfs_btree fext;
	bool              has_fext;
	/*
	 * The extent-reference tree: which stream owns a run of physical blocks and how many references it
	 * has. The read path does not need it, but it is the only record of sharing with a clone, so
	 * apfs_write.c will not write a block without it. Only the id is kept here; the tree is opened
	 * into the caller's memory (apfs_extentref_open), since a full struct apfs_btree would push struct
	 * apfs_mount past its 16 KB limit (apfs_vfsops.c).
	 */
	apfs_oid_t        extentref_oid;
	uint64_t          num_snapshots;
	apfs_oid_t        integrity_meta_oid;
	uint64_t          num_files;
	uint64_t          num_dirs;
	uint64_t          num_symlinks;
	uint64_t          alloc_count;
	char              name[APFS_VOLNAME_LEN];
	struct apfs_omap  omap;
	struct apfs_btree tree;
};

/* One record out of a file-system tree: pointers into a cached block. */
struct apfs_rec {
	const uint8_t *key;
	uint16_t       key_len;
	const uint8_t *val;
	uint16_t       val_len;
	uint64_t       obj_id;
	uint8_t        type;
};

/*
 * A walk over the records of a tree.  It holds one cached block per level, so a cursor
 * must not outlive the container and only one may be open at a time per container unless
 * the cache is larger than the tree is deep.
 */
#define APFS_MAX_LEVELS 8

struct apfs_cursor {
	struct apfs_btree *tree;
	int                depth;
	uint64_t           node[APFS_MAX_LEVELS];

	uint32_t           index[APFS_MAX_LEVELS];
	uint64_t           hash8[APFS_MAX_LEVELS];

	bool               done;
};

/* What an inode record says, after the extended fields have been picked apart. */
struct apfs_inode {
	uint64_t obj_id;
	uint64_t parent_id;
	uint64_t private_id;
	uint64_t create_time;
	uint64_t mod_time;
	uint64_t change_time;
	uint64_t access_time;
	uint64_t internal_flags;
	int32_t  nchildren;
	uint32_t bsd_flags;
	uint32_t owner;
	uint32_t group;
	uint16_t mode;
	uint64_t size;
	uint64_t alloced_size;
	uint32_t rdev;
	bool     has_dstream;
	bool     is_sparse;
};

/* One extent of a data stream. */
struct apfs_extent {
	uint64_t logical;
	uint64_t length;
	uint64_t phys;
};

/* An extended attribute, as found in its record. */
struct apfs_xattr {
	uint16_t       flags;
	const uint8_t *data;
	uint16_t       data_len;
	uint64_t       stream_id;
	uint64_t       stream_size;
};

/* No piece is being held. */
#define APFS_NO_PIECE ((uint64_t)~0ULL)

/*
 * How a file's contents are stored, and what has been found out so far.
 *
 * A compressed file is in 64 KB zlib pieces with a table in the resource fork. Reaching the table
 * costs several tree walks, and a piece must be decompressed whole, so paging through a mapped file
 * was slow. This holds the fork's stream, the whole table and the last decompressed piece. The
 * driver keeps one per vnode and passes it to apfs_read_file() on every call; apfs_cfile_fini()
 * frees it. NULL works too, slowly.
 */
struct apfs_cfile {
	bool      ready;
	uint64_t  obj_id;
	bool      compressed;
	uint32_t  type;
	uint64_t  size;
	bool      in_rsrc;

	/* the resource fork and its table of pieces, read once */
	uint64_t  rsrc_id;
	uint64_t  rsrc_size;
	uint64_t  table_base;
	uint32_t  piece_count;
	uint32_t *piece_off;
	uint32_t *piece_len;

	/* the piece last decompressed */
	uint64_t  held;
	uint8_t  *held_data;
	size_t    held_len;
	size_t    held_cap;

	/*
	 * Read-ahead. A reader with threads to spare (alone, or one of two) that asks for the piece right
	 * after its last read is taken to be reading sequentially: the next pieces are decompressed in the
	 * same batch on the other threads into ra_data, and its next reads copy from there. All inside the
	 * asking request; ra_filling keeps others off ra_data while the lock is released.
	 */
	uint64_t  ra_expect;
	uint64_t  ra_first;
	uint32_t  ra_count;
	bool      ra_filling;
	uint8_t  *ra_data;
	uint32_t  ra_len[APFS_RA_PIECES];
};

/* ---- container and volumes ---- */

int apfs_nx_open(struct apfs_nx *nx, const struct apfs_dev *dev);
void apfs_nx_close(struct apfs_nx *nx);
/* The hash APFS keeps with a name in its directory record (22 bits); false: the name cannot be hashed */
bool apfs_name_hash(const char *name, size_t name_len, bool fold, uint32_t *hash);
/* Free the retired blocks' memory no operation that began at `oldest` or later can see (lock held) */
void apfs_nx_reclaim(struct apfs_nx *nx, uint64_t oldest);
#ifndef KERNEL
/* For tests on the build machine: every cached block out (retired, with a caller's lock), so all is read again */
void apfs_nx_cache_flush(struct apfs_nx *nx);
/* Every directory record of the volume, with the hash stored in its key (hashed keys only) */
int apfs_dirrec_walk(struct apfs_vol *vol, int (*cb)(void *ctx, uint64_t dir_id, const char *name,
    size_t name_len, uint32_t stored_hash, uint64_t file_id), void *ctx);
#endif
int apfs_vol_open(struct apfs_nx *nx, uint32_t index, struct apfs_vol *vol);

/* ---- records ---- */

/*
 * Put a cursor on the first record of (obj_id, type), or on the first record after it if
 * there is none.  A file-system tree sorts by object id first and record type second, so
 * the records of one object and type are a run; apfs_cursor_next() walks it and the
 * caller stops when obj_id or type changes.
 */
int apfs_seek(struct apfs_btree *tree, uint64_t obj_id, uint8_t type,
    struct apfs_cursor *cur);
int apfs_cursor_next(struct apfs_cursor *cur, struct apfs_rec *rec);

/* ---- what the records mean ---- */

/*
 * Read an inode record.  ino->size is the size of the data stream, which for a compressed
 * file or a symbolic link is not the size a reader of the file sees -- those keep their
 * contents elsewhere.  This stays cheap, touching only the one record; use
 * apfs_inode_size() where the size reported to a caller has to be right.
 */
int apfs_inode_get(struct apfs_vol *vol, uint64_t obj_id, struct apfs_inode *ino);

/*
 * The logical size of a file: the uncompressed size for a compressed one, the length of
 * the target for a symbolic link, the data stream's size otherwise.  Costs an attribute
 * lookup for anything that is not a plain file.
 */
int apfs_inode_size(struct apfs_vol *vol, const struct apfs_inode *ino, uint64_t *size);
int apfs_lookup(struct apfs_vol *vol, uint64_t dir_id, const char *name, size_t name_len,
    uint64_t *file_id, uint8_t *d_type);
int apfs_path_lookup(struct apfs_vol *vol, const char *path, uint64_t *file_id,
    uint8_t *d_type);

typedef int (*apfs_dir_cb)(void *ctx, const char *name, size_t name_len,
    uint64_t file_id, uint8_t d_type);
int apfs_readdir(struct apfs_vol *vol, uint64_t dir_id, apfs_dir_cb cb, void *ctx);

/*
 * Find an attribute and report where its value is kept.  Only the fields that are values
 * are filled in -- xa->data is always NULL, because a record's bytes live in a cached
 * block that the next read may reuse.  To get at the value, use apfs_xattr_read().
 */
int apfs_xattr_lookup(struct apfs_vol *vol, uint64_t obj_id, const char *name,
    struct apfs_xattr *xa);

/*
 * The value of one attribute by name, wherever it is kept: copied straight out of the
 * record while it is still in hand if it is embedded there, read from its data stream if
 * it has one.  *out is how many bytes were put in buf, which is less than the whole value
 * if buf is too small.
 */
int apfs_xattr_read(struct apfs_vol *vol, uint64_t obj_id, const char *name, void *buf,
    size_t len, size_t *out);

/*
 * Every attribute of an object.  Inside the callback xa->data points at the value if it
 * is embedded, and is good only until the callback returns; a callback that wants to keep
 * it copies it.  Returning nonzero from the callback ends the walk with that value.
 */
typedef int (*apfs_xattr_cb)(void *ctx, const char *name, size_t name_len,
    const struct apfs_xattr *xa);
int apfs_xattr_list(struct apfs_vol *vol, uint64_t obj_id, apfs_xattr_cb cb, void *ctx);

/* The target of a symbolic link, without the trailing zero byte. */
int apfs_readlink(struct apfs_vol *vol, uint64_t obj_id, char *buf, size_t len,
    size_t *out);

/* ---- file contents ---- */

/*
 * Raw bytes of a data stream, holes reading as zeros.  `stream_id` is an inode's
 * private_id for a file, or an attribute's stream id.  Short reads only at end of stream.
 */
int apfs_read_stream(struct apfs_vol *vol, uint64_t stream_id, uint64_t stream_size,
    uint64_t off, void *buf, size_t len, size_t *out);

/*
 * The extent of a data stream that covers logical offset `off`: where it begins, how long
 * it is, and the block it starts at (0 for a hole).  ENOENT past the last extent.  A
 * reader of contents has no use for this -- apfs_read_stream walks the extents itself --
 * but a writer has to know exactly which blocks are the file's own.
 */
int apfs_extent_at(struct apfs_vol *vol, uint64_t stream_id, uint64_t off,
    struct apfs_extent *ext);

/*
 * Open the volume's extent-reference tree into `tree`, which is the caller's to keep for as
 * long as the volume is open.  ENOENT when the volume has none.
 */
int apfs_extentref_open(struct apfs_vol *vol, struct apfs_btree *tree);

/*
 * Work out how a file's contents are stored and read in whatever is worth reading once.
 * Calling it again for the same inode does nothing; for a different one it starts over.
 */
int apfs_cfile_init(struct apfs_vol *vol, const struct apfs_inode *ino,
    struct apfs_cfile *cf);

/* Give back everything a context holds.  Safe on a zeroed or already finished one. */
void apfs_cfile_fini(struct apfs_cfile *cf);

/*
 * The contents of a file as a reader of the file would see them: the data stream for a
 * plain file, the decompressed bytes for a compressed one.
 */
int apfs_read_file(struct apfs_vol *vol, const struct apfs_inode *ino,
    struct apfs_cfile *cf, uint64_t off, void *buf, size_t len, size_t *out);

/*
 * Where a file's bytes lie on the device, when they lie in one piece as they are: not
 * compressed, and one extent from its start covering its size.  *addr is that extent's first
 * block.  ENOENT otherwise (compressed, in pieces, empty).
 */
int apfs_file_in_place(struct apfs_vol *vol, const struct apfs_inode *ino, uint64_t *addr);

/* ---- odds and ends worth testing on their own ---- */

uint64_t apfs_fletcher64(const uint8_t *data, size_t len);
bool apfs_checksum_ok(const uint8_t *block, uint32_t block_size);
uint16_t apfs_mode_to_dtype(uint16_t mode);

#endif
