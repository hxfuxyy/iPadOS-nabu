#!/usr/bin/env python3
"""Offline host tests: real packer, framing/extraction, fake-fastboot round trip."""
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("unpack", ROOT / "darwin/tools/pull-unpack.py")
unpack = importlib.util.module_from_spec(spec)
spec.loader.exec_module(unpack)

def record(name, data=b""):
    name = os.fsencode(name)
    return struct.pack("<IQ", len(name), len(data)) + name + data

def stream(*items):
    return b"HKPULL1\n" + b"".join(items) + bytes(12)

class PullTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(dir=ROOT)
        cls.base = Path(cls.work.name)
        cls.packer = cls.base / "packer"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                        str(ROOT / "darwin/userland/hakios-pull.c"), "-o", str(cls.packer)], check=True)
        loader = cls.base / "loader-test"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        str(ROOT / "darwin/tools/tests/pull-loader.c"), "-o", str(loader)], check=True)
        subprocess.run([str(loader)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.work.cleanup()

    def test_packer_round_trip(self):
        with tempfile.TemporaryDirectory(dir=self.base) as tmp:
            root = Path(tmp)
            source = root / "source"
            (source / "nested").mkdir(parents=True)
            (source / "empty").write_bytes(b"")
            data = bytes(range(256)) * 1000
            (source / "nested/a file").write_bytes(data)
            (source / "link").symlink_to("/etc/passwd")
            os.mkfifo(source / "fifo")
            packed = subprocess.check_output([self.packer, "--archive", source])
            out = root / "out"
            self.assertEqual(unpack.unpack(packed, out), 2)
            self.assertEqual((out / "nested/a file").read_bytes(), data)
            self.assertEqual((out / "empty").read_bytes(), b"")
            self.assertFalse((out / "link").exists())
            self.assertEqual(unpack.unpack(packed, out), 2)

    def test_bad_framing(self):
        good = stream(record("a", b"hello"))
        for i in range(len(good)):
            with self.subTest(truncated=i), self.assertRaises(ValueError):
                unpack.records(good[:i])
        bad = [b"wrong", good+b"x", b"HKPULL1\n"+struct.pack("<IQ", 0, 1),
               stream(record("a"), record("a")),
               b"HKPULL1\n"+struct.pack("<IQ", 512, 0)+bytes(512)+bytes(12),
               b"HKPULL1\n"+struct.pack("<IQ", 1, 2**64-1)+b"a"+bytes(12)]
        for data in bad:
            with self.assertRaises(ValueError):
                unpack.records(data)

    def test_unsafe_paths(self):
        for path in ["/absolute", "../outside", "a/../b", "a//b", "./a", "a/", "a\0b", "a\\b"]:
            with self.subTest(path=path), self.assertRaises(ValueError):
                unpack.records(stream(record(path)))
        with tempfile.TemporaryDirectory(dir=self.base) as tmp:
            root = Path(tmp)
            with self.assertRaises(ValueError):
                unpack.unpack(stream(record("a"), record("a/b")), root / "out")
            self.assertFalse((root / "out").exists())
            (root / "outside").mkdir()
            (root / "out").mkdir()
            (root / "out/link").symlink_to(root / "outside")
            with self.assertRaises(OSError):
                unpack.unpack(stream(record("link/file", b"escape")), root / "out")
            self.assertFalse((root / "outside/file").exists())

    def test_limit_and_read_errors(self):
        with tempfile.TemporaryDirectory(dir=self.base) as tmp:
            root = Path(tmp)
            oversized = root / "big"
            with oversized.open("wb") as f:
                f.truncate(unpack.MAX)
            result = subprocess.run([self.packer, "--archive", oversized], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            self.assertNotEqual(result.returncode, 0)
            result = subprocess.run([self.packer, "--archive", root / "missing"], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            self.assertNotEqual(result.returncode, 0)

    def test_host_script(self):
        with tempfile.TemporaryDirectory(dir=self.base) as tmp:
            root = Path(tmp)
            archive = root / "data.hkp"
            archive.write_bytes(stream(record("shader.stage", b"shader")))
            fake = root / "fastboot"
            fake.write_text('''#!/usr/bin/env python3
import os, sys, shutil
from pathlib import Path
args = sys.argv[3:]
with open(os.environ['FB_LOG'], 'a') as f: f.write(repr(args)+'\\n')
if args == ['oem', 'pull status']:
    state = os.environ.get('FB_STATE', 'ready')
    print('(bootloader) '+state, file=sys.stderr)
elif args and args[0] == 'get_staged': shutil.copyfile(os.environ['FB_ARCHIVE'], args[1])
''')
            fake.chmod(0o755)
            env = dict(os.environ, FASTBOOT=str(fake), FB_LOG=str(root / "log"), FB_ARCHIVE=str(archive))
            script = ROOT / "darwin/tools/pull-dir.sh"
            subprocess.run([script, "/private/var/cache with spaces", root / "out"], env=env, check=True)
            self.assertEqual((root / "out/shader.stage").read_bytes(), b"shader")
            self.assertIn("pull request /private/var/cache with spaces", (root / "log").read_text())
            for name in ("oslog-1.log", "console-4.log"):
                archive.write_bytes(stream(record(name, b"binary\0log")))
                subprocess.run([ROOT / "scripts/logs.sh", "--archive", name, root / "out"], env=env, check=True)
                self.assertEqual((root / "out" / name).read_bytes(), b"binary\0log")
                self.assertIn("pull request /private/var/log/hakios/" + name, (root / "log").read_text())
            for state in ["error", "pending"]:
                result = subprocess.run([script, "/cache", root / "failed"], env=dict(env, FB_STATE=state, PULL_TIMEOUT="1"), stderr=subprocess.PIPE)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((root / "failed").exists())

    def test_metal_usb(self):
        with tempfile.TemporaryDirectory(dir=self.base) as tmp:
            root = Path(tmp)
            tools = root / "darwin/tools"
            userland = root / "darwin/userland"
            tools.mkdir(parents=True)
            userland.mkdir()
            metal = tools / "metal-cache-pull.sh"
            metal.write_bytes((ROOT / "darwin/tools/metal-cache-pull.sh").read_bytes())
            metal.chmod(0o755)
            for name in ["pull-dir.sh", "pull-unpack.py"]:
                (tools / name).symlink_to(ROOT / "darwin/tools" / name)
            (userland / "env.sh").write_text('OBJ="$TEST_ROOT/obj"; IOS_REPO="$TEST_ROOT"\n')
            (root / "obj/metal-cache-seed").mkdir(parents=True)
            (root / "obj/metal-cache-seed/old.stage").write_bytes(b"old")
            for name in ["db", "tmp"]:
                (root / (name + ".hkp")).write_bytes(stream(record(name + ".stage", name.encode()), record("partial.tmp", b"skip")))
            fake = root / "fastboot"
            fake.write_text('''#!/usr/bin/env python3
import os, sys, shutil
from pathlib import Path
root = Path(os.environ['TEST_ROOT'])
args = sys.argv[3:]
if args[0] == 'oem' and args[1].startswith('pull request '):
    (root / 'request').write_text('tmp' if '/tmp/' in args[1] else 'db')
elif args == ['oem', 'pull status']: print('(bootloader) ready', file=sys.stderr)
elif args[0] == 'get_staged': shutil.copyfile(root / ((root / 'request').read_text()+'.hkp'), args[1])
''')
            fake.chmod(0o755)
            env = dict(os.environ, FASTBOOT=str(fake), TEST_ROOT=str(root))
            subprocess.run([metal, "--usb"], env=env, check=True)
            out = root / "obj/metal-cache-seed"
            self.assertEqual({p.name for p in out.iterdir()}, {"old.stage", "db.stage", "tmp.stage"})

if __name__ == "__main__":
    unittest.main()
