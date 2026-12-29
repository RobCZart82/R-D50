from pathlib import Path
import tempfile
import unittest

from experiments.la32.run import stage


class SourceTests(unittest.TestCase):
    def test_refuse_modified_model_before_build(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder)
            out = source / 'out'
            out.mkdir()
            (source / 'la32.cpp').write_bytes(b'wrong version')
            with self.assertRaisesRegex(ValueError, 'revision'):
                stage(source, out)
            self.assertEqual(list(out.iterdir()), [])
