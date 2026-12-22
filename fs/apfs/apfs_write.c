/*
 * Writing into APFS: the contents of an existing file, in place.
 *
 * A real APFS change is a transaction: new copies of everything from the changed record up to the
 * container superblock, written to free space, then one new container superblock in the checkpoint
 * descriptor ring with a higher transaction id. For one record that means, bottom up:
 *
 *   1. the file's data blocks (not in any tree; this file writes these)
 *   2. the file-system tree leaf and every node above it (new blocks)
 *   3. new object map entries keyed (oid, xid), and the object map's own path to its root
 *   4. the extent-reference tree, if the physical extents changed
 *   5. a new volume superblock and its entry in the container's object map
 *   6. the space manager: chunk bitmaps, chunk-info blocks, totals, free queues
 *   7. the space manager and reaper copied into the checkpoint data ring, plus a checkpoint map
 *   8. the container superblock last, in the next descriptor ring block
 *
 * Step 8 is the commit: apfs_nx_open() takes the valid superblock with the largest xid. This driver
 * does not model the space manager, checkpoint data ring, checkpoint map, snapshot tree or
 * sealed-volume integrity metadata, and has no notion of allocation or transactions.
 *
 * So this file only replaces bytes inside an existing file without changing its length, extents or
 * any structure. Only blocks that both the file's extent records and the extent-reference tree
 * assign to that file are written. A power failure leaves every structure and checksum intact; at
 * worst the written file holds a mix of old and new contents, which the caller detects (two slots
 * and a checksum written last, as in var_store.c).
 *
 * Refused, each checked on the volume before any byte goes out:
 *
 *   the device cannot write       dev.write is NULL, as at every mount
 *   a sealed volume               its integrity metadata hashes each file's contents
 *   a volume with snapshots       a snapshot may refer to these blocks
 *   no extent-reference tree      nothing can show the blocks are not shared
 *   not a regular file, or no data stream
 *   a compressed file             its bytes are in an attribute or resource fork
 *   past the end of the file      growing a file changes its records
 *   a hole in the range           filling it means allocating (step 6)
 *   an extent whose extent-reference record does not start at the same block, does not cover it
 *                                 all, is not owned by this stream, or has more than one reference
 *   a block outside the container, or in block zero, the checkpoint rings or the container's
 *                                 object map (holds even if a tree was misread)
 *
 * Three independent bounds, as for the phone's flash writes (bsd/dev/board/ufs.c): the file's
 * extents, the extent-reference tree, and a plain range check. Every block is read back and
 * compared before the next.
 *
 * Not done: the modification time is not updated (that needs a transaction), and a kernel caller
 * would have to invalidate the file's UBC pages itself; there is no kernel caller yet.
 */

#include "apfs_write.h"

/* ------------------------------------------------------------------ little-endian reads */

static inline uint32_t
w_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint64_t
w_le64(const uint8_t *p)
{
	return (uint64_t)w_le32(p) | (uint64_t)w_le32(p + 4) << 32;
}

/* ------------------------------------------------------------------ the volume */

int
apfs_write_volume_ok(struct apfs_vol *vol, const char **why)
{
	const char *reason = NULL;

	if (vol->nx->dev.write == NULL) {
		reason = "the device does not take writes";
	} else if (vol->nx->block_size < APFS_NX_MINIMUM_BLOCK_SIZE) {
		reason = "the container's block size makes no sense";
	} else if (vol->incompat & APFS_INCOMPAT_SEALED_VOLUME) {
		reason = "a sealed volume: its integrity metadata hashes the contents";
	} else if (vol->integrity_meta_oid != 0) {
		reason = "the volume has integrity metadata: the contents are hashed";
	} else if (vol->num_snapshots != 0) {
		reason = "the volume has snapshots, which share its blocks";
	} else if (vol->role == APFS_VOL_ROLE_SYSTEM || vol->role == APFS_VOL_ROLE_PREBOOT) {
		reason = "the volume is Darwin's own system or preboot volume";
	} else if (vol->extentref_oid == 0) {
		reason = "no extent-reference tree: nothing can say a block is not shared";
	}
	if (why != NULL) {
		*why = reason;
	}
	return reason == NULL ? 0 : EROFS;
}

