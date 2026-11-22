#!/usr/bin/env python3
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

if sys.version_info < (3, 8):
    sys.exit('hackios: Python 3.8 or newer is needed (this is ' + sys.version.split()[0] + ')')
ROOT = Path(__file__).resolve().parents[1]
IMAGE = ROOT / 'work' / 'Mu-nabu.img'
RELEASE = 'https://github.com/hxfuxyy/iPadOS-nabu/releases/latest/download/Mu-nabu.img'
PLATFORM_TOOLS = ROOT / 'work' / 'platform-tools'
LOG = ROOT / 'work' / 'logs' / 'hackios.log'
BOLD, GREEN, RED, RESET = ('\033[1;36m', '\033[1;32m', '\033[1;31m', '\033[0m') if sys.stdout.isatty() else ('',) * 4


def say(text):
    print(f'{BOLD}hackios:{RESET} {text}', flush=True)


def die(text):
    print(f'{RED}hackios:{RESET} {text}', file=sys.stderr, flush=True)
    sys.exit(1)


def megabytes(count):
    return f'{count / 1048576:,.1f} MB'


def show_progress(label, done, total, start):
    speed = done / max(time.time() - start, 0.001)
    if total:
        fraction = min(done / total, 1)
        filled = int(fraction * 30)
        line = (f'  {label} [{"#" * filled}{"." * (30 - filled)}] {fraction * 100:5.1f}%  '
                f'{megabytes(done)} of {megabytes(total)}  {speed / 1048576:4.1f} MB/s ')
    else:
        line = f'  {label} {megabytes(done)}  {speed / 1048576:4.1f} MB/s '
    print('\r' + line, end='', flush=True)


def download(url, path, label, missing_ok=False):
    import urllib.error
    import urllib.request
    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_name(path.name + '.part')
    try:
        with urllib.request.urlopen(url, timeout=60) as response, open(part, 'wb') as out:
            total = int(response.headers.get('Content-Length') or 0)
            done, start, shown = 0, time.time(), 0
            while True:
                block = response.read(1 << 20)
                if not block:
                    break
                out.write(block)
                done += len(block)
                if time.time() - shown >= 0.3:
                    shown = time.time()
                    show_progress(label, done, total, start)
            show_progress(label, done, total, start)
            print(flush=True)
    except (urllib.error.URLError, OSError) as error:
        print(flush=True)
        part.unlink(missing_ok=True)
        if missing_ok and getattr(error, 'code', None) == 404:
            return False
        die(f'download failed ({getattr(error, "reason", error)}): check the Internet connection and run this again')
    if total and done != total:
        part.unlink(missing_ok=True)
        die(f'the download stopped at {megabytes(done)} of {megabytes(total)}: run this again')
    os.replace(part, path)
    return True


def get_platform_tools():
    import zipfile
    archive = ROOT / 'work' / 'platform-tools.zip'
    say("downloading Google's platform-tools (adb, fastboot) into work/platform-tools")
    download('https://dl.google.com/android/repository/platform-tools-latest-linux.zip', archive, 'platform-tools.zip')
    shutil.rmtree(PLATFORM_TOOLS, ignore_errors=True)
    with zipfile.ZipFile(archive) as tools_zip:
        tools_zip.extractall(ROOT / 'work')
    archive.unlink()
    for path in PLATFORM_TOOLS.iterdir():
        if path.is_file() and '.' not in path.name:
            path.chmod(0o755)
    if not (PLATFORM_TOOLS / 'fastboot').is_file():
        die('platform-tools did not unpack: get them from https://developer.android.com/tools/releases/platform-tools')


def find_tool(name):
    local = PLATFORM_TOOLS / name
    if local.is_file():
        return str(local)
    found = shutil.which(name)
    if found:
        return found
    get_platform_tools()
    return str(local)


ADB = FASTBOOT = None


def tools():
    global ADB, FASTBOOT
    if not ADB:
        ADB, FASTBOOT = find_tool('adb'), find_tool('fastboot')
        try:
            subprocess.run([ADB, 'start-server'], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=60)
        except (OSError, subprocess.SubprocessError):
            pass


def call(command, timeout=10):
    try:
        result = subprocess.run(command, capture_output=True, text=True, timeout=timeout)
        return result.returncode, (result.stdout or '') + (result.stderr or '')
    except (subprocess.TimeoutExpired, OSError):
        return 1, ''


def fastboot_devices():
    _, out = call([FASTBOOT, 'devices'], 5)
    return [line.split()[0] for line in out.splitlines() if line.strip().endswith('fastboot')]


