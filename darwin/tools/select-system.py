#!/usr/bin/env python3
"""Choose the part of the iOS root filesystem that goes into the in-memory system image.

darwin/tools/mkimage26.py applies these rules (wanted_file) to an unpacked iOS 26 or 27; as a program, this
is how the first generation chose from iOS 16.5's listing:

usage: select-system.py rootfs.slt system.files system.manifest

rootfs.slt is the technical listing of the root filesystem image ("7z l -slt rootfs.dmg").
Two files are written:
  system.files      the regular files to extract ("7z x -orootfs rootfs.dmg @system.files")
  system.manifest   every chosen file, directory and symbolic link with its owner, group and mode,
                    tab separated: mode(octal, with the type bits) uid gid path [link target].
                    tools/apfs/mkapfs.py builds the image from the extracted files and this manifest,
                    because extraction on Linux keeps neither owners nor all of the symlinks.

The whole root is 7.9 GB and the kernel on the phone has about 4 GB of RAM for everything, so:
  - programs, libraries and their data outside the framework directories are taken whole;
  - from the framework directories (the code itself is in the dyld shared cache) what a
    program may open at run time and is not huge: property lists, string tables, resources,
    plug-ins, and the XPC services and helper executables bundled with frameworks;
  - the applications (the home screen is made of their icons), without their media; those that Darwin
    keeps in /private/var/staged_system_apps until its first boot installs them (Maps, Notes,
    Weather, ...) are put straight into /Applications, where they are system applications like
    the rest: system.files names them where they are in the image, system.manifest where they go
    (userland/build.sh moves the extracted files);
  - machine-learning models, other languages' localizations, media and GPU shader libraries
    are left out, and so are a few very big daemons that have nothing to do with the display;
  - /Library (the wallpapers, regional tables) without its sounds;
  - of pictures, what the user interface itself is drawn with: small images, asset catalogs of
    moderate size; the fonts, the two biggest (colour emoji and Chinese) made smaller by unpack.sh;
  - the empty LANGUAGE.lproj directories of the bundles whose strings are in one .loctable file
    for all languages: they are how CoreFoundation knows which languages a bundle has, and
    without them every string comes out as its key.
"""
import os
import re
import stat
import sys

WHOLE = ('usr/libexec/', 'usr/sbin/', 'usr/bin/', 'usr/lib/', 'usr/share/', 'sbin/', 'bin/', 'private/etc/',
         'System/Library/', 'Applications/', 'Library/')
SKIP_SYSTEM_LIBRARY = ('LinguisticData', 'PreinstalledAssetsV2', 'NanoTimeKit', 'Audio',
                       'Assistant', 'AccessibilityBundles',
                       'VideoProcessors', 'ScreenReader', 'Photos', 'Carrier Bundles', 'NanoPreferenceBundles',
                       'ImagingNetworks', 'ProductDocuments', 'AppPlaceholders', 'UserNotifications',
                       'Caches')
# mecabra opens its Chinese dictionaries by absolute path (the dyld cache holds
# "/System/Library/LinguisticData/RequiredAssets_zh-Hant.bundle/AssetData/commercial.dic" and friends, and the
# path prefix "LINGUISTIC_DATA /System/Library/LinguisticData/"): LinguisticData is skipped below as 636 MB of
# every language, and without these four bundles -- 203 MB, the Chinese ones -- the keyboard types pinyin but
# the candidate line stays empty. /usr/share/mecabra, the place 16.5 kept them, is gone in 26/27.
KEEP_LINGUISTIC = tuple(f'System/Library/LinguisticData/RequiredAssets_{name}.bundle/'
                        for name in ('zh-Hans', 'zh', 'zh-Hant', 'yue-Hant'))
FRAMEWORKS = ('System/Library/Frameworks/', 'System/Library/PrivateFrameworks/')
BLACKPEARL_PACKAGES = tuple('System/Library/PrivateFrameworks/MCCKitCategorization.framework/'
                            f'BlackPearlAssets/assets_BLACKPEARL_SPARROW/{name}ModelPackage/{name}.mlpackage/'
                            for name in ('BlackPearl', 'BlackPearlTS', 'BlackPearlSender'))
SPOTLIGHT_MODELS = ('System/Library/PrivateFrameworks/SpotlightResources.framework/'
                    'RequiredAssets_root.bundle/AssetData/spotlightservices/',
                    'System/Library/PrivateFrameworks/SpotlightResources.framework/'
                    'RequiredAssets_root.bundle/AssetData/333/suggestions_blending.mlmodelc/')
