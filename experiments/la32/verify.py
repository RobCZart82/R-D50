# SPDX-License-Identifier: GPL-3.0-only
"""Standalone synthetic integration test. No external files in the normal test suite."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
# probe_sequence consumes the first argument when imported.
executable = Path(sys.argv[1]).resolve()
from tests.probe_sequence import SequenceTests


def check(image, code, message=b''):
    p = subprocess.run([executable], input=image, capture_output=True, timeout=30)
    if (p.returncode, p.stdout, p.stderr) != (code, message, b''):
        raise SystemExit('Unexpected external model result')


subprocess.run([executable, "--output-control"], check=True, stdin=subprocess.DEVNULL, timeout=10)
fixture = SequenceTests()
data = fixture.boundary_image(127)
# Distinct target, rate and direction on the two slots expose swapped bytes.
pattern = bytearray(data)
setup = bytes(b for i, v in enumerate((0xa5, 0x31, 0x13, 0x72, 0x49))
              for b in (0xb9, v, 9, 0xf1, i, 0xf8))
setup += bytes([9, 0xf0, 0xbf, 0xf9, 0x2c, 0x38, 0xae])
pattern[0x108:0x108+len(setup)] = setup
check(pattern, 0, b'Shadow steps=524 ae92=127 low=132 high=2 frames=16 nonzero=0\n')
check(data, 0, b'Shadow steps=519 ae92=127 low=132 high=2 frames=16 nonzero=0\n')
check(fixture.boundary_image(126), 1,
      b'Shadow steps=516 ae92=126 low=131 high=2 frames=16 nonzero=0\n')
check(data[:-1], 2)
check(data+b'x', 2)
print('Synthetic shadow checks passed')