/*
 * Blocks [start, start + count) may hold the contents of a file and nothing else.  This knows
 * nothing of any tree: it is the bound that stands even if every tree was read wrongly.
 */
static bool
blocks_are_free_ground(struct apfs_nx *nx, uint64_t start, uint64_t count)
{
	uint64_t end;

	if (count == 0 || start == 0 || start >= nx->block_count) {
		return false;
	}
	if (count > nx->block_count - start) {
		return false;
	}
	end = start + count;

	if (nx->xp_desc_blocks != 0 && start < nx->xp_desc_base + nx->xp_desc_blocks &&
	    end > nx->xp_desc_base) {
		return false;
	}
	if (nx->xp_data_blocks != 0 && start < nx->xp_data_base + nx->xp_data_blocks &&
	    end > nx->xp_data_base) {
		return false;
	}

	if (nx->omap_addr >= start && nx->omap_addr < end) {
		return false;
	}
	return true;
}

/*
 * The extent-reference tree's word on an extent: one record, beginning at this very block,
 * covering the whole of it, owned by this stream, referred to once.  Anything else -- a record
 * that begins elsewhere, a shorter one, another owner, a second reference -- is a clone, a
 * snapshot, or a tree we did not read the way the writer of it meant, and is refused.
 */
static int
extent_is_ours(struct apfs_btree *er, uint64_t stream_id, uint64_t phys, uint64_t blocks,
    const char **why)
{
	struct apfs_cursor cur;
	struct apfs_rec rec;
	uint64_t len, owner;
	int32_t refcnt;
	int error;

	error = apfs_seek(er, phys, APFS_TYPE_EXTENT, &cur);
	if (error) {
		*why = "the extent-reference tree cannot be read";
		return error;
	}
	error = apfs_cursor_next(&cur, &rec);
	if (error != 0 || rec.obj_id != phys || rec.type != APFS_TYPE_EXTENT) {
		*why = "no extent-reference record begins at this extent's first block";
		return EROFS;
	}
	if (rec.val == NULL || rec.val_len < 20) {
		*why = "an extent-reference record too short to be one";
		return EIO;
	}
	len = w_le64(rec.val) & APFS_PEXT_LEN_MASK;
	owner = w_le64(rec.val + 8);
	refcnt = (int32_t)w_le32(rec.val + 16);
	if (len < blocks) {
		*why = "the extent-reference record covers less than the extent";
		return EROFS;
	}
	if (owner != stream_id) {
		*why = "the extent-reference record names another stream as the owner";
		return EROFS;
	}
	if (refcnt != 1) {
		*why = "the extent is referred to more than once: a clone or a snapshot";
		return EROFS;
	}
	return 0;
}

/* ------------------------------------------------------------------ the write */

/*
 * One block out and read back. A device that acknowledges a write and returns something else is the
 * one failure no check above can catch, so every block is compared before the next goes out (as the
 * flash writes in bsd/dev/board/ufs.c do).
 */
static int
block_out(struct apfs_nx *nx, uint64_t block, const uint8_t *data, uint8_t *scratch)
{
	uint64_t at = block * (uint64_t)nx->block_size;
	int error;

	error = nx->dev.write(nx->dev.ctx, at, data, nx->block_size);
	if (error) {
		return error;
	}
	error = nx->dev.read_data != NULL ?
	    nx->dev.read_data(nx->dev.ctx, at, scratch, nx->block_size) :
	    nx->dev.read(nx->dev.ctx, at, scratch, nx->block_size);
	if (error) {
		return error;
	}
	if (memcmp(scratch, data, nx->block_size) != 0) {
		apfs_log("block %llu read back as something else than it was written\n",
		    (unsigned long long)block);
		return EIO;
	}
	return 0;
}

