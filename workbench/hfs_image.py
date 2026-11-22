#!/usr/bin/env python3
"""Create a clean, non-journaled HFSX image without host HFS tools.

4096-byte allocation blocks, case-sensitive catalog and ownership. The default
image is empty. --fixture adds files and an inline xattr for read-only tests.
--dsudata-id emits a compact empty-volume package for the DSU loader.
On-disk definitions: components/hfs/core/hfs_format.h; Apple's newfs_hfs/makehfs.c.
"""
import argparse
import os
from pathlib import Path
import stat
import struct
import unicodedata

BLOCK = 4096
MIB_BLOCKS = 1024**2 // BLOCK
COMPACT_MAGIC = b"HakiOS HFSX compact v1\0"
HELLO = b"HakiOS HFS+ read-only mount test\n"
MARKER = b"userdata_gsi persistence fixture\n"
XATTR = b"hfs-step-6"
STAMP = 3856809600  # 2026-03-20 02:00 UTC, HFS epoch; deterministic image bytes


def pack(fmt, *values):
    return struct.pack('>' + fmt, *values)


def unistr(name):
    raw = unicodedata.normalize('NFD', name).encode('utf-16-be')
    if not 0 <= len(raw) // 2 <= 255:
        raise ValueError('HFS+ names must fit 255 UTF-16 code units')
    return pack('H', len(raw) // 2) + raw


def fork(start=0, blocks=0, size=0, clump=None):
    if clump is None:
        clump = blocks
    return pack('QIIII', size, clump * BLOCK, blocks, start, blocks) + bytes(56)


def node(kind, height, records, size):
    b = bytearray(size)
    b[:14] = pack('IIbBHH', 0, 0, kind, height, len(records), 0)
    pos = 14
    offsets = []
    for record in records:
        assert len(record) % 2 == 0
        offsets.append(pos)
        b[pos:pos + len(record)] = record
        pos += len(record)
    offsets.append(pos)
    if pos > size - 2 * len(offsets):
        raise ValueError('node overflow')
    for i, offset in enumerate(offsets, 1):
        b[size - 2*i:size - 2*i + 2] = pack('H', offset)
    return b


def btree(size, count, maxkey, clump, records=(), compare=0, attributes=2):
    used = 2 if records else 1
    header = pack('HIIIIHHIIHIBBI', int(bool(records)), int(bool(records)),
                  len(records), int(bool(records)), int(bool(records)),
                  size, maxkey, count, count-used, 0, clump * BLOCK, 0, compare,
                  attributes) + bytes(64)
    assert len(header) == 106
    # Header node: BTHeaderRec, 128-byte user record, node allocation map.
    bitmap = bytearray(size - 14 - 106 - 128 - 8)
    assert count <= len(bitmap) * 8
    bitmap[0] = 0xc0 if records else 0x80
    result = node(1, 0, [header, bytes(128), bitmap], size)
    if records:
        result += node(-1, 1, records, size)
    return result


def key(parent, name):
    body = pack('I', parent) + unistr(name)
    return pack('H', len(body)) + body


def bsd(mode, uid=0, gid=0):
    return pack('IIBBHI', uid, gid, 0, 0, mode, 0)


def folder(cnid, valence, subfolders=0):
    return (pack('HHII5I', 1, 0x10, valence, cnid, *([STAMP]*4), 0) +
            bsd(stat.S_IFDIR | 0o755) + bytes(32) + pack('II', 0, subfolders))


def file_record(cnid, start, content, uid=501, gid=501):
    return (pack('HHII5I', 2, 2 | (4 if cnid == 16 else 0), 0, cnid, *([STAMP]*4), 0) +
            bsd(stat.S_IFREG | 0o644, uid, gid) + bytes(40) +
            fork(start, 1, len(content)) + fork())


def thread(kind, parent, name):
    return pack('HHI', kind, 0, parent) + unistr(name)


def create(path, size, label='HakiOSData', *, fixture=False, dsudata_id=None):
    if dsudata_id is not None and (fixture or len(dsudata_id) != 64 or
                                   any(c not in '0123456789abcdef' for c in dsudata_id)):
        raise ValueError('DSU packages need an empty volume and a lowercase 64-digit hex identity')
    if size % BLOCK or not 8*1024**2 <= size <= 1024**4:
        raise ValueError('size must be a multiple of 4096, between 8 MiB and 1 TiB')
    if not label or any(c in label for c in '/:\0'):
        raise ValueError('invalid volume label')
    unistr(label)
    total = size // BLOCK
    bitmap_bytes = (total + 7) // 8
    bitmap_blocks = (bitmap_bytes + BLOCK-1) // BLOCK
    alloc = 1
    ext = alloc + bitmap_blocks
    large = size >= 16 * 1024**3
    if large:
        ext_blocks, cat_blocks, attr_blocks = (8 * MIB_BLOCKS, 64 * MIB_BLOCKS, 84 * MIB_BLOCKS)
        ext_clump, cat_clump, attr_clump = (5 * MIB_BLOCKS, 32 * MIB_BLOCKS, 64 * MIB_BLOCKS)
    else:
        ext_blocks, cat_blocks, attr_blocks = 16, 32, 32
        ext_clump, cat_clump, attr_clump = ext_blocks, cat_blocks, attr_blocks
    cat = ext + ext_blocks
    attr = cat + cat_blocks
    hello = attr + attr_blocks
    marker = hello + 1
    next_block = marker + 1 if fixture else hello
    used = next_block + 1  # includes final backup-header block
    bitmap = bytearray(bitmap_blocks * BLOCK)
    for block in range(next_block):
        bitmap[block//8] |= 0x80 >> (block % 8)
    for block in range(total-1, len(bitmap)*8):
        bitmap[block//8] |= 0x80 >> (block % 8)
    entries = [(1, label, folder(2, 2 if fixture else 0, int(fixture))),
               (2, '', thread(3, 1, label))]
    if fixture:
        entries += [
            (2, 'hello.txt', file_record(16, hello, HELLO)),
            (2, 'test', folder(17, 1)),
            (16, '', thread(4, 2, 'hello.txt')),
            (17, '', thread(3, 2, 'test')),
            (17, 'persist.txt', file_record(18, marker, MARKER)),
            (18, '', thread(4, 17, 'persist.txt')),
        ]
    entries.sort(key=lambda e: (e[0], unistr(e[1])[2:]))
    catalog = [key(parent, name) + value for parent, name, value in entries]
    attrname = unistr('com.hakios.test')
    attrkey = pack('HII', 0, 16, 0) + attrname
    attrkey = pack('H', len(attrkey)) + attrkey
    attrval = pack('IIII', 0x10, 0, 0, len(XATTR)) + XATTR
    attrval += bytes(len(attrval) % 2)
    # VolumeHeader fixed portion = 112 bytes, followed by five 80-byte forks.
    vh = (pack('HHIII', 0x4858, 5, 0x100, 0x31302e30, 0) +
          pack('4I', STAMP, STAMP, 0, STAMP) + pack('II', 2 if fixture else 0, 1 if fixture else 0) +
          pack('IIIII', BLOCK, total, total-used, next_block, BLOCK) +
          pack('IIIQ', BLOCK, 19 if fixture else 16, 0, 1) + bytes(32) +
          fork(alloc, bitmap_blocks, bitmap_blocks * BLOCK) +
          fork(ext, ext_blocks, ext_blocks * BLOCK, ext_clump) +
          fork(cat, cat_blocks, cat_blocks * BLOCK, cat_clump) +
          fork(attr, attr_blocks, attr_blocks * BLOCK, attr_clump) + fork())
    assert len(vh) == 512
    # O_EXCL prevents replacement, symlink following, or formatting a device.
    fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, 'r+b') as out:
            ext_nodes = btree(BLOCK, ext_blocks, 10, ext_clump)
            cat_nodes = btree(2 * BLOCK, cat_blocks // 2, 516, cat_clump, catalog, 0xbc, 6)
            attr_nodes = btree(2 * BLOCK, attr_blocks // 2, 266, attr_clump,
                               [attrkey + attrval] if fixture else (), 0xbc, 6)
            compact = large and dsudata_id is not None
            if compact:
                # Fit in the loader's 63 MiB staging window. It zeroes the
                # remaining nodes in each contiguous fork on installation.
                nodes = ext_nodes + cat_nodes + attr_nodes
                tail = ext * BLOCK + len(nodes)
                spans = [(0, COMPACT_MAGIC), (ext * BLOCK, nodes)]
            else:
                tail = size - BLOCK if dsudata_id is None else next_block * BLOCK
                spans = [(ext * BLOCK, ext_nodes), (cat * BLOCK, cat_nodes),
                         (attr * BLOCK, attr_nodes)]
            out.truncate(tail + BLOCK)
            spans += [(1024, vh), (tail + BLOCK - 1024, vh), (alloc * BLOCK, bitmap)]
            if fixture:
                spans += [(hello*BLOCK, HELLO), (marker*BLOCK, MARKER)]
            if dsudata_id is not None:
                spans += [(tail + BLOCK, dsudata_id.encode('ascii'))]
            for offset, data in spans:
                out.seek(offset)
                out.write(data)
            out.flush()
            os.fsync(out.fileno())
    except BaseException:
        Path(path).unlink()
        raise
    return total-used


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('--bytes', type=int, required=True, help='exact logical data partition size')
    parser.add_argument('--label', default='HakiOSData')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--fixture', action='store_true', help='include the read-only test files')
    group.add_argument('--dsudata-id', help='emit a compact DSU loader package with this verified identity')
    args = parser.parse_args()
    free = create(args.image, args.bytes, args.label, fixture=args.fixture, dsudata_id=args.dsudata_id)
    print(f'{args.image}: {args.bytes} bytes, {free} free blocks; clean non-journaled HFSX')
