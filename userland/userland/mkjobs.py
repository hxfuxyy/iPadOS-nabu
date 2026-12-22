#!/usr/bin/env python3
"""Copy stock Darwin launchd job definitions into the small image, adjusted for the bring-up.

usage: mkjobs.py [--rest] [--root-volume LISTING] DARWIN_ROOTFS DEST_DIR label...

For every label, DARWIN_ROOTFS/System/Library/LaunchDaemons/<label>.plist is copied to DEST_DIR with
its standard error sent to the console, which is where a daemon's last words are read (there
is no log viewer or crash reporter yet). For the jobs named in the environment variable OSLOG
("all" for every one) OS_ACTIVITY_DT_MODE is set too, which makes os_log print there as well:
everything the daemon has to say -- SpringBoard alone says a megabyte in half a minute, which
costs time and pushes everybody else out of the log that comes back from the phone.
The program itself must be there at run time; a warning is printed if it will not be.

What "there at run time" means is the recipe, not what happens to be unpacked on this machine, and the
two recipes differ. With the system image as the root, it is what select-system.py chose, and a daemon it
left out as too big really is absent. With the Darwin volume on the phone's flash as the root (build.sh
FLASHBOOT=1), the root is Apple's whole volume: --root-volume names the technical listing of its image
(darwin165/rootfs.slt) and a program counts as there if Apple ships it. Seven jobs turn on that --
fairplayd, identityservicesd, passd, assistantd, callservicesd, lskdd, searchpartyd -- and were being
refused on a flash boot for a reason true only of the thinned copy here. (fairplayd now runs on the phone
and is never missed from a lookup again, but it does not stay: it exits 0 the moment it starts, says nothing,
and KeepAlive brings it back every ten seconds -- 22 times in a session, not one signal. It wants the IOKit
user client com_apple_driver_FairPlayIOKitUserClient, which this kernel has not got. The empty App Store and
Weather were never its doing: see the network section of README.md.) Eight more, Safari's and
AuthenticationServicesAgent, hang on the App cryptex being unpacked beside it at all (see CRYPTEXES
below); a workspace used to lose those silently, which tools/new-workspace.sh no longer does.

With --rest, the other jobs of Darwin follow (their standard error on the console as well, their os_log
only when named in OSLOG), and with them the "launch angels" (System/Library/LaunchAngels: the
applications without an icon that draw parts of the system's own interface in a process of their
own -- the wallpaper, the keyboard, the now playing controls -- and are reached through a Mach
service like a daemon), but strictly on demand: whatever starts them by
itself (RunAtLoad, KeepAlive) is taken out, so that launchd runs one only when a program asks
for one of its Mach services. That is how an application finds the daemons it needs without
all 490 of them being started at boot. Left out: jobs without Mach services (nothing could
ever start them), jobs whose program will not be there at run time, and those in DENY, which
drive hardware that is not there or do things nobody wants here.
"""
import os
import plistlib
import sys

DENY = ('watchdog', 'CommCenter', 'wifi', 'WiFi', 'bluetooth', 'BTServer', 'locationd', 'softwareupdate',
        'datamigrator', 'backupd', 'thermalmonitord', 'keybagd', 'nfcd', 'biometrickitd', 'pearld',
        'obliterat', 'storage_mounter', 'com.apple.fud', 'sepd', 'seputil', 'camerad', 'cameraispd', 'ReportCrash',
        'osanalytics', 'lockdown', 'audio', 'jetsamproperties',
        'purplebuddy', 'restore', 'usb', 'accessoryd',
        'mobileassetd', 'bird',
        'homed', 'routined', 'duetexpertd', 'com.apple.dmd', 'syncdefaultsd', 'photoanalysisd', 'avconferenced')

_fw_base = os.path.basename((os.environ.get('DARWIN_FW') or os.environ.get('IOS') or '').rstrip('/'))
if _fw_base.startswith(('darwin26', 'darwin27', 'ipados27', 'ios27', 'ipados18', 'ios18')):
    DENY = ('watchdog', 'CommCenter', 'wifi', 'WiFi', 'BTServer', 'softwareupdate', 'backupd',
            'nfcd', 'biometrickitd', 'pearld', 'obliterat', 'storage_mounter', 'com.apple.fud', 'sepd', 'seputil',
            'camerad', 'cameraispd', 'restore', 'jetsamproperties', 'usb', 'syncdefaultsd', 'osanalytics',
            'PerfPowerServices')

DENY = tuple(word for word in DENY if word not in os.environ.get('ALLOW', '').split())

args = sys.argv[1:]
rest = '--rest' in args
root_volume = None
if '--root-volume' in args:
    i = args.index('--root-volume')
    root_volume = args[i + 1]
    del args[i:i + 2]
args = [a for a in args if a != '--rest']
src_root, dest, labels = args[0], args[1], args[2:]
oslog = os.environ.get('OSLOG', '').split()
archive = os.environ.get('HAKIOS_OSLOG', '').split()
src = f'{src_root}/System/Library/LaunchDaemons'
CRYPTEXES = {'/System/Cryptexes/OS/': 'cryptex', '/System/Cryptexes/App/': 'cryptex-app'}