def adb_ready():
    _, out = call([ADB, 'devices'], 5)
    return any(line.strip().endswith('\tdevice') for line in out.splitlines()[1:])


def usb_trouble():
    for tool in (FASTBOOT, ADB):
        _, out = call([tool, 'devices'], 5)
        if 'no permissions' in out:
            die(f'{Path(tool).name} has no permission to use the tablet: run  ./hackios --udev  once, replug the cable, then retry')
    _, out = call([ADB, 'devices'], 5)
    if '\tunauthorized' in out:
        say('the tablet asks to allow USB debugging: unlock it and press Allow')


def wait_for(seconds, what, check):
    deadline = time.time() + seconds
    checked = time.time()
    while not check():
        if time.time() > deadline:
            usb_trouble()
            die(f'timeout after {seconds} s waiting for {what}')
        if time.time() - checked > 15:
            checked = time.time()
            usb_trouble()
        time.sleep(2)


def get():
    say('downloading the UEFI image from the latest release')
    if not download(RELEASE, IMAGE, 'Mu-nabu.img', missing_ok=True):
        gh = shutil.which('gh')
        if gh is None or call([gh, 'auth', 'status'], 30)[0] != 0:
            die('the release is not public: sign in with  gh auth login  (an account with access to hxfuxyy/iPadOS-nabu), '
                'or build the image yourself with --build')
        say('the release is not public: downloading it with gh')
        IMAGE.parent.mkdir(parents=True, exist_ok=True)
        code, out = call([gh, 'release', 'download', '--repo', 'hxfuxyy/iPadOS-nabu', '--pattern', 'Mu-nabu.img',
                          '--output', str(IMAGE), '--clobber'], 300)
        if code or not IMAGE.is_file():
            die('gh could not download the release:\n' + out.strip())
    print(f'\n{GREEN}hackios: ready ({megabytes(IMAGE.stat().st_size)}). Now: --boot{RESET}', flush=True)


def boot():
    tools()
    if not IMAGE.is_file():
        die('no UEFI image: run --get (or --build)')
    if not fastboot_devices():
        if not adb_ready():
            usb_trouble()
            die('no tablet over USB: boot it into Android with USB debugging on, or into fastboot (Volume Down + Power)')
        say('Android is up: rebooting the tablet into fastboot')
        call([ADB, 'reboot', 'bootloader'], 15)
        wait_for(120, 'fastboot', lambda: bool(fastboot_devices()))
    if len(fastboot_devices()) > 1:
        die('more than one device in fastboot: connect only the tablet')
    serial = fastboot_devices()[0]
    say('fastboot boot Mu-nabu.img (RAM only, nothing is flashed)')
    code, out = call([FASTBOOT, '-s', serial, 'boot', str(IMAGE)], 60)
    if code:
        die('fastboot boot failed:\n' + out.strip())
    say('the tablet is starting the UEFI image from RAM')


def android():
    tools()
    devices = fastboot_devices()
    if not devices:
        say('the tablet is not in fastboot: hold Power to restart it')
        return
    call([FASTBOOT, '-s', devices[0], 'reboot'], 15)
    say('rebooting into Android')


def status():
    tools()
    _, out = call([ADB, 'devices'], 5)
    print('tablet in Android: ', ', '.join(l.split()[0] for l in out.splitlines()[1:] if l.strip().endswith('device')) or 'no')
    print('tablet in fastboot:', ', '.join(fastboot_devices()) or 'no')
    print('UEFI image:        ', megabytes(IMAGE.stat().st_size) if IMAGE.is_file() else 'none (--get or --build)')


def main(argv):
    command = argv[0].lstrip('-') if argv else ''
    actions = {'get': get, 'boot': boot, 'android': android, 'status': status, 'tools': get_platform_tools}
    if command not in actions:
        die('usage: hackios_tool.py get | boot | android | status | tools')
    actions[command]()


def guarded(argv):
    try:
        main(argv)
    except KeyboardInterrupt:
        print(flush=True)
        die('stopped (Ctrl+C). Run the same command again.')
    except Exception:
        import traceback
        LOG.parent.mkdir(parents=True, exist_ok=True)
        with open(LOG, 'a', encoding='utf-8') as log:
            log.write(time.strftime('\n%Y-%m-%d %H:%M:%S ') + ' '.join(argv) + '\n')
            traceback.print_exc(file=log)
        error = sys.exc_info()[1]
        die(f'unexpected error: {type(error).__name__}: {error}\n'
            f'hackios: details in {LOG.relative_to(ROOT)}; send that file when you report the problem')


if __name__ == '__main__':
    guarded(sys.argv[1:])
