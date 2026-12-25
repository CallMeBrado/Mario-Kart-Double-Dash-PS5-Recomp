"""Run with python -B tests/store_release_test.py. No disc or console needed."""
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import store_release as store
import launch_art


class StoreTest(unittest.TestCase):
    def setUp(self):
        out = ROOT / "build" / "store-tests"
        out.mkdir(parents=True, exist_ok=True)
        temp = tempfile.TemporaryDirectory(dir=out)
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.setup = self.root / store.TITLE
        self.files = {key: key.encode() for key in store.RUNTIME + store.TEXT}
        for name in store.RUNTIME:
            path = self.setup / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(self.files[name])

    def test_reproducible_zip(self):
        store.check_tree(self.setup)
        a, b = self.root / "a.zip", self.root / "b.zip"
        store.write_zip(a, self.files)
        store.write_zip(b, self.files)
        self.assertEqual(store.verify_zip(a, self.files), store.verify_zip(b, self.files))
        with zipfile.ZipFile(a) as z:
            self.assertEqual(len(z.infolist()), 9)
            self.assertIn("PPSA94042/eboot.bin", z.namelist())
            self.assertIn("PPSA94042/sce_sys/pic0.dds", z.namelist())
            self.assertIn("PPSA94042/sce_sys/pic1.dds", z.namelist())
        with self.assertRaises(ValueError):
            store.verify_zip(a, {**self.files, "eboot.bin": b"other"})

    def test_backdrops(self):
        a, b = (self.setup / name for name in launch_art.BACKDROPS)
        self.assertEqual(len(launch_art.header()), 148)
        with self.assertRaises(ValueError):
            launch_art.validate(self.setup)
        image = launch_art.header() + bytes(3840 * 2160)
        a.write_bytes(image)
        b.write_bytes(image)
        launch_art.validate(self.setup)
        with b.open("r+b") as f:
            f.seek(-1, 2)
            f.write(b"x")
        with self.assertRaises(ValueError):
            launch_art.validate(self.setup)
        b.unlink()
        with self.assertRaises(ValueError):
            launch_art.validate(self.setup)

    def test_extras(self):
        for name in ("game.iso", "textures.zip", "port-settings.ini", "account.key",
                     "sce_sys/save.raw", "boot.log", "capture.png"):
            file = self.setup / name
            file.write_bytes(b"local")
            with self.subTest(name=name), self.assertRaises(ValueError):
                store.check_tree(self.setup)
            file.unlink()
        with self.assertRaises(ValueError):
            store.write_zip(self.root / "unsafe.zip", {**self.files, "../game.iso": b"oops"})
        unexpected = self.setup / "game"
        unexpected.mkdir()
        with self.assertRaises(ValueError):
            store.check_tree(self.setup)

    def test_link_and_missing(self):
        path = self.setup / "eboot.bin"
        path.unlink()
        with self.assertRaises(ValueError):
            store.check_tree(self.setup)
        try:
            path.symlink_to(self.setup / "sce_module/libc.prx")
        except OSError:
            return  # Some Windows hosts cannot create symbolic links.
        with self.assertRaises(ValueError):
            store.check_tree(self.setup)

    def test_injected_entry(self):
        path = self.root / "app.zip"
        store.write_zip(path, self.files)
        with zipfile.ZipFile(path, "a") as z:
            z.writestr("PPSA94042/game/game.iso", b"dummy")
        with self.assertRaises(ValueError):
            store.verify_zip(path, self.files)

    def test_version_and_production(self):
        info = {"titleId": store.TITLE, "attribute3": 524352, "contentVersion": "01.002.003"}
        wire = '#define REPORT_VERSION "1.2.3"'
        code = b"mkdd-ps5/1.2.3 kart.callmebrado.xyz GX OpenGL requested"
        self.assertEqual(store.version_for(info, wire, code), "1.2.3")
        for meta, header, app in ((info, wire, code + b"PS5Bench"), (info, "", code),
                                  ({**info, "titleId": "PPSA00000"}, wire, code)):
            with self.assertRaises(ValueError):
                store.version_for(meta, header, app)


if __name__ == "__main__":
    unittest.main()
