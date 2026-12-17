#!/usr/bin/env python3
"""Unpack and repack HakiOS hakios.xnup payloads and root26-dsu.apfs images locally (Windows/Linux/macOS).

Preserves exact APFS POSIX permissions, uid/gid and symlinks via manifest.txt so it works
cleanly on Windows NTFS without requiring symlink privileges.

Examples:
  # 1. Unpack hakios.xnup AND its embedded root26-dsu.apfs:
  python tools/repack_xnup.py unpack-xnup hakios.xnup work --unpack-apfs

  # 2. Edit files in work/apfs/tree/ (e.g. lib/HakiosMetal.bundle/HakiosMetal, etc/metal.args),
  #    or replace work/kernel, work/loader.efi, work/cmdline.txt, then repack everything:
  python tools/repack_xnup.py pack-xnup work hakios-new.xnup --repack-apfs

  # 3. Standalone APFS unpack / repack:
  python tools/repack_xnup.py unpack-apfs root26-dsu.apfs apfs-work
  python tools/repack_xnup.py pack-apfs apfs-work root26-dsu-new.apfs

  # 4. Quick one-shot boot-arg edit without touching anything else:
  python tools/repack_xnup.py pack-xnup work hakios-new.xnup --add-arg metal_bo_pool=1
"""
import argparse
import json
import os
import ntpath
import struct
import subprocess
import sys
import threading
from pathlib import Path, PureWindowsPath

# Windows Python lacks os.pread and defaults os.open() to text mode (EOF on 0x1A),
# both of which tools/apfs/apfs.py needs in binary mode.
if os.name == 'nt':
    _orig_open = os.open

    def _win_open(path, flags, *args, **kwargs):
        return _orig_open(path, flags | getattr(os, 'O_BINARY', 0), *args, **kwargs)

    os.open = _win_open

if not hasattr(os, 'pread'):
    _pread_lock = threading.Lock()

    def _win_pread(fd, length, offset):
        with _pread_lock:
            os.lseek(fd, offset, os.SEEK_SET)
            buf = bytearray()
            while len(buf) < length:
                chunk = os.read(fd, length - len(buf))
                if not chunk:
                    break
                buf += chunk
            return bytes(buf)

    os.pread = _win_pread

REPO = Path(__file__).resolve().parents[1]
APFS_DIR = REPO / 'tools' / 'apfs'
sys.path.insert(0, str(APFS_DIR))
import apfs as apfs_mod  # noqa: E402

XNUP_MAGIC = 0x50554E58  # b'XNUP'
MAX_XNUP_BYTES = 62 * 1024 * 1024

ENTRY_FILENAMES = {
    'loader.efi': 'loader.efi',
    'kernel': 'kernel',
    'ramdisk': 'root26-dsu.apfs',
    'cmdline': 'cmdline.txt',
}


def image_path(root: Path, relative: str) -> Path:
    parts = relative.split('/')
    if any(part in ('', '.', '..') or part.endswith((' ', '.')) or
           (ntpath.isreserved(part) if hasattr(ntpath, 'isreserved') else PureWindowsPath(part).is_reserved()) or any(c in part for c in '\\:\t\r\n\0')
           for part in parts):
        raise ValueError(f'invalid image path: {relative!r}')
    path = root.joinpath(*parts)
    if not path.resolve().is_relative_to(root.resolve()):
        raise ValueError(f'path outside image tree: {relative!r}')
    return path


def entry_file(name):
    if not name or len(name) > 15 or not name.isascii() or any(c in name for c in '/\\:\0\r\n\t'):
        raise ValueError(f'invalid XNUP entry: {name!r}')
    return ENTRY_FILENAMES.get(name, f'entry_{name}.bin')


