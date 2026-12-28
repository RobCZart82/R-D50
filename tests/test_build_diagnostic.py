"""Check staging and command ordering without requiring a Mac or SDK."""
from pathlib import Path
import plistlib
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools import build_diagnostic as diagnostic


class BuildTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='build test ')
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.sdk = self.root / 'sdk'
        interfaces = self.sdk / 'pluginterfaces'
        (interfaces / 'vst').mkdir(parents=True)
        (interfaces / 'vst/ivstaudioprocessor.h').touch()
        (interfaces / 'LICENSE.txt').write_text('test license')
        for change in (patch.object(diagnostic, 'ROOT', self.root),
                       patch.object(diagnostic.platform, 'system', return_value='Darwin')):
            change.start()
            self.addCleanup(change.stop)

    def test_native_bundle_entry_and_verification(self):
        with patch.object(subprocess, 'run') as run:
            bundle = diagnostic.build(self.sdk)
        contents = bundle / 'Contents'
        info = plistlib.loads((contents / 'Info.plist').read_bytes())
        binary = contents / 'MacOS' / info['CFBundleExecutable']
        self.assertEqual(info['CFBundleIdentifier'], 'org.rd50.diagnostic.vst3')
        self.assertEqual((contents / 'Resources/Steinberg-LICENSE.txt').read_text(), 'test license')
        commands = [call.args[0] for call in run.call_args_list]
        self.assertTrue(all(call.kwargs['check'] for call in run.call_args_list))
        self.assertEqual(commands[0][-1], binary)
        self.assertIn('-bundle', commands[0])
        self.assertEqual(commands[1], ['xcrun', 'lipo', binary, '-verify_arch', 'arm64'])
        self.assertEqual(commands[2], ['codesign', '--force', '--sign', '-', bundle])
        self.assertEqual(commands[3], ['codesign', '--verify', '--strict', bundle])
        for cmd in (commands[0], commands[4]):
            self.assertEqual(cmd[:4], ['xcrun', 'clang++', '-arch', 'arm64'])
        self.assertEqual(commands[-1], [bundle.parent / 'diagnostic-host', bundle])

    def test_reject_failed_verification_before_loading(self):
        for index in (1, 2, 3):
            with self.subTest(index=index), patch.object(subprocess, 'run') as run:
                run.side_effect = [None]*index + [subprocess.CalledProcessError(1, 'check')]
                with self.assertRaises(subprocess.CalledProcessError):
                    diagnostic.build(self.sdk)
                self.assertEqual(run.call_count, index+1)
