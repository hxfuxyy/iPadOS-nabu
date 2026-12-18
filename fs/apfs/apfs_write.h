/*
 * Writing into APFS: the contents of an existing file, in place.
 *
 * See apfs_write.c for what this does and, more to the point, what it does not.
 */

#ifndef _MISCFS_APFS_APFS_WRITE_H_
#define _MISCFS_APFS_APFS_WRITE_H_

#include "apfs_lib.h"

/* What a write did, or why it was refused.  Filled in whether it went well or not. */
struct apfs_write_report {
	const char *why;
	uint64_t    first_block;
	uint64_t    blocks;
	uint64_t    bytes;
	uint64_t    partial;
	uint64_t    calls;
};

/*
 * May this volume be written at all?  Answered from the volume alone, before any file is
 * named: 0, or EROFS with the reason in *why.  apfs_write_in_place() asks this itself; it
 * is here so that a caller can say at mount time whether writing is possible.
 */
int apfs_write_volume_ok(struct apfs_vol *vol, const char **why);

/*
 * Replace `len` bytes at offset `off` of file `obj_id` with `buf`, leaving its length, extents and
 * every other container structure unchanged. Refuses with EROFS (reason in rep->why) anything it
 * cannot do that way; see apfs_write.c.
 *
 * Blocks go out in ascending offset order, each read back before the next, so a caller that puts
 * its own checksum in the last bytes can tell whether an interrupted write completed.
 */
int apfs_write_in_place(struct apfs_vol *vol, uint64_t obj_id, uint64_t off,
    const void *buf, size_t len, struct apfs_write_report *rep);

#endif
