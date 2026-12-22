#!/usr/bin/env python3
"""Pack nabu's current loader, kernel and DSU root into a RAM-only Android boot image.

No compiler, fastboot, device or network is invoked. Rebuild loader.efi from this
checkout first (arch/arm64/boot/build.sh, with the matching IPSW identity).
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
BOOT = REPO / 'arch/arm64/boot'
sys.path[:0] = [str(BOOT), str(REPO / 'tools')]
import boardfile
import boards
import mkboot

DEFAULT_BOOT_CAP = 64 * 1024 * 1024
KERNEL_CMDLINE_MAX = 608 - 1
DSU_DEFAULTS = ('dsudata=auto', 'ufs_write=1', 'hfs=1')

def kernel_cmdline_upper_bound(arguments):
    prefix = 'debug=0x8 lowdma=0x00000000 lowdma_mb=128 hv_wdt_pet=1 ufs_shared_pa=0x0000000000000000 '
    if not any(arg.startswith(('cpus=', 'cpumask=')) for arg in arguments):
        prefix += 'cpus=1 '
    if not any(arg.startswith('rd=') for arg in arguments):
        prefix += 'rd=md0 '
    if 'battery=1' in arguments:
        prefix += 'battery_shared_pa=0x0000000000000000 '
    if 'pull=1' in arguments:
        prefix += 'pull_shared_pa=0x0000000000000000 '
    forwarded = dict.fromkeys(
        ('dsudata=1' if arg in ('dsudata=auto', 'dsudata=1') else 'dsudata=0')
        if arg.startswith('dsudata=') else arg
        for arg in arguments if arg != 'debug=0x8' and
        not arg.startswith(('dsudata_id=', 'loader_return_after=')))
    return len((prefix + ' '.join(forwarded)).rstrip().encode())

def boot_arguments(board, identity, return_after, more=()):
    if not re.fullmatch(r'[0-9a-fA-F]{16}', identity):
        raise ValueError('identity must be exactly 16 hexadecimal digits')
    if not 1 <= return_after <= 2592000:
        raise ValueError('return-after must be 1..2592000 seconds (30 days)')
    if any(arg.split('=', 1)[0] in ('identity', 'loader_return_after') for arg in more):
        raise ValueError('use --identity and --return-after for identity and loader_return_after')
    board_args = {arg.split('=', 1)[0] for arg in board['boot']['bootargs']}
    arguments = boards.boot_arguments(board, [
        *(arg for arg in DSU_DEFAULTS if arg.split('=', 1)[0] not in board_args),
        '-v', 'bootcpu=7', f'cpus={board["boot"]["cpus"]}',
        'launchd_unsecure_cache=1', f'loader_return_after={return_after}',
        f'identity={identity.lower()}',
        *([] if any(a.startswith('epoch=') for a in more) else [f'epoch={int(__import__("os").environ.get("SOURCE_DATE_EPOCH") or __import__("time").time())}']), *more])
    values = dict(arg.split('=', 1) if '=' in arg else (arg, '') for arg in arguments)
    if values.get('bootcpu') != '7' or values.get('ufs') != '2':
        raise ValueError('this image requires bootcpu=7 and ufs=2')
    length = kernel_cmdline_upper_bound(arguments)
    if length > KERNEL_CMDLINE_MAX:
        raise ValueError(f'kernel command line can reach {length} bytes (limit {KERNEL_CMDLINE_MAX})')
    return ' '.join(arguments)

def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--kernel', required=True, type=Path, help='current mach.development.bcm2837 (already built)')
    p.add_argument('--root', required=True, type=Path, help='root26-dsu.apfs, not the system volume')
    p.add_argument('--loader', type=Path, default=BOOT / 'loader.efi', help='fresh loader.efi from this checkout')
    p.add_argument('--uefi', type=Path, default=REPO / 'firmware/nabu/uefi', help='directory with mkboot.py UEFI inputs')
    p.add_argument('--board-file', type=Path, default=REPO / 'devices/nabu/board.dts')
    p.add_argument('--identity', required=True, help='16-digit per-device seed; keep it stable across builds')
    p.add_argument('--device-identity', type=Path,
                   help="identity entry made by arch/arm64/boot/mkidentity.py --blob from the IPSW's device tree")
    p.add_argument('--return-after', type=int, default=2592000, help='loader watchdog runtime budget in seconds (maximum and default 30 days)')
    p.add_argument('--reset-on-return', action='store_true',
                   help='cold-reset after the embedded kernel returns instead of staying in USB diagnostics')
    p.add_argument('--boot-arg', action='append', default=[], help='one additional/replacement argument; repeatable')
    p.add_argument('--max-boot-size', type=lambda s: int(s, 0), default=DEFAULT_BOOT_CAP,
                   help='stock bootloader download cap in bytes (default conservative 64 MiB; not measured)')
    p.add_argument('--xnup', type=Path, help='save the XNUP payload for rEFInd; without -o no boot image is made')
    p.add_argument('-o', '--output', type=Path, help='boot image (default build/hakios.img)')
    o = p.parse_args(argv)
    if o.output is None and o.xnup is None:
        o.output = REPO / 'build/hakios.img'
    try:
        board = boardfile.parse(o.board_file.read_text(), boards.BOARD_SCHEMA)
        if board.get('name') != 'nabu':
            raise ValueError('this builder requires the nabu board package')
        command = boot_arguments(board, o.identity, o.return_after, o.boot_arg)
        for path, magic, offset in ((o.kernel, b'\xcf\xfa\xed\xfe', 0),
                                    (o.root, b'NXSB', 32), (o.loader, b'MZ', 0)):
            with path.open('rb') as f:
                f.seek(offset)
                if f.read(len(magic)) != magic:
                    raise ValueError(f'{path}: not the expected Mach-O kernel, APFS root or PE loader')
        input_size = payload_size(o.kernel, o.root, o.loader, *filter(None, [o.device_identity]))
        if input_size + len(command.encode()) + 1 + 2 + 8 + 24 + 5 * (24 + 15) > mkboot.NABU_FDT_OFFSET:
            raise ValueError('embedded payload exceeds the 62 MiB nabu limit; use the small DSU root image')
        if o.max_boot_size <= 0:
            raise ValueError('max-boot-size must be positive')
        for path in filter(None, (o.output, o.xnup)):
            path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='hakios-', dir=(o.output or o.xnup).parent) as tmp:
            payload = Path(tmp) / 'boot.payload'
            startup = [] if o.reset_on_return else ['--usb-autoboot']
            subprocess.run([sys.executable, str(BOOT / 'mkpayload.py'), '-o', str(payload),
                            f'loader.efi={o.loader}', f'kernel={o.kernel}', f'ramdisk={o.root}',
                            *([f'identity={o.device_identity}'] if o.device_identity else []),
                            *startup, '--cmdline', command], check=True)
            data = payload.read_bytes()
            if o.output is not None:
                image, shim, dtb = ((o.uefi / name).read_bytes() for name in mkboot.UEFI_FILES)
                packed = mkboot.pack(shim, image, dtb, data, board['uefi'], nabu=True)
                if len(packed) > o.max_boot_size:
                    raise ValueError(f'boot image {len(packed)} bytes exceeds download cap {o.max_boot_size}')
                result = Path(tmp) / 'hakios.img'
                result.write_bytes(packed)
                result.replace(o.output)
                print(f'{o.output}: {len(packed)} bytes; embedded files {input_size} input bytes')
            if o.xnup is not None:
                o.xnup.write_bytes(data)
                print(f'{o.xnup}: {len(data)} bytes')
        print(f'boot arguments: {command}')
        print('epoch: the build time (the tablet has no set clock)')
    except (OSError, ValueError, KeyError, boardfile.FileError, subprocess.CalledProcessError) as error:
        p.exit(1, f'mk-hakios-img: {error}\n')
    return 0

def payload_size(*paths):
    return sum(path.stat().st_size for path in paths)

if __name__ == '__main__':
    sys.exit(main())
