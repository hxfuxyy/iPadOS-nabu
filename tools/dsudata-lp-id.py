#!/usr/bin/env python3
"""Inspect an installer-selected lp_metadata EXPORT, offline; never writes storage.

Only select the active slot's file using installer/gsid evidence. This helper
checks hashes and prints the identity the loader uses, but the loader performs
physical-device, overlap, and complete-copy validation independently.
"""
import hashlib
from pathlib import Path
import struct
import sys


def u32(p, at):
    return struct.unpack_from('<I', p, at)[0]


def checked_hash(p, at):
    expected = p[at:at+32]
    assert hashlib.sha256(p[:at] + bytes(32) + p[at+32:]).digest() == expected, 'LP checksum'


def inspect(path):
    p = Path(path).read_bytes()
    assert len(p) >= 4224 and u32(p, 0) == 0x616c4467 and u32(p, 4) == 52, 'geometry'
    checked_hash(p[:52], 8)
    h = p[4096:]
    hs, ts = u32(h, 8), u32(h, 44)
    assert u32(h, 0) == 0x414c5030 and hs in (128, 256) and hs+ts <= len(h), 'header/bounds'
    checked_hash(h[:hs], 12)
    t = h[hs:hs+ts]
    assert hashlib.sha256(t).digest() == h[48:80], 'tables checksum'
    print('dsudata_id=' + hashlib.sha256(p[:4096+hs+ts]).hexdigest())
    po, pn, ps = struct.unpack_from('<III', h, 80)
    eo, en, es = struct.unpack_from('<III', h, 92)
    assert ps == 52 and es == 24 and po+pn*ps <= ts and eo+en*es <= ts, 'table bounds'
    for i in range(pn):
        part = t[po+i*ps:po+(i+1)*ps]
        name = part[:36].split(b'\0', 1)[0].decode('ascii')
        first, count = struct.unpack_from('<II', part, 40)
        assert first+count <= en, 'extent bounds'
        extents = [struct.unpack_from('<QIQI', t, eo+j*es) for j in range(first, first+count)]
        print(f'{name}: {sum(e[0] for e in extents)*512} bytes; {count} extents')
        for n, kind, sector, source in extents:
            print(f'  userdata sector={sector} count={n} type={kind} source={source}')


if __name__ == '__main__':
    try:
        inspect(sys.argv[1])
    except (IndexError, AssertionError, ValueError, struct.error, OSError) as exc:
        sys.exit(f'usage: {sys.argv[0]} ACTIVE_SLOT_LP_METADATA; invalid input: {exc}')
