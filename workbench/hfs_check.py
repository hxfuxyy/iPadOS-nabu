#!/usr/bin/env python3
"""Offline HFS object, symbol and patch checks; never runs kernel/build.sh."""
import argparse
import collections
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

def run(args, **kw):
    return subprocess.check_output([str(a) for a in args], text=True, **kw)

def symbols(args):
    return {line.split()[-1] for line in run(['llvm-nm', *args]).splitlines()
            if line.strip() and not line.endswith(':')}

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--xnu', type=Path, required=True)
    ap.add_argument('--ld64', type=Path, help='optional relocatable link with cctools ld64')
    ap.add_argument('--kernel-command', type=Path, help='existing XNU C compile .o.json template')
    ap.add_argument('--kernel', type=Path, required=True, help='existing linked kernel, read only')
    args=ap.parse_args()
    xnu=args.xnu.resolve()
    env=dict(os.environ, XNU_SRC=str(xnu))
    subprocess.run([str(ROOT/'components/hfs/build.sh')], cwd=ROOT, env=env, check=True)
    out=ROOT/'components/hfs/out'
    objects=sorted((out/'objects').glob('*.o'))
    if args.kernel_command:
        template=json.loads(args.kernel_command.read_text().strip().rstrip(','))
        exact=out/'exact'
        exact.mkdir(exist_ok=True)
        objects=[]
        sources=sorted((ROOT/'components/hfs/core').glob('*.c'))+sorted((ROOT/'components/hfs/port').glob('*.c'))
        for src in sources:
            command=list(template['arguments'])
            assert '-c' in command and '-o' in command
            obj=exact/(src.stem+'.o')
            command[command.index('-o')+1]=str(obj)
            command=[str(src) if value==template['file'] else value for value in command]
            sdk=Path(env.get('XNU_SDK',str(xnu.parent/'xnu-deps/MacOSX26.5.sdk')))
            command+=['-I'+str(sdk/'System/Library/Frameworks/Kernel.framework/Headers')]
            print('XNU CC',src.name, flush=True)
            result=subprocess.run(command,cwd=template['directory'],capture_output=True,text=True)
            (out/'logs'/(src.stem+'.exact.log')).write_text(result.stdout+result.stderr)
            if result.returncode:
                raise RuntimeError(src.name+': '+result.stderr)
            objects.append(obj)
        subprocess.run(['llvm-ar','rcs',str(out/'libhfs-exact.a'),*[str(o) for o in objects]],check=True)
    if args.ld64:
        subprocess.run([str(args.ld64),'-r','-arch','arm64','-Z','-o',str(out/'hfs-combined.o'),
                        *[str(o) for o in objects]],check=True)
    undefined=symbols(['--undefined-only', *objects])
    defined=symbols(['--extern-only','--defined-only', *objects])
    # The final kernel localizes private externs. Include those for the inventory;
    # the actual source object still supplies their external definitions at link.
    kernel=symbols(['--defined-only', args.kernel])
    missing=sorted(undefined-defined-kernel)
    dup_kernel=sorted(defined & symbols(['--extern-only','--defined-only',args.kernel]))
    all_def=[]
    for obj in objects:
        all_def.extend(symbols(['--extern-only','--defined-only', obj]))
    dup_hfs=sorted(s for s,n in collections.Counter(all_def).items() if n>1)
    inventory={'objects': [p.name for p in objects], 'undefined_to_xnu': sorted(undefined-defined),
               'missing': missing, 'duplicate_kernel_globals': dup_kernel,
               'duplicate_hfs_globals': dup_hfs,
               'note': 'Symbol-name inventory only; does not prove final kernel linkage or runtime ABI.'}
    (out/'symbols.json').write_text(json.dumps(inventory,indent=2)+'\n')
    assert not (missing or dup_kernel or dup_hfs), inventory
    # Check modified patch series against upstream in a sparse local scratch tree.
    patches=[]
    for line in (ROOT/'kernel/patches/series').read_text().splitlines():
        fields=line.split()
        if fields and not line.startswith('#') and fields[0] not in patches:
            patches.append(fields[0])
    with tempfile.TemporaryDirectory(prefix='.hfs-patches-', dir=ROOT) as temp:
        tree=Path(temp)
        for patch in patches:
            for path in re.findall(r'^--- a/(.*)$',(ROOT/'kernel/patches'/patch).read_text(), re.M):
                p=tree/path
                if p.exists(): continue
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(subprocess.check_output(['git','-C',str(xnu),'show','upstream:'+path]))
        subprocess.run(['git','-C',str(tree),'init','-q'],check=True)
        for patch in patches:
            result=subprocess.run(['git','-C',str(tree),'apply','--whitespace=nowarn',
                            str(ROOT/'kernel/patches'/patch)], capture_output=True,text=True)
            if result.returncode: raise RuntimeError(result.stdout+result.stderr)
        files=(tree/'bsd/conf/files').read_text()
        for src in sorted((ROOT/'components/hfs/core').glob('*.c')):
            assert files.count('bsd/hfs/core/'+src.name+'\t')==1, src
        init=(tree/'bsd/vfs/vfs_init.c').read_text()
        assert init.count('hakios_hfs_init();')==1
        assert init.index('decmpfs_init();')<init.index('hakios_hfs_init();')
    print(f'{len(objects)} arm64 objects; no missing XNU symbols or duplicate globals; patches apply')

if __name__=='__main__':
    main()
