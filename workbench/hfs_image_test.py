#!/usr/bin/env python3
"""Formatter tests, independent C fixture verification, and corruption controls."""
import os
from pathlib import Path
import resource
import shutil
import struct
import subprocess
import tempfile
import hfs_image

ROOT=Path(__file__).resolve().parents[1]
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0')
with tempfile.TemporaryDirectory(prefix='hfs-image-') as d:
    temp=Path(d)
    (temp/'sys').mkdir()
    (temp/'sys/appleapiopts.h').write_text('#define __APPLE_API_UNSTABLE 1\n')
    exe=temp/'check'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fsanitize=address,undefined',
                    '-fno-omit-frame-pointer','-fno-pie','-no-pie','-I'+str(temp),
                    '-I'+str(ROOT/'components/hfs/core'),str(ROOT/'workbench/hfs_image_check.c'),
                    '-o',str(exe)],check=True)
    def check(path,good=True,fixture=False):
        args=[str(exe),str(path)]
        if fixture: args.append('--fixture')
        p=subprocess.run(args,env=env,capture_output=True,text=True)
        assert (p.returncode==0)==good, (path,p.returncode,p.stderr)
    sizes=[8*1024**2,32*1024**2]
    if os.environ.get("HFS_LARGE_TEST")=="1": sizes.append(30*1024**3)
    for size in sizes:
        path=temp/f'{size}.hfs'
        hfs_image.create(path,size)
        assert path.stat().st_size==size
        check(path)
        print(f'PASS independent C reader: {size} bytes',flush=True)
    loader=temp/'loader'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fsanitize=address,undefined',
                    '-fno-omit-frame-pointer','-fno-pie','-no-pie',
                    '-I'+str(ROOT/'arch/arm64/boot'),str(ROOT/'workbench/loader_dsu_test.c'),
                    '-o',str(loader)],check=True)
    for size, initial in [(8*1024**2,'zero'), (32*1024**2+4096,'ext4'),
                          (30*1024**3,'ext4')]:
        actual=temp/'loader.hfs'
        reference=temp/'reference.hfs'
        subprocess.run([str(loader),'--hfs-auto',str(actual),str(size),initial], env=env,check=True)
        check(actual)
        hfs_image.create(reference,size)
        with reference.open('rb') as expected, actual.open('rb') as written:
            # Compare every formatted byte through the end of the system forks.
            expected.seek(1024+52)
            end=struct.unpack('>I',expected.read(4))[0]*4096
            expected.seek(0)
            for offset in range(0, end, 1024**2):
                chunk = min(1024**2, end - offset)
                assert expected.read(chunk) == written.read(chunk)
            expected.seek(-4096,os.SEEK_END)
            written.seek(-4096,os.SEEK_END)
            assert expected.read()==written.read()
        actual.unlink()
        print(f'PASS loader format: {size} bytes, {initial}, fragmented LP, interrupted commit and retry',flush=True)
        if size == 30 * 1024**3:
            identity = subprocess.check_output([str(loader), '--hfs-format-identity', str(size)],
                                               env=env, text=True).strip()
            compact = temp / 'compact-dsu.bin'
            hfs_image.create(compact, size, dsudata_id=identity)
            assert compact.stat().st_size < 2 * 1024**2
            subprocess.run([str(loader), '--hfs-compact', str(actual), str(size), str(compact)],
                           env=env, check=True)
            check(actual)
            with reference.open('rb') as expected, actual.open('rb') as written:
                for offset in range(0, end, 1024**2):
                    chunk = min(1024**2, end - offset)
                    assert expected.read(chunk) == written.read(chunk)
                expected.seek(-4096, os.SEEK_END)
                written.seek(-4096, os.SEEK_END)
                assert expected.read() == written.read()
            actual.unlink()
            print('PASS 30 GiB compact seed expands to identical metadata', flush=True)
        reference.unlink()
    if shutil.which('mke2fs') and shutil.which('debugfs'):
        tree=temp/'metadata'
        dsu=tree/'gsi/dsu'
        slot=dsu/'fixture'
        slot.mkdir(parents=True)
        (dsu/'active').write_text('fixture')
        (dsu/'install_status').write_text('disabled')
        (slot/'complete').write_text('OK')
        subprocess.run([str(loader),'--export-fixture',str(slot/'lp_metadata')],
                       env=env,check=True,capture_output=True)
        # mke2fs -d sparsifies all-zero blocks. gsid normally writes every
        # geometry block, so keep its checksum-excluded padding allocated here.
        with (slot/'lp_metadata').open('r+b') as f:
            for offset in (1024,2048,3072):
                f.seek(offset)
                f.write(b'x')
        for bsize in (1024,4096):
            metadata=temp/f'metadata-{bsize}.ext4'
            with metadata.open('wb') as f: f.truncate(16*1024**2)
            subprocess.run(['mke2fs','-t','ext4','-q','-b',str(bsize),'-d',str(tree),
                            str(metadata)],check=True)
            def active(expect):
                subprocess.run([str(loader),'--hfs-active',str(metadata),expect],
                               env=env,check=True)
            active('live')
            # Simulate an installer wipe. debugfs removes the directory entry
            # and frees the blocks, while their old bytes remain on disk.
            subprocess.run(['debugfs','-w','-R','rm /gsi/dsu/fixture/lp_metadata',
                            str(metadata)],check=True,capture_output=True)
            active('stale' if bsize==4096 else 'absent')
            print(f'PASS ext4 metadata: {bsize}-byte filesystem blocks, live vs. deleted LP',flush=True)
        (dsu/'install_status').write_text('wipe')
        subprocess.run(['mke2fs','-t','ext4','-F','-q','-b','4096','-d',str(tree),
                        str(metadata)],check=True)
        active('absent')
        print('PASS ext4 metadata: pending wipe refuses writes',flush=True)
    else:
        print('SKIP live gsid metadata tests (mke2fs/debugfs unavailable)',flush=True)
    image=temp/'fixture.hfs'
    hfs_image.create(image,32*1024**2,fixture=True)
    check(image,fixture=True)
    identity='0123456789abcdef'*4
    package=temp/'install.bin'
    size=32*1024**2
    hfs_image.create(package,size,dsudata_id=identity)
    data=package.read_bytes()
    assert data[-64:]==identity.encode('ascii') and len(data)<1024**2
    empty=(temp/'33554432.hfs').read_bytes()
    assert data[:-4160]==empty[:len(data)-4160]
    assert data[-4160:-64]==empty[-4096:]
    for bad_identity in [identity[:-1], identity.upper(), 'g'*64]:
        try: hfs_image.create(temp/'bad.hfs',size,dsudata_id=bad_identity)
        except ValueError: pass
        else: raise AssertionError(bad_identity)
    print('PASS compact DSU package matches raw image metadata')
    legacy_identity = subprocess.check_output([str(loader), '--hfs-id'], env=env, text=True).strip()
    legacy = temp / 'legacy-dsu.bin'
    hfs_image.create(legacy, 8 * 1024**2, dsudata_id=legacy_identity)
    subprocess.run([str(loader), '--hfs-install', str(legacy)], env=env, check=True)
    print('PASS legacy DSU seed remains installable')
    # Invalid geometry is rejected before output creation.
    for size in [0,4096,8*1024**2-1,8*1024**2+512,1024**4+4096]:
        path=temp/'bad.hfs'
        try: hfs_image.create(path,size)
        except ValueError: pass
        else: raise AssertionError(size)
        assert not path.exists()
    for label in ['', 'bad/name', 'bad:name', '\0', 'x'*256]:
        try: hfs_image.create(temp/'bad.hfs',8*1024**2,label)
        except ValueError: pass
        else: raise AssertionError(label)
        assert not (temp/'bad.hfs').exists()
    # Never follow a symlink or replace an existing image.
    target=temp/'target'; target.write_bytes(b'preserve')
    symlink=temp/'symlink'; symlink.symlink_to(target)
    for path in [target,symlink,image]:
        before=path.read_bytes() if path!=image else None
        try: hfs_image.create(path,8*1024**2)
        except FileExistsError: pass
        else: raise AssertionError(path)
        if before is not None: assert path.read_bytes()==before
    # Deterministic bytes; Unicode volume label is normalized to HFS NFD.
    other=temp/'other'; hfs_image.create(other,32*1024**2,fixture=True)
    assert image.read_bytes()==other.read_bytes()
    unicode_image=temp/'unicode'; hfs_image.create(unicode_image,8*1024**2,'Caf\u00e9')
    with unicode_image.open('rb') as f:
        f.seek(1024+272+16); cat_start=struct.unpack('>I',f.read(4))[0]
        f.seek(cat_start*4096+8192+14+8)
        assert f.read(10)=='Cafe\u0301'.encode('utf-16-be')
    # Corruption controls prove independent checks inspect the relevant bytes.
    with image.open('r+b') as f:
        f.seek(1024+272+16); cat=struct.unpack('>I',f.read(4))[0]*4096
        f.seek(1024+112+16); bitmap=struct.unpack('>I',f.read(4))[0]*4096
        mutations=[1024, image.stat().st_size-1024,bitmap,cat+8192+8190,cat+8192+50]
        # File payload starts immediately after the attributes B-tree.
        f.seek(1024+352+16); attr=struct.unpack('>I',f.read(4))[0]
        mutations.append((attr+32)*4096)
        for at in mutations:
            f.seek(at); old=f.read(1); f.seek(at); f.write(bytes([old[0]^1])); f.flush()
            check(image,False,fixture=True)
            f.seek(at); f.write(old); f.flush()
    check(image,fixture=True)
    print('PASS geometry/name bounds, exclusive creation, determinism, NFD and six corruption controls')
