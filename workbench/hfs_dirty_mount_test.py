#!/usr/bin/env python3
"""Exercise the production dirty-mount preflight against sparse HFSX images."""

import hashlib
import os
from pathlib import Path
import shutil
import re
import struct
import subprocess
import tempfile
import time

import hfs_image as hfs

ROOT = Path(__file__).resolve().parents[1]
B = hfs.BLOCK
VH = 1024
FORK_FIELDS = (112, 192, 272, 352)
SIZE = 32 << 20

ADAPTER = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef char uuid_string_t[37];
#include "hfs_format.h"
#undef EFTYPE
#define EFTYPE 79
#define MAXPATHLEN 1024
#define hfs_malloc_data(size) malloc(size)
#define hfs_free_data(p, size) free(p)
#define hfs_say printf
#include "hfs_fsck_lite.inc"
#include "hfs_fsck_lite_format.inc"

struct image {
    FILE *file;
    unsigned reads, writes, flushes;
    uint64_t read_bytes;
    long fail_read, fail_write, expire;
};

static int read_image(void *arg, uint64_t offset, void *data, unsigned size)
{
    struct image *image = arg;
    assert(offset % 4096 == 0 && size % 4096 == 0 && size <= FSCK_IO_SIZE);
    image->read_bytes += size;
    if (++image->reads == image->fail_read)
        return EIO;
    if (fseeko(image->file, offset, SEEK_SET) || fread(data, 1, size, image->file) != size)
        return EIO;
    return 0;
}

static int write_image(void *arg, uint64_t offset, const void *data, unsigned size)
{
    struct image *image = arg;
    assert(offset % 4096 == 0 && size % 4096 == 0 && size <= FSCK_IO_SIZE);
    if (++image->writes == image->fail_write)
        return EIO;
    if (fseeko(image->file, offset, SEEK_SET) || fwrite(data, 1, size, image->file) != size)
        return EIO;
    return 0;
}

static int flush_image(void *arg)
{
    struct image *image = arg;
    image->flushes++;
    return fflush(image->file) ? EIO : 0;
}

static bool expired(void *arg)
{
    struct image *image = arg;
    return image->expire >= 0 && image->reads >= (unsigned long)image->expire;
}

static int fold_compare(const uint8_t *a, unsigned an, const uint8_t *b, unsigned bn)
{
    (void)a; (void)an; (void)b; (void)bn;
    abort(); /* These images use the binary catalog comparator. */
}

