"""Probe comparisons with synthetic CLI records only."""
from contextlib import redirect_stdout
from io import StringIO
import subprocess
import unittest
from unittest.mock import patch

from tools.compare_polls import compare, first_difference, parse_run, parse_timeline, normalize_polls


def run(polls=0, *, steps=30, write='42', status=1):
    lines = ['Injected F9BF read PC=ae38 value=02'] * polls
    lines += ['Injected F9BF read PC=ae38 value=00',
              'Experimental ignored F800 follow-up PC=ae3f value=00',
              f'PC=abcd SP=cccc IC22=abcd data=f801 write={write} stop=unmapped steps={steps + 2*polls}']
    return subprocess.CompletedProcess([], status, stdout='\n'.join(lines).encode())


class ComparisonTests(unittest.TestCase):
    def test_bad_output(self):
        for result in (run(status=3), run(status=2), run(status=0),
                       subprocess.CompletedProcess([], 1, stdout=b'no stop')):
            with self.assertRaises(ValueError):
                parse_run(result)

    def test_unsupported_is_a_stop_not_a_boot(self):
        result = subprocess.CompletedProcess([], 0, stdout=b'PC=0012 SP=cccc stop=unsupported steps=5')
        parsed = parse_run(result)
        self.assertIn('stop=unsupported', parsed.stop)
        self.assertEqual(parsed.first_io, 'none')

    def test_same_address_different_data_or_step_count(self):
        for last in (run(1, write='43'), run(1, steps=31), run(0, steps=32)):
            with patch('tools.compare_polls.subprocess.run',
                       side_effect=[run(), run(1), run(), last]) as calls:
                log = StringIO()
                with redirect_stdout(log):
                    self.assertFalse(compare(b'', 'probe'))
                self.assertEqual(calls.call_count, 4)
                self.assertEqual(log.getvalue().count('first_io=f801 write'), 4)
                self.assertNotIn('write=', log.getvalue())

    def test_first_e7_write_is_compared_privately(self):
        runs = [run(0), run(1), run(0), run(1)]
        for result, value in zip(runs, ('35', '35', '35', '36')):
            line = f'Experimental ignored write address=e703 value={value}\n'
            result.stdout = result.stdout.replace(b'PC=abcd', line.encode() + b'PC=abcd')
        log = StringIO()
        with patch('tools.compare_polls.subprocess.run', side_effect=runs), redirect_stdout(log):
            self.assertFalse(compare(b'', 'probe'))
        self.assertEqual(log.getvalue().count('first_io=e703 write'), 4)
        self.assertNotIn('value=', log.getvalue())

    def test_ae92_rejects_bad_event_order_and_data(self):
        for steps in [('30',), ('11', '11'), ('11', '10'), ('15 value=72',)]:
            result = run()
            events = ''.join(f'Experimental AE92 ignored F800 write step={step}\n' for step in steps)
            result.stdout = result.stdout.replace(b'PC=abcd', events.encode() + b'PC=abcd')
            with self.assertRaisesRegex(ValueError, 'invalid AE92 write sequence'):
                parse_run(result)
        result = run()
        result.stdout = b'Experimental AE92 ignored F800 write step=1\n' + result.stdout
        with self.assertRaises(ValueError):
            parse_run(result)

    def test_ae92_checks_each_step_even_when_stops_match(self):
        runs = [run(0), run(1), run(0), run(1)]
        for result, step in zip(runs, (12, 14, 12, 15)):
            line = f'Experimental AE92 ignored F800 write step={step}\n'
            result.stdout = result.stdout.replace(b'PC=abcd', line.encode() + b'PC=abcd')
        with patch('tools.compare_polls.subprocess.run', side_effect=runs), redirect_stdout(StringIO()):
            self.assertFalse(compare(b'', 'probe', ae92_writes=1))

    def test_require_exactly_one_valid_layout_record(self):
        match = b'Register RAM matched through stop\n'
        delta = b'Register RAM difference step=30 PC=abcd field=status\n'
        for record in (b'', match * 2, match + delta, delta * 2,
                       delta.replace(b'30', b'31'), delta.replace(b'abcd', b'ffff'),
                       delta.replace(b'status', b'unknown'), delta.replace(b'\n', b' value=72\n')):
            result = run()
            result.stdout = record + result.stdout
            with self.assertRaisesRegex(ValueError, 'register RAM'):
                parse_run(result, compare_ram=True)
        result = run()
        result.stdout = delta + result.stdout
        self.assertEqual(parse_run(result, compare_ram=True).ram, 'difference step=30 PC=abcd field=status')
        with self.assertRaises(ValueError):
            parse_run(result)

    def test_one_transient_layout_difference_fails_all_path_comparison(self):
        runs = [run(), run(1), run(), run(1)]
        for i, result in enumerate(runs):
            record = ('difference step=7 PC=0104 field=registers' if i == 1
                      else 'matched through stop')
            result.stdout = f'Register RAM {record}\n'.encode() + result.stdout
        log = StringIO()
        with patch('tools.compare_polls.subprocess.run', side_effect=runs) as calls, redirect_stdout(log):
            self.assertFalse(compare(b'', 'probe', compare_ram=True))
        self.assertEqual(calls.call_count, 4)
        for args, _ in calls.call_args_list:
            self.assertEqual(args[0].count('--compare-register-ram'), 1)
        self.assertEqual(log.getvalue().count('ram=matched'), 3)
        self.assertIn('internal polls=1 transfer=ok ram=difference step=7 PC=0104 field=registers', log.getvalue())
        self.assertNotIn('write=', log.getvalue())

    def test_timeline_requires_complete_consistent_metadata(self):
        result = parse_run(run())
        read = b'IO step=4 PC=0100 read=f9bf accepted\n'
        fault = b'IO step=30 PC=abcd write=f801 rejected\n'
        footer = b'IO count=2 truncated=0\n'
        self.assertEqual(len(parse_timeline(read+fault+footer, result)), 2)
        for raw in (b'', read+fault, read+footer, read+fault+footer+footer,
                    read+fault+footer.replace(b'=0', b'=1'),
                    read.replace(b'f9bf', b'fe00')+fault+footer,
                    read.replace(b'accepted', b'accepted value=af')+fault+footer,
                    read+fault.replace(b'30', b'31')+footer,
                    read+fault.replace(b'f801', b'f802')+footer,
                    read+fault.replace(b'rejected', b'accepted')+footer,
                    fault+read+footer):
            with self.assertRaisesRegex(ValueError, 'timeline'):
                parse_timeline(raw, result)

    def test_normalize_only_the_observed_poll_loop(self):
        before = (3, '0100', 'write', 'e702', 'accepted')
        poll = (7, 'ae38', 'read', 'f9bf', 'accepted')
        repeat = (9, *poll[1:])
        transfer = (11, 'ae3f', 'write', 'f800', 'accepted')
        expected = [before, poll, (9, *transfer[1:])]
        self.assertEqual(normalize_polls([before, poll, repeat, transfer], 1), expected)
        for events in ([poll, transfer], [poll, (8, *poll[1:]), transfer],
                       [poll, repeat, (10, *transfer[1:])],
                       [poll, (8, *before[1:]), repeat, transfer]):
            with self.assertRaisesRegex(ValueError, 'timeline'):
                normalize_polls(events, 1)

    def test_timeline_detects_step_changes_and_missing_tail(self):
        access = (4, '0100', 'write', 'e702', 'accepted')
        later = (5, *access[1:])
        self.assertIn('difference index=0', first_difference([access], [later]))
        self.assertIn('actual=end', first_difference([access, later], [access]))
        self.assertIn('expected=end', first_difference([access], [access, later]))
        self.assertEqual(first_difference([access, later], [access, later]), 'matched')
