#!/usr/bin/env python3
import collections
import re
import subprocess
import sys
from pathlib import PurePosixPath


def git(*args):
    return subprocess.check_output(['git', *args])


paths = collections.defaultdict(set)
commits = collections.defaultdict(set)
current = ''
for line in git('log', '--all', '--full-history', '-m', '--root', '--format=%H',
                '--raw', '--no-abbrev', '--no-renames').splitlines():
    if re.fullmatch(rb'[0-9a-f]{40,64}', line):
        current = line.decode()
    elif line.startswith(b':'):
        fields, _, path = line.partition(b'\t')
        _, mode, _, oid, _ = fields.split()
        if oid.strip(b'0') and mode != b'160000':
            paths[oid].add(path.decode(errors='replace'))
            commits[oid].add(current)

for line in git('rev-list', '--objects', '--all').splitlines():
    oid, _, path = line.partition(b' ')
    if path:
        paths[oid].add(path.decode(errors='replace'))

suffixes = re.compile(r'\.(bin|mbn|mdt|b[0-9][0-9]|elf|efi|fd|dtb|metallib|bc|air|ipsw|img|apfs|apk|raw|dmg|hfs|im4p|img4|fw)$', re.I)
patterns = {
    'home path': rb'/Users/[a-z]|/home/[a-z]|/private/tmp/[a-z]*-[0-9]*/',
    'secret': rb'ghp_[A-Za-z0-9]{20}|github_pat_|AKIA[0-9A-Z]{16}|BEGIN (RSA|OPENSSH|EC) PRIVATE KEY',
    'email': rb'[A-Za-z0-9._%+-]+@(gmail|qq|163|outlook|hotmail|icloud|me)\.com',
    'disallowed name': rb'cl[a]ude|anthrop[i]c|netusd|wannqn|oodze',
    'old name': rb'hac[k]ios',
}
checker_paths = {'tools/check-publishable.sh', 'tools/check-history.py'}
email = git('config', 'user.email').strip()
batch = subprocess.Popen(['git', 'cat-file', '--batch'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
count = bad = 0
for oid, names in paths.items():
    batch.stdin.write(oid + b'\n')
    batch.stdin.flush()
    header = batch.stdout.readline().split()
    if len(header) != 3:
        continue
    _, kind, size = header
    size = int(size)
    data = batch.stdout.read(size)
    batch.stdout.read(1)
    if kind != b'blob':
        continue
    count += 1
    binary = b'\0' in data[:8192]
    flags = set()
    if data[:4] in (b'\xcf\xfa\xed\xfe', b'\xfe\xed\xfa\xcf', b'\xce\xfa\xed\xfe', b'\xfe\xed\xfa\xce', b'\xca\xfe\xba\xbe', b'\xbe\xba\xfe\xca'):
        flags.add('Mach-O/fat or compiled Java')
    if data.startswith((b'\x7fELF', b'MZ', b'\xd0\x0d\xfe\xed', b'BC\xc0\xde', b'\xde\xc0\x17\x0b')):
        flags.add('ELF/PE/DTB/LLVM binary')
    if data[32:36] == b'NXSB' or (binary and data[1024:1026] in (b'H+', b'HX', b'BD')) or data[-512:-508] == b'koly':
        flags.add('APFS/HFS/DMG image')
    if re.search(rb'\x16\x04(?:IMG4|IM4P)', data[:128]):
        flags.add('IMG4/IM4P')
    if binary and size >= 1024 * 1024 and not all(PurePosixPath(p).suffix.lower() in ('.png', '.jpg', '.jpeg') for p in names):
        flags.add('large binary')
    for path in sorted(names):
        issues = set(flags)
        if not PurePosixPath(path).name.startswith('rc.') and (suffixes.search(path) or path.endswith(('_fw.h', '/identity.h'))):
            issues.add('firmware/Apple filename')
        if path.startswith('firmware/nabu/'):
            issues -= {'firmware/Apple filename', 'ELF/PE/DTB/LLVM binary', 'large binary'}
        if re.search(r'hac[k]ios', path, re.I):
            issues.add('old name in path')
        if not binary and path not in checker_paths:
            for label, pattern in patterns.items():
                if label == 'home path' and path.startswith('components/metal/'):
                    continue
                matches = re.finditer(pattern, data, re.I if label in ('disallowed name', 'old name') else 0)
                if any(label != 'email' or match.group() != email for match in matches):
                    issues.add(label)
            if not (path.startswith('components/metal/plugin/tests/fixtures/') and path.endswith('_bc.hpp')):
                if sum(bool(re.search(rb'0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x[0-9a-f]{2}, 0x', line)) for line in data.splitlines()) > 64:
                    issues.add('byte array')
        if issues:
            bad += 1
            print(f'{oid.decode()} {path}: {", ".join(sorted(issues))}')
            print('  commits introducing/changing blob: ' + ' '.join(sorted(commits[oid])))
batch.stdin.close()
batch.wait()
print(f'Scanned {count} reachable blobs; {bad} flagged blob paths.')
sys.exit(bool(bad))
