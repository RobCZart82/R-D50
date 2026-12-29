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


fixture = SequenceTests()
data = fixture.boundary_image(127)
check(data, 0, b'Shadow steps=519 ae92=127 low=132 high=2 frames=16 nonzero=0\n')
check(fixture.boundary_image(126), 1,
      b'Shadow steps=516 ae92=126 low=131 high=2 frames=16 nonzero=0\n')
check(data[:-1], 2)
check(data+b'x', 2)
print('Synthetic shadow checks passed')
