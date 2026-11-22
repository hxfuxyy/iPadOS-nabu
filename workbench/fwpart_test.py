#!/usr/bin/env python3
"""Host-test the kernel FAT reader against mkfs.fat/mtools images."""
import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile


def run(*args):
    subprocess.run(args, check=True)


def check_image(test, tmp, kind, image_bytes, sector, sectors_per_cluster):
    image = tmp / 'modem.img'
    with image.open('wb') as f:
        f.truncate(image_bytes)
    run('mkfs.fat', '-F', str(kind), '-S', str(sector), '-s', str(sectors_per_cluster), image)
    run('mmd', '-i', image, '::/IMAGE', '::/IMAGE/McFg')
    data = tmp / 'expect.bin'
    data.write_bytes(bytes(range(256)) * 701 + b'123')
    empty = tmp / 'empty'
    empty.touch()
    for name in ('MODEM.MDT', 'bdwlan.b0a', 'McFg/Long carrier configuration.bin',
                 'München Radio Database.qdb', 'm' * 251 + '.qdb'):
        run('mcopy', '-i', image, data, f'::/IMAGE/{name}')
    run('mcopy', '-i', image, empty, '::/IMAGE/EMPTY')
    run(test, image, str(kind),
        'modem.mdt', data, 'BDWLAN.B0A', data, 'mCfG/loNG CARRIER CONFIGURATION.bIn', data,
        'MÜNCHEN radio DATABASE.QDB', data, 'M' * 251 + '.QDB', data, 'empty', empty,
        'missing.bin', '!missing', '../MODEM.MDT', '!invalid-path',
        'McFg//missing.bin', '!invalid-path', r'McFg\missing.bin', '!invalid-path')

    with image.open('r+b') as f:
        boot = f.read(512)
        reserved, fats, roots = struct.unpack_from('<HBH', boot, 14)
        fat_sectors, = struct.unpack_from('<H', boot, 22)
        fat_sectors = fat_sectors or struct.unpack_from('<I', boot, 36)[0]
        first_fat = reserved * sector
        fat_bytes = fat_sectors * sector
        first_data = first_fat + fats * fat_bytes + (roots * 32 + sector - 1) // sector * sector
        cluster_bytes = sector * sectors_per_cluster

        def lookup(at, name):
            f.seek(at)
            while entry := f.read(32):
                if entry[:11] == name:
                    low = struct.unpack_from('<H', entry, 26)[0]
                    high = struct.unpack_from('<H', entry, 20)[0] if kind == 32 else 0
                    return low | high << 16
                if entry[0] == 0:
                    break
            raise AssertionError(name)

        def cluster_at(cluster):
            return first_data + (cluster - 2) * cluster_bytes

        root = cluster_at(struct.unpack_from('<I', boot, 44)[0]) if kind == 32 else first_fat + fats * fat_bytes
        first = lookup(cluster_at(lookup(root, b'IMAGE      ')), b'MODEM   MDT')
        entries = (data.stat().st_size + cluster_bytes - 1) // cluster_bytes
        # Move the second cluster to a free one near the end to force a fragmented read.
        free = (image_bytes - first_data) // cluster_bytes - 1

        def set_entry(base, cluster, value):
            if kind == 12:
                at = base + cluster + cluster // 2
                f.seek(at)
                old = struct.unpack('<H', f.read(2))[0]
                packed = (old & 0x000f) | value << 4 if cluster % 2 else (old & 0xf000) | value
                word = struct.pack('<H', packed)
            else:
                at = base + cluster * (kind // 8)
                word = value.to_bytes(kind // 8, 'little')
            f.seek(at)
            f.write(word)

        assert entries > 2 and free > first + entries
        f.seek(cluster_at(first + 1))
        second = f.read(cluster_bytes)
        f.seek(cluster_at(free))
        f.write(second)
        active_fat = first_fat
        if kind == 32:
            # Disable mirroring, declare the second FAT active and poison the first.
            set_entry(first_fat, first, 0)
            f.seek(40)
            f.write(struct.pack('<H', 0x81))
            active_fat += fat_bytes
        set_entry(active_fat, first, free)
        set_entry(active_fat, free, first + 2)
        f.flush()
        run(test, image, str(kind), 'MODEM.MDT', data)

        for value in (first, 0, {12: 0xff7, 16: 0xfff7, 32: 0x0ffffff7}[kind],
                      {12: 0xfff, 16: 0xffff, 32: 0x0fffffff}[kind]):
            set_entry(active_fat, first, value)
            f.flush()
            run(test, image, str(kind), 'modem.mdt', '!invalid-chain')
        # The partition ends before the size claimed by the BPB.
        f.truncate(image_bytes // 2)
    run(test, image, '0')


def main():
    with tempfile.TemporaryDirectory(prefix='fwpart-test-') as name:
        tmp = Path(name)
        test = tmp / 'fwpart-test'
        flags = shlex.split(subprocess.check_output(['pkg-config', '--cflags', '--libs', 'icu-uc'], text=True))
        run(*shlex.split(os.environ.get('CC', 'clang')), '-std=c11', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-g', str(Path(__file__).with_suffix('.c')), '-o', test, *flags)
        check_image(test, tmp, 12, 1440 * 1024, 512, 1)
        check_image(test, tmp, 16, 40 << 20, 4096, 1)
        check_image(test, tmp, 32, 64 << 20, 512, 1)


if __name__ == '__main__':
    main()
