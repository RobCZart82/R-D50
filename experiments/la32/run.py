# SPDX-License-Identifier: GPL-3.0-only
"""Build a temporary, local-only LA32 co-simulation from verified sources."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))
from tools.check import load

EXPECTED = {
    'la32.cpp': 'cd1ab374ac777042ac1d2fb0e1c47fb4c8fc83e78cc4fbf54ad94f565324315c',
    'la32.h': 'd4f737025fd3580bf15704fa9f2223b84cd2cda51b1a1c636bead5d18bce83db',
}


def stage(source, temp):
    for name, digest in EXPECTED.items():
        with (source / name).open('rb') as stream:
            content = stream.read(100001)
        if hashlib.sha256(content).hexdigest() != digest:
            raise ValueError('Unexpected LA32 revision. Check the commit and LF endings.')
        (temp / name).write_bytes(content)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('model', type=Path, help='Directory containing la32.cpp and la32.h')
    parser.add_argument('--archive', type=Path, help='Optional private 2.22 archive')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        temp = Path(folder)
        stage(args.model, temp)
        exe = temp / 'shadow'
        subprocess.run(['/usr/bin/c++', '-std=c++17', '-O2', '-I', ROOT / 'source/core',
                        '-I', temp, HERE / 'shadow.cpp', temp / 'la32.cpp', '-o', exe],
                       check=True, timeout=120)
        subprocess.run([sys.executable, HERE / 'verify.py', exe], check=True, timeout=120)
        if args.archive is None:
            return 0
        data = load(args.archive)
        return subprocess.run([exe], input=data, timeout=30).returncode


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (OSError, zipfile.BadZipFile, ValueError, subprocess.SubprocessError) as error:
        print(str(error) if isinstance(error, ValueError) else 'Local LA32 check failed')
        raise SystemExit(2)