int
apfs_write_in_place(struct apfs_vol *vol, uint64_t obj_id, uint64_t off, const void *buf,
    size_t len, struct apfs_write_report *rep)
{
	struct apfs_nx *nx = vol->nx;
	struct apfs_inode ino;
	struct apfs_xattr xa;
	struct apfs_btree er;
	const uint8_t *src = buf;
	uint8_t *block = NULL, *scratch = NULL;
	uint32_t bs = nx->block_size;
	uint64_t at = off, left = len;
	const char *why = NULL;
	int error;

	memset(rep, 0, sizeof(*rep));
	rep->bytes = len;

	error = apfs_write_volume_ok(vol, &why);
	if (error) {
		goto refuse;
	}
	error = apfs_inode_get(vol, obj_id, &ino);
	if (error) {
		why = "there is no such inode";
		goto refuse;
	}
	if ((ino.mode & APFS_S_IFMT) != APFS_S_IFREG) {
		why = "not a regular file";
		error = EROFS;
		goto refuse;
	}
	if (!ino.has_dstream) {
		why = "the file has no data stream";
		error = EROFS;
		goto refuse;
	}

	error = apfs_xattr_lookup(vol, obj_id, APFS_DECMPFS_XATTR_NAME, &xa);
	if (error == 0) {
		why = "the file is compressed: its bytes are not in its extents";
		error = EROFS;
		goto refuse;
	}
	if (error != ENOENT) {
		why = "the file's attributes cannot be read";
		goto refuse;
	}
	if (len == 0) {
		error = 0;
		goto out;
	}
	if (off > ino.size || len > ino.size - off) {
		why = "the write would go past the end of the file";
		error = EROFS;
		goto refuse;
	}
	error = apfs_extentref_open(vol, &er);
	if (error) {
		why = "the extent-reference tree cannot be opened";
		goto refuse;
	}
	block = apfs_alloc(bs);
	scratch = apfs_alloc(bs);
	if (block == NULL || scratch == NULL) {
		why = "no memory";
		error = ENOMEM;
		goto refuse;
	}

	while (left > 0) {
		struct apfs_extent ext;
		uint64_t ext_blocks, piece;

		error = apfs_extent_at(vol, ino.private_id, at, &ext);
		if (error) {
			why = "no extent of the file covers this offset";
			error = error == ENOENT ? EROFS : error;
			goto refuse;
		}
		if (ext.phys == 0) {
			why = "a hole in the range: filling one means allocating blocks";
			error = EROFS;
			goto refuse;
		}
		ext_blocks = ext.length / bs;
		if (!blocks_are_free_ground(nx, ext.phys, ext_blocks)) {
			why = "the extent is not where a file's contents can be";
			error = EROFS;
			goto refuse;
		}
		error = extent_is_ours(&er, ino.private_id, ext.phys, ext_blocks, &why);
		if (error) {
			goto refuse;
		}

		piece = ext.length - (at - ext.logical);
		if (piece > left) {
			piece = left;
		}

		while (piece > 0) {
			uint64_t in_block = (at - ext.logical) % bs;
			uint64_t take = bs - in_block;
			uint64_t b = ext.phys + (at - ext.logical) / bs;

			if (take > piece) {
				take = piece;
			}
			if (in_block == 0 && take == bs) {
				memcpy(block, src, bs);
			} else {
				error = nx->dev.read_data != NULL ?
				    nx->dev.read_data(nx->dev.ctx, b * (uint64_t)bs, block, bs) :
				    nx->dev.read(nx->dev.ctx, b * (uint64_t)bs, block, bs);
				if (error) {
					why = "the block to be patched cannot be read";
					goto refuse;
				}
				memcpy(block + in_block, src, (size_t)take);
				rep->partial++;
			}
			error = block_out(nx, b, block, scratch);
			rep->calls++;
			if (error) {
				why = "the device did not take the block";
				goto refuse;
			}
			if (rep->blocks == 0) {
				rep->first_block = b;
			}
			rep->blocks++;
			src += take;
			at += take;
			piece -= take;
			left -= take;
		}
	}
	error = 0;
	goto out;

refuse:
	if (why == NULL) {
		why = "the write failed";
	}
	rep->why = why;
	apfs_log("write of %llu bytes at %llu of inode %llu refused: %s\n",
	    (unsigned long long)len, (unsigned long long)off, (unsigned long long)obj_id, why);
out:
	if (block != NULL) {
		apfs_free(block, bs);
	}
	if (scratch != NULL) {
		apfs_free(scratch, bs);
	}
	return error;
}