HANDWRITING = 'System/Library/PrivateFrameworks/CoreHandwriting.framework/'
SMALL = 4 << 20
SKIP_EXT = ('.weights', '.weights_nonane', '.metallib', '.mov', '.pcm', '.scnz', '.espresso.net',
            '.espresso.shape', '.caf', '.m4a', '.aiff', '.mp4', '.heic', '.wav', '.art', '.scube',
            '.ds', '.dat', '.bin')
DATA_FRAMEWORKS = tuple(f'System/Library/{name}.framework/' for name in (
    'PrivateFrameworks/TextInputUI', 'PrivateFrameworks/CoreEmoji', 'Frameworks/CFNetwork'))
SKIP_APP_EXT = ('.mov', '.mp4', '.m4a', '.caf', '.wav', '.heic', '.aiff', '.metallib', '.scnz', '.usdz')
MAX_ASSET_CATALOG = 4 << 20
MAX_FONT = 25 << 20
TRIMMED_FONTS = ('System/Library/Fonts/CoreAddition/AppleColorEmoji-160px.ttc',
                 'System/Library/Fonts/LanguageSupport/PingFang.ttc',
                 # 26/27: the Chinese UI font left Fonts/LanguageSupport for FontServices' CorePrivate
                 # (PingFangUI.ttc, 61 MB, over SMALL), and without it every Han glyph is a tofu box
                 'System/Library/PrivateFrameworks/FontServices.framework/CorePrivate/PingFangUI.ttc')
MAX_STRING_TABLE = 16 << 20
STAGED_APPS = 'private/var/staged_system_apps/'
ALL_PICTURES = ('System/Library/PrivateFrameworks/ProgressUI.framework/',)
BIG_CATALOGS = ('System/Library/PrivateFrameworks/SFSymbols.framework/', 'System/Library/CoreServices/CoreGlyphs.bundle/',
                'System/Library/CoreServices/CoreGlyphsPrivate.bundle/', 'System/Library/CoreServices/CoreGlyphsPriority.bundle/',
                'System/Library/PrivateFrameworks/AuthKitUI.framework/')
HEALTH = 'System/Library/Health/'
SKIP_PREFIX = ('usr/share/tokenizer/', 'usr/share/firmware/', 'usr/share/mecabra/',
               'usr/standalone/', 'Library/Audio/',
               HEALTH + 'Assets/FitnessUIAssets.bundle/') + \
    tuple(f'System/Library/{name}/' for name in SKIP_SYSTEM_LIBRARY)
BIG_PROGRAM = 10 << 20
AUDIO = ('Library/Audio/Plug-Ins/', 'Library/Audio/Tunings/',
         'System/Library/Audio/UISounds/', 'Library/Ringtones/',
         'System/Library/Audio/Plug-Ins/HAL/AirPlayHalogen.driver/')
SKIP_AUDIO = ('System/Library/Audio/UISounds/nano/',)
KEEP_LANG = ('en', 'Base', 'English', 'en_US', 'en_GB')

def entries(listing):
    """Yield one dict per entry of a 7z technical listing."""
    entry = {}
    for line in open(listing, errors='replace'):
        line = line.rstrip('\n')
        if not line:
            if 'Path' in entry and 'Mode' in entry:
                yield entry
            entry = {}
        elif ' = ' in line or line.endswith(' ='):
            key, _, value = line.partition(' =')
            entry[key] = value[1:] if value.startswith(' ') else value
    if 'Path' in entry and 'Mode' in entry:
        yield entry

def mode_bits(text):
    """'-rwsr-xr-x' -> st_mode"""
    kinds = {'-': stat.S_IFREG, 'd': stat.S_IFDIR, 'l': stat.S_IFLNK}
    if text[0] not in kinds:
        return None
    mode = kinds[text[0]]
    for i, ch in enumerate(text[1:10]):
        if ch in 'rwxst':
            mode |= 0o400 >> i
        if ch in 'sS' and i == 2:
            mode |= stat.S_ISUID
        if ch in 'sS' and i == 5:
            mode |= stat.S_ISGID
        if ch in 'tT' and i == 8:
            mode |= stat.S_ISVTX
        if ch in 'ST':
            mode &= ~(0o400 >> i)
    return mode

