#!/usr/bin/env python3
"""Two methods of the rewritten dyld shared cache made right for this tablet.

usage: cachefix.py CACHE_DIR KEYBOARD HARDWARE   (after pacstrip cache; addresses without the slide,
0 to leave that one)

KEYBOARD: -[UIKBDerivedKeyboard setKeyboardSize:] stores a height of 0 for this display and no key is drawn. It is made
to store -1, "not set", instead: a branch to five instructions in the padding at the end of a library's text.
HARDWARE: VTIsHardwareDecodeSupported looks for a hardware decoder in the program that asks, and ours is in videocodecd
alone, so apps decode on the processor. It is made to say yes for H.264 and HEVC.
A library put into every app for these would cost each its dyld launch closure.
"""
import os
import struct
import subprocess
import sys

PACSTRIP = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'arch', 'arm64', 'tools', 'pacstrip')
SETTER = struct.pack('<2I', 0x6d018400, 0xd65f03c0)
FIXED = struct.pack('<5I', 0x1e7e1002, 0x1e602028, 0x1e610c41, 0x6d018400, 0xd65f03c0)
PROLOGUES = (struct.pack('<4I', 0xa9bc5ff8, 0xa90157f6, 0xa9024ff4, 0xa9037bfd),
             struct.pack('<4I', 0xa9bd57f6, 0xa9014ff4, 0xa9027bfd, 0x910083fd))
PAGE = 0x4000
PADDING = 256
REACH = 0x7000000


def text_of(f, address):
    f.seek(0)
    header = f.read(0x20)
    if len(header) < 0x20 or not header.startswith(b'dyld_v1'):
        return None
    offset, count = struct.unpack_from('<II', header, 0x10)
    f.seek(offset)
    for start, size, at, _, protection in struct.iter_unpack('<QQQII', f.read(32 * count)):
        if start <= address < start + size and protection & 4:
            return start, size, at
    return None


def branch(source, target):
    return struct.pack('<I', 0x14000000 | ((target - source) >> 2) & 0x3ffffff)


def move(register, value):
    return 0x52800000 | (value & 0xffff) << 5 | register, 0x72a00000 | (value >> 16) << 5 | register


def answers(codecs):
    """w0 = 1 if it is one of `codecs`, else 0"""
    words, yes = [], 4 * len(codecs) + 2
    for codec in codecs:
        words += move(8, int.from_bytes(codec, 'big'))
        words.append(0x6b08001f)
        words.append(0x54000000 | (yes - len(words)) << 5)
    words += 0x52800000, 0xd65f03c0, 0x52800020, 0xd65f03c0
    return struct.pack(f'<{len(words)}I', *words)


def hardware(path, address):
    with open(path, 'r+b') as f:
        found = text_of(f, address)
        if found is None:
            return False
        start, _, at = found
        code = answers((b'avc1', b'hvc1', b'hev1'))
        f.seek(at + address - start)
        there = f.read(len(code))
        if there == code:
            print(f'cachefix: {os.path.basename(path)}: done already')
            return True
        if there[4:20] not in PROLOGUES:
            sys.exit(f'cachefix: {os.path.basename(path)}: not the expected function at {address:#x}')
        f.seek(at + address - start)
        f.write(code)
    print(f'cachefix: {os.path.basename(path)}: hardware decoding of H.264 and HEVC at {address:#x}')
    subprocess.run([PACSTRIP, 'resign', path], check=True)
    return True


def keyboard(path, address):
    with open(path, 'r+b') as f:
        found = text_of(f, address)
        if found is None:
            return False
        start, size, at = found
        low = max(start, address - REACH) // PAGE * PAGE
        high = min(start + size, address + REACH)
        f.seek(at + low - start)
        text = f.read(high - low)
        here = address - low
        if text[here:here + 8] != SETTER:
            word = struct.unpack_from('<I', text, here)[0]
            target = address + (((word & 0x3ffffff) ^ 0x2000000) - 0x2000000) * 4
            if word >> 26 == 5 and text[target - low:target - low + len(FIXED)] == FIXED:
                print(f'cachefix: {os.path.basename(path)}: done already')
                return True
            sys.exit(f'cachefix: {os.path.basename(path)}: not the expected method at {address:#x}')
        ends = range(PAGE, len(text), PAGE)
        for end in sorted(ends, key=lambda e: abs(e - here)):
            if not any(text[end - PADDING:end]):
                break
        else:
            sys.exit('cachefix: no padding in reach')
        cave = end - 2 * len(FIXED) & ~15
        f.seek(at + low - start + cave)
        f.write(FIXED)
        f.seek(at + address - start)
        f.write(branch(address, low + cave))
    print(f'cachefix: {os.path.basename(path)}: keyboard height at {address:#x}, through {low + cave:#x}')
    subprocess.run([PACSTRIP, 'resign', path], check=True)
    return True


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    paths = [os.path.join(sys.argv[1], name) for name in sorted(os.listdir(sys.argv[1]))]
    for fix, address in (keyboard, int(sys.argv[2], 16)), (hardware, int(sys.argv[3], 16)):
        if address and not any(fix(path, address) for path in paths):
            sys.exit(f'cachefix: no text at {address:#x} in this cache')


if __name__ == '__main__':
    main()
