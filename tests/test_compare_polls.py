"""Probe comparisons with synthetic CLI records only."""
from contextlib import redirect_stdout
from io import StringIO
import subprocess
import unittest
from unittest.mock import patch

from tools.compare_polls import compare, parse_run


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

    def test_ae92_requires_one_matching_private_write(self):
        for last in ('35', '36', None):
            runs = [run(), run(1), run(), run(1)]
            for result, value in zip(runs, ('35', '35', '35', last)):
                if value:
                    line = f'Experimental ignored AE92 F800 write PC=ae92 value={value}\n'
                    result.stdout = result.stdout.replace(b'PC=abcd', line.encode() + b'PC=abcd')
            log = StringIO()
            with patch('tools.compare_polls.subprocess.run', side_effect=runs), redirect_stdout(log):
                self.assertEqual(compare(b'', 'probe', 1), last == '35')
            self.assertNotIn('value=', log.getvalue())
            self.assertNotIn('write=', log.getvalue())
            runs[0].stdout = runs[0].stdout.replace(b'PC=abcd', line.encode() + b'PC=abcd')
            with self.assertRaises(ValueError):
                parse_run(runs[0], 1)

    def test_compare_every_ae92_byte_without_printing(self):
        for second in ('a1', 'a2'):
            runs = [run(), run(1), run(), run(1)]
            for result, value in zip(runs, ('a1', 'a1', 'a1', second)):
                prefix = 'Experimental ignored AE92 F800 write PC=ae92 value='
                lines = f'{prefix}00\n{prefix}{value}\n'
                result.stdout = result.stdout.replace(b'PC=abcd', lines.encode() + b'PC=abcd')
            log = StringIO()
            with patch('tools.compare_polls.subprocess.run', side_effect=runs), redirect_stdout(log):
                self.assertEqual(compare(b'', 'probe', 2), second == 'a1')
            self.assertNotIn('value=', log.getvalue())
            self.assertEqual(log.getvalue().count('ae92=2'), 4)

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
