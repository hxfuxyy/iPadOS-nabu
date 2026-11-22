#!/usr/bin/env python3
"""Offline, noninstalling link probe against an existing XNU object file list.

Raw input objects are diagnostic only: they have not undergone ld64 -r export
localization. This is not an installable kernel or an ath11k-pci.o producer.
"""
import argparse
import os
from pathlib import Path
import subprocess


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--kernel-filelist', type=Path, required=True)
    p.add_argument('--linker', default='ld64.lld')
    args = p.parse_args()
    root = Path(__file__).resolve().parent.parent
    build = root / 'build/ath11k-pci'
    out = build / 'out'
    kernel = [Path(x.strip('"')) for x in args.kernel_filelist.read_text().splitlines() if x]
    missing = [str(x) for x in kernel if not x.is_file()]
    if missing:
        p.error('missing cached kernel objects: ' + ', '.join(missing[:5]))
    # Refresh kernel-facing Wi-Fi objects with check-qca6390.sh first. Keep
    # other kernel inputs exactly as the cached file list specifies them.
    overrides = {x.name.removesuffix('.c.o') + '.o': x
                 for x in (root / 'build/qca6390-objects').glob('*.c.o')}
    files = [overrides.pop(x.name, x) for x in kernel]
    files.extend(overrides.values())
    # Match the builder's explicit list, not a wildcard containing stale objects.
    status = (out / 'compile-status.txt').read_text().splitlines()
    if not status or any(not x.startswith('PASS ') for x in status):
        p.error('run mk-ath11k-pci.sh --check successfully first')
    files.extend(build / 'obj' / (x.split()[1] + '.o') for x in status)
    filelist = out / 'kernel-probe.filelist'
    filelist.write_text(''.join(str(x.resolve()) + '\n' for x in files))
    result = subprocess.run([os.environ.get('NM', 'llvm-nm'), '--extern-only',
                             '--defined-only', '--format=just-symbols', *map(str, files)],
                            check=True, capture_output=True, text=True)
    defined = {x.removeprefix('_') for x in result.stdout.splitlines() if x.startswith('_')}
    unresolved = set((out / 'undefined.txt').read_text().splitlines()) - defined
    (out / 'kernel-probe-missing.txt').write_text(''.join(x + '\n' for x in sorted(unresolved)))
    probe = out / 'kernel-probe.dylib'
    probe.unlink(missing_ok=True)
    command = [args.linker, '-arch', 'arm64', '-platform_version', 'ios', '16.5', '16.5',
               '-dylib', '-no_fixup_chains', '--error-limit=0', '-filelist', str(filelist),
               '-o', str(probe)]
    result = subprocess.run(command, capture_output=True, text=True)
    (out / 'kernel-probe-link.log').write_text(result.stdout + result.stderr)
    # Even a successful diagnostic dylib must never be mistaken for a kernel.
    probe.unlink(missing_ok=True)
    print(f'{len(files)} cached/fresh objects; {len(unresolved)} PCI imports absent from their definitions')
    print(f'Cross-link exit {result.returncode}; diagnostics in {out}/kernel-probe-*.txt and kernel-probe-link.log')
    return 1 if unresolved or result.returncode else 0


if __name__ == '__main__':
    raise SystemExit(main())
