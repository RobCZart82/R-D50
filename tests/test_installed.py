"""Only synthetic chip identities. Never access the real home directory."""
import hashlib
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
        for config in (header(127, 0, 262144), header(126, 262143, 1, next_store=True)):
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
