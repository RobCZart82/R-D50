"""End-to-end diagnostic tests with synthetic instructions and no ROM files."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import subprocess
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.compare_polls import compare

PROBE = sys.argv.pop(1)
FORWARD = ['--f9bf', '00', '--forward-f9bf']
TRACE = ['--trace-f8-sequence']


def probe(args, stores, tail=(9, 0xf0, 0, 0xf8)):
    image = bytearray(8192 + 65536 + 524288)
    image[0:2] = bytes([0, 1])
    code = bytearray([9, 0xf0, 0xbf, 0xf9, 9, 0xf1, 0, 0xf8])
    for low, value in stores:
        code.extend([0xb9, value, 9, 0xf1, low, 0xf8])
    code.extend(tail)
    image[256:256+len(code)] = code
    result = subprocess.run([PROBE, *args], input=image, capture_output=True, timeout=10)
    return result.returncode, result.stdout.decode()


def injected_samples(log):
    return [line[-2:] for line in log.splitlines() if line.startswith('Injected F9BF')]


class SequenceTests(unittest.TestCase):
    def test_one_pass(self):
        writes = list(enumerate([0, 17, 255, 0, 42]))
        status, log = probe(FORWARD + TRACE, writes + [(0, 99)])
        self.assertEqual(status, 1)
        self.assertEqual(log.count('F8 sequence'), 5)
        for low, value in writes:
            self.assertIn(f'F8 sequence address=f80{low} ignored value={value:02x}', log)
        self.assertIn('data=f800 write=63 stop=unmapped', log)

    def test_second_read_is_single_use(self):
        stores = list(enumerate(range(5)))
        read = [9, 0xf0, 0xbf, 0xf9]
        write = [9, 0xf1, 0, 0xf8]
        args = FORWARD + TRACE
        self.assertIn('data=f9bf read stop=unmapped', probe(args, stores, read)[1])
        for sample in ['00', 'a5', 'ff']:
            opts = args + ['--second-f9bf', sample]
            status, log = probe(opts, stores, read + read)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('Injected F9BF read'), 2)
            self.assertIn('data=f9bf read stop=unmapped', log)
            # The second sample must never authorize another forwarded store.
            status, log = probe(opts, stores, read + write)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('ignored F800 transfer'), 1)
            self.assertIn(f'data=f800 write={sample} stop=unmapped', log)

    def test_second_read_requires_complete_sequence(self):
        second = ['--second-f9bf', '00']
        read = [9, 0xf0, 0xbf, 0xf9]
        for n in range(5):
            status, log = probe(FORWARD + TRACE + second, [(i, 0) for i in range(n)], read)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('Injected F9BF read'), 1)
            self.assertIn('data=f9bf read stop=unmapped', log)
        for args in [second, FORWARD + second, FORWARD + TRACE + second + second,
                     FORWARD + TRACE + ['--second-f9bf'],
                     FORWARD + TRACE + ['--second-f9bf', 'gg'],
                     FORWARD + TRACE + ['--second-f9bf', '0']]:
            self.assertEqual(probe(args, [])[0], 2)

    def test_second_sample_controls_bit_branch(self):
        # A synthetic BT A.3 skips one unmapped read when the bit is set.
        tail = [9, 0xf0, 0xbf, 0xf9, 3, 0xbb, 4,
                9, 0xf0, 1, 0xf8, 9, 0xf0, 2, 0xf8]
        for sample, target in [('f7', 'f801'), ('08', 'f802')]:
            args = FORWARD + TRACE + ['--second-f9bf', sample]
            status, log = probe(args, [(i, 0) for i in range(5)], tail)
            self.assertEqual(status, 1)
            self.assertIn(f'data={target} read stop=unmapped', log)

    def test_bounded_retries(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        batch = [byte for i in range(5) for byte in (9, 0xf1, i, 0xf8)]
        args = FORWARD + TRACE + ['--f8-retries']
        for n in range(9):
            opts = args + [str(n)]
            status, log = probe(opts, [], (batch + read) * (n + 1) + batch)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('F8 sequence'), 5 * (n + 1))
            self.assertEqual(injected_samples(log), ['00'] + ['01'] * n + ['00'])
            self.assertIn('data=f800 write=00 stop=unmapped', log)
        for tail in [batch + batch, batch + read + read, batch[:-4] + read]:
            status, log = probe(args + ['1'], [], tail)
            self.assertEqual(status, 1)
            self.assertLessEqual(log.count('F8 sequence'), 5)
        for bad in [[], ['9'], ['00'], ['1', '--second-f9bf', '00'], ['0', '--f8-retries', '1']]:
            self.assertEqual(probe(args + bad, [])[0], 2)

    def test_after_sample(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        opts = FORWARD + TRACE + ['--after-f9bf', 'a5']
        self.assertEqual(probe(opts, [])[0], 2)
        opts += ['--f8-retries', '0']
        stores = [(i, 0) for i in range(5)]
        for tail, stop in [(read, 'data=f9bf read'), ([9, 0xf1, 0, 0xf8], 'data=f800 write=a5')]:
            status, log = probe(opts, stores, read * 2 + tail)
            self.assertEqual(status, 1)
            self.assertIn(stop + ' stop=unmapped', log)
            self.assertEqual(log.count('Injected F9BF read'), 3)

    def test_forward_after_status(self):
        opts = FORWARD + TRACE + ['--f8-retries', '0', '--forward-after-f9bf']
        stores = [(i, 0) for i in range(5)]
        read = [9, 0xf0, 0xbf, 0xf9]
        write = [9, 0xf1, 0, 0xf8]
        branch = [3, 0xb9, 4]  # BT A.1 skips the first store when set.
        for byte in range(256):
            value = f'{byte:02x}'
            args = opts + ['--after-f9bf', value]
            status, log = probe(args, stores, read * 2 + branch + write * 2)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('F800 follow-up'), 0 if byte & 2 else 1)
            self.assertIn(f'data=f800 write={value} stop=unmapped', log)
            self.assertEqual(log.count('F8 sequence'), 5)
        self.assertEqual(probe(opts, stores)[0], 2)

    def test_follow_up_must_be_adjacent(self):
        args = FORWARD + TRACE + ['--f8-retries', '0', '--after-f9bf', '00',
                                  '--forward-after-f9bf']
        read = [9, 0xf0, 0xbf, 0xf9]
        write = [9, 0xf1, 0, 0xf8]
        branch = [3, 0xb9, 4]
        for tail in [write, [3, 0xb8, 4] + write, branch + [0xb9, 0] + write,
                     branch + [9, 0xf1, 1, 0xf8], branch + read]:
            status, log = probe(args, [(i, 0) for i in range(5)], read * 2 + tail)
            self.assertEqual(status, 1)
            self.assertNotIn('F800 follow-up', log)
            self.assertIn('stop=unmapped', log)

    def test_indirect_read_cannot_arm_follow_up(self):
        opts = FORWARD + TRACE + ['--f8-retries', '0', '--after-f9bf', '04',
                                  '--forward-after-f9bf']
        read = [9, 0xf0, 0xbf, 0xf9]
        indirect = [0x67, 0xbf, 0xf9, 0x5d]  # MOVW HL,#F9BF then MOV A,[HL]
        tail = read + indirect + [3, 0xb9, 4, 9, 0xf1, 0, 0xf8] + read
        status, log = probe(opts, [(i, 0) for i in range(5)], tail)
        self.assertEqual(status, 1)
        self.assertNotIn('F800 follow-up', log)
        self.assertIn('data=f800 write=04 stop=unmapped', log)

    def test_read_poll_limits(self):
        opts = FORWARD + TRACE + ['--f8-retries', '0', '--after-f9bf', 'a5',
                                  '--forward-after-f9bf', '--f9bf-polls']
        read = [9, 0xf0, 0xbf, 0xf9]
        loop = read + [3, 0xb9, 0xf9]  # BT A.1 back to this read
        write = [9, 0xf1, 0, 0xf8]
        for n in range(9):
            status, log = probe(opts + [str(n)], [(i, 0) for i in range(5)],
                                read + loop + write + read)
            self.assertEqual(status, 1)
            self.assertEqual(injected_samples(log), ['00', '00'] + ['02'] * n + ['a5'])
            self.assertEqual(log.count('F800 follow-up'), 1)
            self.assertIn('data=f9bf read stop=unmapped', log)
        for bad in [[], ['9'], ['00'], ['-1'], ['a'], ['0', '--f9bf-polls', '1']]:
            self.assertEqual(probe(opts + bad, [])[0], 2)
        self.assertEqual(probe(FORWARD + TRACE + ['--f8-retries', '0',
                                                   '--f9bf-polls', '1'], [])[0], 2)

    def test_poll_branch_and_exhaustion(self):
        opts = FORWARD + TRACE + ['--f8-retries', '0', '--f9bf-polls', '1']
        read = [9, 0xf0, 0xbf, 0xf9]
        back = [3, 0xb9, 0xf9]
        stores = [(i, 0) for i in range(5)]
        # Missing branch, different read site, or BF A.0 to the same site.
        for branch in [[], [3, 0xb9, 0], [3, 0xa8, 0xf9]]:
            status, log = probe(opts + ['--after-f9bf', '55'], stores, read * 2 + branch + read)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('Injected F9BF read'), 3)
            self.assertIn('data=f9bf read stop=unmapped', log)
        # A final sample with bit 1 still set must not grant an extra iteration.
        status, log = probe(opts + ['--after-f9bf', 'ff'], stores, read * 2 + back)
        self.assertEqual(status, 1)
        self.assertEqual(log.count('Injected F9BF read'), 4)
        self.assertIn('data=f9bf read stop=unmapped', log)

    def test_polls_after_write_retry(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        batch = [byte for i in range(5) for byte in (9, 0xf1, i, 0xf8)]
        for retries in range(9):
            for polls in range(9):
                with self.subTest(retries=retries, polls=polls):
                    opts = FORWARD + TRACE + ['--f8-retries', str(retries),
                                              '--f9bf-polls', str(polls), '--after-f9bf', '00']
                    tail = (batch + read) * (retries + 1) + read + [3, 0xb9, 0xf9, 9, 0xf1, 0, 0xf8]
                    status, log = probe(opts, [], tail)
                    self.assertEqual(status, 1)
                    self.assertEqual(log.count('F8 sequence'), 5 * (retries + 1))
                    expected = ['00'] + ['01'] * retries + ['00'] + ['02'] * polls + ['00']
                    self.assertEqual(injected_samples(log), expected)
                    self.assertIn('data=f800 write=00 stop=unmapped', log)

    def test_indirect_fault_after_follow_up(self):
        opts = FORWARD + TRACE + ['--f8-retries', '0', '--after-f9bf', '00',
                                  '--forward-after-f9bf']
        read = [9, 0xf0, 0xbf, 0xf9]
        transfer = read * 2 + [3, 0xb9, 4, 9, 0xf1, 0, 0xf8]
        for op, fault in [(0x5d, 'read'), (0x55, 'write=00')]:
            tail = transfer + [0x67, 1, 0xf8, op]  # HL = F801
            status, log = probe(opts, [(i, 0) for i in range(5)], tail)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('F800 follow-up'), 1)
            self.assertIn(f'data=f801 {fault} stop=unmapped', log)

    @staticmethod
    def poll_image():
        # Both reset vectors initially point to the same synthetic setup.
        image = bytearray(8192 + 65536 + 524288)
        read = [9, 0xf0, 0xbf, 0xf9]
        batch = [byte for i in range(5) for byte in (9, 0xf1, i, 0xf8)]
        setup = read + [9, 0xf1, 0, 0xf8] + batch + read + [0x2c, 0x38, 0xae]
        for base in (0, 8192):
            image[base:base+2] = bytes([0, 1])
            image[base+256:base+256+len(setup)] = bytes(setup)
        start = 8192 + 0xae38
        loop = read + [3, 0xb9, 0xf9, 9, 0xf1, 0, 0xf8]
        image[start:start+len(loop)] = bytes(loop)
        return image, start + len(loop)

    def test_ae92_single_store(self):
        image, after = self.poll_image()
        store = bytes([9, 0xf1, 0, 0xf8])
        jump = bytes([0x2c, 0x92, 0xae])
        image[after:after+3] = jump
        site = 8192 + 0xae92
        image[site:site+8] = store * 2
        args = FORWARD + TRACE + ['--f8-retries', '0', '--after-f9bf', '00',
                                  '--forward-after-f9bf', '--bank', '4']

        def run(options):
            return subprocess.run([PROBE, *options], input=image, capture_output=True, timeout=10)

        flag = ['--trace-ae92']
        self.assertIn(b'PC=ae92 SP=0000 IC22=ae92 data=f800', run(args).stdout)
        result = run(args + flag)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout.count(b'Experimental ignored AE92'), 1)
        self.assertIn(b'PC=ae96 SP=0000 IC22=ae96 data=f800', result.stdout)
        self.assertEqual(run(flag).returncode, 2)
        self.assertEqual(run(args[:-1] + ['5'] + flag).returncode, 2)
        self.assertEqual(run(args + flag * 2).returncode, 2)
        # A branch back to the same store must exhaust the exact budget.
        image[site+4:site+7] = jump
        for n in (1, 2, 126, 127):
            result = run(args + ['--ae92-writes', str(n)])
            self.assertEqual(result.returncode, 1)
            self.assertEqual(result.stdout.count(b'Experimental ignored AE92'), n)
            self.assertIn(b'IC22=ae92 data=f800 write=00 stop=unmapped', result.stdout)
        for bad in ([], ['0'], ['128'], ['-1'], ['1x'], ['2', '--trace-ae92']):
            self.assertEqual(run(args + ['--ae92-writes'] + bad).returncode, 2)
        # A wrong target, an indirect store or a missing handshake must stop.
        image[site+2] = 1
        self.assertIn(b'data=f801 write=00 stop=unmapped', run(args + flag).stdout)
        image[after:after+6] = bytes([0x67, 0, 0xf8]) + jump
        image[site] = 0x55
        self.assertIn(b'IC22=ae92 data=f800 write=00 stop=unmapped', run(args + flag).stdout)
        image[site:site+4] = store
        image[256:259] = jump
        self.assertIn(b'IC22=ae92 data=f800 write=00 stop=unmapped', run(args + flag).stdout)

    def test_compare_reset_modes_and_poll_counts(self):
        image, after = self.poll_image()
        tail = [0xb9, 0x73, 9, 0xf1, 2, 0xe7, 0x67, 1, 0xf8, 0x55]
        image[after:after+len(tail)] = bytes(tail)
        log = StringIO()
        with redirect_stdout(log):
            self.assertTrue(compare(image, PROBE))
        self.assertEqual(log.getvalue().count('first_io=e702 write'), 4)
        self.assertEqual(log.getvalue().count('data=f801 write stop=unmapped'), 4)
        self.assertNotIn('write=73', log.getvalue())
        self.assertNotIn('value=', log.getvalue())

        read = [9, 0xf0, 0xbf, 0xf9]
        # One reset now ends before the experiment. Two identical early
        # stops in both modes must also fail the comparison.
        for base in (8192, 0):
            image[base+256:base+260] = bytes(read)
            image[base+260:base+264] = bytes(read)
            with redirect_stdout(StringIO()):
                self.assertFalse(compare(image, PROBE))

    def test_status_bit_round_trip(self):
        # Feed A.5 through CY and RAM, then consume the bit with BTCLR.
        # Both routes stop at a different unmapped read without more injections.
        tail = [9, 0xf0, 0xbf, 0xf9, 3, 0x0d, 8, 0x12, 0x20,
                8, 0xd2, 0x20, 4, 9, 0xf0, 1, 0xf8, 9, 0xf0, 2, 0xf8]
        for value, address in [('20', 'f802'), ('df', 'f801')]:
            args = FORWARD + TRACE + ['--second-f9bf', value]
            status, log = probe(args, [(i, 0) for i in range(5)], tail)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('Injected F9BF read'), 2)
            self.assertIn(f'data={address} read stop=unmapped', log)

    def test_shift_status_through_user_flag(self):
        # SHR A,2 extracts bit 1. Save it in UF, clear CY, then branch on UF.
        tail = [9, 0xf0, 0xbf, 0xf9, 0x30, 0x91, 2, 0x13, 0x40, 2, 0xd3, 4,
                9, 0xf0, 1, 0xf8, 9, 0xf0, 2, 0xf8]
        for value, address in [('02', 'f802'), ('fd', 'f801')]:
            args = FORWARD + TRACE + ['--second-f9bf', value]
            status, log = probe(args, [(i, 0) for i in range(5)], tail)
            self.assertEqual(status, 1)
            self.assertEqual(injected_samples(log), ['00', value])
            self.assertIn(f'data={address} read stop=unmapped', log)

    def test_guards(self):
        self.assertEqual(probe(TRACE, [])[0], 2)
        self.assertIn('data=f9bf read stop=unmapped', probe([], [])[1])
        self.assertIn('data=f800 write=01 stop=unmapped', probe(FORWARD, [(0, 1)])[1])
        self.assertIn('data=f801 write=00 stop=unmapped', probe(FORWARD + TRACE, [(1, 0)])[1])
        self.assertIn('data=f800 read stop=unmapped', probe(FORWARD + TRACE, [])[1])


if __name__ == '__main__':
    unittest.main()
