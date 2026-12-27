"""Compare four local diagnostic runs without saving or printing raw traces."""
import argparse
from dataclasses import dataclass
import re
import subprocess
import sys
import zipfile

if __package__:
    from .check import load, root
else:
    from check import load, root


@dataclass(frozen=True)
class Result:
    stop: str
    steps: int
    polls: tuple
    transfers: tuple
    first_io: str
    first_write: str
    ae92: tuple


def parse_run(completed, ae92_limit=0):
    """Check the probe's stop record even when it exits zero for an unknown opcode."""
    lines = completed.stdout.decode('ascii').splitlines()
    if completed.returncode == 3:
        raise ValueError('probe reached the instruction limit')
    if completed.returncode not in (0, 1) or not lines:
        raise ValueError(f'probe failed with exit code {completed.returncode}')
    stop, _, count = lines[-1].rpartition(' steps=')
    if not count.isdecimal() or not re.fullmatch(
            r'PC=[0-9a-f]{4} SP=[0-9a-f]{4}(?: IC22=[0-9a-f]{4})?'
            r'(?: data=[0-9a-f]{4} (?:read|write=[0-9a-f]{2}))?'
            r'(?: bank=unselected)? stop=(?:unsupported|unmapped|stack fault)', stop):
        raise ValueError('missing or malformed probe stop record')
    if (completed.returncode == 0) != stop.endswith('stop=unsupported'):
        raise ValueError('probe exit code disagrees with stop record')

    samples, transfers = [], []
    first_io = first_write = None
    ae92 = []
    for line in lines:
        if line.startswith('Injected F9BF read PC=ae38 '):
            if transfers:
                raise ValueError('unexpected poll after the follow-up transfer')
            samples.append(line.split('value=')[-1])
        elif line.startswith('Experimental ignored F800 follow-up '):
            transfers.append(line)
        elif line.startswith('Experimental ignored AE92'):
            match = re.fullmatch(r'Experimental ignored AE92 F800 write PC=ae92 value=([0-9a-f]{2})', line)
            if not match or len(transfers) != 1 or len(ae92) >= ae92_limit or first_io:
                raise ValueError('unexpected AE92 transfer')
            ae92.append(match[1])
        elif transfers and first_io is None and line.startswith('Experimental ignored write address='):
            # The E7 sink remains active after the F800 sequence.
            write = re.fullmatch(r'Experimental ignored write address=(e70[23]) value=([0-9a-f]{2})', line)
            if not write:
                raise ValueError('malformed E7 write record')
            first_io = write[1] + ' write'
            first_write = write[2]
    if transfers and first_io is None:
        fault = re.search(r' data=([ef][0-9a-f]{3} (?:read|write))', stop)
        if fault:
            first_io = fault[1]
    return Result(stop, int(count), tuple(samples), tuple(transfers), first_io or 'none', first_write or '', tuple(ae92))


def compare(image, probe, ae92_limit=0):
    baseline = None
    matches = True
    for mode in ('internal', 'mirror'):
        for polls in (0, 1):
            args = [probe, '--bank', '4', '--trace-f8-init', '--f9bf', '5a',
                    '--forward-f9bf', '--trace-f8-sequence', '--f8-retries', '0',
                    '--f9bf-polls', str(polls), '--after-f9bf', '00', '--forward-after-f9bf']
            if ae92_limit:
                args.extend(['--ae92-writes', str(ae92_limit)])
            if mode == 'mirror':
                args.append('--mirror')
            result = parse_run(subprocess.run(args, input=image, capture_output=True, timeout=15), ae92_limit)
            reached = (len(result.ae92) == ae92_limit and
                       result.polls == ('02',) * polls + ('00',) and
                       result.transfers == ('Experimental ignored F800 follow-up PC=ae3f value=00',))
            # Compare the actual write byte privately. Only display its direction.
            summary = re.sub(r'write=[0-9a-f]{2}', 'write', result.stop)
            count = f'ae92={len(result.ae92)} ' if ae92_limit else ''
            print(f'{mode} polls={polls} {count}transfer={"ok" if reached else "unconfirmed"} '
                  f'first_io={result.first_io} {summary} steps={result.steps}')
            # Each additional poll executes one absolute read and one BT.
            key = (result.stop, result.steps - 2 * polls, result.first_io, result.first_write, result.ae92)
            if baseline is None:
                baseline = key
            if not reached or key != baseline:
                matches = False
    return matches


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', help='local D-50 2.22 archive')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--trace-ae92', action='store_true', help='require one guarded AE92 transfer')
    group.add_argument('--ae92-writes', type=int, metavar='N', help='require N guarded AE92 writes (1-127)')
    args = parser.parse_args()
    if args.ae92_writes is not None and not 1 <= args.ae92_writes <= 127:
        parser.error('expected 1 to 127 AE92 writes')
    try:
        matches = compare(load(args.archive), root / 'build' / 'probe', args.ae92_writes or int(args.trace_ae92))
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.TimeoutExpired, SystemExit) as exc:
        print(f'Comparison incomplete: {exc}', file=sys.stderr)
        return 2
    print('Observed stops agree.' if matches else 'Stops differ or transfer was not confirmed.')
    return 0 if matches else 1


if __name__ == '__main__':
    raise SystemExit(main())
