#!/usr/bin/env python3
"""Standalone image builder: synthetic inputs, independent unpacking, no device."""
import os
os.environ["SOURCE_DATE_EPOCH"] = "1795000000"
import importlib.util
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / 'darwin/tools/mk-hakios-img.py'
NABU_BOARD = ROOT / 'devices/nabu/board.dts'
spec = importlib.util.spec_from_file_location('hakios_img', TOOL)
hakios = importlib.util.module_from_spec(spec)
spec.loader.exec_module(hakios)

HFS_ARGS = ['dsudata=1', 'ufs_write=1', 'hfs=1', 'dsudata_id=' + 'a' * 64]

class Image(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(dir=ROOT)
        self.addCleanup(self.tmp.cleanup)
        self.d = Path(self.tmp.name)
        self.board = {'boot': {'cpus': 8, 'bootargs': ['ufs=2', 'thermal=1', 'touchscreen=1']}}
        self.kernel = b'\xcf\xfa\xed\xfe' + b'kernel' * 90
        self.root = bytes(32) + b'NXSB' + b'root' * 90
        self.loader = b'MZ' + b'loader' * 90
        for name, data in [('kernel', self.kernel), ('root', self.root), ('loader', self.loader),
                           ('SILICIUM_UEFI.fd', bytes(4096)), ('device-tree.dtb', b'test-dtb')]:
            (self.d / name).write_bytes(data)
        self.shim = struct.pack('<IIQQQQQQ4sI', 0, 0, 0x9fc00000, 4096, 0, 0, 0, 0, b'ARMd', 0)
        (self.d / 'BootShim.bin').write_bytes(self.shim)
        (self.d / 'board.dts').write_text('''/dts-v1/; / {
            name = "nabu";
            boot { cpus = <8>; bootargs = "ufs=2", "thermal=1", "touchscreen=1"; };
            uefi { fd-base = <0x9fc00000>; fd-size = <4096>; header-version = <1>; };
        };''')
        self.out = self.d / 'hakios.img'

    def run_builder(self, *args):
        return subprocess.run([sys.executable, str(TOOL), '--kernel', str(self.d / 'kernel'),
                               '--identity', '0123456789abcdef', '--root', str(self.d / 'root'), '--loader', str(self.d / 'loader'),
                               '--uefi', str(self.d), '--board-file', str(self.d / 'board.dts'),
                               '-o', str(self.out), *args], capture_output=True, text=True)

    def payload_entries(self, image):
        self.assertEqual(image[:8], b'ANDROID!')
        size = struct.unpack_from('<I', image, 8)[0]
        unzip = zlib.decompressobj(31)
        blob = unzip.decompress(image[2048:2048 + size])
        self.assertEqual(unzip.unused_data, b'test-dtb')
        self.assertEqual(blob[:len(self.shim)], self.shim)
        offset = len(self.shim) + 4096
        self.assertEqual(blob[offset:offset + 4], b'XNUP')
        end = offset + 8 + struct.unpack_from('<I', blob, offset + 4)[0]
        offset += 8
        entries = {}
        while offset + 24 <= end:
            name, size, reserved = struct.unpack_from('<16sII', blob, offset)
            name = name.rstrip(b'\0').decode()
            if not name:
                break
            self.assertEqual(reserved, 0)
            entries[name] = blob[offset + 24:offset + 24 + size]
            offset += 24 + (size + 15) // 16 * 16
        return entries

    def test_image_embeds_every_input_and_autoboot_without_usb_wait(self):
        result = self.run_builder()
        self.assertEqual(result.returncode, 0, result.stderr)
        image = self.out.read_bytes()
        entries = self.payload_entries(image)
        self.assertEqual(entries['kernel'], self.kernel)
        self.assertEqual(entries['ramdisk'], self.root)
        self.assertEqual(entries['loader.efi'], self.loader)
        self.assertIn('usb-autoboot', entries)
        self.assertNotIn('usb', entries)
        args = entries['cmdline'].rstrip(b'\0').decode().split()
        for arg in ('ufs=2', 'thermal=1', 'touchscreen=1', 'bootcpu=7', 'cpus=8',
                    'launchd_unsecure_cache=1', 'loader_return_after=2592000',
                    'identity=0123456789abcdef', '-v', *hakios.DSU_DEFAULTS):
            self.assertIn(arg, args)
        self.assertTrue(any(a.startswith('epoch=') for a in args))
        self.assertEqual(self.run_builder().returncode, 0)
        self.assertEqual(self.out.read_bytes(), image)

    def test_reset_on_return_only_omits_the_usb_autoboot_entry(self):
        result = self.run_builder()
        self.assertEqual(result.returncode, 0, result.stderr)
        entries = self.payload_entries(self.out.read_bytes())
        self.assertEqual(entries.pop('usb-autoboot'), b'1\0')

        result = self.run_builder('--reset-on-return')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.payload_entries(self.out.read_bytes()), entries)

    def test_xnup_is_the_payload_of_the_boot_image_and_needs_no_uefi(self):
        xnup = self.d / 'hakios.xnup'
        result = self.run_builder('--xnup', str(xnup))
        self.assertEqual(result.returncode, 0, result.stderr)
        data = xnup.read_bytes()
        self.assertEqual(data[:4], b'XNUP')
        self.assertEqual(struct.unpack_from('<I', data, 4)[0], len(data) - 8)
        image = self.out.read_bytes()
        size = struct.unpack_from('<I', image, 8)[0]
        blob = zlib.decompressobj(31).decompress(image[2048:2048 + size])
        start = len(self.shim) + 4096
        self.assertEqual(blob[start:start + len(data)], data)

        self.out.unlink()
        (self.d / 'SILICIUM_UEFI.fd').unlink()
        result = subprocess.run([sys.executable, str(TOOL), '--kernel', str(self.d / 'kernel'),
                                 '--identity', '0123456789abcdef', '--root', str(self.d / 'root'),
                                 '--loader', str(self.d / 'loader'), '--board-file', str(self.d / 'board.dts'),
                                 '--xnup', str(xnup)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(xnup.read_bytes(), data)
        self.assertFalse(self.out.exists())

    def test_defaults_are_replaced_once(self):
        args = hakios.boot_arguments(self.board, '0123456789ABCDEF', 3600, ['thermal=2']).split()
        self.assertIn('thermal=2', args)
        self.assertNotIn('thermal=1', args)
        self.assertIn('identity=0123456789abcdef', args)
        self.assertIn('loader_return_after=3600', args)

    def test_nabu_defaults_enable_verified_features_within_kernel_budget(self):
        board = hakios.boardfile.parse(NABU_BOARD.read_text(), hakios.boards.BOARD_SCHEMA)
        args = hakios.boot_arguments(board, '0123456789abcdef', 2592000).split()
        for arg in ('fb_hz=120', 'fb_flip=1', 'fb_flip_map=1', 'adreno_dcvs=1',
                    'hall=1', 'rotate=1', 'usbnet=1', 'adsp=1', 'sound=1',
                    'identity=0123456789abcdef'):
            self.assertIn(arg, args)
        metal = (NABU_BOARD.parent / 'metal.args').read_text().split()
        for arg in ('metal_a640_retile=1', 'metal_gmem_draws=20'):
            self.assertIn(arg, metal)
        self.assertFalse(any(arg.startswith('metal_') for arg in args))
        keys = {arg.split('=', 1)[0] for arg in args}
        self.assertTrue(keys.isdisjoint({'cpu_gov', 'dsudata_id'}))
        self.assertTrue(set(hakios.DSU_DEFAULTS).issubset(args))
        self.assertLess(hakios.kernel_cmdline_upper_bound(args), 608)

    def test_nabu_can_pack_explicit_identity_and_keep_loader_only_arguments(self):
        board = hakios.boardfile.parse(NABU_BOARD.read_text(), hakios.boards.BOARD_SCHEMA)
        command = hakios.boot_arguments(board, '0123456789abcdef', 2592000, HFS_ARGS)
        args = command.split()
        self.assertTrue(set(HFS_ARGS).issubset(args))
        self.assertEqual(sum(arg.startswith('dsudata=') for arg in args), 1)
        self.assertIn('loader_return_after=2592000', args)
        self.assertLess(hakios.kernel_cmdline_upper_bound(args), 608)
        forwarded = [arg for arg in args if not arg.startswith(('dsudata_id=', 'loader_return_after='))]
        self.assertEqual(hakios.kernel_cmdline_upper_bound(args), hakios.kernel_cmdline_upper_bound(forwarded))
        with self.assertRaisesRegex(ValueError, 'kernel command line'):
            hakios.boot_arguments(board, '0123456789abcdef', 2592000, [*HFS_ARGS, 'pull=' + '1' * 120])

    def test_kernel_budget_counts_utf8_bytes_at_the_limit(self):
        defaults = hakios.boot_arguments(self.board, '0123456789abcdef', 3600).split()
        room = 607 - hakios.kernel_cmdline_upper_bound(defaults) - len(' x=')
        value = 'é' * (room // 2) + 'a' * (room % 2)
        args = hakios.boot_arguments(self.board, '0123456789abcdef', 3600, ['x=' + value]).split()
        self.assertEqual(hakios.kernel_cmdline_upper_bound(args), 607)
        with self.assertRaisesRegex(ValueError, '608 bytes'):
            hakios.boot_arguments(self.board, '0123456789abcdef', 3600, ['x=' + value + 'a'])

    def test_size_cap_and_bad_inputs_preserve_existing_output(self):
        self.out.write_bytes(b'previous image')
        result = self.run_builder('--max-boot-size', '2048')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('exceeds download cap', result.stderr)
        self.assertEqual(self.out.read_bytes(), b'previous image')
        (self.d / 'root').write_bytes(b'not APFS')
        self.assertNotEqual(self.run_builder().returncode, 0)
        self.assertEqual(self.out.read_bytes(), b'previous image')

    def test_invalid_arguments_are_refused(self):
        for args in (['bootcpu=0'], ['ufs=1'], ['x=' + 'a' * 650],
                     ['loader_return_after=0'], ['identity=bad']):
            with self.subTest(args=args), self.assertRaises(ValueError):
                hakios.boot_arguments(self.board, '0123456789abcdef', 3600, args)
        for seed, seconds in [('bad', 10), ('0123456789abcdef', 0)]:
            with self.assertRaises(ValueError):
                hakios.boot_arguments(self.board, seed, seconds)

    def test_large_root_is_rejected_before_packing(self):
        with (self.d / 'root').open('r+b') as root:
            root.truncate(64 * 1024 * 1024)
        result = self.run_builder()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('62 MiB nabu limit', result.stderr)
        self.assertFalse(self.out.exists())

if __name__ == '__main__':
    unittest.main()
