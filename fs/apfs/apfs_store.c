/*
 * A store of a few fixed-length files of an APFS volume, overwritten in place.
 *
 * It replaces the raw store of userland/src/var_store.c and bsd/dev/board/ufs.c (two 2 GB slots at
 * byte 8589934592 of the darwin partition), whose location exists only as a constant in two places.
 * Here the slots are two files in the volume root, a slot's length is its inode's length, and every
 * write goes through apfs_write_in_place(), which only touches blocks that the file's extents and
 * the extent-reference tree both assign to that file. No volume record is ever rewritten, so no
 * transaction is needed.
 *
 * The volume is made on the build machine by tools/apfs/mkstore.py (which is tools/apfs/mkapfs.py)
 * and written once into the free space of darwin past the blocks the loader and kernel refuse to
 * write; its structure never changes after that (tools/apfs/txn-probe.py shows why a writable APFS
 * is a separate job).
 *
 * Choosing the newest good slot, as in var_store.c:
 *
 * - a save goes into the slot that does not hold the newest good header;
 *
 * - that slot's header block is zeroed first, so until the commit a reader takes the other slot;
 *
 * - then the payload, from the front;
 *
 * - the header last, in its own block: generation, payload length and sum, and its own sum.
 *
 * An unfinished save can only lose itself. A reader takes the highest generation whose header and
 * payload sums check. Header and payload never share a block.
 *
 * Sums are 64-bit FNV-1a, as elsewhere in the port (tools/apfs/fnvsum.c); they catch torn writes,
 * not an adversary.
 */

#include "apfs_store.h"

#define FNV_INIT  0xcbf29ce484222325ULL
#define FNV_PRIME 0x100000001b3ULL

static uint64_t
fnv1a(const void *data, size_t len, uint64_t h)
{
	const uint8_t *p = data;
	size_t i;

	for (i = 0; i < len; i++) {
		h ^= p[i];
		h *= FNV_PRIME;
	}
	return h;
}

/* ---------------------------------------------------------------- the header on disk */

