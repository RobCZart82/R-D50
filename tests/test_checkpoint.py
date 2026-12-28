"""Private input and Apple Silicon staging checks with synthetic bytes only."""
from pathlib import Path
import plistlib
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools import build_diagnostic as build
from tools import prepare_checkpoint as prep


class CheckpointTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_bounds(self):
        self.assertEqual(prep.header(127, 262143, 1),
                         b'RD50PCM1' + bytes([127, 255, 255, 3, 1, 0, 0]))
        for args in [(0, 0, 1), (128, 0, 1), (1, -1, 1), (1, 0, 0), (1, 1, 262144)]:
            with self.assertRaises(ValueError):
                prep.header(*args)

    def test_private_input(self):
        with patch.object(Path, 'home', return_value=self.root), patch.object(prep, 'load') as load:
            load.side_effect = SystemExit('missing')
            with self.assertRaises(SystemExit):
                prep.prepare('fixture', 1, 0, 1)
            self.assertFalse(prep.input_path(self.root).exists())
            load.side_effect = None
            load.return_value = b'synthetic'
            path = prep.prepare('fixture', 1, 0, 256)
            expected = prep.header(1, 0, 256) + b'synthetic'
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            with self.assertRaises(FileExistsError):
                prep.prepare('fixture', 2, 1, 10)
            self.assertEqual(path.read_bytes(), expected)
            prep.prepare('fixture', 2, 1, 10, replace=True)
            self.assertEqual(path.read_bytes(), prep.header(2, 1, 10) + b'synthetic')

    def test_distinct_bundle_and_private_test_home(self):
        interfaces = self.root / 'pluginterfaces'
        (interfaces / 'vst').mkdir(parents=True)
        (interfaces / 'vst/ivstaudioprocessor.h').touch()
        (interfaces / 'LICENSE.txt').touch()
        with patch.object(build, 'ROOT', self.root), patch.object(build.platform, 'system',
                return_value='Darwin'), patch.object(subprocess, 'run') as run:
            bundle = build.build(self.root, checkpoint=True)
        self.assertEqual(bundle.name, 'R-D50 Checkpoint.vst3')
        info = plistlib.loads((bundle / 'Contents/Info.plist').read_bytes())
        self.assertEqual(info['CFBundleIdentifier'], 'org.rd50.checkpoint.vst3')
        for index in (0, 4):
            self.assertIn('-DRD50_CHECKPOINT', run.call_args_list[index].args[0])
        for call in run.call_args_list[-3:]:
            self.assertFalse(Path(call.kwargs['env']['HOME']).exists())
        self.assertFalse(list(bundle.rglob('*.bin')))