def volume_paths(listing, _cache={}):
    """Every path in a 7z technical listing of the Darwin root filesystem image, without a leading slash."""
    if listing not in _cache:
        _cache[listing] = {line[len('Path = '):].strip()
                           for line in open(listing, errors='replace') if line.startswith('Path = ')}
    return _cache[listing]

def present(program):
    for prefix, unpacked in CRYPTEXES.items():
        if program.startswith(prefix):
            return os.path.isfile(os.path.join(os.path.dirname(os.path.abspath(src_root)), unpacked,
                                               program[len(prefix):]))
    if root_volume:
        return program.lstrip('/') in volume_paths(root_volume)
    return os.path.isfile(f'{src_root}{program}')

STDERR_LOG = {'OS_ACTIVITY_DT_MODE': 'YES', 'ACTIVITY_LOG_STDERR': '1', 'CFLOG_FORCE_STDERR': '1'}
if os.environ.get('OSLOG_LEVEL'):
    STDERR_LOG['OS_ACTIVITY_MODE'] = os.environ['OSLOG_LEVEL']

def configure_logging(label, job, all_jobs=False):
    job['StandardErrorPath'] = '/dev/hakios-oslog' if label in archive else '/dev/console'
    job['StandardOutPath'] = '/dev/console'
    if label in archive or label in oslog or (all_jobs and 'all' in oslog):
        job.setdefault('EnvironmentVariables', {}).update(STDERR_LOG)
    elif archive and label in ('com.apple.SpringBoard', 'com.apple.symptomsd'):
        for key in ('OS_ACTIVITY_DT_MODE', 'ACTIVITY_LOG_STDERR', 'CFLOG_FORCE_STDERR'):
            job.get('EnvironmentVariables', {}).pop(key, None)


SLOW_RESTART_JOBS = {
    'com.apple.replicatord',
    'com.apple.telephonyutilities.callservicesd',
    'com.apple.spotlightknowledged.updater',
    'com.apple.icloudmailagent',
}
ON_DEMAND_KEYS = ('RunAtLoad', 'KeepAlive', 'StartInterval', 'StartCalendarInterval', 'WatchPaths',
                  'QueueDirectories', 'StartOnMount', 'LaunchEvents')

def configure_launch_policy(label, job, on_demand=False):
    job.pop('_LimitLoadToDeviceTree', None)
    job.pop('_Conclave', None)
    if on_demand or label in SLOW_RESTART_JOBS:
        for key in ON_DEMAND_KEYS:
            job.pop(key, None)
    if label in SLOW_RESTART_JOBS or label.startswith('com.apple.fairplayd.'):
        job['KeepAlive'] = False
        job['ThrottleInterval'] = 600

angels = f'{src_root}/System/Library/LaunchAngels'
os.makedirs(dest, exist_ok=True)
for label in labels:
    with open(f'{src}/{label}.plist', 'rb') as f:
        job = plistlib.load(f)
    configure_logging(label, job, all_jobs=True)
    for name in ('RWA_PACKED16',):
        if os.environ.get(name):
            job.setdefault('EnvironmentVariables', {})[name] = os.environ[name]
    if label in ('com.apple.backboardd', 'com.apple.SpringBoard'):
        job.setdefault('EnvironmentVariables', {})['CA_DISABLE_SECURE_INDICATOR'] = '1'
    configure_launch_policy(label, job)
    with open(f'{dest}/{label}.plist', 'wb') as f:
        plistlib.dump(job, f, fmt=plistlib.FMT_BINARY)
    program = job.get('Program') or job['ProgramArguments'][0]
    missing = '' if present(program) else ('   (NOT on the Darwin volume!)' if root_volume
                                           else '   (NOT in the system image!)')
    print(f'  job {label}: {program}{missing}')

if rest:
    count = 0
    rest_jobs = [(src, name) for name in sorted(os.listdir(src))]
    if os.path.isdir(angels):
        rest_jobs += [(angels, name) for name in sorted(os.listdir(angels))]
    for directory, name in rest_jobs:
        label = name[:-len('.plist')]
        if not name.endswith('.plist') or label in labels or any(word in label for word in DENY):
            continue
        try:
            with open(f'{directory}/{name}', 'rb') as f:
                job = plistlib.load(f)
        except (OSError, plistlib.InvalidFileException):
            continue
        program = job.get('Program') or (job.get('ProgramArguments') or [''])[0]
        if not job.get('MachServices') or not present(program):
            continue
        configure_logging(label, job)
        for var in ('RWA_PACKED16',):
            if os.environ.get(var):
                job.setdefault('EnvironmentVariables', {})[var] = os.environ[var]
        configure_launch_policy(label, job, on_demand=True)
        with open(f'{dest}/{name}', 'wb') as f:
            plistlib.dump(job, f, fmt=plistlib.FMT_BINARY)
        count += 1
    print(f'  ... and {count} more jobs, started on demand only')
