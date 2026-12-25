import tempfile
import unittest
import zipfile
from pathlib import Path
from tools import check

class InputTests(unittest.TestCase):
    def test_bad_rom(self):
        with tempfile.TemporaryDirectory() as tmp:
            archive = Path(tmp)/"test.zip"
            with zipfile.ZipFile(archive, "w") as z:
                z.writestr("d-50_222.ic22", bytes(65536))
            with self.assertRaisesRegex(SystemExit, "IC22"):
                check.load(archive)

    def test_artwork(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            self.assertEqual(list(check.artwork(folder)), [])
            logo = folder/"maker.svg"
            logo.write_text('<svg xmlns="http://www.w3.org/2000/svg"/>')
            self.assertEqual(list(check.artwork(folder)), ["maker"])
            logo.write_text("<html/>")
            with self.assertRaises(ValueError):
                list(check.artwork(folder))
