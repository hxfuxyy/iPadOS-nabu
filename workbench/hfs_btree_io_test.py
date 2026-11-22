#!/usr/bin/env python3
"""Exercise the kernel's B-tree buffer and growth-clear paths with fake I/O."""

import pathlib
import subprocess
import tempfile

from hfs_durable_test import ROOT, function


STUBS = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define E_NONE 0
#define NOCRED 0
#define BLK_META 1
#define kGetBlockHint 1
#define kGetEmptyBlock 8
#define kBTHeaderNode 1
#define kSwapBTNodeHeaderRecordOnly 1
#define kSwapBTNodeBigToHost 2
#define SWAP_BE16 __builtin_bswap16

typedef int OSStatus;
typedef int GetBlockOptions;
typedef int64_t daddr64_t;
typedef struct { uint8_t kind; } BTNodeDescriptor;
typedef struct { uint16_t nodeSize; } BTHeaderRec;
typedef struct {
    uint32_t blockSize;
    int blockNum, blockReadFromDisk, isModified;
    struct buf *blockHeader;
    char *buffer;
} BlockDescriptor;
struct hfsmount { int jnl; };
struct vnode { struct hfsmount mount; };
typedef struct vnode *FileReference;
#define VTOHFS(vp) (&(vp)->mount)

struct buf { daddr64_t logical, physical; char bytes[8192]; };
struct vnop_blockmap_args {
    struct vnode *a_vp;
    off_t a_foffset;
    size_t a_size, *a_run;
    daddr64_t *a_bpn;
};
static struct buf backing;
static int invalidated, released, writes, write_error;
static size_t mapped_run = 8192;
static off_t physical_eof = 3 * 8192;

static struct buf *buf_getblk(struct vnode *vp, daddr64_t node, int size,
    int a, int b, int kind)
{
    assert(vp && size == 8192 && !a && !b && kind == BLK_META);
    backing.logical = node;
    backing.physical = 99; /* stale physical mapping in the cache */
    return &backing;
}

static int hfs_vnop_blockmap(struct vnop_blockmap_args *args)
{
    assert(args->a_vp && args->a_size == 8192 && args->a_foffset == backing.logical * 8192);
    if (args->a_foffset >= physical_eof)
        return ERANGE;
    *args->a_bpn = 200 + args->a_foffset / 4096;
    if (args->a_run)
        *args->a_run = mapped_run;
    return 0;
}

static int buf_meta_bread(struct vnode *vp, daddr64_t node, int size, int cred, struct buf **out)
{
    assert(vp && node >= 0 && size == 8192 && cred == NOCRED);
    *out = NULL;
    return ERANGE;
}

static void buf_setblkno(struct buf *bp, daddr64_t block) { bp->physical = block; }
static int buf_lblkno(struct buf *bp) { return bp->logical; }
static char *buf_dataptr(struct buf *bp) { return bp->bytes; }
static int buf_fromcache(struct buf *bp) { return bp == &backing; }
static int buf_count(struct buf *bp) { return sizeof(bp->bytes); }
static void buf_markinvalid(struct buf *bp) { assert(bp == &backing); ++invalidated; }
static void buf_brelse(struct buf *bp) { assert(bp == &backing); ++released; }
static void buf_markaged(struct buf *bp) { assert(bp == &backing); }

static int hfs_swap_BTNode(BlockDescriptor *b, struct vnode *vp, int how, bool allow)
{
    (void)b; (void)vp; (void)how; (void)allow;
    assert(false);
    return EINVAL;
}

static int VNOP_BWRITE(struct buf *bp)
{
    assert(bp == &backing);
    for (size_t i = 0; i < sizeof(bp->bytes); ++i)
        assert(bp->bytes[i] == 0);
    ++writes;
    return write_error;
}

#define buf_bawrite VNOP_BWRITE
#define vnode_waitforwrites(vp, a, b, c, message) ((void)0)
"""

TESTS = r"""
int main(void)
{
    struct vnode vp = {0};
    BlockDescriptor block = { .blockSize = 8192 };

    assert(GetBTreeBlock(&vp, 3, kGetEmptyBlock, &block) == ERANGE);
    assert(!block.buffer && !block.blockHeader && invalidated == 1 && released == 1);
    assert(GetBTreeBlock(&vp, 3, 0, &block) == ERANGE);
    assert(!block.buffer && !block.blockHeader);

    assert(GetBTreeBlock(&vp, 1, kGetEmptyBlock, &block) == 0);
    assert(backing.physical == 202);
    mapped_run = 4096;
    assert(GetBTreeBlock(&vp, 1, kGetEmptyBlock, &block) == 0);
    assert(backing.physical == backing.logical);

    memset(backing.bytes, 0x34, sizeof(backing.bytes));
    assert(ClearBTNodes(&vp, 8192, 2 * 8192, 2 * 8192) == ERANGE);
    assert(writes == 1 && invalidated == 2);
    write_error = EIO;
    assert(ClearBTNodes(&vp, 8192, 8192, 2 * 8192) == EIO);
    assert(writes == 2);
    puts("PASS B-tree range and write errors, contiguous and split buffer mappings");
}
"""

with tempfile.TemporaryDirectory(prefix="hfs-btree-io-") as directory:
    source = (ROOT / "hfs_btreeio.c").read_text()
    source = source.replace("OSStatus GetBTreeBlock(", "OSStatus\nGetBTreeBlock(")
    binary = pathlib.Path(directory) / "btree_io"
    test = binary.with_suffix(".c")
    test.write_text(STUBS + function(source, "GetBTreeBlock") + "\n" +
                    function(source, "ClearBTNodes") + TESTS)
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    str(test), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
