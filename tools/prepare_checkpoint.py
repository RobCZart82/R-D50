"""Write a private local input for R-D50 Checkpoint. Never stage it in the bundle."""
import argparse
from pathlib import Path
import tempfile
import subprocess

if __package__:
    from .check import load
else:
    from check import load


def input_path(home):
    return home / 'Library/Application Support/R-D50/checkpoint.bin'


def header(writes, first, length):
    if not (1 <= writes <= 127 and 0 <= first < first + length <= 262144):
        raise ValueError('Expected 1..127 stores and a nonempty region within 262144 words')
    return b'RD50PCM1' + bytes([writes]) + first.to_bytes(3, 'little') + length.to_bytes(3, 'little')


def prepare(archive, writes, first, length, *, replace=False, verify=False):
    config = header(writes, first, length)
    image = config + load(archive)
    if verify:
        probe = Path(__file__).resolve().parents[1] / 'build' / 'probe'
        try:
            result = subprocess.run([probe, '--check-audition'], input=image,
                                    capture_output=True, timeout=30)
        except (OSError, subprocess.TimeoutExpired) as exc:
            raise ValueError('Unable to run build/probe. Rebuild the probe and retry.') from exc
        if result.returncode == 1 and result.stdout == b'Checkpoint stereo=constant\n':
            raise ValueError('Constant PCM region. Select another region.')
        if result.returncode == 1 and result.stdout == b'Checkpoint load failed\n':
            raise ValueError('Checkpoint load failed. Check the AE92 reset path and store count.')
        if result.returncode or result.stdout != b'Checkpoint stereo=varying\n':
            raise ValueError('Unexpected audition result. Rebuild the probe and retry.')
    dest = input_path(Path.home())
    dest.parent.mkdir(parents=True, mode=0o700, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        stage = Path(tmp) / 'input'
        stage.write_bytes(image)
        stage.chmod(0o600)
        if replace:
            stage.replace(dest)
        else:
            # Atomically publish without overwriting an existing file.
            import os
            os.link(stage, dest)
    return dest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', type=Path)
    parser.add_argument('writes', type=int)
    parser.add_argument('first', type=int)
    parser.add_argument('length', type=int)
    parser.add_argument('--replace', action='store_true', help='Replace the previous private input')
    parser.add_argument('--verify', action='store_true', help='Require a varying stereo signal before saving')
    args = parser.parse_args()
    try:
        print(prepare(args.archive, args.writes, args.first, args.length, replace=args.replace, verify=args.verify))
    except FileExistsError:
        parser.error('Input already exists. Use --replace to change the selection.')
    except ValueError as exc:
        parser.error(str(exc))
