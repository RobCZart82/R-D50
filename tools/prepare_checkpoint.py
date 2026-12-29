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


def header(writes, first, length, *, next_store=False, four_stores=False, paired=False):
    if not (1 <= writes <= 127 and 0 <= first < first + length <= 262144):
        raise ValueError('Expected 1..127 stores and a nonempty region within 262144 words')
    if paired:
        if next_store or four_stores or writes > 123 or length < 2 or first + 2*length > 262144:
            raise ValueError('Paired windows require 1..123 writes and two adjacent ranges of at least two words')
        magic = b'RD50AB01'
    elif four_stores:
        if next_store or writes > 123:
            raise ValueError('The four-store cycle requires 1..123 boot stores and no --next-store')
        magic = b'RD50SEQ1'
    elif next_store and writes == 127:
        raise ValueError('The next-store gate requires 1..126 boot stores')
    else:
        magic = b'RD50GAT1' if next_store else b'RD50PCM1'
    return magic + bytes([writes]) + first.to_bytes(3, 'little') + length.to_bytes(3, 'little')


def prepare(archive, writes, first, length, *, replace=False, verify=False, next_store=False, four_stores=False, paired=False):
    config = header(writes, first, length, next_store=next_store, four_stores=four_stores, paired=paired)
    image = config + load(archive)
    if verify or next_store or four_stores or paired:
        probe = Path(__file__).resolve().parents[1] / 'build' / 'probe'
        try:
            flag = '--compare-audition' if paired else '--check-audition'
            result = subprocess.run([probe, flag], input=image,
                                    capture_output=True, timeout=30)
        except (OSError, subprocess.TimeoutExpired) as exc:
            raise ValueError('Unable to run build/probe. Rebuild the probe and retry.') from exc
        if result.returncode == 1 and result.stdout == b'Checkpoint stereo=constant\n':
            raise ValueError('Constant PCM region. Select another region.')
        if result.returncode == 1 and result.stdout == b'Checkpoint load failed\n':
            raise ValueError('Checkpoint load failed. Check the AE92 reset path and store count.')
        expected = b'Checkpoint stereo=varying' + (b' next-store=accepted' if next_store else b'')
        if four_stores:
            expected += b' cycle=4'
        if paired:
            if result.returncode == 1 and result.stdout == b'Paired windows unavailable\n':
                raise ValueError('Check both PCM windows and whether the four post-boot writes vary.')
            expected = b'Audition windows=2 stereo=matched triggers=5'
        if result.returncode or result.stdout != expected + b'\n':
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
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--paired-windows', dest='paired', action='store_true',
                       help='Compare four writes to select two adjacent windows. Length is per window.')
    modes.add_argument('--four-stores', action='store_true',
                       help='Advance through four guarded transfers, then rewind')
    modes.add_argument('--next-store', action='store_true',
                        help='Require a bounded AE92 replay on Note On and verify before saving')
    args = parser.parse_args()
    try:
        print(prepare(args.archive, args.writes, args.first, args.length,
                      replace=args.replace, verify=args.verify, next_store=args.next_store,
                      four_stores=args.four_stores, paired=args.paired))
    except FileExistsError:
        parser.error('Input already exists. Use --replace to change the selection.')
    except ValueError as exc:
        parser.error(str(exc))
