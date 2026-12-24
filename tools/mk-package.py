#!/usr/bin/env python3
"""Put the system and its boot image into one ZIP for HakiOS Installer on the tablet."""
import argparse
import json
import os
import sys
import zipfile
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--system', type=Path, required=True, help='system27-ipad.apfs or system18-ipad.apfs')
    parser.add_argument('--boot', type=Path, required=True, help='hakios.img')
    parser.add_argument('--version', required=True)
    parser.add_argument('-o', '--output', type=Path, required=True)
    options = parser.parse_args()
    size = options.system.stat().st_size
    if size <= 0 or size % 4096:
        sys.exit(f'mk-package: {options.system} is not made of whole 4096-byte blocks')
    with options.system.open('rb') as system, options.boot.open('rb') as boot:
        system.seek(32)
        if system.read(4) != b'NXSB':
            sys.exit(f'mk-package: {options.system} is not an APFS image')
        if boot.read(8) != b'ANDROID!':
            sys.exit(f'mk-package: {options.boot} is not a boot image')
    options.output.parent.mkdir(parents=True, exist_ok=True)
    partial = options.output.with_name(options.output.name + '.part')
    try:
        with zipfile.ZipFile(partial, 'w', zipfile.ZIP_STORED) as package:
            package.writestr('hakios.json', json.dumps({'name': 'iPadOS', 'version': options.version, 'size': size}) + '\n')
            package.write(options.boot, 'hakios-boot.img')
            package.write(options.system, 'system.apfs')
        os.replace(partial, options.output)
    finally:
        partial.unlink(missing_ok=True)
    print(f'{options.output}: {options.output.stat().st_size} bytes')


if __name__ == '__main__':
    main()
