import hashlib
import io
import unittest
import zipfile
from unittest.mock import patch

from tools import check


def chip(tag, data):
    return tag, len(data), hashlib.sha1(data).hexdigest()


class PcmTests(unittest.TestCase):
    def load(self, parts, reference=b'lowerupper'):
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, 'w') as z:
            for i, data in enumerate([b'cpu', b'program'] + parts):
                z.writestr(f'nested/{i}', data)
        main = [chip('IC25', b'cpu'), chip('IC22', b'program'), chip('IC30', reference)]
        split = [chip('A', b'lower'), chip('B', b'upper')]
        with patch.object(check, 'expected', main), patch.object(check, 'halves', split):
            return check.load(archive)

    def test_equivalent_layouts(self):
        combined = self.load([b'lowerupper'])
        self.assertEqual(combined, b'cpuprogramlowerupper')
        self.assertEqual(self.load([b'upper', b'lower']), combined)
        self.assertEqual(self.load([b'upper', b'lowerupper']), combined)

    def test_missing_duplicate_corrupt(self):
        for parts in ([b'lower'], [b'upper']*2, [b'upper', b'lowEr']):
            with self.assertRaisesRegex(SystemExit, 'IC30'):
                self.load(parts)

    def test_recheck_combined_identity(self):
        with self.assertRaisesRegex(SystemExit, 'IC30'):
            self.load([b'lower', b'upper'], reference=b'upperlower')
