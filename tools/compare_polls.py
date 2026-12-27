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
    ae92_steps: tuple
    ram: str


def layout_report(lines, requested, steps, stop):
    """Only carry validated metadata into the shareable summary."""
    reports = [line for line in lines if line.startswith('Register RAM')]
    if len(reports) != int(requested):
        raise ValueError('missing or unexpected register RAM report')
    if not requested:
        return ''
    if reports[0] == 'Register RAM matched through stop':
        return 'matched'
    delta = re.fullmatch(
        r'Register RAM difference step=([0-9]{1,5}) PC=([0-9a-f]{4}) '
        r'field=(status|pc|sp|fault|registers|flags|sfr|io)', reports[0])
    if not delta or int(delta[1]) > steps or (
            int(delta[1]) == steps and not stop.startswith(f'PC={delta[2]} ')):
        raise ValueError('invalid register RAM difference')
    return f'difference step={int(delta[1])} PC={delta[2]} field={delta[3]}'


def parse_run(completed, *, compare_ram=False):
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

    ram = layout_report(lines, compare_ram, int(count), stop)
    samples, transfers, ae92_steps = [], [], []
    first_io = first_write = None
    for line in lines:
        if line.startswith('Injected F9BF read PC=ae38 '):
            if transfers:
                raise ValueError('unexpected poll after the follow-up transfer')
            samples.append(line.split('value=')[-1])
        elif line.startswith('Experimental ignored F800 follow-up '):
            transfers.append(line)
        elif line.startswith('Experimental AE92'):
            event = re.fullmatch(r'Experimental AE92 ignored F800 write step=([0-9]{1,5})', line)
            if not transfers or not event or int(event[1]) >= int(count) or (
                    ae92_steps and int(event[1]) <= ae92_steps[-1]):
                raise ValueError('invalid AE92 write sequence')
            ae92_steps.append(int(event[1]))
            if first_io is None:
                first_io = 'f800 write'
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
    return Result(stop, int(count), tuple(samples), tuple(transfers), first_io or 'none',
                  first_write or '', tuple(ae92_steps), ram)


def compare(image, probe, *, ae92_writes=0, compare_ram=False):
    baseline = None
    matches = True
    for mode in ('internal', 'mirror'):
        for polls in (0, 1):
            args = [probe, '--bank', '4', '--trace-f8-init', '--f9bf', '5a',
                    '--forward-f9bf', '--trace-f8-sequence', '--f8-retries', '0',
                    '--f9bf-polls', str(polls), '--after-f9bf', '00', '--forward-after-f9bf']
            if compare_ram:
                args.append('--compare-register-ram')
            if ae92_writes:
                args.extend(['--ae92-writes', str(ae92_writes)])
            if mode == 'mirror':
                args.append('--mirror')
            completed = subprocess.run(args, input=image, capture_output=True, timeout=15)
            result = parse_run(completed, compare_ram=compare_ram)
            reached = (result.polls == ('02',) * polls + ('00',) and
                       result.transfers == ('Experimental ignored F800 follow-up PC=ae3f value=00',))
            # Compare the actual write byte privately. Only display its direction.
            summary = re.sub(r'write=[0-9a-f]{2}', 'write', result.stop)
            observed = len(result.ae92_steps)
            extra = f'ae92_writes={observed} ' if ae92_writes else ''
            if compare_ram:
                extra += f'ram={result.ram} '
                if result.ram != 'matched':
                    matches = False
            print(f'{mode} polls={polls} transfer={"ok" if reached else "unconfirmed"} '
                  f'{extra}first_io={result.first_io} {summary} steps={result.steps}')
            # Each additional poll executes one absolute read and one BT.
            offsets = tuple(step - 2 * polls for step in result.ae92_steps)
            key = (result.stop, result.steps - 2 * polls, result.first_io, result.first_write, offsets)
            if baseline is None:
                baseline = key
            if not reached or observed != ae92_writes or key != baseline:
                matches = False
    return matches


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', help='local D-50 2.22 archive')
    parser.add_argument('--compare-register-ram', action='store_true',
                        help='require agreement with register-mapped RAM through each stop')
    parser.add_argument('--ae92-writes', type=int, metavar='N',
                        help='experimentally discard and require N writes at AE92 (1 to 127)')
    args = parser.parse_args()
    if args.ae92_writes is not None and not 1 <= args.ae92_writes <= 127:
        parser.error('--ae92-writes requires 1 to 127')
    try:
        matches = compare(load(args.archive), root / 'build' / 'probe',
                          ae92_writes=args.ae92_writes or 0, compare_ram=args.compare_register_ram)
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.TimeoutExpired, SystemExit) as exc:
        print(f'Comparison incomplete: {exc}', file=sys.stderr)
        return 2
    if args.compare_register_ram:
        print('Stops and RAM comparisons agree.' if matches else
              'Stops or RAM results differ, or a required transfer was not confirmed.')
    else:
        print('Observed stops agree.' if matches else 'Stops differ or transfer was not confirmed.')
    return 0 if matches else 1


if __name__ == '__main__':
    raise SystemExit(main())
