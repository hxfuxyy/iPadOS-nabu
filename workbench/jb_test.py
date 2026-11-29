"""Offline checks of the boot graft, image staging, and Procursus version selection.
python3 workbench/jb_test.py
Optional real-release staging: JB_TEST_OBJ=... JB_TEST_LDID=... python3 workbench/jb_test.py
"""
import importlib.util
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]

def module(name, rel):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod

image = module('mkimage26', 'darwin/tools/mkimage26.py')
packages = module('preinstall', 'components/tweaks/tools/jb-preinstall.py')

class Packages(unittest.TestCase):
    def test_epoch_revision_and_tilde(self):
        for older, newer in [('1.9', '1.10'), ('1:9', '2:1'), ('1.0~rc1', '1.0'),
                             ('1.0-2', '1.0-10'), ('1:1.1.1', '1:1.2.0')]:
            self.assertTrue(packages.newer(newer, older))
            self.assertFalse(packages.newer(older, newer))
            self.assertFalse(packages.newer(newer, newer))

    def test_current_index_selects_filename_not_hardcoded_launchctl(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            status = tmp / 'root/var/jb/Library/dpkg/status'
            status.parent.mkdir(parents=True)
            status.write_text('Package: launchctl\nVersion: 1:1.1.1\n\n')
            index = tmp / 'Packages'
            index.write_text('Package: launchctl\nVersion: 1:1.3.0\nFilename: pool/current.deb\n\n'
                             'Package: launchctl\nVersion: 1:1.2.0\nFilename: pool/old.deb\n\n')
            calls = []

            def command(args, **kw):
                calls.append(args)
                if args[0] == 'curl':
                    Path(args[args.index('-o') + 1]).write_bytes(b'partial')
                    return subprocess.CompletedProcess(args, 1)
                raise AssertionError(args)

            with patch('sys.argv', ['preinstall', str(tmp/'root'), str(index), str(tmp), 'launchctl']), \
                 patch.object(packages.subprocess, 'run', side_effect=command), \
                 patch.dict(os.environ, {'MIRROR': 'https://offline.invalid'}):
                with self.assertRaisesRegex(SystemExit, 'pool/current.deb'):
                    packages.main()
            self.assertEqual(calls[0][-1], 'https://offline.invalid/pool/current.deb')
            self.assertFalse((tmp / 'current.deb').exists())
            self.assertIn('1:1.1.1', status.read_text())

class BootstrapRegistration(unittest.TestCase):
    def run_prep(self, mode, listed=''):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            prefix = tmp / 'jb'
            app = prefix / 'Applications/Test App.app'
            app.mkdir(parents=True)
            (app / 'Info.plist').write_text('fixture')
            registry = tmp / 'registry'
            registry.write_text(listed.replace('$APP', str(app)))

            def command(name, body):
                path = prefix / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('#!/bin/sh\n' + body)
                path.chmod(0o755)

            command('usr/libexec/firmware', 'echo firmware >> "$CALLS"')
            command('usr/sbin/pwd_mkdb', 'echo accounts >> "$CALLS"')
            command('Library/dpkg/info/apt.postinst', 'echo apt >> "$CALLS"')
            (prefix / 'usr/bin').mkdir(parents=True)
            (prefix / 'usr/bin/readlink').symlink_to(shutil.which('readlink'))
            command('usr/bin/sleep', 'echo retry >> "$CALLS"')
            command('usr/bin/uicache', """
case "$1" in
    -l) cat "$REGISTRY" ;;
    -p)
        printf 'register %s\n' "$2" >> "$CALLS"
        case "$MODE" in
            unsupported)
                [ "$OS_ACTIVITY_DT_MODE" = 1 ] || exit 3
                echo 'You cannot use -[LSApplicationWorkspace registerApplicationDictionary:] to register applications anymore.' >&2
                ;;
            registers) printf 'com.example.test : %s\n' "$2" > "$REGISTRY" ;;
        esac
        ;;
    *) exit 2 ;;
esac
""")
            script = (ROOT / 'components/tweaks/tools/jb-prep.sh').read_text()
            script = script.replace('"/Applications/', f'"{tmp}/system-apps/')
            script = script.replace('/var/jb', str(prefix))
            calls = tmp / 'calls'
            env = dict(os.environ, CALLS=str(calls), REGISTRY=str(registry), MODE=mode)
            env['PATH'] = str(prefix / 'usr/bin') + os.pathsep + env.get('PATH', '')
            result = subprocess.run(['sh', '-s'], input=script, env=env, text=True,
                                    capture_output=True, check=True, timeout=15)
            return result.stdout, calls.read_text().splitlines(), str(app)

    def test_zero_status_without_exact_record_is_failure(self):
        output, calls, app = self.run_prep('legacy', 'com.example.other : $APP.backup\n')
        self.assertEqual(calls.count(f'register {app}'), 24)
        self.assertIn('could not be registered', output)
        self.assertNotIn('registered from', output)

    def test_unsupported_api_stops_retries_and_other_boot_steps_run(self):
        output, calls, app = self.run_prep('unsupported')
        self.assertEqual(calls.count(f'register {app}'), 1)
        self.assertNotIn('retry', calls)
        self.assertIn('LaunchServices disabled the registration API', output)
        self.assertIn('accounts', calls)
        self.assertIn('apt', calls)

    def test_exact_registration_is_detected_and_reused(self):
        output, calls, app = self.run_prep('registers')
        self.assertEqual(calls.count(f'register {app}'), 1)
        self.assertIn(f'registered from {app} (try 1)', output)
        _, calls, app = self.run_prep('unsupported', 'com.example.test : $APP\n')
        self.assertNotIn(f'register {app}', calls)

class Image(unittest.TestCase):
    def test_graft_image_layout_and_sileo_helper_mode(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            prefix, work = tmp/'prefix', tmp/'image'
            helper = prefix/'Applications/Sileo.app/giveMeRoot'
            helper.parent.mkdir(parents=True)
            helper.write_bytes(b'helper')
            (prefix/'usr/bin').mkdir(parents=True)
            (prefix/'usr/bin/ldid').write_bytes(b'device ldid')
            old_helper = work/'Applications/Sileo.app/giveMeRoot'
            old_helper.parent.mkdir(parents=True)
            old_helper.write_bytes(b'stale helper')
            input_helper = tmp/'input_helper'
            os.link(old_helper, input_helper)
            with patch.object(image, 'JB', str(prefix)), patch.object(image, 'WORK', str(work)), \
                 patch.object(image, 'trollstore_app') as troll, patch.dict(os.environ, {'JB': str(prefix)}):
                image.package_prefix()
                troll.assert_called_once()
            self.assertEqual(stat.S_IMODE((work/'jb/Applications/Sileo.app/giveMeRoot').stat().st_mode), 0o4755)
            self.assertTrue((work/'private/preboot/jb-rw').is_dir())
            self.assertEqual(os.readlink(work/'bin/cp'), '/var/jb/usr/bin/cp')
            self.assertEqual(os.readlink(work/'bin/sh'), '/var/jb/usr/bin/sh')
            self.assertEqual(os.readlink(work/'usr/bin/env'), '/var/jb/usr/bin/env')
            self.assertEqual(stat.S_IMODE(old_helper.stat().st_mode), 0o4755)
            self.assertEqual(old_helper.read_bytes(), b'helper')
            self.assertEqual(input_helper.read_bytes(), b'stale helper')
            config = work/'jb/etc/apt/apt.conf.d/10hakios.conf'
            self.assertEqual(config.read_bytes(), (ROOT/'components/tweaks/tools/apt.conf').read_bytes())

    def test_explicit_missing_prefix_fails_and_zero_omits(self):
        with patch.object(image, 'JB', '/missing/bootstrap'), patch.dict(os.environ, {'JB': '1'}):
            with self.assertRaisesRegex(SystemExit, 'missing bootstrap'):
                image.package_prefix()
        with patch.dict(os.environ, {'JB': '0'}), patch.object(image.shutil, 'copytree') as copy:
            image.package_prefix()
            copy.assert_not_called()

    def test_dylib_command_uses_padding_and_refuses_code_overwrite(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'app'
            header = struct.pack('<IIIIIIII', 0xfeedfacf, 0x100000c, 0, 2, 0, 0, 0, 0)
            p.write_bytes(header + bytes(1024))
            image.load_dylib(p, '/test/shim.dylib')
            data = p.read_bytes()
            self.assertEqual(struct.unpack_from('<I', data, 16)[0], 1)
            self.assertEqual(struct.unpack_from('<I', data, 32)[0], 0xc)
            p.write_bytes(header + b'X'*1024)
            with self.assertRaisesRegex(ValueError, 'padding'):
                image.load_dylib(p, '/test/shim.dylib')
            self.assertEqual(p.read_bytes(), header + b'X'*1024)

    @unittest.skipUnless(os.environ.get('JB_TEST_OBJ') and os.environ.get('JB_TEST_LDID'), 'optional real-release staging')
    def test_downloaded_trollstore_with_real_helper_and_signer(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(image, 'WORK', tmp), \
             patch.object(image, 'OBJ', os.environ['JB_TEST_OBJ']), \
             patch.dict(os.environ, {'LDID': os.environ['JB_TEST_LDID']}):
            image.trollstore_app()
            app = Path(tmp)/'Applications/TrollStore.app'
            self.assertEqual(stat.S_IMODE((app/'trollstorehelper').stat().st_mode), 0o4755)
            self.assertEqual((app/'trollstorehelper').read_bytes(), (Path(image.OBJ)/'trollinstall').read_bytes())
            self.assertIn(b'/Applications/TrollStore.app/persona.dylib\0', (app/'TrollStore').read_bytes())
            self.assertFalse(list(app.rglob('._*')))

@unittest.skipUnless(shutil.which('cc'), 'host C compiler')
class InitGraft(unittest.TestCase):
    def test_real_init_functions_copy_state_apps_and_setid_link_other_files(self):
        source = (ROOT/'init/init.c').read_text()
        copyfile = source[source.index('static int\ncopy_file('):source.index('/*\n * Everything under a directory')]
        trees = source[source.index('static int\ncopy_tree('):source.index('/*\n * A configuration file read whole')]
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            c = tmp/'graft.c'
            c.write_text('#include <sys/types.h>\n#include <sys/stat.h>\n#include <fcntl.h>\n'
                         '#include <unistd.h>\n#include <dirent.h>\n#include <stdio.h>\n'
                         '#include <string.h>\n#include <errno.h>\n'
                         'static int test_owner(const char *p,int u,int g) { (void)u; (void)g; return chown(p,getuid(),getgid()); }\n'
                         '#define chown test_owner\n' + copyfile + trees +
                         '\nint main(int n,char **v) { int d=0,e=0; (void)n; return !graft_tree(v[1],v[2],1,&d,&e); }\n')
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', str(c), '-o', str(tmp/'graft')], check=True)
            src, dst = tmp/'source', tmp/'dest'
            for rel in ['usr/bin/tool', 'Library/dpkg/status', 'etc/apt/sources.list.d/procursus.sources',
                        'var/lib/apt/lists/partial/index', 'Applications/Sileo.app/giveMeRoot']:
                path = src/rel
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('original')
            (src/'Applications/Sileo.app/giveMeRoot').chmod(0o4755)
            os.symlink('tool', src/'usr/bin/alias')
            subprocess.run([str(tmp/'graft'), str(src), str(dst)], check=True)
            self.assertTrue((dst/'usr/bin/tool').is_symlink())
            self.assertTrue((dst/'usr/bin/alias').is_symlink())
            self.assertFalse((dst/'Library/dpkg/status').is_symlink())
            self.assertFalse((dst/'Applications/Sileo.app/giveMeRoot').is_symlink())
            self.assertEqual(stat.S_IMODE((dst/'Applications/Sileo.app/giveMeRoot').stat().st_mode), 0o4755)
            for rel in ['etc/apt/sources.list.d/procursus.sources', 'var/lib/apt/lists/partial/index']:
                self.assertFalse((dst/rel).is_symlink())
                (dst/rel).write_text('changed')
                self.assertEqual((src/rel).read_text(), 'original')
            (dst/'Library/dpkg/status').write_text('changed')
            self.assertEqual((src/'Library/dpkg/status').read_text(), 'original')
            (dst/'usr/bin/tool').unlink()
            (dst/'usr/bin/tool').write_text('upgrade')
            self.assertEqual((src/'usr/bin/tool').read_text(), 'original')

@unittest.skipUnless(shutil.which('cc'), 'host C compiler')
class ExecInjection(unittest.TestCase):
    def test_runtime_app_selector_and_multiple_libraries(self):
        patch_text = (ROOT/'kernel/patches/0006-bsd-process.patch').read_text()
        start = patch_text.index('+/* Scope app selectors')
        end = patch_text.index('+/*\n+ * Boot-arg exec_deny', start)
        source = '\n'.join(line[1:] for line in patch_text[start:end].splitlines())
        harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define EXECUTABLE_KEY "executable_path="
#define IMGPF_INTERPRET 1
#define VSUID 04000
#define VSGID 02000
struct vnode_attr { unsigned va_mode; };
struct nameidata { struct { const char *cn_nameptr; size_t cn_namelen; } ni_cnd; };
struct image_params {
    const char *ip_strings;
    int ip_flags;
    struct vnode_attr *ip_vattr;
    struct nameidata *ip_ndp;
};
static char exec_inject_conf[4096] = "/sb.dylib SpringBoard; /tweaks.dylib @springboard @stock:Files @stock:Preferences @installedapp !Preferences";
static size_t test_strlcpy(char *out, const char *value, size_t size) {
    snprintf(out, size, "%s", value);
    return strlen(value);
}
#define strlcpy test_strlcpy
''' + source + r'''
static void check(const char *path, int flags, unsigned mode, const char *expected) {
    const char *name = strrchr(path, '/') + 1;
    struct vnode_attr attr = { mode };
    struct nameidata nd = { { name, strlen(name) } };
    struct image_params img = { path, flags, &attr, &nd };
    char env[256];
    assert(exec_inject_env(&img, env, sizeof(env)) == (expected != NULL));
    if (expected != NULL)
        assert(strcmp(env, expected) == 0);
}
int main(void) {
    #define CONTAINER "00000000-0000-0000-0000-000000000000/"
    check(EXECUTABLE_KEY "/System/Library/CoreServices/SpringBoard.app/SpringBoard", 0, 0,
          "DYLD_INSERT_LIBRARIES=/sb.dylib:/tweaks.dylib");
    check(EXECUTABLE_KEY "/var/containers/Bundle/Application/" CONTAINER "New.app/New", 0, 0,
          "DYLD_INSERT_LIBRARIES=/tweaks.dylib");
    check(EXECUTABLE_KEY "/private/var/containers/Bundle/Application/" CONTAINER "New.app/New", 0, 0,
          "DYLD_INSERT_LIBRARIES=/tweaks.dylib");
    check(EXECUTABLE_KEY "/private/var/staged_system_apps/Files.app/Files", 0, 0,
          "DYLD_INSERT_LIBRARIES=/tweaks.dylib");
    check(EXECUTABLE_KEY "/Applications/Preferences.app/Preferences", 0, 0, NULL);
    check(EXECUTABLE_KEY "/Applications/WidgetRenderer_Default.app/WidgetRenderer_Default", 0, 0, NULL);
    check(EXECUTABLE_KEY "/System/Library/PrivateFrameworks/Packages.framework/Files.app/Files", 0, 0, NULL);
    check(EXECUTABLE_KEY "/Applications/Files.app/Files", 0, VSUID, NULL);
    check(EXECUTABLE_KEY "/Applications/Files.app/Files", IMGPF_INTERPRET, 0, NULL);
    check(EXECUTABLE_KEY "/Applications/Files.app/PlugIns/X.appex/Files", 0, 0, NULL);
    check(EXECUTABLE_KEY "/var/containers/Bundle/Application/" CONTAINER "New.app/XPCServices/X.app/X",
          0, 0, NULL);
    check(EXECUTABLE_KEY "/usr/bin/apt-get", 0, 0, NULL);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            c, binary = Path(tmp)/'selector.c', Path(tmp)/'selector'
            c.write_text(harness)
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', str(c), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == '__main__':
    unittest.main()
