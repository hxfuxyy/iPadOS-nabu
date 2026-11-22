#!/usr/bin/env python3
"""Verify the pinned import locally; optional read-only source-clone comparison."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

root=Path(__file__).resolve().parent
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('--upstream',type=Path)
args=ap.parse_args()
m=json.loads((root/'MANIFEST.json').read_text())
if args.upstream:
    head=subprocess.check_output(['git','-C',str(args.upstream),'rev-parse','HEAD'],text=True).strip()
    assert head==m['upstream_commit'],head
for entry in m['files']:
    path=entry['path']
    assert hashlib.sha256((root/path).read_bytes()).hexdigest()==entry['local_sha256'],path
    if args.upstream:
        assert hashlib.sha256((args.upstream/path).read_bytes()).hexdigest()==entry['upstream_sha256'],path
expected=sorted('core/'+p.name for p in (root/'core').glob('*.c'))+['port/hfs_builtin.c']
assert sorted(expected)==sorted(m['build_units'])
print(f"Pinned HFS import verified: {len(m['files'])} files, {len(expected)} units")
