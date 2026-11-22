#!/usr/bin/env python3
"""Offline wallpaper image tests: python3 -m unittest discover -s darwin/tools -p 'test_mkimage26.py'."""
import importlib.util
import os
from pathlib import Path
import plistlib
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('mkimage26', Path(__file__).with_name('mkimage26.py'))
image = importlib.util.module_from_spec(spec)
spec.loader.exec_module(image)


class WallpaperTests(unittest.TestCase):
    def setUp(self):
        # All writes stay in the worktree, including when TMPDIR is elsewhere.
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[2])
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.work = self.root / 'image'
        self.wallpaper = self.work / 'Library/Wallpaper'
        self.wallpaper.mkdir(parents=True)
        self.source = self.root / 'source.plist'
        self.original = plistlib.dumps({'default': {'wallpaperIdentifier': 7570,
            'collectionIdentifier': '62879BFA-F700-4384-83E1-7AD1CC0D081E'}, 'other': 'preserve'})
        self.source.write_bytes(self.original)
        self.defaults = self.wallpaper / 'DefaultWallpapers~ipad.plist'
        os.link(self.source, self.defaults)
        extension = self.work / image.MERCURY_EXTENSION
        extension.mkdir(parents=True)
        for name in ('Info.plist', 'MercuryPosterExtension', 'default.metallib', 'Celosia.metallib'):
            (extension / name).touch()
        self.marker = self.work / image.OS_POSTER_MARKER

    def select(self, mode):
        with patch.object(image, 'WORK', str(self.work)), patch.dict(os.environ, WALLPAPER=mode):
            image.default_wallpaper()
        self.assertEqual(self.source.read_bytes(), self.original)

    def test_os_preserves_legacy_mapping_and_selects_procedural_poster(self):
        self.select(' OS ')
        self.assertTrue(self.marker.is_file())
        self.assertEqual(self.defaults.read_bytes(), self.original)
        self.select('default')
        self.assertFalse(self.marker.exists())
        self.assertEqual(self.defaults.read_bytes(), self.original)

    def test_os_marker_never_writes_through_source_hardlink(self):
        os.link(self.source, self.marker)
        self.select('os')
        self.assertIn('celosia.timeOfDay', self.marker.read_text())

    def test_stripe_after_os_replaces_mapping_without_mutating_rootfs(self):
        self.select('os')
        self.select('blue')
        self.assertFalse(self.marker.exists())
        data = plistlib.loads(self.defaults.read_bytes())
        self.assertEqual(data['default'], {'wallpaperIdentifier': 7390,
                                         'collectionIdentifier': image.STRIPE_COLLECTION})
        self.assertEqual(data['other'], 'preserve')

    def test_os_rejects_missing_celosia_shader(self):
        (self.work / image.MERCURY_EXTENSION / 'Celosia.metallib').unlink()
        with self.assertRaisesRegex(SystemExit, 'Celosia.metallib'):
            self.select('os')
        self.assertFalse(self.marker.exists())

    def test_unknown_wallpaper_is_rejected(self):
        with self.assertRaises(SystemExit):
            self.select('not-a-wallpaper')


if __name__ == '__main__':
    unittest.main()
