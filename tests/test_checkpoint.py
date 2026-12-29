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

    def test_next_store_always_preflights_and_protects_existing_input(self):
        self.assertEqual(prep.header(126, 0, 2, next_store=True)[:8], b'RD50GAT1')
        with self.assertRaises(ValueError):
            prep.header(127, 0, 2, next_store=True)
        with patch.object(Path, 'home', return_value=self.root), patch.object(
                prep, 'load', return_value=b'synthetic'), patch.object(subprocess, 'run') as run:
            dest = prep.prepare('fixture', 1, 0, 2)
            old = dest.read_bytes()
            # A direct-mode probe result cannot approve the gate.
            run.return_value = subprocess.CompletedProcess([], 0, b'Checkpoint stereo=varying\n')
            with self.assertRaises(ValueError):
                prep.prepare('fixture', 1, 0, 2, next_store=True, replace=True)
            self.assertEqual(dest.read_bytes(), old)
            run.return_value = subprocess.CompletedProcess([], 0, b'Checkpoint stereo=varying next-store=accepted\n')
            prep.prepare('fixture', 1, 0, 2, next_store=True, replace=True)
            self.assertEqual(dest.read_bytes(), b'RD50GAT1'+old[8:])
            self.assertEqual(run.call_args.kwargs['input'], dest.read_bytes())

    def test_preflight_before_replace(self):
        with patch.object(Path, 'home', return_value=self.root), patch.object(
                prep, 'load', return_value=b'synthetic'), patch.object(subprocess, 'run') as run:
            dest = prep.prepare('fixture', 1, 0, 5)
            old = dest.read_bytes()
            for code, output in [(1, b'Checkpoint stereo=constant\n'), (1, b'Checkpoint load failed\n'),
                                 (0, b'unexpected'), (2, b''), (1, b'Checkpoint stereo=varying\n')]:
                run.return_value = subprocess.CompletedProcess([], code, output)
                with self.assertRaises(ValueError):
                    prep.prepare('fixture', 2, 1, 10, replace=True, verify=True)
                self.assertEqual(dest.read_bytes(), old)
            run.side_effect = subprocess.TimeoutExpired('probe', 30)
            with self.assertRaises(ValueError):
                prep.prepare('fixture', 2, 1, 10, replace=True, verify=True)
            self.assertEqual(dest.read_bytes(), old)
            run.side_effect = None
            run.return_value = subprocess.CompletedProcess([], 0, b'Checkpoint stereo=varying\n')
            prep.prepare('fixture', 2, 1, 10, replace=True, verify=True)
            self.assertEqual(run.call_args.kwargs['input'], dest.read_bytes())
            self.assertNotEqual(dest.read_bytes(), old)

    def test_four_store_preflight(self):
        for args in (dict(writes=124), dict(writes=1, next_store=True)):
            with self.assertRaises(ValueError):
                prep.header(first=0, length=2, four_stores=True, **args)
        with patch.object(Path, 'home', return_value=self.root), patch.object(prep, 'load',
                return_value=b'fixture'), patch.object(subprocess, 'run') as run:
            dest = prep.prepare('fixture', 1, 0, 2)
            original = dest.read_bytes()
            run.return_value = subprocess.CompletedProcess([], 0, b'Checkpoint stereo=varying next-store=accepted\n')
            with self.assertRaises(ValueError):
                prep.prepare('fixture', 123, 0, 2, four_stores=True, replace=True)
            self.assertEqual(dest.read_bytes(), original)
            run.return_value.stdout = b'Checkpoint stereo=varying cycle=4\n'
            prep.prepare('fixture', 123, 0, 2, four_stores=True, replace=True)
            self.assertEqual(dest.read_bytes()[:9], b'RD50SEQ1\x7b')
            self.assertEqual(dest.read_bytes(), run.call_args.kwargs['input'])

    def test_window_pair_requires_comparison(self):
        for kwargs in (dict(writes=124), dict(writes=1, four_stores=True),
                       dict(writes=1, next_store=True)):
            with self.assertRaises(ValueError):
                prep.header(first=0, length=2, paired=True, **kwargs)
        for start, width in ((262141, 2), (0, 1)):
            with self.assertRaises(ValueError):
                prep.header(1, start, width, paired=True)
        with patch.object(Path, 'home', return_value=self.root), patch.object(prep, 'load',
                return_value=b'fixture'), patch.object(subprocess, 'run') as run:
            dest = prep.prepare('fixture', 1, 0, 2)
            before = dest.read_bytes()
            run.return_value = subprocess.CompletedProcess([], 1, b'Paired windows unavailable\n')
            with self.assertRaisesRegex(ValueError, 'windows'):
                prep.prepare('fixture', 1, 0, 2, paired=True, replace=True)
            self.assertEqual(dest.read_bytes(), before)
            run.return_value = subprocess.CompletedProcess([], 0, b'Audition windows=2 stereo=matched triggers=5\n')
            prep.prepare('fixture', 123, 262140, 2, paired=True, replace=True)
            self.assertEqual(run.call_args.args[0][-1], '--compare-audition')
            self.assertEqual(dest.read_bytes(), run.call_args.kwargs['input'])
            self.assertEqual(dest.read_bytes()[:8], b'RD50AB01')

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
        host_calls = [call for call in run.call_args_list if 'env' in call.kwargs]
        self.assertEqual([call.args[0][-1] == '--reject' for call in host_calls],
                         [True, True, False, True, False, True, False, True, False])
        self.assertEqual(host_calls[-1].args[0][-1], '--paired')
        for call in host_calls:
            self.assertFalse(Path(call.kwargs['env']['HOME']).exists())
        self.assertFalse(list(bundle.rglob('*.bin')))
