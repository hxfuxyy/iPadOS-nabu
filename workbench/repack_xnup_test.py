from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import repack_xnup as repack


class RepackTest(unittest.TestCase):
    def test_apfs_metadata(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            source = root / 'source'
            (source / 'tree/bin').mkdir(parents=True)
            (source / 'tree/bin/tool').write_bytes(b'payload')
            (source / 'volume.txt').write_text('TestVolume\n')
            manifest = ('40750\t501\t20\tbin\n100751\t502\t21\tbin/tool\n'
                        '120777\t503\t22\tlink\tbin/tool\n')
            (source / 'manifest.txt').write_bytes(manifest.encode())
            for index in range(2):
                image = root / f'{index}.apfs'
                repack.pack_apfs_image(source, image)
                source = root / str(index)
                repack.unpack_apfs_image(image, source)
                self.assertEqual((source / 'manifest.txt').read_text(), manifest)
                self.assertEqual((source / 'volume.txt').read_text(), 'TestVolume\n')
                self.assertEqual((source / 'tree/bin/tool').read_bytes(), b'payload')

    def test_entries(self):
        entries = [('kernel', b'example', 7), ('usb-autoboot', b'1', 0)]
        self.assertEqual(repack.parse_xnup(repack.build_xnup(entries)), entries)
        with self.assertRaises(ValueError):
            repack.parse_xnup(repack.build_xnup(entries * 2))
        for name in ('a/b', 'a\\b', 'a:b', 'a\0b'):
            with self.assertRaises(ValueError):
                repack.build_xnup([(name, b'', 0)])

    def test_paths(self):
        with tempfile.TemporaryDirectory() as work:
            for name in ('../other', 'dir/../file', '/absolute', 'C:\\file', 'a\tb'):
                with self.assertRaises(ValueError):
                    repack.image_path(Path(work), name)


if __name__ == '__main__':
    unittest.main()
