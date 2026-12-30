"""Only synthetic chip identities. Never access the real home directory."""
import hashlib
from contextlib import redirect_stdout
from io import StringIO
import subprocess
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools import check, check_installed as installed
from tools.prepare_checkpoint import header, input_path


class InstalledTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        home = Path(tmp.name)
        self.dest = input_path(home)
        self.dest.parent.mkdir(parents=True)
        self.chips = [bytes([i])*size for i, (_, size, _) in enumerate(check.expected, 1)]
        self.payload = b''.join(self.chips)
        identities = [(tag, size, hashlib.sha1(data).hexdigest())
                      for (tag, size, _), data in zip(check.expected, self.chips)]
        for mock in (patch.object(Path, 'home', return_value=home),
                     patch.object(check, 'expected', identities)):
            mock.start()
            self.addCleanup(mock.stop)

    def test_exact_input(self):
        for config in (header(127, 0, 262144), header(126, 262143, 1, next_store=True),
                       header(123, 0, 2, four_stores=True), header(123, 0, 2, paired=True)):
            data = config + self.payload
            self.dest.write_bytes(data)
            self.assertEqual(installed.read_input(), data)
            self.assertEqual(self.dest.read_bytes(), data)

    def test_invalid_input(self):
        with self.assertRaisesRegex(ValueError, 'unavailable'):
            installed.read_input()
        data = header(1, 262143, 1) + self.payload
        for bad in (data[:-1], data+b'x', b'?'+data[1:], data[:8]+b'\0'+data[9:],
                    b'RD50GAT1\x7f'+data[9:], data[:12]+b'\x02'+data[13:]):
            self.dest.write_bytes(bad)
            with self.assertRaises(ValueError):
                installed.read_input()

    def test_chip_mismatch(self):
        offset = 15
        for tag, size, _ in check.expected:
            data = bytearray(header(1, 0, 2) + self.payload)
            data[offset] ^= 1
            self.dest.write_bytes(data)
            with self.assertRaisesRegex(ValueError, tag):
                installed.read_input()
            offset += size

    def test_build_uses_no_private_data(self):
        data = header(2, 0, 100) + self.payload
        self.dest.write_bytes(data)
        with patch.object(subprocess, 'run') as build, patch.object(installed, 'run_checks',
                return_value=1) as checks, redirect_stdout(StringIO()):
            self.assertEqual(installed.main(), 1)
        probe, snapshot = checks.call_args.args
        self.assertEqual(snapshot, data)
        self.assertFalse(probe.parent.exists())
        self.assertEqual(build.call_args.args[0][-1], probe)
        self.assertNotIn(self.dest, build.call_args.args[0])
        self.assertNotIn('input', build.call_args.kwargs)
        self.assertEqual(self.dest.read_bytes(), data)

    def test_boundary_uses_verified_raw_input_only(self):
        data = header(127, 0, 100) + self.payload
        self.dest.write_bytes(data)
        for status in (0, 1):
            with patch.object(subprocess, 'run') as run, redirect_stdout(StringIO()) as output:
                run.side_effect = [None, subprocess.CompletedProcess([], status, b'Boundary result\n', b'')]
                self.assertEqual(installed.main(['--ae92-boundary']), status)
                self.assertEqual(run.call_count, 2)
                command = run.call_args.args[0]
                self.assertEqual(command[1:], ['--ae92-boundary'])
                self.assertEqual(run.call_args.kwargs['input'], self.payload)
                self.assertNotIn(str(self.dest), output.getvalue())
                self.assertIn('Boundary result', output.getvalue())
                self.assertFalse(command[0].exists())
                self.assertEqual(self.dest.read_bytes(), data)
        self.dest.write_bytes(data[:-1]+b'x')
        with patch.object(subprocess, 'run') as run, redirect_stdout(StringIO()):
            self.assertEqual(installed.main(['--ae92-boundary']), 2)
            run.assert_not_called()

    def test_optional_la32_observer(self):
        self.dest.write_bytes(header(1, 0, 100) + self.payload)
        with patch.object(subprocess, 'run') as run, redirect_stdout(StringIO()):
            run.side_effect = [None, subprocess.CompletedProcess([], 0, b'LA32 summary\n', b'')]
            self.assertEqual(installed.main(['--la32-bus']), 0)
            self.assertEqual(run.call_args.args[0][1:], ['--la32-bus'])
            self.assertEqual(run.call_args.kwargs['input'], self.payload)

    def test_port_window(self):
        self.dest.write_bytes(header(1, 0, 100) + self.payload)
        with patch.object(subprocess, 'run') as run, redirect_stdout(StringIO()):
            run.side_effect = [None, subprocess.CompletedProcess([], 0, b'Window summary\n', b'')]
            self.assertEqual(installed.main(['--port-window']), 0)
            self.assertEqual(run.call_args.args[0][1:], ['--port-window'])
            self.assertEqual(run.call_args.kwargs['input'], self.payload)

    def test_window_comparison(self):
        self.dest.write_bytes(header(1, 0, 100) + self.payload)
        with patch.object(subprocess, 'run') as run, redirect_stdout(StringIO()):
            run.side_effect = [None, subprocess.CompletedProcess([], 0, b'Window summary\n', b'')]
            self.assertEqual(installed.main(['--compare-8000']), 0)
            self.assertEqual(run.call_args.args[0][1:], ['--compare-8000'])
            self.assertEqual(run.call_args.kwargs['input'], self.payload)

    def test_failure_privacy(self):
        output = StringIO()
        with patch.object(subprocess, 'run') as run, redirect_stdout(output):
            self.assertEqual(installed.main(), 2)
            run.assert_not_called()
            self.dest.write_bytes(header(1, 0, 2) + self.payload)
            run.side_effect = FileNotFoundError('/private/compiler')
            self.assertEqual(installed.main(), 2)
            run.side_effect = subprocess.TimeoutExpired('/private/probe', 30)
            self.assertEqual(installed.run_checks('probe', installed.read_input()), 2)
            run.side_effect = None
            run.return_value = subprocess.CompletedProcess([], 2, b'secret', b'/private/error')
            self.assertEqual(installed.run_checks('probe', installed.read_input()), 2)
        self.assertNotIn('/private', output.getvalue())
        self.assertNotIn('secret', output.getvalue())
        self.assertNotIn(str(self.dest), output.getvalue())
