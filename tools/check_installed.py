"""Read-only checks for the private R-D50 Checkpoint input."""
import argparse
import hashlib
import sys
import subprocess
import tempfile
from pathlib import Path

if __package__:
    from . import check
    from .prepare_checkpoint import header, input_path
else:
    import check
    from prepare_checkpoint import header, input_path


HEADER_SIZE = len(header(1, 0, 1))


def read_input():
    size = HEADER_SIZE + sum(length for _, length, _ in check.expected)
    try:
        path = input_path(Path.home())
        if not path.is_file():
            raise ValueError('Checkpoint unavailable')
        with path.open('rb') as stream:
            data = stream.read(size + 1)
    except OSError:
        raise ValueError('Checkpoint unavailable') from None
    if len(data) != size:
        raise ValueError('Incorrect checkpoint size')

    first = int.from_bytes(data[9:12], 'little')
    length = int.from_bytes(data[12:15], 'little')
    config = header(data[8], first, length, next_store=data.startswith(b'RD50GAT1'),
                    four_stores=data.startswith(b'RD50SEQ1'), paired=data.startswith(b'RD50AB01'))
    if config != data[:HEADER_SIZE]:
        raise ValueError('Unknown checkpoint format')

    offset = HEADER_SIZE
    for tag, length, digest in check.expected:
        chip = memoryview(data)[offset:offset+length]
        if hashlib.sha1(chip).hexdigest() != digest:
            raise ValueError(f'Incorrect {tag} identity')
        offset += length
    return data


def run_checks(probe, data):
    """Run independent probes on a single verified snapshot, without a ZIP."""
    raw = data[HEADER_SIZE:]
    first = data[8] + 1
    count = 4 if data.startswith((b'RD50SEQ1', b'RD50AB01')) else 1
    last = first + count - 1
    tests = [('Survey', raw, '--survey-f9bf'),
             ('Installed playback', data, '--check-audition')]
    if last <= 127:
        for target in range(first, last + 1):
            suffix = f' {target}' if count > 1 else ''
            tests.extend([('Selected poll' + suffix, raw, '--f9bf-impact', str(target), '--at-store'),
                          ('Next transfer' + suffix, raw, '--ae92-route', str(target), '--test-flow')])
        tests.append(('Playback comparison', data, '--compare-audition'))

    status = run_probes(probe, tests)
    if status != 2 and last > 127:
        print('Next transfer and comparison unavailable at the store limit')
        return 1
    return status


def run_probes(probe, tests):
    status = 0
    for label, payload, *flags in tests:
        try:
            result = subprocess.run([probe, *flags], input=payload, capture_output=True, timeout=30)
        except (OSError, subprocess.TimeoutExpired):
            print(label, 'could not run')
            return 2
        if result.returncode not in (0, 1) or not result.stdout or result.stderr:
            print(label, 'probe error')
            return 2
        print(label, 'passed' if result.returncode == 0 else 'failed')
        print(result.stdout.decode('ascii'), end='')
        status = max(status, result.returncode)
    return status


def main(argv=()):
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--ae92-boundary', action='store_true',
                       help='Only compare guarded 126/127-store resets across four paths')
    modes.add_argument('--la32-bus', action='store_true',
                       help='Also classify bus accesses assuming a linear LA32 at F800')
    modes.add_argument('--port-window', action='store_true',
                       help='Trace experimental P0 ROM selection from reset')
    modes.add_argument('--compare-8000', action='store_true',
                       help='Compare two ROM windows on entry at 8000 after 127 stores')
    args = parser.parse_args(argv)
    try:
        data = read_input()
    except ValueError as exc:
        print(exc)
        return 2
    print('IC25 + IC22 v2.22 + IC30 verified')
    try:
        with tempfile.TemporaryDirectory() as tmp:
            probe = Path(tmp) / 'probe'
            source = check.root / 'source'
            subprocess.run(['/usr/bin/c++', '-std=c++17', '-O2', '-I', source / 'core',
                            source / 'cli/probe.cpp', '-o', probe],
                           check=True, capture_output=True, timeout=120)
            if args.port_window:
                return run_probes(probe, [('ROM windows', data[HEADER_SIZE:], '--port-window')])
            if args.compare_8000:
                return run_probes(probe, [('ROM windows', data[HEADER_SIZE:], '--compare-8000')])
            if args.la32_bus:
                return run_probes(probe, [('LA32 hypothesis', data[HEADER_SIZE:], '--la32-bus')])
            if args.ae92_boundary:
                return run_probes(probe, [('AE92 boundary', data[HEADER_SIZE:], '--ae92-boundary')])
            return run_checks(probe, data)
    except (OSError, subprocess.SubprocessError):
        print('Could not build the temporary probe. Check the C++17 command line tools.')
        return 2


if __name__ == '__main__':
    raise SystemExit(main(sys.argv[1:]))