# Vision's models of faces, for unlocking with the front camera (components/faceunlock); the weights its IPSW leaves out come from FACE_MODELS
FACE_MODELS = re.compile(r'System/Library/Frameworks/Vision\.framework/(anodv[45]|face|landmarksflow)[^/]*$') \
    if os.environ.get('FACE_MODELS') else None

def wanted_file(path, size):
    if path in TRIMMED_FONTS or path.startswith(KEEP_LINGUISTIC):
        return True
    if path.endswith('.hwx'):
        return False
    if FACE_MODELS and FACE_MODELS.match(path):
        return True
    if path.startswith(BLACKPEARL_PACKAGES) or path.startswith(SPOTLIGHT_MODELS) or path.startswith(HANDWRITING):
        return True
    lproj = re.search(r'/([^/]+)\.lproj/', path)
    if lproj and lproj.group(1) not in KEEP_LANG:
        return False
    if path.startswith(AUDIO):
        return not path.startswith(SKIP_AUDIO) and '.espresso.' not in path
    if path.startswith(SKIP_PREFIX):
        return False
    if path.startswith('System/Library/Fonts/'):
        return size <= MAX_FONT
    if path.startswith(ALL_PICTURES) and path.lower().endswith('.png'):
        return True
    if path.startswith(('usr/libexec/', 'usr/sbin/')):
        return size <= BIG_PROGRAM
    if path.startswith(('Applications/', HEALTH)):
        return not path.lower().endswith(SKIP_APP_EXT) and '.mlmodelc/' not in path
    if path.startswith(FRAMEWORKS):
        if re.search(r'/(XPCServices|Support|Helpers)/', path):
            return size <= 32 << 20 and not path.lower().endswith(('.png', '.car', '.loctable', '.caml'))
        if path.endswith('.car'):
            return size <= MAX_ASSET_CATALOG or path.startswith(BIG_CATALOGS)
        if path.endswith('.loctable'):
            return size <= MAX_STRING_TABLE
        if path.startswith(DATA_FRAMEWORKS) and path.lower().endswith(('.dat', '.bin')):
            return size <= SMALL
        if re.search(r'\.appex/[^/]+$', path) and not path.lower().endswith(SKIP_EXT):
            return size <= 32 << 20
        return size <= SMALL and not path.lower().endswith(SKIP_EXT) and '.mlmodelc/' not in path
    return path.startswith(WHOLE)

def main():
    listing, files_out, manifest_out = sys.argv[1:4]
    meta = {}
    source = {}
    for e in entries(listing):
        mode = mode_bits(e['Mode'])
        path = e['Path']
        if mode is None:
            continue
        if path.startswith(STAGED_APPS):
            source['Applications/' + path[len(STAGED_APPS):]] = path
            path = 'Applications/' + path[len(STAGED_APPS):]
        elif path.startswith('private/var/'):
            continue
        meta[path] = (mode, int(e.get('User ID') or 0), int(e.get('Group ID') or 0),
                      e.get('Symbolic Link', ''), int(e.get('Size') or 0))

    chosen = set()
    for path, (mode, uid, gid, target, size) in meta.items():
        if stat.S_ISREG(mode):
            keep = wanted_file(path, size)
        elif stat.S_ISLNK(mode):
            keep = '/' not in path or path.startswith(WHOLE) and not path.startswith(SKIP_PREFIX)
        else:
            lproj = re.search(r'/([^/]+)\.lproj$', path)
            keep = '/' not in path or path in ('private/var', 'private/tmp', 'private/etc', 'private/preboot',
                                               'private/xarts', 'private') or \
                bool(lproj) and lproj.group(1) in KEEP_LANG and \
                (path.startswith(WHOLE) and not path.startswith(SKIP_PREFIX) or
                 path.startswith(AUDIO) and not path.startswith(SKIP_AUDIO))
        if keep:
            chosen.add(path)
    for path in list(chosen):
        while '/' in path:
            path = path.rsplit('/', 1)[0]
            chosen.add(path)

    total = count = 0
    with open(files_out, 'w') as files, open(manifest_out, 'w') as manifest:
        for path in sorted(chosen):
            if path not in meta:
                continue
            mode, uid, gid, target, size = meta[path]
            manifest.write(f'{mode:o}\t{uid}\t{gid}\t{path}\t{target if stat.S_ISLNK(mode) else ""}\n')
            if stat.S_ISREG(mode):
                files.write(source.get(path, path) + '\n')
                total += size
                count += 1
    print(f'select-system: {count} files, {total / 1048576:.0f} MB; {len(chosen)} entries in the manifest')

if __name__ == '__main__':
    main()