def parse_xnup(data: bytes):
    if len(data) < 8:
        raise ValueError('file too small to be XNUP')
    magic, body_size = struct.unpack_from('<II', data, 0)
    if magic != XNUP_MAGIC:
        raise ValueError(f'bad XNUP magic {magic:#010x} (expected {XNUP_MAGIC:#010x})')
    limit = 8 + body_size
    if limit > len(data):
        raise ValueError(f'truncated XNUP: header says {body_size} bytes, file has {len(data) - 8}')
    entries = []
    seen = set()
    pos = 8
    while pos + 24 <= limit:
        raw_name, size, reserved = struct.unpack_from('<16sII', data, pos)
        pos += 24
        name = raw_name.split(b'\0', 1)[0].decode('ascii')
        if not name:
            break
        key = entry_file(name).casefold()
        if key in seen:
            raise ValueError(f'duplicate XNUP file: {name!r}')
        seen.add(key)
        if pos + size + (-size % 16) > limit:
            raise ValueError(f'entry {name!r} extends past XNUP body')
        payload = data[pos:pos + size]
        pos += size + (-size % 16)
        entries.append((name, payload, reserved))
    return entries


def build_xnup(entries) -> bytes:
    body = bytearray()
    for name, payload, reserved in entries:
        entry_file(name)
        name_b = name.encode('ascii')
        body += struct.pack('<16sII', name_b, len(payload), reserved)
        body += payload
        body += b'\0' * (-len(payload) % 16)
    body += b'\0' * 24
    return struct.pack('<II', XNUP_MAGIC, len(body)) + bytes(body)


def unpack_apfs_image(apfs_path: Path, out_dir: Path):
    tree_dir = out_dir / 'tree'
    manifest_path = out_dir / 'manifest.txt'
    vol_path = out_dir / 'volume.txt'
    tree_dir.mkdir(parents=True, exist_ok=True)

    c = apfs_mod.Container(str(apfs_path))
    try:
        v = apfs_mod.pick_volume(c, None)
        if len(c.volumes()) != 1:
            raise ValueError('repacking requires a single APFS volume')
        vol_name = v.volname
        vol_path.write_text(str(vol_name) + '\n', encoding='utf-8')
        root_id = v.lookup('/')[0]
        manifest_lines = []
        n_files = n_dirs = n_links = 0

        for rel, _name, fid, dt in apfs_mod.walk(v, root_id, ''):
            rel_clean = rel.lstrip('/')
            if not rel_clean:
                continue
            ino = v.inode(fid)
            mode = ino.mode
            uid, gid = ino.owner, ino.group
            dst = image_path(tree_dir, rel_clean)

            if dt == 4:  # DT_DIR
                dst.mkdir(parents=True, exist_ok=True)
                manifest_lines.append(f'{mode:o}\t{uid}\t{gid}\t{rel_clean}')
                n_dirs += 1
            elif dt == 10:  # DT_LNK
                target = ino.contents().decode('utf-8', 'surrogateescape')
                if any(c in target for c in '\r\n\t'):
                    raise ValueError(f'unrepresentable symlink target: {rel_clean!r}')
                manifest_lines.append(f'{mode:o}\t{uid}\t{gid}\t{rel_clean}\t{target}')
                n_links += 1
            elif dt == 8:  # DT_REG
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(ino.contents())
                manifest_lines.append(f'{mode:o}\t{uid}\t{gid}\t{rel_clean}')
                n_files += 1

        manifest_path.write_bytes(('\n'.join(manifest_lines) + '\n').encode('utf-8', 'surrogateescape'))
    finally:
        c.close()

    print(f'Unpacked APFS ({vol_name}): {n_files} files, {n_dirs} dirs, {n_links} symlinks -> {out_dir}')


