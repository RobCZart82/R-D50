"""End-to-end diagnostic tests with synthetic instructions and no ROM files."""
import subprocess
import sys
import unittest

PROBE = sys.argv.pop(1)
FORWARD = ['--f9bf', '00', '--forward-f9bf']
TRACE = ['--trace-f8-sequence']


def probe(args, stores):
    image = bytearray(8192 + 65536 + 524288)
    image[0:2] = bytes([0, 1])
    code = bytearray([9, 0xf0, 0xbf, 0xf9, 9, 0xf1, 0, 0xf8])
    for low, value in stores:
        code.extend([0xb9, value, 9, 0xf1, low, 0xf8])
    code.extend([9, 0xf0, 0, 0xf8])
    image[256:256+len(code)] = code
    result = subprocess.run([PROBE, *args], input=image, capture_output=True, timeout=10)
    return result.returncode, result.stdout.decode()


class SequenceTests(unittest.TestCase):
    def test_one_pass(self):
        writes = list(enumerate([0, 17, 255, 0, 42]))
        status, log = probe(FORWARD + TRACE, writes + [(0, 99)])
        self.assertEqual(status, 1)
        self.assertEqual(log.count('F8 sequence'), 5)
        for low, value in writes:
            self.assertIn(f'F8 sequence address=f80{low} ignored value={value:02x}', log)
        self.assertIn('data=f800 write=63 stop=unmapped', log)

    def test_guards(self):
        self.assertEqual(probe(TRACE, [])[0], 2)
        self.assertIn('data=f9bf read stop=unmapped', probe([], [])[1])
        self.assertIn('data=f800 write=01 stop=unmapped', probe(FORWARD, [(0, 1)])[1])
        self.assertIn('data=f801 write=00 stop=unmapped', probe(FORWARD + TRACE, [(1, 0)])[1])
        self.assertIn('data=f800 read stop=unmapped', probe(FORWARD + TRACE, [])[1])


if __name__ == '__main__':
    unittest.main()
