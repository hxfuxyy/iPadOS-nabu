#!/usr/bin/env python3
import os
import shutil
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == 'nt'
IMAGE = ROOT / 'work' / 'Mu-nabu.img'
RELEASE = 'https://github.com/hxfuxyy/iPadOS-nabu/releases/latest/download/Mu-nabu.img'


def say(text):
    print('hackios: ' + text, flush=True)


def die(text):
    print('hackios: ' + text, file=sys.stderr, flush=True)
    sys.exit(1)


def find_tool(name):
    exe = name + ('.exe' if WINDOWS else '')
    found = shutil.which(name)
    if found:
        return found
    local = ROOT / 'work' / 'platform-tools' / exe
    if local.exists():
        return str(local)
    die(f'{name} not found: install Android platform-tools (hackios.bat --tools on Windows)')


def call(command, timeout=10):
    try:
        result = subprocess.run(command, capture_output=True, text=True, timeout=timeout)
        return result.returncode, (result.stdout or '') + (result.stderr or '')
    except (subprocess.TimeoutExpired, OSError):
        return 1, ''


def fastboot_devices(fastboot):
    _, out = call([fastboot, 'devices'], 5)
    return [line.split()[0] for line in out.splitlines() if line.strip().endswith('fastboot')]


def adb_ready(adb):
    _, out = call([adb, 'devices'], 5)
    return any(line.strip().endswith('\tdevice') for line in out.splitlines()[1:])


def wait_for(seconds, what, check):
    deadline = time.time() + seconds
    while not check():
        if time.time() > deadline:
            die(f'timeout after {seconds} s waiting for {what}')
        time.sleep(2)


def get():
    IMAGE.parent.mkdir(parents=True, exist_ok=True)
    say('downloading the UEFI image from the latest release')
    with urllib.request.urlopen(RELEASE, timeout=120) as response, open(IMAGE, 'wb') as out:
        shutil.copyfileobj(response, out)
    say(f'{IMAGE.relative_to(ROOT)}: {IMAGE.stat().st_size} bytes')


def boot():
    adb, fastboot = find_tool('adb'), find_tool('fastboot')
    if not IMAGE.is_file():
        die('no UEFI image: run --get (or --build)')
    if not fastboot_devices(fastboot):
        if not adb_ready(adb):
            die('no tablet over USB: boot it into Android with USB debugging on, or into fastboot (Volume Down + Power)')
        say('rebooting the tablet into fastboot')
        call([adb, 'reboot', 'bootloader'], 15)
        wait_for(120, 'fastboot', lambda: bool(fastboot_devices(fastboot)))
    serial = fastboot_devices(fastboot)[0]
    say('fastboot boot Mu-nabu.img (RAM only, nothing is flashed)')
    code, out = call([fastboot, '-s', serial, 'boot', str(IMAGE)], 60)
    print(out.strip())
    if code:
        die('fastboot boot failed')
    say('the tablet is starting the UEFI image from RAM')


def android():
    fastboot = find_tool('fastboot')
    devices = fastboot_devices(fastboot)
    if not devices:
        say('the tablet is not in fastboot: hold Power to restart it')
        return
    call([fastboot, '-s', devices[0], 'reboot'], 15)
    say('rebooting into Android')


def status():
    adb, fastboot = find_tool('adb'), find_tool('fastboot')
    _, out = call([adb, 'devices'], 5)
    print('tablet in Android: ', ', '.join(l.split()[0] for l in out.splitlines()[1:] if l.strip().endswith('device')) or 'no')
    print('tablet in fastboot:', ', '.join(fastboot_devices(fastboot)) or 'no')
    print('UEFI image:        ', f'{IMAGE.stat().st_size} bytes' if IMAGE.is_file() else 'none')


def main(argv):
    command = argv[0].lstrip('-') if argv else ''
    actions = {'get': get, 'boot': boot, 'android': android, 'status': status}
    if command not in actions:
        die('usage: hackios_tool.py get | boot | android | status')
    actions[command]()


if __name__ == '__main__':
    main(sys.argv[1:])
