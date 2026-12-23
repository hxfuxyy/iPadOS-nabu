#!/usr/bin/env python3
"""Offline image tests: python3 -m unittest discover -s darwin/tools -p 'test_mkimage26.py'."""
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

class SelectionTests(unittest.TestCase):
    def test_pruned_selection_keeps_complete_blackpearl_package(self):
        package = ('System/Library/PrivateFrameworks/MCCKitCategorization.framework/'
                   'BlackPearlAssets/assets_BLACKPEARL_SPARROW/BlackPearlModelPackage/BlackPearl.mlpackage')
        package_files = {
            f'{package}/Manifest.json': 617,
            f'{package}/Data/com.apple.CoreML/model.mlmodel': 1024,
            f'{package}/Data/com.apple.CoreML/weights/weight.bin': 3_185_600,
            f'{package}/Data/nested.mlmodelc/fr.lproj/resource.dat': 5 << 20,
        }
        for name in ('BlackPearlTS', 'BlackPearlSender'):
            other = f'{Path(package).parent.parent}/{name}ModelPackage/{name}.mlpackage'
            package_files[f'{other}/Data/com.apple.CoreML/weights/weight.bin'] = 2_351_576
        other_files = {
            f'{package}.backup/Data/com.apple.CoreML/weights/weight.bin': 1024,
            f'{Path(package).parent}/Other.mlpackage/Data/weights/weight.bin': 1024,
        }
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'rootfs'
            for rel, size in (package_files | other_files).items():
                file = root / rel
                file.parent.mkdir(parents=True, exist_ok=True)
                with file.open('wb') as out:
                    out.truncate(size)
            with patch.multiple(image, ROOT=str(root), I=temp, METAL=False), patch.dict(os.environ, clear=True):
                selected = {rel for rel, _ in image.selection(minimal=False) if not image.pruned(rel)}
        self.assertEqual(selected, set(package_files))

    def test_pruned_selection_keeps_spotlight_canned_models(self):
        base = 'System/Library/PrivateFrameworks/SpotlightResources.framework/RequiredAssets_root.bundle/AssetData'
        kept = {
            f'{base}/spotlightservices/spotlight_l2.mlmodelc/_B0000.DAT': 2 << 20,
            f'{base}/spotlightservices/spotlight_l2.mlmodelc/coremldata.bin': 4096,
            f'{base}/spotlightservices/spotlight_l3_ios.mlmodelc/weights/weight.bin': 600_000,
            f'{base}/333/suggestions_blending.mlmodelc/_B0000.DAT': 2 << 20,
        }
        skipped = {
            'System/Library/PrivateFrameworks/SpotlightResources.framework/RequiredAssets_en.bundle/AssetData/qu/U2Head.mlmodelc/coremldata.bin': 1024,
        }
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'rootfs'
            for rel, size in (kept | skipped).items():
                file = root / rel
                file.parent.mkdir(parents=True, exist_ok=True)
                with file.open('wb') as out:
                    out.truncate(size)
            with patch.multiple(image, ROOT=str(root), I=temp, METAL=False), patch.dict(os.environ, clear=True):
                selected = {rel for rel, _ in image.selection(minimal=False) if not image.pruned(rel)}
        self.assertEqual(selected, set(kept))

    def test_pruned_selection_keeps_handwriting_models(self):
        base = 'System/Library/PrivateFrameworks/CoreHandwriting.framework'
        kept = {
            f'{base}/gd.bundle/model.espresso.net': 5876,
            f'{base}/gd.bundle/model.espresso.shape': 2053,
            f'{base}/gd.bundle/model.espresso.weights': 874_376,
            f'{base}/ctc_latn.bundle/model.espresso.weights': 10_670_976,
            f'{base}/ctc_latn.bundle/coremldata.bin': 395,
        }
        skipped = {
            'System/Library/PrivateFrameworks/FRC.framework/Networks/flow.H12.espresso.hwx': 1024,
            'System/Library/PrivateFrameworks/TextRecognition.framework/a.bundle/model.espresso.weights': 1024,
        }
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'rootfs'
            for rel, size in (kept | skipped).items():
                file = root / rel
                file.parent.mkdir(parents=True, exist_ok=True)
                with file.open('wb') as out:
                    out.truncate(size)
            with patch.multiple(image, ROOT=str(root), I=temp, METAL=False), patch.dict(os.environ, clear=True):
                selected = {rel for rel, _ in image.selection(minimal=False) if not image.pruned(rel)}
        self.assertEqual(selected, set(kept))

    def test_links_into_the_unpacked_tree_point_at_the_phone_path(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'rootfs'
            bundles = root / 'System/Library/LocationBundles'
            bundles.mkdir(parents=True)
            (bundles / 'Weather.framework').symlink_to(root / 'System/Library/PrivateFrameworks/Weather.framework')
            (bundles / 'FMF.framework').symlink_to('../PrivateFrameworks/FMF.framework')
            (bundles / 'Other.bundle').symlink_to('/private/var/Other.bundle')
            with patch.multiple(image, ROOT=str(root)):
                found = dict(image.links(minimal=False))
        self.assertEqual(found, {
            'System/Library/LocationBundles/Weather.framework': '/System/Library/PrivateFrameworks/Weather.framework',
            'System/Library/LocationBundles/FMF.framework': '../PrivateFrameworks/FMF.framework',
            'System/Library/LocationBundles/Other.bundle': '/private/var/Other.bundle',
        })


class WallpaperTests(unittest.TestCase):
    def setUp(self):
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

    def test_os_selects_fluidity_dynamic_on_ipados18(self):
        (self.work / image.MERCURY_EXTENSION / 'Celosia.metallib').unlink()
        (self.work / image.MERCURY_EXTENSION / 'default.fluidity').touch()
        self.select('os')
        self.assertEqual(self.marker.read_text(), 'com.apple.MercuryPoster\nfluidity.dynamic\n')
        self.assertEqual(self.defaults.read_bytes(), self.original)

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
