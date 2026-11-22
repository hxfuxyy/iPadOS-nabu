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
import boardfile  # noqa: E402
import boards  # noqa: E402
import mkboot  # noqa: E402

# A conservative packaging cap, NOT a measured nabu ABL limit. An offline build
# cannot query stock fastboot's getvar max-download-size. Never confuse that with
# xnuloader's own max-download-size, which applies only after UEFI has started.
DEFAULT_BOOT_CAP = 64 * 1024 * 1024
# XNU's commandLine buffer includes its terminating NUL.
KERNEL_CMDLINE_MAX = 608 - 1
DSU_DEFAULTS = ('dsudata=auto', 'ufs_write=1', 'hfs=1')


def kernel_cmdline_upper_bound(arguments):
    # Keep in sync with arch/arm64/boot/src/run.c. Nabu has no PL011 and this
    # image requires ufs=2 and an embedded ramdisk. Reserve the watchdog,
    # low DMA and UFS arguments even if their setup fails on a particular boot.
    prefix = 'debug=0x8 lowdma=0x00000000 lowdma_mb=128 hv_wdt_pet=1 ufs_shared_pa=0x0000000000000000 '
    if not any(arg.startswith(('cpus=', 'cpumask=')) for arg in arguments):
        prefix += 'cpus=1 '
    if not any(arg.startswith('rd=') for arg in arguments):
        prefix += 'rd=md0 '
    if 'battery=1' in arguments:
        prefix += 'battery_shared_pa=0x0000000000000000 '
    if 'pull=1' in arguments:
        prefix += 'pull_shared_pa=0x0000000000000000 '
    # Only count tokens the loader forwards. Keep the originals in the payload
    # so the loader still reads its timeout and DSU capability.
    forwarded = dict.fromkeys(
        ('dsudata=1' if arg in ('dsudata=auto', 'dsudata=1') else 'dsudata=0')
        if arg.startswith('dsudata=') else arg
        for arg in arguments if arg != 'debug=0x8' and
        not arg.startswith(('dsudata_id=', 'loader_return_after=')))
    return len((prefix + ' '.join(forwarded)).rstrip().encode())


def boot_arguments(board, identity, return_after, more=()):
    if not re.fullmatch(r'[0-9a-fA-F]{16}', identity):
        raise ValueError('identity must be exactly 16 hexadecimal digits')
    # (the kernel turns it into ticks of the 19.2 MHz timer: past about 30 days that overflows and the run ends at once)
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
        # The tablet's PMIC clock is not set (Android keeps the time in a daemon of its own): the firmware reports a year
        # before 2024 and the loader gives the kernel no time at all, which made it 1 January 1970. The image's build
        # time is the start instead: close enough for certificates until the network sets the clock.
        *([] if any(a.startswith('epoch=') for a in more) else [f'epoch={int(__import__("os").environ.get("SOURCE_DATE_EPOCH") or __import__("time").time())}']), *more])
    values = dict(arg.split('=', 1) if '=' in arg else (arg, '') for arg in arguments)
    # Core 0 must stay in the loader to service storage, USB and the watchdog.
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
    p.add_argument('--return-after', type=int, default=2592000, help='seconds until return to loader (default 30 days, the most)')
    p.add_argument('--boot-arg', action='append', default=[], help='one additional/replacement argument; repeatable')
    p.add_argument('--max-boot-size', type=lambda s: int(s, 0), default=DEFAULT_BOOT_CAP,
                   help='stock bootloader download cap in bytes (default conservative 64 MiB; not measured)')
    p.add_argument('-o', '--output', type=Path, default=REPO / 'build/hakios.img')
    o = p.parse_args(argv)
    try:
        # Packing needs boot/uefi values only; use the shared DTS parser without
        # requiring unrelated kernel driver schemas to understand the package.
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
        input_size = payload_size(o.kernel, o.root, o.loader)
        # Header, terminator and five entries (three files, cmdline, mode),
        # each with at most 15 bytes of padding. Refuse huge inputs before
        # mkpayload.py reads them into memory.
        if input_size + len(command.encode()) + 1 + 2 + 8 + 24 + 5 * (24 + 15) > mkboot.NABU_FDT_OFFSET:
            raise ValueError('embedded payload exceeds the 62 MiB nabu limit; use the small DSU root image')
        if o.max_boot_size <= 0:
            raise ValueError('max-boot-size must be positive')
        o.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='hakios-', dir=o.output.parent) as tmp:
            payload = Path(tmp) / 'boot.payload'
            subprocess.run([sys.executable, str(BOOT / 'mkpayload.py'), '-o', str(payload),
                            f'loader.efi={o.loader}', f'kernel={o.kernel}', f'ramdisk={o.root}',
                            '--usb-autoboot', '--cmdline', command], check=True)
            image, shim, dtb = ((o.uefi / name).read_bytes() for name in mkboot.UEFI_FILES)
            packed = mkboot.pack(shim, image, dtb, payload.read_bytes(), board['uefi'], nabu=True)
            if len(packed) > o.max_boot_size:
                raise ValueError(f'boot image {len(packed)} bytes exceeds download cap {o.max_boot_size}')
            result = Path(tmp) / 'hakios.img'
            result.write_bytes(packed)
            result.replace(o.output)
        print(f'{o.output}: {len(packed)} bytes; embedded files {input_size} input bytes')
        print(f'boot arguments: {command}')
        print('epoch: the build time (the tablet has no set clock)')
    except (OSError, ValueError, KeyError, boardfile.FileError, subprocess.CalledProcessError) as error:
        p.exit(1, f'mk-hakios-img: {error}\n')
    return 0


def payload_size(*paths):
    return sum(path.stat().st_size for path in paths)


if __name__ == '__main__':
    sys.exit(main())