def pack_apfs_image(in_dir: Path, out_apfs: Path, plain_dirs=None):
    tree_dir = in_dir / 'tree'
    manifest_path = in_dir / 'manifest.txt'
    vol_path = in_dir / 'volume.txt'
    if not tree_dir.is_dir():
        raise FileNotFoundError(f'missing tree directory: {tree_dir}')
    vol_name = vol_path.read_text(encoding='utf-8').strip() if vol_path.is_file() else 'hakios'
    vol_spec = f'{vol_name}={tree_dir}'
    if manifest_path.is_file():
        # Strip Windows CRLF so mkapfs.py (which only strips LF) never embeds '\r' in names.
        raw_manifest = manifest_path.read_bytes()
        if b'\r\n' in raw_manifest:
            manifest_path.write_bytes(raw_manifest.replace(b'\r\n', b'\n'))
        vol_spec += f',manifest={manifest_path}'

    out_apfs.parent.mkdir(parents=True, exist_ok=True)
    cmd = [sys.executable, str(APFS_DIR / 'mkapfs.py'), '-z']
    for pd in (plain_dirs if plain_dirs is not None else ['fw']):
        if (tree_dir / pd).is_dir():
            cmd += ['--plain', pd]
    cmd += ['-o', str(out_apfs), vol_spec]
    subprocess.run(cmd, check=True)

    # Quick sanity check with apfs.py
    c = apfs_mod.Container(str(out_apfs))
    try:
        v = apfs_mod.pick_volume(c, None)
        v.lookup('/')
    finally:
        c.close()
    print(f'Packed APFS: {out_apfs} ({out_apfs.stat().st_size} bytes)')


def cmd_unpack_xnup(args):
    src = Path(args.xnup)
    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    entries = parse_xnup(src.read_bytes())
    meta = {'entries': []}
    for name, payload, reserved in entries:
        fname = entry_file(name)
        dst = image_path(out_dir, fname)
        if name == 'cmdline':
            text = payload.rstrip(b'\0').decode('utf-8', 'replace')
            dst.write_text(text + '\n', encoding='utf-8')
        else:
            dst.write_bytes(payload)
        meta['entries'].append({'name': name, 'file': fname, 'reserved': reserved, 'size': len(payload)})
        print(f'  extracted {name:14s} -> {fname} ({len(payload)} bytes)')

    image_path(out_dir, 'xnup_meta.json').write_text(json.dumps(meta, indent=2) + '\n', encoding='utf-8')
    print(f'Unpacked XNUP -> {out_dir}')

    if args.unpack_apfs:
        apfs_file = out_dir / 'root26-dsu.apfs'
        if not apfs_file.is_file():
            raise FileNotFoundError(f'ramdisk (root26-dsu.apfs) not found in {out_dir}')
        unpack_apfs_image(apfs_file, out_dir / 'apfs')