static void
put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void
put_le64(uint8_t *p, uint64_t v)
{
	put_le32(p, (uint32_t)v);
	put_le32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t
get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t
get_le64(const uint8_t *p)
{
	return (uint64_t)get_le32(p) | (uint64_t)get_le32(p + 4) << 32;
}

/* The header block as it goes out: head_sum covers the bytes before it and is written over zero. */
static void
head_pack(uint8_t *blk, const struct apfs_store_head *h)
{
	memset(blk, 0, APFS_STORE_PAYLOAD);
	memcpy(blk, APFS_STORE_MAGIC, 8);
	put_le32(blk + 8, h->version);
	put_le32(blk + 12, h->slot);
	put_le64(blk + 16, h->generation);
	put_le64(blk + 24, h->bytes);
	put_le64(blk + 32, h->seconds);
	put_le64(blk + 40, h->note);
	put_le64(blk + 48, h->sum);
	put_le64(blk + 56, fnv1a(blk, 56, FNV_INIT));
}

static bool
head_unpack(const uint8_t *blk, int slot, uint64_t payload_max, struct apfs_store_head *h)
{
	if (memcmp(blk, APFS_STORE_MAGIC, 8) != 0) {
		return false;
	}
	if (get_le64(blk + 56) != fnv1a(blk, 56, FNV_INIT)) {
		return false;
	}
	h->version = get_le32(blk + 8);
	h->slot = get_le32(blk + 12);
	h->generation = get_le64(blk + 16);
	h->bytes = get_le64(blk + 24);
	h->seconds = get_le64(blk + 32);
	h->note = get_le64(blk + 40);
	h->sum = get_le64(blk + 48);
	if (h->version != APFS_STORE_VERSION || h->slot != (uint32_t)slot || h->generation == 0 ||
	    h->bytes > payload_max) {
		return false;
	}
	return true;
}

/* ---------------------------------------------------------------- the slots */

static int
slot_read(struct apfs_store *st, int slot, uint64_t off, void *buf, size_t len)
{
	struct apfs_inode ino;
	struct apfs_cfile cf;
	size_t got = 0;
	int error;

	if (slot < 0 || slot >= APFS_STORE_SLOTS || len == 0) {
		return EINVAL;
	}
	if (off > st->slot_bytes || len > st->slot_bytes - off) {
		return EINVAL;
	}
	error = apfs_inode_get(st->vol, st->slot_id[slot], &ino);
	if (error) {
		return error;
	}
	memset(&cf, 0, sizeof(cf));
	error = apfs_read_file(st->vol, &ino, &cf, off, buf, len, &got);
	apfs_cfile_fini(&cf);
	if (error == 0 && got != len) {
		error = EIO;
	}
	return error;
}

static int
slot_write(struct apfs_store *st, int slot, uint64_t off, const void *buf, size_t len,
    uint64_t *blocks)
{
	struct apfs_write_report rep;
	int error;

	if (slot < 0 || slot >= APFS_STORE_SLOTS) {
		return EINVAL;
	}
	error = apfs_write_in_place(st->vol, st->slot_id[slot], off, buf, len, &rep);
	if (blocks != NULL) {
		*blocks += rep.blocks;
	}
	return error;
}

int
apfs_store_open(struct apfs_vol *vol, struct apfs_store *st, const char **why)
{
	static const char *const names[APFS_STORE_SLOTS] = { APFS_STORE_SLOT0, APFS_STORE_SLOT1 };
	struct apfs_xattr xa;
	const char *reason = NULL;
	uint64_t size = 0;
	int i, error = 0;

	memset(st, 0, sizeof(*st));
	st->vol = vol;

	if (strncmp(vol->name, APFS_STORE_VOLNAME, sizeof(vol->name)) != 0) {
		reason = "the volume is not named " APFS_STORE_VOLNAME;
		error = ENOENT;
		goto out;
	}

	for (i = 0; i < APFS_STORE_SLOTS; i++) {
		struct apfs_inode ino;
		uint64_t id = 0;
		uint8_t type = 0;

		error = apfs_lookup(vol, APFS_ROOT_DIR_INO_NUM, names[i], strlen(names[i]), &id,
		    &type);
		if (error != 0 || type != APFS_DT_REG) {
			reason = "the volume's root has no such slot file";
			error = ENOENT;
			goto out;
		}
		error = apfs_inode_get(vol, id, &ino);
		if (error) {
			reason = "a slot file's inode cannot be read";
			goto out;
		}
		if ((ino.mode & APFS_S_IFMT) != APFS_S_IFREG) {
			reason = "a slot is not a plain file";
			error = ENOENT;
			goto out;
		}

		if (apfs_xattr_lookup(vol, id, APFS_DECMPFS_XATTR_NAME, &xa) == 0) {
			reason = "a slot was stored compressed: its volume must be built without -z";
			error = ENOENT;
			goto out;
		}
		if (!ino.has_dstream) {
			reason = "a slot has no data stream";
			error = ENOENT;
			goto out;
		}
		if (ino.size <= APFS_STORE_PAYLOAD) {
			reason = "a slot is too short to hold a header and anything else";
			error = ENOENT;
			goto out;
		}
		if (i == 0) {
			size = ino.size;
		} else if (ino.size != size) {
			reason = "the slots are not the same length";
			error = ENOENT;
			goto out;
		}
		st->slot_id[i] = id;
	}
	if (st->slot_id[0] == st->slot_id[1]) {
		reason = "both slots are the same file";
		error = ENOENT;
		goto out;
	}
	st->slot_bytes = size;
	st->payload_max = size - APFS_STORE_PAYLOAD;
out:
	if (why != NULL) {
		*why = reason;
	}
	if (error != 0) {
		apfs_log("store: %s\n", reason != NULL ? reason : "cannot be opened");
	}
	return error;
}

int
apfs_store_writable(struct apfs_store *st, const char **why)
{
	return apfs_write_volume_ok(st->vol, why);
}

int
apfs_store_head(struct apfs_store *st, int slot, struct apfs_store_head *head)
{
	uint8_t *blk = apfs_alloc(APFS_STORE_PAYLOAD);
	int error;

	if (blk == NULL) {
		return ENOMEM;
	}
	error = slot_read(st, slot, 0, blk, APFS_STORE_PAYLOAD);
	if (error == 0 && !head_unpack(blk, slot, st->payload_max, head)) {
		error = ENOENT;
	}
	apfs_free(blk, APFS_STORE_PAYLOAD);
	return error;
}

/* Does the payload still sum to what the header says?  This is the second reading of it. */
static int
slot_payload_ok(struct apfs_store *st, int slot, const struct apfs_store_head *h, void *scratch,
    size_t scratch_len, bool *ok)
{
	uint64_t off = 0, sum = FNV_INIT;

	*ok = false;
	if (scratch == NULL || scratch_len == 0) {
		return EINVAL;
	}
	while (off < h->bytes) {
		size_t want = (size_t)(h->bytes - off);
		int error;

		if (want > scratch_len) {
			want = scratch_len;
		}
		error = slot_read(st, slot, APFS_STORE_PAYLOAD + off, scratch, want);
		if (error) {
			return error;
		}
		sum = fnv1a(scratch, want, sum);
		off += want;
	}
	*ok = (sum == h->sum);
	return 0;
}

int
apfs_store_newest(struct apfs_store *st, void *scratch, size_t scratch_len,
    struct apfs_store_head *head)
{
	int best = -1, slot;

	for (slot = 0; slot < APFS_STORE_SLOTS; slot++) {
		struct apfs_store_head h;
		bool ok = false;

		if (apfs_store_head(st, slot, &h) != 0) {
			continue;
		}
		if (best >= 0 && h.generation <= head->generation) {
			continue;
		}
		if (slot_payload_ok(st, slot, &h, scratch, scratch_len, &ok) != 0 || !ok) {
			apfs_log("store: slot %d says generation %llu but its payload does not "
			    "sum right: passing over it\n", slot,
			    (unsigned long long)h.generation);
			continue;
		}
		*head = h;
		best = slot;
	}
	return best;
}

int
apfs_store_read(struct apfs_store *st, int slot, uint64_t off, void *buf, size_t len)
{
	if (off > st->payload_max || len > st->payload_max - off) {
		return EINVAL;
	}
	return slot_read(st, slot, APFS_STORE_PAYLOAD + off, buf, len);
}

/* ---------------------------------------------------------------- saving */

int
apfs_store_begin(struct apfs_store *st, void *scratch, size_t scratch_len,
    struct apfs_store_write *w)
{
	struct apfs_store_head newest;
	uint8_t *blk;
	int best, error;

	memset(w, 0, sizeof(*w));
	memset(&newest, 0, sizeof(newest));
	w->st = st;
	w->sum = FNV_INIT;
	best = apfs_store_newest(st, scratch, scratch_len, &newest);

	w->slot = (best == 0) ? 1 : 0;
	w->generation = newest.generation + 1;

	blk = apfs_alloc(APFS_STORE_PAYLOAD);
	if (blk == NULL) {
		return ENOMEM;
	}

	memset(blk, 0, APFS_STORE_PAYLOAD);
	error = slot_write(st, w->slot, 0, blk, APFS_STORE_PAYLOAD, &w->blocks);
	apfs_free(blk, APFS_STORE_PAYLOAD);
	if (error == 0) {
		w->open = true;
	}
	return error;
}

int
apfs_store_put(struct apfs_store_write *w, const void *data, size_t len)
{
	int error;

	if (!w->open) {
		return EINVAL;
	}
	if (len == 0) {
		return 0;
	}
	if (w->at > w->st->payload_max || len > w->st->payload_max - w->at) {
		apfs_log("store: %llu bytes more than the slot's %llu will hold\n",
		    (unsigned long long)len, (unsigned long long)w->st->payload_max);
		return ENOSPC;
	}
	error = slot_write(w->st, w->slot, APFS_STORE_PAYLOAD + w->at, data, len, &w->blocks);
	if (error) {
		return error;
	}
	w->sum = fnv1a(data, len, w->sum);
	w->at += len;
	return 0;
}

int
apfs_store_commit(struct apfs_store_write *w, uint64_t seconds, uint64_t note)
{
	struct apfs_store_head h;
	uint8_t *blk;
	int error;

	if (!w->open) {
		return EINVAL;
	}
	memset(&h, 0, sizeof(h));
	h.version = APFS_STORE_VERSION;
	h.slot = (uint32_t)w->slot;
	h.generation = w->generation;
	h.bytes = w->at;
	h.seconds = seconds;
	h.note = note;
	h.sum = w->sum;

	blk = apfs_alloc(APFS_STORE_PAYLOAD);
	if (blk == NULL) {
		return ENOMEM;
	}
	head_pack(blk, &h);
	error = slot_write(w->st, w->slot, 0, blk, APFS_STORE_PAYLOAD, &w->blocks);
	apfs_free(blk, APFS_STORE_PAYLOAD);
	if (error == 0) {
		w->open = false;
	}
	return error;
}

int
apfs_store_save(struct apfs_store *st, const void *data, uint64_t len, uint64_t seconds,
    uint64_t note, void *scratch, size_t scratch_len, struct apfs_store_write *w)
{
	int error = apfs_store_begin(st, scratch, scratch_len, w);

	if (error == 0 && len != 0) {
		error = apfs_store_put(w, data, (size_t)len);
	}
	if (error == 0) {
		error = apfs_store_commit(w, seconds, note);
	}
	return error;
}