static long option(const char *name)
{
    const char *value = getenv(name);
    return value ? strtol(value, NULL, 10) : -1;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    struct image image = {
        .file = fopen(argv[1], "r+b"),
        .fail_read = option("FAIL_READ"), .fail_write = option("FAIL_WRITE"),
        .expire = option("EXPIRE"),
    };
    assert(image.file);
    struct stat st;
    HFSPlusVolumeHeader vh;
    assert(!fstat(fileno(image.file), &st));
    assert(!fseeko(image.file, 1024, SEEK_SET) && fread(&vh, 1, sizeof(vh), image.file) == sizeof(vh));
    uint32_t stale[4];
    unsigned stale_count = 0;
    const struct fsck_io io = {
        .arg = &image, .read = read_image, .write = write_image,
        .flush = flush_image, .expired = expired, .fold_compare = fold_compare,
        .stale_attrs = stale, .stale_attr_count = &stale_count, .stale_attr_slots = 4,
    };
    int error = hfs_fsck_lite_prepare(&io, &vh, st.st_size, atoi(argv[2]) == 1);
    /* Emulate the successful mount's later volume-header publication. */
    if (!error && image.reads && !(fsck_u32(&vh.attributes) & kHFSVolumeUnmountedMask)) {
        assert(!fseeko(image.file, 1024, SEEK_SET));
        assert(fwrite(&vh, 1, sizeof(vh), image.file) == sizeof(vh));
    }
    assert(!fclose(image.file));
    printf("result=%d reads=%u read_bytes=%llu writes=%u flushes=%u stale=%u stale_id=%u\n", error,
        image.reads, (unsigned long long)image.read_bytes, image.writes, image.flushes, stale_count,
        stale_count ? stale[0] : 0);
}
"""

def build(temp):
    (temp / "sys").mkdir()
    (temp / "sys/appleapiopts.h").write_text("#define __APPLE_API_UNSTABLE 1\n")
    source = temp / "fsck-lite.c"
    source.write_text(ADAPTER)
    binary = temp / "fsck-lite"
    extra = os.environ.get("HFS_TEST_CFLAGS", "").split()
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", str(temp), "-I", str(ROOT / "components/hfs/core"),
                    *extra, str(source), "-o", str(binary)], check=True)
    return binary

def read(path, offset, size):
    with path.open("rb") as disk:
        disk.seek(offset)
        return disk.read(size)

def write(path, offset, data):
    with path.open("r+b") as disk:
        disk.seek(offset)
        disk.write(data)

def u32(path, offset):
    return struct.unpack(">I", read(path, offset, 4))[0]

def fork_at(path, index):
    return u32(path, VH + FORK_FIELDS[index] + 16) * B

def dirty(path):
    write(path, VH + 4, hfs.pack("I", 0))

def bitmap_bit(path, block, value):
    offset = fork_at(path, 0) + block // 8
    old = read(path, offset, 1)[0]
    mask = 0x80 >> (block % 8)
    write(path, offset, bytes([old | mask if value else old & ~mask]))

def digest(path):
    with path.open("rb") as disk:
        return hashlib.file_digest(disk, "sha256").digest()

def mount(binary, path, expected=0, *, wipe=False, **faults):
    result = subprocess.check_output([binary, path, str(int(wipe))], text=True,
                                     env=dict(os.environ, **{k: str(v) for k, v in faults.items()}))
    print(result, end="")
    stats = dict(item.split("=") for item in result.splitlines()[-1].split())
    assert int(stats["result"]) == expected
    return result, {k: int(v) for k, v in stats.items()}

def records_at(path, offset, size):
    node = read(path, offset, size)
    count = struct.unpack_from(">H", node, 10)[0]
    offsets = [struct.unpack_from(">H", node, size - 2 * (i + 1))[0] for i in range(count + 1)]
    return [node[start:end] for start, end in zip(offsets, offsets[1:])]

def fork(start, counts, allocated=None):
    total = sum(counts) if allocated is None else allocated
    extents = []
    for i, count in enumerate(counts):
        extents.append(hfs.pack("II", start + 2 * i, count))
    return hfs.pack("QII", total * B, 0, total) + b"".join(extents).ljust(64, b"\0")

def attr_key(file_id, start, name):
    raw = hfs.pack("HII", 0, file_id, start) + hfs.unistr(name)
    return hfs.pack("H", len(raw)) + raw

def install_overflow_fixture(path, attr_id=16):
    cat_at, attr_at, ext_at = (fork_at(path, i) for i in (2, 3, 1))
    data_start = (attr_at // B) + 32
    new = data_start + 32
    catalog = records_at(path, cat_at + 2 * B, 2 * B)
    for i, record in enumerate(catalog):
        key_size = 2 + struct.unpack_from(">H", record)[0]
        value = record[key_size:]
        if value[:2] == hfs.pack("H", 2) and value[8:12] == hfs.pack("I", 16):
            catalog[i] = (record[:key_size] + value[:88] + fork(new, [1] * 8, 9) +
                          fork(new + 20, [1]))
        elif i == 0:
            catalog[i] = record[:key_size + 4] + hfs.pack("I", 99) + record[key_size + 8:]
    write(path, cat_at + 2 * B, hfs.node(-1, 1, catalog, 2 * B))
    attr_blocks = 10
    extents = b"".join(hfs.pack("II", new + 64 + 2 * n, 1) for n in range(8))
    write(path, VH + FORK_FIELDS[3], hfs.pack("QII", attr_blocks * B, 0, attr_blocks) + extents)
    attr = [attr_key(attr_id, 0, "big") + hfs.pack("II", 0x20, 0) + fork(new + 24, [1] * 8, 9),
            attr_key(attr_id, 8, "big") + hfs.pack("II", 0x30, 0) +
            hfs.pack("II", new + 40, 1) + bytes(56)]
    attr_tree = hfs.btree(2 * B, 5, 266, 32, attr, 0xbc, 6)
    attr_tree = bytearray(attr_tree)
    attr_tree[14 + 36] = 0xff
    for i in range(4):
        write(path, (new + 64 + 2 * i) * B, attr_tree[i * B:(i + 1) * B])
    overflow = [hfs.pack("HBBII", 10, 0, 0, 8, 8) +
                hfs.pack("II", new + 80, 2) + bytes(56),
                hfs.pack("HBBII", 10, 0, 0, 16, 8) +
                hfs.pack("II", new + 16, 1) + bytes(56)]
    write(path, ext_at, hfs.btree(B, 16, 10, 16, overflow))
    claimed = set(range(data_start - 32)) | {data_start + 1, SIZE // B - 1}
    claimed |= {new + i for i in range(0, 17, 2)} | {new + 20}
    claimed |= {new + i for i in range(24, 41, 2)}
    claimed |= {new + i for i in range(64, 80, 2)} | {new + 80, new + 81}
    return claimed

def new_start(path):
    return (fork_at(path, 3) // B) + 64

def expected_bitmap(claimed, total):
    data = bytearray((total + 7) // 8)
    for block in claimed:
        data[block // 8] |= 0x80 >> (block % 8)
    return bytes(data)

def cases(temp, binary):
    base = temp / "base.hfs"
    free = hfs.create(base, SIZE, fixture=True)

    clean = temp / "clean.hfs"
    shutil.copyfile(base, clean)
    before = digest(clean)
    _, stats = mount(binary, clean)
    assert stats["reads"] == stats["writes"] == 0 and digest(clean) == before
    write(clean, fork_at(clean, 2) + 2 * B, bytes(2 * B))
    before = digest(clean)
    log, stats = mount(binary, clean, wipe=True)
    assert "fsck-lite" not in log and stats["reads"] == stats["writes"] == 0
    assert digest(clean) == before

    image = temp / "stale.hfs"
    shutil.copyfile(base, image)
    dirty(image)
    claimed = install_overflow_fixture(image)
    write(image, VH + 32, hfs.pack("II", 60, 60))
    write(image, VH + 48, hfs.pack("I", free))
    write(image, VH + 64, hfs.pack("I", 16))
    log, stats = mount(binary, image, wipe=True)
    assert "reformat" not in log and "marked allocated" in log and "released" in log
    assert "repaired 1 folder valences" in log and stats["writes"] >= 2
    total = SIZE // B
    assert read(image, fork_at(image, 0), total // 8) == expected_bitmap(claimed, total)
    assert u32(image, VH + 48) == total - len(claimed)
    assert u32(image, VH + 64) == 19
    assert (u32(image, VH + 32), u32(image, VH + 36)) == (2, 1)
    root = records_at(image, fork_at(image, 2) + 2 * B, 2 * B)[0]
    key_bytes = 2 + struct.unpack_from(">H", root)[0]
    assert struct.unpack_from(">I", root, key_bytes + 4)[0] == 2
    write(image, VH + 64, hfs.pack("I", 100))
    _, stats = mount(binary, image)
    assert u32(image, VH + 64) == 100 and stats["writes"] == 0

    for next_id, expected in ((60, 0), (16, 79)):
        gone = temp / f"gone-{next_id}.hfs"
        shutil.copyfile(base, gone)
        dirty(gone)
        install_overflow_fixture(gone, attr_id=40)
        write(gone, VH + 64, hfs.pack("I", next_id))
        log, stats = mount(binary, gone, expected)
        if expected:
            assert "may be handed out again (id 40)" in log
        else:
            assert "1 files gone with their attributes left" in log
            assert stats["stale"] == 1 and stats["stale_id"] == 40

    for allocated, expect_blocks in ((10, 9), (11, 9)):
        grown = temp / f"grown-{allocated}.hfs"
        shutil.copyfile(base, grown)
        dirty(grown)
        install_overflow_fixture(grown)
        cat_at = fork_at(grown, 2)
        records = records_at(grown, cat_at + 2 * B, 2 * B)
        for i, record in enumerate(records):
            key_size = 2 + struct.unpack_from(">H", record)[0]
            value = record[key_size:]
            if value[:2] == hfs.pack("H", 2) and value[8:12] == hfs.pack("I", 16):
                records[i] = record[:key_size] + value[:88] + fork(new_start(grown), [1] * 8, allocated) + value[168:]
                at = i
        write(grown, cat_at + 2 * B, hfs.node(-1, 1, records, 2 * B))
        log, stats = mount(binary, grown)
        assert "repaired 1 forks" in log
        record = records_at(grown, cat_at + 2 * B, 2 * B)[at]
        key_size = 2 + struct.unpack_from(">H", record)[0]
        size, total = struct.unpack_from(">Q", record, key_size + 88)[0], struct.unpack_from(">I", record, key_size + 100)[0]
        assert (size, total) == (expect_blocks * B, expect_blocks)
        log, stats = mount(binary, grown)
        assert stats["writes"] == 0 or "repaired" not in log

    equal = temp / "equal.hfs"
    shutil.copyfile(base, equal)
    dirty(equal)
    data_start = fork_at(equal, 3) // B + 32
    bitmap_bit(equal, data_start, False)
    bitmap_bit(equal, data_start + 2, True)
    log, _ = mount(binary, equal)
    assert "1 marked allocated, 1 released" in log
    assert read(equal, B, total // 8) == read(base, B, total // 8)

    cross = temp / "cross.hfs"
    shutil.copyfile(base, cross)
    dirty(cross)
    cat_at = fork_at(cross, 2)
    records = records_at(cross, cat_at + 2 * B, 2 * B)
    for i, record in enumerate(records):
        key_bytes = 2 + struct.unpack_from(">H", record)[0]
        if record[key_bytes:key_bytes + 2] == hfs.pack("H", 2):
            records[i] = record[:key_bytes + 104] + hfs.pack("I", data_start) + record[key_bytes + 108:]
    write(cross, cat_at + 2 * B, hfs.node(-1, 1, records, 2 * B))
    shared = read(cross, data_start * B, B)
    log, stats = mount(binary, cross, wipe=True)
    assert "cross-linked" not in log and "reformat" not in log and "shared with another file" in log
    copy = int(re.search(r"copied to (\d+)", log).group(1))
    assert copy != data_start and read(cross, copy * B, B) == shared
    assert read(cross, data_start * B, B) == shared
    bitmap = read(cross, fork_at(cross, 0), SIZE // B // 8)
    assert bitmap[copy // 8] & (0x80 >> (copy % 8)) and bitmap[data_start // 8] & (0x80 >> (data_start % 8))
    starts = []
    for record in records_at(cross, cat_at + 2 * B, 2 * B):
        key_bytes = 2 + struct.unpack_from(">H", record)[0]
        if record[key_bytes:key_bytes + 2] == hfs.pack("H", 2):
            starts.append(struct.unpack_from(">I", record, key_bytes + 104)[0])
    assert copy in starts
    log, stats = mount(binary, cross)
    assert "shared with another file" not in log and "cross-linked" not in log

    for index in (1, 2, 3):
        torn = temp / f"torn-{index}.hfs"
        shutil.copyfile(base, torn)
        dirty(torn)
        size = B if index == 1 else 2 * B
        write(torn, fork_at(torn, index) + (0 if index == 1 else size), bytes(size))
        before = digest(torn)
        log, stats = mount(binary, torn, 30)
        assert "1 damaged nodes; volume kept read-only (data preserved)" in log
        assert stats["writes"] == stats["flushes"] == 0 and digest(torn) == before
        if index == 1:
            _, stats = mount(binary, torn, 5, wipe=True, FAIL_READ=2)
            assert stats["writes"] == 0 and digest(torn) == before
        if index == 2:
            log, stats = mount(binary, torn, wipe=True)
            assert "reformatted empty HFSX volume" in log and stats["flushes"] == 3
            assert read(torn, VH, 512) == read(torn, SIZE - VH, 512)
            subprocess.run([build_checker(temp), torn, "--reformatted"], check=True)
            dirty(torn)
            log, stats = mount(binary, torn)
            assert "0 marked allocated, 0 released" in log and stats["writes"] == 0

    flagged = temp / "flagged.hfs"
    shutil.copyfile(base, flagged)
    write(flagged, VH + 4, hfs.pack("I", 0x4000))
    bitmap_bit(flagged, data_start, False)
    log, stats = mount(binary, flagged, wipe=True)
    assert "reformat" not in log and "inconsistency mark cleared" in log and "1 marked allocated" in log
    assert not u32(flagged, VH + 4) & 0x4000
    write(flagged, VH + 4, hfs.pack("I", 0x4000))
    write(flagged, fork_at(flagged, 2) + 2 * B, bytes(2 * B))
    before = digest(flagged)
    log, stats = mount(binary, flagged, 30)
    assert "inconsistency mark cleared" not in log and stats["writes"] == 0 and digest(flagged) == before
    log, _ = mount(binary, flagged, wipe=True)
    assert "reformatted empty HFSX volume" in log

    malformed = temp / "malformed.hfs"
    shutil.copyfile(base, malformed)
    dirty(malformed)
    catalog_leaf = fork_at(malformed, 2) + 2 * B
    write(malformed, catalog_leaf + 2 * B - 6, hfs.pack("H", 2 * B - 2))
    before = digest(malformed)
    log, stats = mount(binary, malformed, 30)
    assert "1 damaged nodes" in log and stats["writes"] == 0 and digest(malformed) == before

    interrupted = temp / "interrupted.hfs"
    shutil.copyfile(base, interrupted)
    dirty(interrupted)
    bitmap_bit(interrupted, data_start, False)
    before = digest(interrupted)
    for expected, fault in ((110, {"EXPIRE": 1}), (5, {"FAIL_READ": 2})):
        _, stats = mount(binary, interrupted, expected, wipe=True, **fault)
        assert stats["writes"] == 0 and digest(interrupted) == before
    mount(binary, interrupted, 5, FAIL_WRITE=1)
    assert digest(interrupted) == before
    log, _ = mount(binary, interrupted)
    assert "1 marked allocated" in log

def build_checker(temp):
    checker = temp / "hfs-image-check"
    source = ROOT / "workbench/hfs_image_check.c"
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", str(temp), "-I", str(ROOT / "components/hfs/core"),
                    str(source), "-o", str(checker)], check=True)
    return checker

def map_extension(temp, binary):
    image = temp / "map-extension.hfs"
    size = 256 << 20
    hfs.create(image, size)
    dirty(image)
    node_size = B
    count = (node_size - 256) * 8 + 2
    start = 1024
    map_id = count - 1
    write(image, VH + FORK_FIELDS[1], hfs.fork(start, count, count * B))
    header = bytearray(hfs.btree(node_size, 1, 10, 16))
    struct.pack_into(">I", header, 0, map_id)
    struct.pack_into(">II", header, 14 + 22, count, count - 2)
    map_record = bytes([0x40]) + bytes(node_size - 21)
    write(image, start * B, header)
    write(image, (start + map_id) * B, hfs.node(2, 0, [map_record], node_size))
    log, _ = mount(binary, image)
    assert "extents overflow: 2 nodes in use, 0 damaged" in log
    write(image, (start + map_id) * B, bytes(node_size))
    before = (read(image, VH, 512), read(image, B, 2 * B))
    log, stats = mount(binary, image, 30)
    assert "1 damaged nodes" in log and stats["writes"] == 0
    assert (read(image, VH, 512), read(image, B, 2 * B)) == before

def linked_node(kind, height, records, size, prev, following):
    node = hfs.node(kind, height, records, size)
    struct.pack_into(">II", node, 0, following, prev)
    return node

def catalog_records(files):
    yield hfs.key(1, "HakiOSData") + hfs.folder(2, files)
    yield hfs.key(2, "") + hfs.thread(3, 1, "HakiOSData")
    for file in range(files):
        entry = hfs.file_record(16 + file, 0, b"")[:88] + bytes(160)
        yield hfs.key(2, f"file-{file:06d}") + entry
    for file in range(files):
        yield hfs.key(16 + file, "") + hfs.thread(4, 2, f"file-{file:06d}")

def pack_nodes(records, size):
    batch = []
    used = 16
    for record in records:
        if used + len(record) + 2 > size:
            yield batch
            batch = []
            used = 16
        batch.append(record)
        used += len(record) + 2
    if batch:
        yield batch

def large_fixture(temp, binary):
    image = temp / "large.hfs"
    size = 30 << 30
    files = 209000
    node_size = 2 * B
    hfs.create(image, size)
    dirty(image)
    start = u32(image, VH + 52)
    summaries = []
    height = 1
    records = catalog_records(files)
    with image.open("r+b") as disk:
        disk.seek(start * B + node_size)
        for batch in pack_nodes(records, node_size):
            id = len(summaries) + 1
            disk.write(linked_node(-1, 1, batch, node_size, id - 1, id + 1))
            key_bytes = 2 + struct.unpack_from(">H", batch[0])[0]
            summaries.append(batch[0][:key_bytes] + hfs.pack("I", id))
        leaves = len(summaries)
        disk.seek(start * B + leaves * node_size)
        disk.write(bytes(4))
        disk.seek(start * B + (leaves + 1) * node_size)
        last = leaves
        while len(summaries) > 1:
            height += 1
            previous = 0
            parents = []
            for batch in pack_nodes(summaries, node_size):
                last += 1
                disk.write(linked_node(0, height, batch, node_size, previous, last + 1))
                previous = last
                parents.append(batch[0][:-4] + hfs.pack("I", last))
            disk.seek(start * B + last * node_size)
            disk.write(bytes(4))
            disk.seek(start * B + (last + 1) * node_size)
            summaries = parents
    count = last + 1
    header = bytearray(hfs.btree(node_size, count, 516, 8192, compare=0xbc, attributes=6))
    struct.pack_into(">HIIII", header, 14, height, last, 2 * files + 2, 1, leaves)
    struct.pack_into(">I", header, 14 + 26, 0)
    for id in range(count):
        header[248 + id // 8] |= 0x80 >> (id % 8)
    write(image, start * B, header)
    write(image, VH + FORK_FIELDS[2], hfs.fork(start, 2 * count, count * node_size))
    write(image, VH + 64, hfs.pack("I", 16))
    started = time.perf_counter()
    log, stats = mount(binary, image)
    elapsed = time.perf_counter() - started
    assert "0 damaged" in log and u32(image, VH + 64) == files + 16
    assert u32(image, VH + 32) == files
    assert stats["read_bytes"] <= count * node_size + (4 << 20)
    print(f"PASS 30 GiB image, {count * node_size / 1e6:.1f} MB occupied catalog, "
          f"{height} levels, preflight {elapsed:.3f}s")
    write(image, start * B + 2 * node_size + 4, bytes(4))
    log, stats = mount(binary, image, 30)
    assert "1 damaged nodes" in log and stats["writes"] == 0

def main():
    with tempfile.TemporaryDirectory(prefix="hfs-fsck-lite-") as directory:
        temp = Path(directory)
        binary = build(temp)
        cases(temp, binary)
        map_extension(temp, binary)
        if os.environ.get("HFS_LARGE_TEST") == "1":
            large_fixture(temp, binary)
        print("PASS HFSX dirty-mount preflight and opt-in reformat")

if __name__ == "__main__":
    main()