def cmd_pack_xnup(args):
    in_dir = Path(args.in_dir)
    out_xnup = Path(args.out_xnup)
    meta_path = in_dir / 'xnup_meta.json'

    if args.repack_apfs:
        apfs_dir = in_dir / 'apfs'
        if not apfs_dir.is_dir():
            raise FileNotFoundError(f'--repack-apfs requested, but {apfs_dir} does not exist')
        pack_apfs_image(apfs_dir, in_dir / 'root26-dsu.apfs', plain_dirs=args.plain)

    if meta_path.is_file():
        meta = json.loads(meta_path.read_text(encoding='utf-8'))
        entry_specs = meta['entries']
    else:
        entry_specs = [
            {'name': 'loader.efi', 'file': 'loader.efi', 'reserved': 0},
            {'name': 'kernel', 'file': 'kernel', 'reserved': 0},
            {'name': 'ramdisk', 'file': 'root26-dsu.apfs', 'reserved': 0},
            {'name': 'cmdline', 'file': 'cmdline.txt', 'reserved': 0},
            {'name': 'usb-autoboot', 'file': 'entry_usb-autoboot.bin', 'reserved': 0},
        ]

    entries = []
    for spec in entry_specs:
        name = spec['name']
        fpath = image_path(in_dir, spec['file'])
        reserved = int(spec.get('reserved', 0))

        if name == 'cmdline':
            if args.cmdline is not None:
                text = args.cmdline.strip()
            else:
                text = ' '.join(fpath.read_text(encoding='utf-8').split())
            if args.add_arg:
                tokens = text.split()
                for extra in args.add_arg:
                    key = extra.split('=', 1)[0]
                    tokens = [t for t in tokens if t.split('=', 1)[0] != key]
                    tokens.append(extra)
                text = ' '.join(tokens)
            payload = text.encode('utf-8') + b'\0'
        else:
            if not fpath.is_file():
                if name == 'usb-autoboot':
                    payload = b'1\0'
                else:
                    raise FileNotFoundError(f'missing {name} file: {fpath}')
            else:
                payload = fpath.read_bytes()

        # Basic magic validation
        if name == 'kernel' and payload[:4] != b'\xcf\xfa\xed\xfe':
            raise ValueError(f'{fpath}: invalid Mach-O 64-bit kernel magic')
        if name == 'loader.efi' and payload[:2] != b'MZ':
            raise ValueError(f'{fpath}: invalid PE/COFF loader.efi magic')
        if name == 'ramdisk' and payload[32:36] != b'NXSB':
            raise ValueError(f'{fpath}: invalid APFS NXSB magic at offset 32')

        entries.append((name, payload, reserved))
        print(f'  packed    {name:14s} <- {fpath.name} ({len(payload)} bytes)')

    blob = build_xnup(entries)
    if len(blob) > MAX_XNUP_BYTES:
        print(f'WARNING: XNUP size {len(blob)} bytes exceeds 62 MiB nabu boot limit!', file=sys.stderr)
    out_xnup.parent.mkdir(parents=True, exist_ok=True)
    out_xnup.write_bytes(blob)
    print(f'Packed XNUP: {out_xnup} ({len(blob)} bytes)')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)

    u_x = sub.add_parser('unpack-xnup', help='Unpack hakios.xnup into a working directory')
    u_x.add_argument('xnup', help='Path to input hakios.xnup')
    u_x.add_argument('out_dir', help='Output working directory')
    u_x.add_argument('--unpack-apfs', action='store_true', help='Also unpack embedded root26-dsu.apfs into <out_dir>/apfs')
    u_x.set_defaults(func=cmd_unpack_xnup)

    p_x = sub.add_parser('pack-xnup', help='Repack a working directory into hakios.xnup')
    p_x.add_argument('in_dir', help='Working directory created by unpack-xnup')
    p_x.add_argument('out_xnup', help='Path to output hakios.xnup')
    p_x.add_argument('--repack-apfs', action='store_true', help='Repack <in_dir>/apfs into root26-dsu.apfs first')
    p_x.add_argument('--plain', action='append', default=None, help='Uncompressed APFS subdir (default: fw)')
    p_x.add_argument('--cmdline', default=None, help='Replace entire cmdline string')
    p_x.add_argument('--add-arg', action='append', default=[], help='Add or replace a single boot-arg (repeatable)')
    p_x.set_defaults(func=cmd_pack_xnup)

    u_a = sub.add_parser('unpack-apfs', help='Unpack an APFS image (Windows-safe with manifest.txt)')
    u_a.add_argument('apfs', help='Path to input .apfs image')
    u_a.add_argument('out_dir', help='Output directory (creates tree/ and manifest.txt)')
    u_a.set_defaults(func=lambda a: unpack_apfs_image(Path(a.apfs), Path(a.out_dir)))

    p_a = sub.add_parser('pack-apfs', help='Repack a directory + manifest.txt into an APFS image')
    p_a.add_argument('in_dir', help='Input directory containing tree/ and manifest.txt')
    p_a.add_argument('out_apfs', help='Path to output .apfs image')
    p_a.add_argument('--plain', action='append', default=None, help='Uncompressed APFS subdir (default: fw)')
    p_a.set_defaults(func=lambda a: pack_apfs_image(Path(a.in_dir), Path(a.out_apfs), plain_dirs=a.plain))

    args = p.parse_args()
    args.func(args)


if __name__ == '__main__':
    main()
