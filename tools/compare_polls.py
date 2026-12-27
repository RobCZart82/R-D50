"""Compare four local diagnostic runs without saving or printing raw traces."""
import argparse
from itertools import zip_longest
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


def parse_timeline(raw, result):
    """Reject partial logs and inconsistent stops before comparing any events."""
    if not raw or not raw.isascii():
        raise ValueError('missing or non-ASCII I/O timeline')
    lines = raw.decode('ascii').splitlines()
    footer = re.fullmatch(r'IO count=([0-9]{1,4}) truncated=0', lines.pop()) if lines else None
    if not footer or int(footer[1]) != len(lines) or len(lines) > 1024:
        raise ValueError('missing or incomplete I/O timeline')
    events = []
    for line in lines:
        match = re.fullmatch(
            r'IO step=([0-9]{1,5}) PC=([0-9a-f]{4}) (read|write)=([ef][0-9a-f]{3}) '
            r'(accepted|rejected)', line)
        if not match or match[4].startswith('fe'):
            raise ValueError('invalid I/O timeline record')
        step = int(match[1])
        pc = match[2]
        if step > result.steps or (step == result.steps and not result.stop.startswith(f'PC={pc} ')):
            raise ValueError('I/O timeline disagrees with stop')
        if events:
            last = events[-1]
            if last[4] == 'rejected' or step < last[0] or (step == last[0] and pc != last[1]):
                raise ValueError('invalid I/O timeline order')
        events.append((step, pc, match[3], match[4], match[5]))

    fault = re.search(r' data=([ef][0-9a-f]{3}) (read|write)', result.stop)
    rejected = events[-1] if events and events[-1][4] == 'rejected' else None
    if fault and not fault[1].startswith('fe'):
        if rejected != (result.steps, result.stop[3:7], fault[2], fault[1], 'rejected'):
            raise ValueError('missing or inconsistent I/O timeline fault')
    elif rejected:
        raise ValueError('unexpected I/O timeline fault')
    writes = tuple(e[0] for e in events if e[1:] == ('ae92', 'write', 'f800', 'accepted'))
    if writes != result.ae92_steps:
        raise ValueError('I/O timeline disagrees with AE92 records')
    return events


def normalize_polls(events, polls):
    """Collapse only the confirmed AE38 read/branch repetitions."""
    read = ('ae38', 'read', 'f9bf', 'accepted')
    store = ('ae3f', 'write', 'f800', 'accepted')
    sites = [i for i, event in enumerate(events) if event[1:] == read]
    if len(sites) != polls+1:
        raise ValueError('incorrect I/O timeline poll count')
    start = sites[0]
    step = events[start][0]
    expected = [(step+2*i, *read) for i in range(polls+1)]
    expected.append((step+2*(polls+1), *store))
    if events[start:start+len(expected)] != expected:
        raise ValueError('unexpected I/O timeline poll sequence')
    return events[:start] + [(e[0]-2*polls, *e[1:]) for e in events[start+polls:]]


def first_difference(reference, actual):
    def describe(event):
        return '/'.join(map(str, event)) if event else 'end'
    for index, (a, b) in enumerate(zip_longest(reference, actual)):
        if a != b:
            return f'difference index={index} expected={describe(a)} actual={describe(b)}'
    return 'matched'


def compare(image, probe, *, ae92_writes=0, compare_ram=False, compare_io=False):
    reference = None
    baseline = None
    matches = True
    for mode in ('internal', 'mirror'):
        for polls in (0, 1):
            args = [probe, '--bank', '4', '--trace-f8-init', '--f9bf', '5a',
                    '--forward-f9bf', '--trace-f8-sequence', '--f8-retries', '0',
                    '--f9bf-polls', str(polls), '--after-f9bf', '00', '--forward-after-f9bf']
            if compare_io:
                args.append('--io-timeline')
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
            if compare_io:
                events = parse_timeline(completed.stderr, result)
                if reached:
                    events = normalize_polls(events, polls)
                    if reference is None:
                        reference = events
                        report = 'baseline'
                    else:
                        report = first_difference(reference, events)
                        if report != 'matched':
                            matches = False
                    extra += f'io_events={len(events)} io={report} '
                    if observed >= 2:
                        gaps = [b-a for a, b in zip(result.ae92_steps, result.ae92_steps[1:])]
                        extra += f'ae92_gap_steps={min(gaps)}..{max(gaps)} '
                else:
                    extra += 'io=unconfirmed '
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
    parser.add_argument('--compare-io', action='store_true',
                        help='compare ordered high external accesses after removing extra polls')
    parser.add_argument('--compare-register-ram', action='store_true',
                        help='require agreement with register-mapped RAM through each stop')
    parser.add_argument('--ae92-writes', type=int, metavar='N',
                        help='experimentally discard and require N writes at AE92 (1 to 127)')
    args = parser.parse_args()
    if args.ae92_writes is not None and not 1 <= args.ae92_writes <= 127:
        parser.error('--ae92-writes requires 1 to 127')
    try:
        matches = compare(load(args.archive), root / 'build' / 'probe',
                          ae92_writes=args.ae92_writes or 0, compare_ram=args.compare_register_ram,
                          compare_io=args.compare_io)
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.TimeoutExpired, SystemExit) as exc:
        print(f'Comparison incomplete: {exc}', file=sys.stderr)
        return 2
    if args.compare_io:
        print('Stops and requested comparisons agree.' if matches else
              'A comparison failed or a required transfer was not confirmed.')
    elif args.compare_register_ram:
        print('Stops and RAM comparisons agree.' if matches else
              'Stops or RAM results differ, or a required transfer was not confirmed.')
    else:
        print('Observed stops agree.' if matches else 'Stops differ or transfer was not confirmed.')
    return 0 if matches else 1


if __name__ == '__main__':
    raise SystemExit(main())
