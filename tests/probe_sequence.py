"""End-to-end diagnostic tests with synthetic instructions and no ROM files."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import subprocess
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.compare_polls import compare
from tools.prepare_checkpoint import header
from tools.check_installed import run_checks

PROBE = sys.argv.pop(1)
FORWARD = ['--f9bf', '00', '--forward-f9bf']
UNSUPPORTED = [0x05, 0xff]  # Reserved prefix form on the 78312.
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
    def test_sfr_writes(self):
        code = [0x2b, 0, 0x20, 0x3a, 0, 0x20, 0x08, 0x8d, 0,
                0x01, 0x6f, 0, 0x20, 0x0b, 0x8a, 0x34, 0x12, *UNSUPPORTED]
        plain = self.timeline(code, ['--bank', '4'])
        traced = self.timeline(code, ['--bank', '4', '--trace-sfr'])
        lines = traced.stdout.decode().splitlines()
        self.assertEqual([x for x in lines if x.startswith('SFR ')], [
            'SFR step=0 bank=4 pc=0100 addr=ff00 P0 old=00 new=20',
            'SFR step=1 bank=4 pc=0103 addr=ff00 P0 old=20 new=20',
            'SFR step=2 bank=4 pc=0106 addr=ff00 P0 old=20 new=20',
            'SFR step=4 bank=4 pc=010d addr=ff8a MD0L old=00 new=34',
            'SFR step=4 bank=4 pc=010d addr=ff8b MD0H old=00 new=12'])
        self.assertEqual(plain.returncode, traced.returncode)
        self.assertEqual(plain.stdout.decode().splitlines(),
                         [x for x in lines if not x.startswith('SFR ')])


    @staticmethod
    def timeline(code, options):
        image = bytearray(8192 + 65536 + 524288)
        image[0:2] = bytes([0, 1])
        image[256:256+len(code)] = bytes(code)
        return subprocess.run([PROBE, *options], input=image, capture_output=True, timeout=10)

    def test_table_call_scales_injected_value_without_granting_output(self):
        # Synthetic arithmetic only. CALLT reads vector 007E, then RET
        # resumes the caller at 0109. The F800 store must still be rejected.
        image = bytearray(8192 + 65536 + 524288)
        image[0:2] = bytes([0, 1])
        image[0x7e:0x80] = bytes([0, 2])
        image[0x100:0x10d] = bytes([0x0b, 0xfc, 0, 0xd0, 9, 0xf0, 0xbf, 0xf9,
                                    0xff, 9, 0xf1, 0, 0xf8])
        image[0x200:0x209] = bytes([0xba, 233, 5, 0x0a, 0xbb, 3, 5, 0x1b, 0x56])
        for sample in (0, 4, 121, 255):
            result = subprocess.run([PROBE, '--f9bf', f'{sample:02x}', '--io-timeline'],
                                    input=image, capture_output=True, timeout=10)
            self.assertEqual(result.returncode, 1)
            high = (sample * 233 // 3) >> 8
            self.assertIn(f'data=f800 write={high:02x} stop=unmapped', result.stdout.decode())
            self.assertEqual(result.stderr.decode().splitlines(), [
                'IO step=1 PC=0104 read=f9bf accepted',
                'IO step=8 PC=0109 write=f800 rejected',
                'IO count=2 truncated=0'])

    def test_io_timeline_is_passive(self):
        # Exclude work RAM and internal RAM. Keep high accesses after step 64.
        code = ([9, 0xf0, 0, 0xc0, 9, 0xf1, 0x20, 0xfe] + [0x40]*64 +
                [9, 0xf0, 0xbf, 0xf9, 9, 0xf1, 0, 0xf8, 9, 0xf0, 0xbf, 0xf9])
        args = ['--f9bf', 'a6', '--forward-f9bf', '--compare-register-ram']
        plain = self.timeline(code, args)
        traced = self.timeline(code, args + ['--io-timeline'])
        self.assertEqual(plain.returncode, 1)
        self.assertEqual(traced.returncode, plain.returncode)
        self.assertEqual(traced.stdout, plain.stdout)
        self.assertEqual(plain.stderr, b'')
        self.assertEqual(traced.stderr.decode().splitlines(), [
            'IO step=66 PC=0148 read=f9bf accepted',
            'IO step=67 PC=014c write=f800 accepted',
            'IO step=68 PC=0150 read=f9bf rejected',
            'IO count=3 truncated=0'])
        self.assertEqual(self.timeline(code, ['--io-timeline']*2).returncode, 2)

    def test_io_timeline_preserves_transfer_order(self):
        # One MOVM with three destinations. Only E702 and E703 are enabled.
        code = [0x65, 2, 0xe7, 0xba, 3, 0x15, 0]
        result = self.timeline(code, ['--trace-e7', '--io-timeline'])
        self.assertEqual(result.returncode, 1)
        self.assertIn(b'data=e704 write=00', result.stdout)
        self.assertEqual(result.stderr.decode().splitlines(), [
            'IO step=2 PC=0105 write=e702 accepted',
            'IO step=2 PC=0105 write=e703 accepted',
            'IO step=2 PC=0105 write=e704 rejected',
            'IO count=3 truncated=0'])

    def test_io_timeline_limit_is_explicit(self):
        args = ['--trace-e7', '--io-timeline']
        for n in (0, 1024, 1025):
            result = self.timeline([9, 0xf1, 2, 0xe7]*n + UNSUPPORTED, args)
            self.assertEqual(result.returncode, 0)
            lines = result.stderr.decode().splitlines()
            self.assertEqual(len(lines), min(1024, n)+1)
            self.assertEqual(lines[-1], f'IO count={min(1024, n)} truncated={int(n>1024)}')
            self.assertIn(f'steps={n}\n'.encode(), result.stdout)

    def test_one_pass(self):
        writes = list(enumerate([0, 17, 255, 0, 42]))
        status, log = probe(FORWARD + TRACE, writes + [(0, 99)])
        self.assertEqual(status, 1)
        self.assertEqual(log.count('F8 sequence'), 5)
        for low, value in writes:
            self.assertIn(f'F8 sequence address=f80{low} ignored value={value:02x}', log)
        self.assertIn('data=f800 write=63 stop=unmapped', log)

    def test_indirect_sequence_and_post_update(self):
        # Five MOV [DE+],A stores, then MOV A,[HL+] and a second read.
        setup = [0x65, 0, 0xf8, 0x67, 0xbf, 0xf9]
        batch = [0x16, 0x80] * 5
        args = FORWARD + TRACE + ['--second-f9bf', 'a6', '--compare-register-ram']
        for last, fault in [([0x16, 0x50], 'data=f9c0 read'),
                            ([0x16, 0xc0], 'data=f805 write=a6')]:
            status, log = probe(args, [], setup + batch + [0x16, 0x10] + last)
            self.assertEqual(status, 1)
            self.assertEqual(log.count('F8 sequence'), 5)
            self.assertEqual(injected_samples(log), ['00', 'a6'])
            self.assertIn(fault + ' stop=unmapped', log)
            self.assertIn('Register RAM matched through stop', log)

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

    def test_block_store_completes_sequence(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        args = FORWARD + TRACE + ['--compare-register-ram']
        # Any prefix of scalar writes, then MOVM or MOVBK up to F804.
        for mode in (0, 0x20):
            for prefix in range(5):
                stores = [(i, i) for i in range(prefix)]
                block = [0x65, prefix, 0xf8, 0x67, 0, 0xc0, 0xba, 5-prefix, 0x15, mode]
                status, log = probe(args + ['--second-f9bf', 'a4'], stores, block + read*2)
                self.assertEqual(status, 1)
                self.assertEqual(log.count('F8 sequence'), 5)
                self.assertEqual(injected_samples(log), ['00', 'a4'])
                self.assertIn('Register RAM matched through stop', log)
                self.assertIn('data=f9bf read stop=unmapped', log)

    def test_block_retries_require_success_and_status_read(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        args = FORWARD + TRACE + ['--f8-retries', '1']
        batch = [0x65, 0, 0xf8, 0xba, 5, 0x15, 0]
        status, log = probe(args, [], (batch + read)*2 + batch)
        self.assertEqual(status, 1)
        self.assertEqual(log.count('F8 sequence'), 10)
        self.assertEqual(injected_samples(log), ['00', '01', '00'])
        self.assertIn('data=f800 write=00 stop=unmapped', log)
        for count, stop in [(4, 'data=f9bf read'), (6, 'data=f805 write=00')]:
            partial = batch.copy()
            partial[4] = count
            status, log = probe(args, [], partial + read)
            self.assertEqual(status, 1)
            self.assertEqual(injected_samples(log), ['00'])
            self.assertIn(stop + ' stop=unmapped', log)
        status, log = probe(args, [], batch*2)
        self.assertEqual(status, 1)
        self.assertIn('data=f800 write=00 stop=unmapped', log)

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
    def poll_image(tail, site=0xae38):
        # Both reset vectors initially point to the same synthetic setup.
        image = bytearray(8192 + 65536 + 524288)
        read = [9, 0xf0, 0xbf, 0xf9]
        batch = [byte for i in range(5) for byte in (9, 0xf1, i, 0xf8)]
        setup = read + [9, 0xf1, 0, 0xf8] + batch + read + [0x2c, site & 255, site >> 8]
        for base in (0, 8192):
            image[base:base+2] = bytes([0, 1])
            image[base+256:base+256+len(setup)] = bytes(setup)
        start = 8192 + site
        loop = read + [3, 0xb9, 0xf9, 9, 0xf1, 0, 0xf8]
        image[start:start+len(loop+tail)] = bytes(loop + tail)
        return image

    def test_compare_reset_modes_and_poll_counts(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        tail = [0xb9, 0x73, 9, 0xf1, 2, 0xe7, 0x67, 1, 0xf8, 0x55]
        image = self.poll_image(tail)
        log = StringIO()
        with redirect_stdout(log):
            self.assertTrue(compare(image, PROBE))
        self.assertEqual(log.getvalue().count('first_io=e702 write'), 4)
        self.assertEqual(log.getvalue().count('data=f801 write stop=unmapped'), 4)
        self.assertNotIn('write=73', log.getvalue())
        self.assertNotIn('value=', log.getvalue())

        # One reset now ends before the experiment. Two identical early
        # stops in both modes must also fail the comparison.
        for base in (8192, 0):
            image[base+256:base+260] = bytes(read)
            image[base+260:base+264] = bytes(read)
            with redirect_stdout(StringIO()):
                self.assertFalse(compare(image, PROBE))

    def test_compare_io_finds_early_difference_despite_matching_stops(self):
        image = self.poll_image([9, 0xf0, 1, 0xf8])
        for start, low in [(256, 2), (8192+256, 3)]:
            image[start+4:start+68] = image[start:start+64]
            image[start:start+4] = bytes([9, 0xf1, low, 0xe7])
        log = StringIO()
        with redirect_stdout(log):
            self.assertTrue(compare(image, PROBE))
        self.assertNotIn('io_events=', log.getvalue())
        log = StringIO()
        with redirect_stdout(log):
            self.assertFalse(compare(image, PROBE, compare_io=True))
        summary = log.getvalue()
        self.assertEqual(summary.count('io_events=12 '), 4)
        self.assertEqual(summary.count('io=difference index=0'), 2)
        self.assertEqual(summary.count('expected=0/0100/write/e702/accepted'), 2)
        self.assertEqual(summary.count('actual=0/0100/write/e703/accepted'), 2)
        self.assertNotIn('value=', summary)
        self.assertNotIn('write=', summary)

    def test_compare_io_does_not_confirm_early_stops(self):
        image = self.poll_image([])
        for base in (0, 8192):
            image[base+256:base+258] = bytes(UNSUPPORTED)
        with redirect_stdout(StringIO()):
            self.assertFalse(compare(image, PROBE, compare_io=True))

    def test_compare_layouts_despite_identical_stops(self):
        # A temporary write into inactive RB7 is undone before the stop.
        image = self.poll_image([0x3a, 0x81, 0x73, 0x3a, 0x81, 0, 9, 0xf0, 1, 0xf8])
        log = StringIO()
        with redirect_stdout(log):
            self.assertTrue(compare(image, PROBE))
        self.assertNotIn('ram=', log.getvalue())
        log = StringIO()
        with redirect_stdout(log):
            self.assertFalse(compare(image, PROBE, compare_ram=True))
        summary = log.getvalue()
        self.assertEqual(summary.count('PC=ae43 field=registers'), 4)
        self.assertEqual(summary.count('ram=difference step=12 '), 2)
        self.assertEqual(summary.count('ram=difference step=14 '), 2)
        self.assertEqual(summary.count('data=f801 read stop=unmapped'), 4)
        self.assertNotIn('value=', summary)

    def test_resume_checkpoint(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0xb9, 0x79, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)
        def run(*args):
            return subprocess.run([PROBE, '--resume-checkpoint', *args],
                                  input=header(1, 0, 2)+image, capture_output=True, timeout=10)
        result = run('2')
        self.assertEqual(result.returncode, 0)
        self.assertIn(b'boot=14 resumed=2 PC=ae92 stop=budget', result.stdout)
        result = run('3')
        self.assertEqual(result.returncode, 1)
        self.assertIn(b'boot=14 resumed=2 PC=ae92 stop=unmapped write=f800', result.stdout)
        self.assertNotIn(b'79', result.stdout)
        self.assertEqual(result.stderr, b'')
        for args in ([], ['0'], ['65537'], ['-1'], ['2x'], ['1', '--mirror']):
            self.assertEqual(run(*args).returncode, 2)
        image[pos+4:pos+7] = bytes([0x2c, 0x96, 0xae])
        result = run('65536')
        self.assertEqual(result.returncode, 1)
        self.assertIn(b'boot=14 resumed=65522 PC=ae96 stop=limit', result.stdout)
        image[pos+4:pos+6] = bytes(UNSUPPORTED)
        self.assertIn(b'PC=ae96 stop=unsupported', run('3').stdout)
        image[pos+4:pos+8] = bytes([9, 0xf0, 0xbf, 0xf9])
        self.assertIn(b'stop=unmapped read=f9bf', run('3').stdout)

    def test_resume_extra_ae92(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0x2c, 0x9c, 0xae, 0, 0, 0,
                0x0a, 0x30, 0x60, 0x01, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)
        image[0x160] = 0x7d
        def run(extra, steps='1000', initial=1, *options):
            return subprocess.run([PROBE, '--resume-checkpoint', steps, '--extra-ae92', extra, *options],
                                  input=header(initial, 0, 2)+image, capture_output=True, timeout=10)
        traced = run('126', '1000', 1, '--trace-pairs')
        self.assertEqual(traced.stdout.count(b'Pair '), 126)
        self.assertIn(b'Pair load=502 store=504 gap=1 ', traced.stdout)
        self.assertNotIn(b'7d', traced.stdout)
        self.assertEqual(run('1', '4', 1, '--unknown').returncode, 2)
        result = run('126')
        self.assertEqual(result.returncode, 1)
        self.assertIn(b'stop=unmapped write=f800', result.stdout)
        self.assertIn(b'extra=126 indexed=127 paired=126 equal=126', result.stdout)
        self.assertNotIn(b'7d', result.stdout)
        self.assertEqual(result.stderr, b'')
        self.assertEqual(run('1', '4').returncode, 0)
        for extra in ('0', '127', '128', '-1', '1x'):
            self.assertEqual(run(extra).returncode, 2)
        self.assertIn(b'Checkpoint load failed', run('126', initial=2).stdout)
        self.assertIn(b'extra=125 indexed=126 paired=125 equal=125', run('125', initial=2).stdout)
        image[0x160] = 0
        self.assertIn(b'extra=1 indexed=1 paired=1 equal=1', run('1', '4').stdout)
        # A failed load never contributes a pair.
        image[pos+12:pos+14] = bytes([0, 0xf8])
        self.assertIn(b'read=f800 extra=0 indexed=0 paired=0 equal=0', run('1').stdout)
        image[pos+12:pos+14] = bytes([0x60, 1])
        # Change A after the indexed load, then omit the load altogether.
        image[pos+14:pos+19] = bytes([0xb9, 0x3e, 0x2c, 0x92, 0xae])
        self.assertIn(b'extra=1 indexed=1 paired=1 equal=0', run('1', '5').stdout)
        image[pos+4:pos+7] = bytes([0x2c, 0x92, 0xae])
        self.assertIn(b'extra=1 indexed=0 paired=0 equal=0', run('1', '2').stdout)
        image[pos+4:pos+8] = bytes([9, 0xf1, 0, 0xf8])
        self.assertIn(b'PC=ae96 stop=unmapped write=f800', run('1').stdout)

    def test_intervening_accumulator_changes(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0x2c, 0x9c, 0xae, 0, 0, 0,
                0x0a, 0x30, 0x60, 0x01]
        image[pos:pos+len(code)] = bytes(code)

        def run(middle, value=0, budget=64, trace=False):
            image[0x160] = value
            tail = middle + [0x2c, 0x92, 0xae]
            image[pos+14:pos+14+len(tail)] = bytes(tail)
            result = subprocess.run([PROBE, '--resume-checkpoint', str(budget), '--extra-ae92', '1',
                                     *(['--trace-pairs'] if trace else [])],
                                    input=header(1, 0, 2)+image, capture_output=True, timeout=10)
            self.assertEqual(result.stderr, b'')
            self.assertIn(b'SP=0000', result.stdout)
            self.assertNotIn(b'7d', result.stdout)
            return result.stdout

        self.assertNotIn(b'Pair ', run([]))
        self.assertEqual(run([], trace=True).splitlines()[0],
                         b'Pair load=2 store=4 gap=1 equal=1 changed=0 switched=0')
        self.assertIn(b'Pair load=2 store=6 gap=3 equal=1 changed=1 switched=0',
                      run([0xb9, 0x3e, 0xb9, 0x7d], 0x7d, trace=True))
        self.assertNotIn(b'Pair ', run([], budget=3, trace=True))
        self.assertIn(b'equal=1 changed=0 switched=0', run([], 0x7d))
        self.assertIn(b'equal=0 changed=1 switched=0', run([0xb9, 0x3e], 0x7d))
        self.assertIn(b'equal=1 changed=1 switched=0', run([0xb9, 0x3e, 0xb9, 0x7d], 0x7d))
        # SWRS and SEL can select another accumulator even when both hold zero.
        for middle in ([0x43, 0x43], [5, 0xa9, 5, 0xa8]):
            self.assertIn(b'equal=1 changed=0 switched=1', run(middle))
        self.assertIn(b'equal=1 changed=1 switched=1', run([0x43, 0x43], 0x7d))
        # Neither an incomplete pair nor a rejected second store adds a count.
        self.assertIn(b'paired=0 equal=0 changed=0 switched=0', run([0xb9, 1], budget=3))
        self.assertIn(b'paired=1 equal=0 changed=1 switched=0', run([0xb9, 1]))

    def test_checkpoint_source_address(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 5, 0xba, 0xbf, 3, 0x14, 0,
                0x0a, 0x30, 0xfe, 0xff, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)

        def run(steps):
            result = subprocess.run([PROBE, '--resume-checkpoint', str(steps), '--extra-ae92', '2'],
                                    input=header(1, 0, 2)+image, capture_output=True, timeout=10)
            self.assertEqual(result.stderr, b'')
            return result.stdout

        # SEL RB2,ALT selects R7 as B. FFFE + 3 wraps to internal address 1.
        self.assertNotIn(b'source=', run(5))
        self.assertIn(b'source=0001 intervening=1', run(6))
        image[pos+12:pos+14] = bytes([0xfd, 0xff])
        self.assertIn(b'source=0000 intervening=1', run(6))
        image[pos+12:pos+14] = bytes([0xfd, 0xf7])
        self.assertIn(b'read=f800', run(6))
        self.assertNotIn(b'source=', run(6))
        image[pos+12:pos+14] = bytes([0x20, 0xfe])
        image[pos+14:pos+19] = bytes([0x43, 0x43, 0x2c, 0x92, 0xae])
        self.assertIn(b'source=fe23 intervening=3', run(8))

    def test_compare_checkpoint(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0x2c, 0x9c, 0xae, 0, 0, 0,
                0x0a, 0x30, 0x60, 0x01, 0x0b, 0xfc, 0x34, 0xd2, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)
        image[0x160] = 0x7d

        def run(status, steps='512', data=None, *options):
            result = subprocess.run([PROBE, '--compare-checkpoint', steps, *options],
                                    input=header(1, 0, 2)+image if data is None else data,
                                    capture_output=True, timeout=10)
            self.assertEqual(result.returncode, status, result.stdout)
            self.assertEqual(result.stderr, b'')
            self.assertNotIn(b'7d', result.stdout)
            return result.stdout

        log = run(0)
        self.assertIn(b'Baseline boot=14 resumed=4 PC=ae92 stop=unmapped write=f800 SP=d234', log)
        self.assertIn(b'Trial boot=14 resumed=9 PC=ae92 stop=unmapped write=f800 extra=1', log)
        self.assertIn(b'indexed=2 paired=1 equal=1 changed=0 switched=0 SP=d234', log)
        self.assertIn(b'advanced=1', log)
        self.assertIn(b'advanced=0', run(1, '4'))
        self.assertIn(b'PC=ae96 stop=budget extra=1', run(0, '5'))
        for data in (header(1, 0, 2)+image[:-1], header(1, 0, 2)+image+b'x',
                     header(127, 0, 2)+image):
            self.assertEqual(run(1, data=data), b'Checkpoint load failed\n')
        for args in (('0',), ('65537',), ('1', None, '--extra-ae92', '1')):
            self.assertEqual(run(2, *args), b'')
        # A different F800 write site and a failed indexed read block both runs.
        image[pos+12:pos+14] = bytes([0, 0xf8])
        self.assertEqual(run(1).count(b'read=f800'), 2)
        image[pos+4:pos+8] = bytes([9, 0xf1, 0, 0xf8])
        self.assertEqual(run(1).count(b'PC=ae96 stop=unmapped write=f800'), 2)

        # DBNZ returns to AE92 just once. The trial must still reject F9BF.
        image = self.poll_image([0x3a, 0x81, 2, 0x2c, 0x92, 0xae])
        image[pos:pos+11] = bytes([9, 0xf1, 0, 0xf8, 0x3b, 0x81, 0xf9, 9, 0xf0, 0xbf, 0xf9])
        self.assertIn(b'PC=ae99 stop=unmapped read=f9bf extra=1 indexed=0 paired=0', run(0))
        image[pos+4:pos+6] = bytes([0x14, 0xfe])
        self.assertEqual(run(1, '65536').count(b'stop=limit'), 2)

    def test_installed_route_and_playback(self):
        image = self.route_image()
        image[-2:] = bytes([0x7f, 0xff])

        def check(config, status):
            output = StringIO()
            with redirect_stdout(output):
                self.assertEqual(run_checks(PROBE, config+image), status, output.getvalue())
            return output.getvalue()

        config = header(2, 262142, 2, next_store=True)
        # A mirror mismatch must not hide an independent successful audition.
        report = check(config, 1)
        self.assertIn('first_difference=2', report)
        self.assertIn('AE92 target=3 ', report)
        self.assertIn('F9BF target=3 ', report)
        self.assertIn('Checkpoint stereo=varying next-store=accepted', report)
        self.assertIn('triggers=3', report)
        image[8192+0x160] = image[0x160]
        report = check(config, 0)
        self.assertIn('AE92 target=127 ', report)
        self.assertIn('AE92 target=3 ', report)
        self.assertEqual(report.count('Flow preserved=8'), 2)
        report = check(header(127, 262142, 2), 1)
        self.assertIn('Checkpoint stereo=varying', report)
        self.assertIn('store limit', report)
        self.assertNotIn('target=128', report)

    def test_installed_cycle_checks_each_transfer(self):
        image = self.route_image()
        image[8192+0x160] = image[0x160]
        image[-2:] = bytes([0x7f, 0xff])

        def check(boot, status):
            output = StringIO()
            config = header(boot, 262142, 2, four_stores=True)
            with redirect_stdout(output):
                self.assertEqual(run_checks(PROBE, config+image), status, output.getvalue())
            return output.getvalue()

        report = check(123, 0)
        self.assertEqual(report.count('F9BF target='), 4)
        self.assertEqual(report.count('Flow preserved=8'), 5)  # survey plus four
        for target in range(124, 128):
            self.assertIn(f'F9BF target={target} ', report)
            self.assertIn(f'AE92 target={target} ', report)
        self.assertNotIn('target=128', report)

        # Only the second continuation overwrites A with the same value.
        # The playback comparison still passes and cannot mask that failure.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0xba, 2, 0x2c, 0x92, 0xae])
        pos = 8192 + 0xaea0
        image[pos:pos+7] = bytes([0x32, 2, 0xb9, image[0x160], 0x2c, 0x92, 0xae])
        report = check(1, 1)
        self.assertIn('Next transfer 3 failed', report)
        self.assertIn('Flow preserved=0 unchanged=8', report)
        for target in (2, 4, 5):
            self.assertIn(f'Next transfer {target} passed', report)
        self.assertIn('Playback comparison passed', report)

    def test_compare_audition_takes_either_format(self):
        image = self.route_image()
        image[-2:] = bytes([0x7f, 0xff])

        def run(config, status):
            p = subprocess.run([PROBE, '--compare-audition'], input=config+image,
                               capture_output=True, timeout=10)
            self.assertEqual(p.returncode, status, p.stdout)
            self.assertEqual(p.stderr, b'')
            return p.stdout

        # A late change after many blocks must count. No raw bytes or paths.
        plain = header(1, 0, 262144)
        gated = b'RD50GAT1'+plain[8:]
        for config in (plain, gated):
            self.assertEqual(run(config, 0), b'Audition words=262144 replay=4 stereo=matched timelines=6 triggers=3\n')
        self.assertEqual(run(header(1, 0, 128), 1), b'Audition constant\n')
        self.assertEqual(run(b'INVALID!'+plain[8:], 2), b'')
        self.assertEqual(run(plain[:-1], 2), b'')
        self.assertEqual(run(plain+b'x', 2), b'')
        self.assertEqual(run(header(127, 0, 2), 1), b'Audition gate unavailable\n')
        image[8192+0xae96:8192+0xae98] = bytes(UNSUPPORTED)
        self.assertEqual(run(plain, 1), b'Audition gate unavailable\n')

    def test_compare_audition_split_retrigger(self):
        image = self.route_image()
        image[-512:] = bytes([0x7f, 0xff, 0xff, 0xff])*128
        config = header(1, 261888, 256)
        p = subprocess.run([PROBE, '--compare-audition'], input=config+image,
                           capture_output=True, timeout=10)
        self.assertEqual(p.returncode, 0)
        self.assertEqual(p.stderr, b'')
        self.assertEqual(p.stdout, b'Audition words=256 replay=4 stereo=matched timelines=6 triggers=3\n')

    def test_compare_audition_maximum_replay(self):
        image = self.route_image()
        # A 64-instruction continuation and a one-shot shorter than a block.
        pos = 8192 + 0xae96
        image[pos:pos+7] = bytes([0xba, 61, 0x32, 0xfe, 0x2c, 0x92, 0xae])
        image[-4:] = bytes([0x7f, 0xff, 0xff, 0xff])
        p = subprocess.run([PROBE, '--compare-audition'], input=header(1, 262142, 2)+image,
                           capture_output=True, timeout=10)
        self.assertEqual(p.returncode, 0, p.stdout)
        self.assertEqual(p.stderr, b'')
        self.assertEqual(p.stdout, b'Audition words=2 replay=64 stereo=matched timelines=6 triggers=3\n')

    def discover(self, image, status, *args):
        p = subprocess.run([PROBE, *args], input=image, capture_output=True, timeout=10)
        self.assertEqual((p.returncode, p.stderr), (status, b''), p.stdout)
        return p.stdout

    def boundary_image(self, count):
        image = self.route_image(value=0)
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0xba, count, 0x2c, 0x92, 0xae])
        pos = 8192 + 0xae96
        # DBNZ C enters the load path or falls through to a fresh F9BF read.
        image[pos:pos+6] = bytes([0x32, 4, 9, 0xf0, 0xbf, 0xf9])
        return image

    def test_ae92_boundary(self):
        image = self.boundary_image(127)
        flag = '--ae92-boundary'
        out = self.discover(image, 0, flag)
        self.assertEqual(out.count(b'limit=126 writes=126'), 4)
        self.assertEqual(out.count(b'PC=ae92 SP=0000 stop=unmapped write=f800'), 4)
        self.assertEqual(out.count(b'PC=ae98 SP=0000 stop=unmapped read=f9bf'), 4)
        self.assertEqual(out.count(b'matched=1'), 4)
        self.assertIn(b'mirror=0 polls=0 limit=127 writes=127 steps=520 ', out)
        self.assertIn(b'mirror=1 polls=1 limit=127 writes=127 steps=522 ', out)
        self.assertEqual(self.discover(image, 2, flag, '127'), b'')
        self.assertEqual(self.discover(image+b'x', 2, flag), b'')

    def test_experimental_eram(self):
        flag = '--port-window'
        image = bytearray(8192 + 65536 + 524288)
        for bit in ('5', '7', '8', '-1', '00'):
            self.assertEqual(self.discover(image, 2, flag, '--eram-a14', bit), b'')
        # Write distinct bytes to both tone pages. Read each page into P1.
        code = []
        for bank in (0, 1):
            code += [0x2b, 0, bank, 0xb9, 0x31+bank, 9, 0xf1, 0xff, 0xbf]
        for bank in range(8):
            pins = (bank & 1) | ((bank & 2) << 6) | ((bank & 4) << 3)
            code += [0x2b, 0, pins, 9, 0xf0, 0xff, 0xbf, 0x22, 1]
        code += UNSUPPORTED
        for base in (0, 8192):
            image[base:base+2] = bytes([0, 1])
            image[base+256:base+256+len(code)] = bytes(code)
        image[8192+0xbfff] = 0x45
        image[8192+0xffff] = 0x67
        out = self.discover(image, 1, flag, '--eram-a14', '0', '--trace-sfr')
        rows = [r for r in out.splitlines() if b'addr=ff01 ' in r]
        values = ['31', '32', 'ff', 'ff', '45', '45', '67', '67']
        self.assertEqual(len(rows), 32)
        for i, row in enumerate(rows):
            self.assertIn(f'bank={i%8} '.encode(), row)
            self.assertTrue(row.endswith(('new='+values[i%8]).encode()), row)

    def test_internal_ram_bounds(self):
        for addr in (0xe000, 0xe704, 0xf3ff, 0xfdff, 0xfe00, 0xfeff, 0xff00):
            for op in (0xf0, 0xf1):
                code = [9, op, addr & 255, addr >> 8, *UNSUPPORTED]
                result = self.timeline(code, [])
                self.assertIn(b'PC=0104' if 0xfe00 <= addr < 0xff00 else b'PC=0100',
                              result.stdout)

    def test_e701_modes(self):
        image = self.boundary_image(127)
        for base in (0, 8192):
            image[base:base+2] = bytes([253, 0])
            image[base+253:base+256] = bytes([43, 0, 0x20])
        image[8192+0xae98:8192+0xae98+3] = bytes([44, 0, 0x21])
        image[8192+0x2100:8192+0x2106] = bytes([43, 0, 0xa0, 44, 0, 0x80])
        pos = 8192+0xc000
        image[pos:pos+3] = bytes([44, 0xf4, 0x81])
        start = pos+500
        store = [9, 0xf1, 1, 0xe7]
        image[start:start+10] = bytes(store + [9, 0xf0, 1, 0xe7] + UNSUPPORTED)
        def run(*args, status=0):
            return self.discover(image, status, '--port-window', '--trace-e7', *args)
        mode = '--e701-mode'
        rb = '--e701-readback'
        self.assertEqual(run(), run(mode, 'reject'))
        self.assertEqual(run().count(b'PC=81f4 SP=0000 bank=6 write=e701 accepted=0'), 4)
        for args in [(mode,), (mode, 'bad'), (rb,), (mode, 'sink', rb),
                     (mode, 'model', rb), (mode, 'latch', rb, rb),
                     (mode, 'sink', mode, 'model')]:
            self.assertEqual(run(*args, status=2), b'')
        for args, accepted in [(('sink',), 0), (('latch',), 0),
                               (('latch', rb), 1), (('model',), 1)]:
            out = run(mode, *args)
            self.assertEqual(out.count(b'write=e701 accepted=1'), 4)
            self.assertEqual(out.count(f'read=e701 accepted={accepted}'.encode()), 4)
            self.assertEqual(out.count(b'acceptedWrites=1 limitHit=0'), 4)
        once = '--e700-once'
        self.assertEqual(run(once, status=2), b'')
        self.assertEqual(run(mode, 'sink', once, once, status=2), b'')
        # A second E700 store must fault even after the one permitted store.
        e700 = [9, 0xf1, 0, 0xe7]
        image[start+4:start+14] = bytes([0xb9, 1] + e700 + e700)
        self.assertEqual(run(mode, 'sink').count(b'PC=81fa SP=0000 bank=6 stop=unmapped write=e700'), 4)
        for name in ('sink', 'latch', 'model'):
            out = run(mode, name, once)
            self.assertEqual(out.count(b'write=e700 accepted=1'), 4)
            self.assertEqual(out.count(b'PC=81fe SP=0000 bank=6 stop=unmapped write=e700'), 4)
            self.assertEqual(out.count(b'e700Used=1'), 4)
        image[start+4:start+8] = bytes(e700)
        self.assertEqual(run(mode, 'sink', once).count(b'e700Used=0'), 4)
        image[start+4:start+10] = bytes([0xb9, 1] + e700)
        image[start:start+4] = bytes([9, 0xf1, 2, 0xe7])
        self.assertEqual(run(mode, 'sink', once).count(b'e700Used=0'), 4)
        image[start:start+4] = bytes(store)
        image[start+4:start+7] = bytes([44, 0xf4, 0x81])
        for name in ('sink', 'latch', 'model'):
            out = run(mode, name)
            self.assertEqual(out.count(b'write=e701 accepted=1'), 4*64)
            self.assertEqual(out.count(b'write=e701 accepted=0'), 4)
            self.assertEqual(out.count(b'acceptedWrites=64 limitHit=1'), 4)

    def test_e7_port_trace(self):
        flag = '--port-window'
        image = self.boundary_image(127)
        for base in (0, 8192):
            image[base:base+2] = bytes([253, 0])
            image[base+253:base+256] = bytes([43, 0, 0x20])
        pos = 8192 + 0xae98
        image[pos:pos+3] = bytes([44, 0, 0x21])
        image[8192+0x2100:8192+0x2106] = bytes([43, 0, 0xa0, 44, 0, 0x80])
        pos = 8192 + 0xc000
        image[pos:pos+11] = bytes([9, 0xf1, 2, 0xe7, 9, 0xf1, 3, 0xe7, 44, 0xf4, 0x81])
        for opcode, direction in ((0xf1, b'write'), (0xf0, b'read')):
            image[pos+500:pos+504] = bytes([9, opcode, 1, 0xe7])
            control = self.discover(image, 0, flag)
            traced = self.discover(image, 0, flag, '--trace-e7')
            rows = traced.splitlines(keepends=True)
            self.assertEqual(b''.join(r for r in rows if not r.startswith(b'E7 ')), control)
            events = [r for r in rows if r.startswith(b'E7 ')]
            self.assertEqual(len(events), 12)
            for i in range(0, 12, 3):
                self.assertIn(b'write=e702 accepted=1', events[i])
                self.assertIn(b'write=e703 accepted=1', events[i+1])
                self.assertIn(b'PC=81f4 SP=0000 bank=6 '+direction+b'=e701 accepted=0', events[i+2])
        self.assertEqual(self.discover(image, 2, flag, '--trace-e7', '--trace-e7'), b'')

    def test_port_lower_mirror(self):
        image = self.boundary_image(127)
        pos = 8192 + 0xae98
        image[pos:pos+3] = bytes([0x2c, 0, 0x80])
        image[8192+0x8000:8192+0x8002] = bytes(UNSUPPORTED)
        for bit in (0, 1, 2, 3, 4, 6):
            for bank, bits in ((4, 0x20), (5, 0x20 | (1 << bit))):
                for base in (0, 8192):
                    image[base:base+2] = bytes([253, 0])
                    image[base+253:base+256] = bytes([43, 0, bits])
                out = self.discover(image, 0, '--port-window', '--eram-a14', str(bit))
                self.assertEqual(out.count(b'writes=127'), 4)
                self.assertEqual(out.count(f'bank={bank} stop=unsupported'.encode()), 4)

    def test_port_rom_window(self):
        flag = '--port-window'
        image = self.boundary_image(127)
        # With no ROM selection the first banked fetch must fail.
        self.assertIn(b'stop=unmapped', self.discover(image, 1, flag))
        for base in (0, 8192):
            image[base:base+2] = bytes([0xfd, 0])
            image[base+0xfd:base+0x100] = bytes([0x2b, 0, 0x20])
        pos = 8192 + 0xae98
        image[pos:pos+3] = bytes([0x2c, 0, 0x21])
        image[8192+0x8000:8192+0x8002] = bytes(UNSUPPORTED)
        image[8192+0xc000:8192+0xc004] = bytes([9, 0xf0, 0xbf, 0xf9])
        for bits in (0, 0x20, 0x60, 0xa0, 0xe0):
            image[8192+0x2100:8192+0x2106] = bytes([0x2b, 0, bits, 0x2c, 0, 0x80])
            out = self.discover(image, 0 if bits else 1, flag)
            expected = (b'bank=6 stop=unmapped read=f9bf' if bits&0x80 else
                        b'bank=4 stop=unsupported' if bits else b'bank=none stop=unmapped')
            self.assertEqual(out.count(expected), 4)
            self.assertEqual(out.count(b'writes=127'), 4)
        self.assertEqual(self.discover(image, 2, flag, '4'), b'')

    def test_post_reset_banks(self):
        flag = '--compare-8000'
        image = self.boundary_image(127)
        self.assertEqual(self.discover(image, 1, flag).count(b'paired=0'), 4)
        pos = 8192 + 0xae98
        image[pos:pos+3] = bytes([0x2c, 0, 0x80])
        image[8192+0x8000:8192+0x8002] = bytes(UNSUPPORTED)
        image[8192+0xc000:8192+0xc004] = bytes([9, 0xf0, 0xbf, 0xf9])
        out = self.discover(image, 0, flag)
        for polls, step in ((0, 521), (1, 523)):
            prefix = f'polls={polls} '.encode()
            self.assertEqual(out.count(prefix + f'bank=4 steps={step} PC=8000 SP=0000 stop=unsupported'.encode()), 2)
            self.assertEqual(out.count(prefix + f'bank=6 steps={step} PC=8000 SP=0000 stop=unmapped read=f9bf'.encode()), 2)
            self.assertEqual(out.count(prefix + f'paired=1 entry={step} SP=0000'.encode()), 2)
        self.assertEqual(self.discover(image, 2, flag, '6'), b'')
        self.assertNotIn(b'bank=6', self.discover(image, 0, '--ae92-boundary'))
        self.assertNotIn(b'bank=6', self.discover(self.boundary_image(128), 1, flag))

    def test_la32_bus_observation(self):
        image = self.boundary_image(127)
        plain = self.discover(image, 0, '--ae92-boundary')
        report = self.discover(image, 0, '--la32-bus')
        self.assertEqual(b''.join(line for line in report.splitlines(True)
                                  if not line.startswith(b'LA32 ')), plain)
        self.assertEqual(report.count(b' low=132 high=2 control=0 denied=1 ae92=127'), 4)
        self.assertEqual(report.count(b' low=131 high=2 control=0 denied=1 ae92=126'), 4)
        self.assertEqual(report.count(b' status=3 '), 4)
        self.assertEqual(report.count(b' status=4 '), 4)
        self.assertNotIn(b'value=', report)
        # A denied odd-address store must not count as a high-byte write.
        pos = 8192 + 0xae98
        image[pos:pos+4] = bytes([9, 0xf1, 1, 0xf8])
        report = self.discover(image, 0, '--la32-bus')
        self.assertEqual(report.count(b' high=2 control=0 denied=1 ae92=127'), 4)
        self.assertEqual(report.count(b'write=f801'), 4)
        self.assertEqual(self.discover(image, 2, '--la32-bus', '1'), b'')

    def test_boundary_control_flow(self):
        flag = '--ae92-boundary'
        out = self.discover(self.boundary_image(127), 0, flag)
        self.assertEqual(out.count(b'common=1 branch=ae96 after126=ae9c after127=ae98'), 4)
        # One more iteration reaches the denied 128th write on an identical path.
        out = self.discover(self.boundary_image(128), 0, flag)
        self.assertEqual(out.count(b'common=4 next=repeat'), 4)
        self.assertEqual(out.count(b'write=f800'), 8)
        self.assertNotIn(b'branch=', out)
        # A later fault must preserve the first divergence.
        image = self.boundary_image(127)
        image[8192+0xae98:8192+0xae9c] = bytes([5, 0xa8, *UNSUPPORTED])
        out = self.discover(image, 0, flag)
        self.assertEqual(out.count(b'PC=ae9a SP=0000 stop=unsupported'), 4)
        self.assertEqual(out.count(b'after127=ae98'), 4)

    def test_ae92_boundary_incomplete_paths(self):
        flag = '--ae92-boundary'
        for count in (1, 125, 126):
            out = self.discover(self.boundary_image(count), 1, flag)
            self.assertEqual(out.count(b'matched=0'), 4)
            self.assertEqual(out.count(b'read=f9bf'), 8)
        image = self.boundary_image(127)
        image[8192+256:8192+258] = bytes(UNSUPPORTED)
        out = self.discover(image, 1, flag)
        self.assertEqual(out.count(b'matched=1'), 2)
        self.assertEqual(out.count(b'steps=0 PC=0100 SP=0000 stop=unsupported'), 4)
        image = self.boundary_image(127)
        image[8192+0xae96:8192+0xae98] = bytes([0x14, 0xfe])
        self.assertEqual(self.discover(image, 1, flag).count(b'steps=65536'), 8)

    def test_find_cycle_respects_store_ceiling(self):
        image = self.route_image([0xc3], value=0)
        flag = '--find-cycle'
        self.assertEqual(self.discover(image, 1, flag), b'Cycle unavailable stores=127\n')
        for index in (126, 125, 7, 3, 0):
            image[0x160+index] = 0x7d
            if index == 126:
                self.assertEqual(self.discover(image, 1, flag), b'Cycle unavailable stores=127\n')
            else:
                expected = f'Cycle boot={max(1, index-2)}\n'.encode()
                self.assertEqual(self.discover(image, 0, flag), expected)
        self.assertEqual(self.discover(image, 2, flag, '1'), b'')
        self.assertEqual(self.discover(image[:-1], 2, flag), b'')
        self.assertEqual(self.discover(image+b'x', 2, flag), b'')

    def test_find_cycle_limits_each_replay(self):
        flag = '--find-cycle'
        # Jump, load, increment B, counted delay, jump and store.
        for n in (59, 60):
            image = self.route_image([0xc3, 0xba, n-1, 0x32, 0xfe], value=0)
            image[0x161] = 1
            if n == 59:
                self.assertEqual(self.discover(image, 0, flag), b'Cycle boot=1\n')
            else:
                self.assertEqual(self.discover(image, 1, flag), b'Cycle unavailable stores=127\n')
        # DBNZ C from zero delays every interval.
        image = self.route_image([0xc3], value=0)
        pos = 8192 + 0xae96
        image[pos:pos+5] = bytes([0x32, 0xfe, 0x2c, 0x9c, 0xae])
        image[0x162] = 1
        self.assertEqual(self.discover(image, 1, flag), b'Cycle unavailable stores=127\n')
        # Reset C to one after the first long delay. The second store can end boot.
        image[8192+0xaea0:8192+0xaea6] = bytes([0xc3, 0xba, 1, 0x2c, 0x92, 0xae])
        self.assertEqual(self.discover(image, 0, flag), b'Cycle boot=2\n')
        image = self.route_image([0xc3], value=0)
        image[0x162] = 1
        # A varying but incomplete suffix must fail on an unmapped read.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0xba, 4, 0x2c, 0x92, 0xae])
        pos = 8192 + 0xae96
        image[pos:pos+6] = bytes([0x32, 4, 9, 0xf0, 0xbf, 0xf9])
        self.assertEqual(self.discover(image, 1, flag), b'Cycle unavailable stores=4\n')
        image[8192+0xae38+12] = 5
        self.assertEqual(self.discover(image, 0, flag), b'Cycle boot=1\n')
        image = self.route_image([0xc3, 0x65, 0, 0xc0, 0xba, 1, 0x15, 0], value=0)
        image[0x161] = 1
        self.assertEqual(self.discover(image, 1, flag), b'Cycle unavailable stores=127\n')

    def test_find_pair_checks_every_offset(self):
        image = self.route_image([0xc3], value=0)
        flag = '--find-pair'
        self.assertEqual(self.discover(image, 1, flag, '3'), b'Cycle unavailable stores=127\n')
        image[0x164] = 1
        for args in ([], ['1'], ['131073'], ['-2'], ['3x'], ['3', '4']):
            self.assertEqual(self.discover(image, 2, flag, *args), b'')
        self.assertEqual(self.discover(image, 1, flag, '2'), b'Windows unavailable\n')
        # Last possible pair. Equal decoded windows, then vary only the final word.
        image[-12:-10] = image[-6:-4] = bytes([0x7f, 0xff])
        self.assertEqual(self.discover(image, 1, flag, '3'), b'Windows unavailable\n')
        image[-2:] = bytes([0xff, 0xff])
        self.assertEqual(self.discover(image, 0, flag, '3'), b'Pair boot=2 first=262138 length=3\n')
        # An earlier, unaligned start wins. Check actual playback from this configuration.
        pcm = 8192 + 65536
        image[pcm+6:pcm+8] = image[pcm+10:pcm+12] = bytes([0xff, 0xff])
        self.assertEqual(self.discover(image, 0, flag, '3'), b'Pair boot=2 first=1 length=3\n')
        config = header(2, 1, 3, paired=True)
        self.assertEqual(self.discover(config+image, 0, '--compare-audition'),
                         b'Audition windows=2 stereo=matched triggers=5\n')
        self.assertEqual(self.discover(image, 0, flag, '131072'),
                         b'Pair boot=2 first=0 length=131072\n')

    def test_paired_window_comparison(self):
        image = self.route_image([0xc3], value=0)
        image[0x161] = image[0x163] = 1
        config = b'RD50AB01' + header(1, 261886, 129)[8:]
        # Both regions vary but only the last word distinguishes them.
        image[-516:-514] = image[-258:-256] = bytes([0x7f, 0xff])
        image[-2:] = bytes([0xff, 0xff])

        def run(flag, status, message):
            result = subprocess.run([PROBE, flag], input=config+image,
                                    capture_output=True, timeout=10)
            self.assertEqual((result.returncode, result.stdout, result.stderr),
                             (status, message+b'\n', b''))

        run('--check-audition', 0, b'Checkpoint stereo=varying windows=2')
        run('--compare-audition', 0, b'Audition windows=2 stereo=matched triggers=5')
        image[0x161] = image[0x163] = 0
        run('--compare-audition', 1, b'Paired windows unavailable')
        image[0x163] = 1
        run('--compare-audition', 0, b'Audition windows=2 stereo=matched triggers=5')
        image[-2:] = bytes(2)
        run('--compare-audition', 1, b'Paired windows unavailable')

    def test_four_store_audition(self):
        image = self.route_image()
        image[-2:] = bytes([0x7f, 0xff])
        config = b'RD50SEQ1' + header(1, 262142, 2)[8:]
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0xba, 4, 0x2c, 0x92, 0xae])
        pos = 8192 + 0xae96
        image[pos:pos+7] = bytes([0x32, 2, 0x14, 0, 0x2c, 0x92, 0xae])
        for opcode, status, message in (([0x14, 0], 0, b'Checkpoint stereo=varying cycle=4'),
                                        (UNSUPPORTED, 1, b'Checkpoint load failed')):
            image[pos+2:pos+4] = bytes(opcode)
            p = subprocess.run([PROBE, '--check-audition'], input=config+image,
                               capture_output=True, timeout=10)
            self.assertEqual((p.returncode, p.stdout, p.stderr), (status, message+b'\n', b''))
            comparison = subprocess.run([PROBE, '--compare-audition'], input=config+image,
                                        capture_output=True, timeout=10)
            expected = (b'Audition gate unavailable\n' if status else
                        b'Audition words=2 cycle=3,3,3,4 stereo=matched timelines=6 triggers=5\n')
            self.assertEqual((comparison.returncode, comparison.stdout, comparison.stderr),
                             (status, expected, b''))

    def test_checkpoint_note_gate(self):
        image = self.route_image()
        image[-2:] = bytes([0x7f, 0xff])
        config = b'RD50GAT1' + header(1, 262142, 2)[8:]

        def audition():
            return subprocess.run([PROBE, '--check-audition'], input=config+image,
                                  capture_output=True, timeout=10)
        good = audition()
        self.assertEqual(good.returncode, 0)
        self.assertEqual(good.stdout, b'Checkpoint stereo=varying next-store=accepted\n')
        self.assertEqual(good.stderr, b'')
        # Keep the first store intact but block the second transfer.
        image[8192+0xae96:8192+0xae9a] = bytes([9, 0xf0, 0xbf, 0xf9])
        blocked = audition()
        self.assertEqual(blocked.returncode, 1)
        self.assertEqual(blocked.stdout, b'Checkpoint load failed\n')

    def test_checkpoint_preflight(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        image[pos:pos+6] = bytes([9, 0xf1, 0, 0xf8, 5, 255])
        image[-2:] = bytes([0x7f, 0xff])
        def check(data, code, message):
            result = subprocess.run([PROBE, '--check-audition'], input=data,
                                    capture_output=True, timeout=10)
            self.assertEqual(result.returncode, code)
            self.assertEqual(result.stdout, message + b'\n')
            self.assertEqual(result.stderr, b'')
        # Only the very last word varies, after many blocks.
        for size in (2, 128, 129, 16384, 262144):
            check(header(1, 262144-size, size)+image, 0, b'Checkpoint stereo=varying')
        check(header(1, 0, 262143)+image, 1, b'Checkpoint stereo=constant')
        check(header(2, 0, 256)+image, 1, b'Checkpoint load failed')
        check(header(1, 0, 256)+image[:-1], 1, b'Checkpoint load failed')

    def test_compare_private_ae92_payloads(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 9, 0xf0, 0x60, 1, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)
        def run(count):
            return subprocess.run([PROBE, '--compare-ae92', str(count)], input=image,
                                  capture_output=True, timeout=10)
        image[0x160] = image[8192+0x160] = 0xa5
        result = run(127)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b'AE92 paths=4 writes=127 payloads=matched\n')
        # Same timing, different byte on the second store only in mirror mode.
        image[8192+0x160] = 0x7d
        self.assertEqual(run(1).returncode, 0)
        result = run(2)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, b'AE92 mirror=1 polls=0 first_difference=2\n')
        self.assertEqual(result.stderr, b'')
        image[pos+4:pos+6] = bytes(UNSUPPORTED)
        result = run(2)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, b'AE92 mirror=0 polls=0 incomplete=1\n')
        for bad in (0, 128, '1x', -1):
            self.assertEqual(run(bad).returncode, 2)

    def test_compare_ae92_sources(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0x2c, 0x9c, 0xae, 0, 0, 0,
                0x0a, 0x30, 0x60, 0x01, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)
        for base in (0, 8192):
            # Select B before the initial poll. Adjacent locations have equal bytes.
            image[base:base+2] = bytes([0xfe, 0])
            image[base+0xfe:base+0x100] = bytes([0xbb, 0])
            image[base+0x160:base+0x162] = bytes([0x7d, 0x7d])

        def run(count, status, option='--compare-ae92-sources'):
            result = subprocess.run([PROBE, option, str(count)], input=image,
                                    capture_output=True, timeout=10)
            self.assertEqual(result.returncode, status, result.stdout)
            self.assertEqual(result.stderr, b'')
            self.assertNotIn(b'7d', result.stdout)
            return result.stdout

        for bad in (0, 1, 128, '2x', -1):
            self.assertEqual(run(bad, 2), b'')
        self.assertIn(b'writes=127 paired=126 equal=126 changed=0 switched=0', run(127, 0))
        self.assertIn(b'first=0160 last=0160', run(2, 0))
        image[8192+0xff] = 1
        self.assertIn(b'payloads=matched', run(2, 0, '--compare-ae92'))
        self.assertIn(b'mirror=1 polls=0 first_difference=2', run(2, 1))
        image[8192+0xff] = 0
        # Identical addresses and bytes but an extra instruction in the mirror.
        image[pos+14:pos+17] = bytes([0x2c, 0x80, 1])
        image[0x180:0x183] = bytes([0x2c, 0x92, 0xae])
        image[8192+0x180:8192+0x185] = bytes([0x14, 0, 0x2c, 0x92, 0xae])
        self.assertIn(b'payloads=matched', run(2, 0, '--compare-ae92'))
        self.assertIn(b'first_difference=2', run(2, 1))
        # A later overwrite hides the different loaded byte from a payload-only check.
        image[pos+14:pos+19] = bytes([0xb9, 0x3e, 0x2c, 0x92, 0xae])
        self.assertIn(b'paired=1 equal=0 changed=1 switched=0', run(2, 0))
        image[8192+0x160] = 0x40
        self.assertIn(b'payloads=matched', run(2, 0, '--compare-ae92'))
        self.assertIn(b'first_difference=2', run(2, 1))
        image[pos+12:pos+14] = bytes([0, 0xf8])
        self.assertIn(b'incomplete=1', run(2, 1))
        image[pos+4:pos+7] = bytes([0x2c, 0x92, 0xae])
        self.assertIn(b'unpaired=2', run(2, 1))

    def route_image(self, middle=(), value=0x7d):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0x2c, 0x9c, 0xae, 0, 0, 0,
                0x0a, 0x30, 0x60, 0x01, *middle, 0x2c, 0x92, 0xae]
        image[pos:pos+len(code)] = bytes(code)
        image[0x160] = value
        return image

    def route(self, image, status, *args):
        result = subprocess.run([PROBE, '--ae92-route', *args], input=image,
                                capture_output=True, timeout=10)
        self.assertEqual(result.returncode, status, result.stdout)
        self.assertEqual(result.stderr, b'')
        self.assertNotIn(b'7d', result.stdout)
        return result.stdout

    def impact(self, image, status, *args):
        p = subprocess.run([PROBE, '--f9bf-impact', *args], input=image,
                           capture_output=True, timeout=10)
        self.assertEqual(p.returncode, status, p.stdout)
        self.assertEqual(p.stderr, b'')
        self.assertNotIn(b'value=', p.stdout)
        return p.stdout

    def test_selected_poll_ignores_earlier_changes(self):
        # B indexes a different word once, then the code clears B.
        image = self.route_image([0xbb, 0], value=0)
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0x24, 0x31, 0x2c, 0x92, 0xae])
        image[0x161] = 0x7d
        self.assertIn(b'later=1 earliest=2', self.impact(image, 0, '3'))
        self.assertIn(b'target=2 paired=1 address=7 data=1 output=1',
                      self.impact(image, 0, '2', '--at-store'))
        self.assertIn(b'target=3 paired=1 address=0 data=0 output=0',
                      self.impact(image, 0, '3', '--at-store'))
        for args in (['1', '--at-store'], ['128', '--at-store'], ['2', '--at-store', '3']):
            self.assertEqual(self.impact(image, 2, *args), b'')

    def test_selected_poll_restores_only_the_paired_load(self):
        def run(middle, status=0):
            image = self.route_image(middle, value=0)
            pos = 8192 + 0xae38 + 11
            image[pos:pos+5] = bytes([0x24, 0x31, 0x2c, 0x92, 0xae])
            for bit in range(8):
                image[0x160+(1 << bit)] = 1 << bit
            return self.impact(image, status, '3', '--at-store')

        # The two original observations are identical. A later MOV A,B
        # bypasses the selected load and only the intervention reveals it.
        for middle, recovered in (([], 7), ([0x24, 0x13], 0)):
            report = run(middle)
            self.assertIn(b'address=7 data=7 output=7', report)
            self.assertIn(f'both=7 restored={recovered} unstable=0'.encode(), report)
        # An unconditional constant suppresses the effect before the store.
        self.assertIn(b'data=7 output=0 both=0 restored=0 unstable=0', run([0xb9, 0]))

        # A-B is zero on every original path. Restoring A changes the
        # branch for one trial only. Do not count it as a stable result.
        branch = [0x8a, 0x13, 3, 0xb8, 2, 0x14, 0, 0x24, 0x13]
        self.assertIn(b'both=7 restored=0 unstable=1 diverged=0', run(branch, 1))

    def test_selected_poll_excludes_divergence(self):
        image = self.route_image()
        pos = 8192 + 0xae96
        image[pos:pos+8] = bytes([3, 0xb8, 2, 0x14, 0, 0x2c, 0x92, 0xae])
        report = self.impact(image, 1, '2', '--at-store')
        self.assertIn(b'target=2 paired=0 address=0 data=0 output=6', report)
        self.assertIn(b'diverged=1', report)

    def test_f9bf_impact(self):
        image = self.route_image()
        # The poll sample is echoed only at store 1. Later indexed loads
        # replace A with a constant from the synthetic image.
        self.assertEqual(self.impact(image, 0, '127'),
                         b'F9BF stores=127 trials=7 first=7 later=0 earliest=0 diverged=0 paired=126 address=0 data=0\n')
        for args in ([], ['1'], ['128'], ['2x'], ['-2'], ['2', '--mirror']):
            self.assertEqual(self.impact(image, 2, *args), b'')
        # A loop without the indexed load continues to echo the sample.
        pos = 8192 + 0xae92 + 4
        image[pos:pos+3] = bytes([0x2c, 0x92, 0xae])
        self.assertIn(b'first=7 later=7 earliest=2 diverged=0', self.impact(image, 0, '3'))
        # Mask away all but bit zero after the first store.
        image[pos:pos+5] = bytes([0xac, 1, 0x2c, 0x92, 0xae])
        self.assertIn(b'first=7 later=1 earliest=2 diverged=0', self.impact(image, 0, '3'))

    def test_f9bf_impact_requires_aligned_complete_runs(self):
        image = self.route_image()
        pos = 8192 + 0xae92 + 4
        # One bit changes the branch, then the path reconverges.
        image[pos:pos+8] = bytes([3, 0xb8, 2, 0x14, 0, 0x2c, 0x92, 0xae])
        self.assertIn(b'first=6 later=6 earliest=2 diverged=1', self.impact(image, 1, '2'))
        image[pos:pos+4] = bytes([9, 0xf0, 0xbf, 0xf9])
        self.assertIn(b'control incomplete=1', self.impact(image, 1, '2'))
        image[pos:pos+2] = bytes([0x14, 0xfe])
        self.assertIn(b'control incomplete=1', self.impact(image, 1, '2'))
        self.assertIn(b'control incomplete=0', self.impact(self.poll_image([9, 0xf1, 0, 0xf8]), 1, '2'))

    def test_f9bf_impact_separates_address_data_and_output(self):
        image = self.route_image(value=0)
        # Copy the final sample into B before entering AE92, so AE9C reads
        # different locations even though all locations contain zero.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0x24, 0x31, 0x2c, 0x92, 0xae])
        log = self.impact(image, 0, '3')
        self.assertIn(b'first=7 later=0', log)
        self.assertIn(b'paired=2 address=7 data=0', log)
        image[0x161] = 0x7d
        log = self.impact(image, 0, '3')
        self.assertIn(b'later=1 earliest=2', log)
        self.assertIn(b'paired=2 address=7 data=1', log)
        self.assertNotIn(b'7d', log)
        # A constant overwrite before the store hides the input difference.
        pos = 8192 + 0xaea0
        image[pos:pos+5] = bytes([0xb9, 0, 0x2c, 0x92, 0xae])
        log = self.impact(image, 0, '3')
        self.assertIn(b'later=0 earliest=0', log)
        self.assertIn(b'paired=2 address=7 data=1', log)

    def test_f9bf_impact_drops_faulted_loads(self):
        image = self.route_image()
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0x24, 0x31, 0x2c, 0x92, 0xae])
        # Only bit 7 crosses the boundary into unmapped E000.
        image[8192+0xae9e:8192+0xaea0] = bytes([0x80, 0xdf])
        log = self.impact(image, 1, '2')
        self.assertIn(b'first=6 later=0 earliest=0 diverged=1', log)
        self.assertIn(b'paired=1 address=6 data=0', log)

    def survey(self, image, status, *args):
        p = subprocess.run([PROBE, '--survey-f9bf', *args], input=image,
                           capture_output=True, timeout=10)
        self.assertEqual(p.returncode, status, p.stdout)
        self.assertEqual(p.stderr, b'')
        self.assertNotIn(b'value=', p.stdout)
        self.assertNotIn(b'7d', p.stdout)
        return p.stdout

    def test_survey_limits_and_faults(self):
        image = self.route_image()
        image[8192+0x160] = image[0x160]
        self.assertIn(b'Survey stores=127 steps=518 PC=ae96 SP=0000 stop=stores',
                      self.survey(image, 0))
        self.assertEqual(self.survey(image, 2, '127'), b'')
        pos = 8192 + 0xae96
        image[pos:pos+4] = bytes([9, 0xf0, 0xbf, 0xf9])
        self.assertEqual(self.survey(image, 1),
                         b'Survey stores=1 steps=14 PC=ae96 SP=0000 stop=unmapped read=f9bf\n')
        image[pos:pos+4] = bytes([9, 0xf1, 0, 0xf8])
        self.assertIn(b'stop=unmapped write=f800', self.survey(image, 1))
        image[pos:pos+2] = bytes([0x14, 0xfe])
        self.assertIn(b'stores=1 steps=65536 PC=ae96 SP=0000 stop=steps', self.survey(image, 1))
        image[pos:pos+2] = bytes(UNSUPPORTED)
        self.assertIn(b'stop=unsupported', self.survey(image, 1))

    def test_survey_stops_after_finite_sequence(self):
        image = self.route_image()
        image[8192+0x160] = image[0x160]
        # Set C to two before the loop. DBNZ C reaches AE9C once.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0xba, 2, 0x2c, 0x92, 0xae])
        pos = 8192 + 0xae96
        image[pos:pos+6] = bytes([0x32, 4, 9, 0xf0, 0xbf, 0xf9])
        log = self.survey(image, 0)
        self.assertIn(b'stores=2 steps=20 PC=ae98 SP=0000 stop=unmapped read=f9bf', log)

    def test_survey_selects_effect_or_last_store(self):
        image = self.route_image()
        image[8192+0x160] = image[0x160]
        log = self.survey(image, 0)
        self.assertIn(b'paths=4 writes=127 paired=126', log)
        self.assertIn(b'F9BF stores=127 trials=7 first=7 later=0', log)
        self.assertIn(b'AE92 target=127 source=0160', log)
        self.assertIn(b'Flow preserved=8', log)
        # Each bit changes the table index and the output at store two.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+5] = bytes([0x24, 0x31, 0x2c, 0x92, 0xae])
        log = self.survey(image, 0)
        self.assertIn(b'later=7 earliest=2', log)
        self.assertIn(b'AE92 target=2 source=0160', log)
        self.assertIn(b'Flow preserved=8', log)

    def test_survey_rejects_unstable_or_overwritten_transfer(self):
        image = self.route_image()
        log = self.survey(image, 1)
        self.assertIn(b'first_difference=2', log)
        self.assertNotIn(b'trials=', log)
        self.assertNotIn(b'Flow', log)
        image = self.route_image([0xb9, 0x7d])
        image[8192+0x160] = image[0x160]
        self.assertIn(b'Flow preserved=0 unchanged=8', self.survey(image, 1))
        # One input takes a different path after the poll.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+8] = bytes([3, 0xb8, 2, 0x14, 0, 0x2c, 0x92, 0xae])
        log = self.survey(image, 1)
        self.assertIn(b'diverged=1', log)
        self.assertNotIn(b'Flow', log)

    def test_selected_ae92_route(self):
        image = self.route_image()
        self.assertEqual(self.route(image, 0, '2'),
                         b'AE92 target=2 source=0160 load=16 store=18 gap=1 equal=1 changed=0 switched=0\n')
        self.assertIn(b'load=516 store=518', self.route(image, 0, '127'))
        self.assertIn(b'unpaired=1', self.route(image, 1, '1'))
        self.assertIn(b'changed=1 switched=1', self.route(self.route_image([0x43, 0x43]), 0, '2'))
        for args in ([], ['0'], ['128'], ['2', '--mirror'], ['2x'], ['-1']):
            self.assertEqual(self.route(image, 2, *args), b'')
        self.assertIn(b'PC=aea0 read=f9bf', self.route(self.route_image([9, 0xf0, 0xbf, 0xf9]), 1, '2'))
        self.assertIn(b'PC=aea0 write=f800', self.route(self.route_image([9, 0xf1, 0, 0xf8]), 1, '2'))
        self.assertIn(b'steps=65536', self.route(self.route_image([0x14, 0xfe]), 1, '2'))
        # A previous pair must not supply a source for the next unpaired store.
        image = self.poll_image([0x2c, 0x9c, 0xae])
        pos = 8192 + 0xae92
        image[pos:pos+17] = bytes([9, 0xf1, 0, 0xf8, 0x2c, 0x92, 0xae, 0, 0, 0,
                                   0x0a, 0x30, 0x60, 0x01, 0x2c, 0x92, 0xae])
        self.assertIn(b'unpaired=2', self.route(image, 1, '2'))

    def test_ae92_bit_flow(self):
        def run(middle, status, value=0x7d, target='2'):
            return self.route(self.route_image(middle, value), status, target, '--test-flow')

        direct = b'Flow preserved=8 unchanged=0 transformed=0 diverged=0'
        self.assertIn(direct, run([], 0))
        self.assertIn(direct, run([0x43, 0x43], 0, 0, '127'))
        # A same-value MOV hides the overwrite from passive observation.
        log = run([0xb9, 0x7d], 1)
        self.assertIn(b'equal=1 changed=0 switched=0', log)
        self.assertIn(b'preserved=0 unchanged=8', log)
        self.assertIn(b'preserved=7 unchanged=1', run([0xac, 0xfd], 1))
        # XOR preserves bit differences but does not copy the baseline value.
        self.assertIn(direct, run([0xad, 1], 1))
        self.assertIn(b'transformed=2', run([0xa8, 1], 1))
        # BT A.1 skips a branch with zero displacement on only one trial.
        self.assertIn(b'preserved=7 unchanged=0 transformed=0 diverged=1',
                      run([3, 0xb9, 2, 0x14, 0], 1))
        self.assertNotIn(b'Flow', run([], 1, target='1'))
        self.assertNotIn(b'Flow', run([9, 0xf0, 0xbf, 0xf9], 1))
        self.assertEqual(self.route(self.route_image(), 2, '2', '--test-flow', '--mirror'), b'')

    def test_flow_uses_last_load_only(self):
        image = self.route_image([0x3b, 0x81, 0xf9])
        # Execute two loads before one store. Changing the first would be lost.
        pos = 8192 + 0xae38 + 11
        image[pos:pos+6] = bytes([0x3a, 0x81, 2, 0x2c, 0x92, 0xae])
        log = self.route(image, 0, '2', '--test-flow')
        self.assertIn(b'load=19 store=22 gap=2', log)
        self.assertIn(b'Flow preserved=8', log)

    def test_pair_trace_matches_selected_route(self):
        image = self.route_image([0x3b, 0x81, 0xf9])
        pos = 8192 + 0xae38 + 11
        image[pos:pos+6] = bytes([0x3a, 0x81, 2, 0x2c, 0x92, 0xae])
        args = [PROBE, '--resume-checkpoint', '8', '--extra-ae92', '1']
        data = header(1, 0, 2)+image
        traced = subprocess.run([*args, '--trace-pairs'], input=data, capture_output=True, timeout=10)
        plain = subprocess.run(args, input=data, capture_output=True, timeout=10)
        self.assertEqual(traced.returncode, 0)
        self.assertEqual(traced.stderr, b'')
        pair, summary = traced.stdout.splitlines()
        self.assertEqual(pair, b'Pair load=4 store=7 gap=2 equal=1 changed=0 switched=0')
        self.assertEqual(summary, plain.stdout.strip())
        self.assertIn(b'boot=15 resumed=8', summary)
        self.assertIn(b'source=0160 intervening=2', summary)
        self.assertIn(b'load=19 store=22 gap=2', self.route(image, 0, '2'))

    def test_ae92_pcm_gate(self):
        image = self.poll_image([0x2c, 0x92, 0xae])
        pos = 8192 + 0xae92
        image[pos:pos+7] = bytes([9, 0xf1, 0, 0xf8, 0x2c, 0x92, 0xae])
        image[-2:] = bytes([0x7f, 0xff])
        for count in (1, 2, 127):
            result = subprocess.run([PROBE, '--ae92-pcm-check', str(count), '261888'],
                                    input=image, capture_output=True, timeout=10)
            self.assertEqual(result.returncode, 0)
            self.assertEqual(result.stdout, f'AE92 writes={count} stereo=varying frames=256\n'.encode())
            self.assertEqual(result.stderr, b'')
        # A constant region and an early stop are different failures.
        result = subprocess.run([PROBE, '--ae92-pcm-check', '1', '0'], input=image,
                                capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 1)
        self.assertIn(b'stereo=constant', result.stdout)
        image[pos+4:pos+6] = bytes(UNSUPPORTED)
        result = subprocess.run([PROBE, '--ae92-pcm-check', '2', '261888'], input=image,
                                capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, b'AE92 writes=1 stereo=unreached PC=ae96 steps=14\n')

    def test_ae92_pcm_arguments(self):
        for args in ([], ['1'], ['0','0'], ['128','0'], ['1','261889'], ['1','-1'],
                     ['1','1x'], ['1','0','--mirror'], ['1','4294967296']):
            self.assertEqual(self.timeline([], ['--ae92-pcm-check', *args]).returncode, 2)

    def test_ae92_budget_and_indexed_read(self):
        # Branch to the store. Read via B at AE9C and repeat with a new A.
        image = self.poll_image([0x2c, 0x92, 0xae])
        start = 8192 + 0xae92
        code = [9, 0xf1, 0, 0xf8, 0x2c, 0x9c, 0xae, 0, 0, 0,
                0x0a, 0x30, 0x60, 0x01, 0x2c, 0x92, 0xae]
        image[start:start+len(code)] = bytes(code)
        for base in (0, 8192):
            image[base+0x160] = 0x76
        for budget in (0, 1, 2, 127):
            log = StringIO()
            with redirect_stdout(log):
                self.assertTrue(compare(image, PROBE, ae92_writes=budget,
                                        compare_ram=True, compare_io=True))
            summary = log.getvalue()
            self.assertEqual(summary.count('ram=matched'), 4)
            self.assertEqual(summary.count('io=matched'), 3)
            self.assertEqual(summary.count('io=baseline'), 1)
            if budget >= 2:
                self.assertEqual(summary.count('ae92_gap_steps=4..4'), 4)
            self.assertEqual(summary.count('first_io=f800 write'), 4)
            self.assertEqual(summary.count('PC=ae92'), 4)
            for polls in (0, 1):
                steps = 13 + 4 * budget + 2 * polls
                self.assertEqual(summary.count(f'steps={steps}\n'), 2)
            self.assertNotIn('value=', summary)
            self.assertNotIn('write=', summary)
            if budget:
                self.assertEqual(summary.count(f'ae92_writes={budget} '), 4)

    def test_ae92_requires_the_observed_transfer_and_store(self):
        opts = ['--bank', '4'] + FORWARD + TRACE + ['--f8-retries', '0',
                '--after-f9bf', '00', '--forward-after-f9bf', '--compare-register-ram']
        flag = ['--ae92-writes', '1']
        def execute(image, args):
            return subprocess.run([PROBE, *args], input=image, capture_output=True, timeout=10)
        for site, pc, op, low, count in [(0xae38, 0xae92, 0xf1, 0, 1),
                                         (0xae37, 0xae92, 0xf1, 0, 0),
                                         (0xae38, 0xae91, 0xf1, 0, 0),
                                         (0xae38, 0xae92, 0xf0, 0, 0),
                                         (0xae38, 0xae92, 0xf1, 1, 0)]:
            image = self.poll_image([0x2c, pc & 255, pc >> 8], site)
            start = 8192 + pc
            image[start:start+8] = bytes([9, op, low, 0xf8, 9, 0xf0, 0, 0xf8])
            result = execute(image, opts + flag)
            self.assertEqual(result.returncode, 1)
            self.assertEqual(result.stdout.count(b'Experimental AE92'), count)
            self.assertIn(b'Register RAM matched through stop', result.stdout)
            self.assertIn(f'PC={pc+4*count:04x} SP='.encode(), result.stdout.splitlines()[-1])
            if count:
                self.assertIn(b'data=f800 read stop=unmapped', result.stdout)
                with redirect_stdout(StringIO()):
                    self.assertFalse(compare(image, PROBE, ae92_writes=2))
        for bad in [[], ['0'], ['128'], ['-1'], ['1a'], ['1'] + flag]:
            self.assertEqual(execute(image, opts + ['--ae92-writes'] + bad).returncode, 2)
        for invalid in [opts[2:], ['--bank', '5'] + opts[2:], opts[:-2]]:
            self.assertEqual(execute(image, invalid + flag).returncode, 2)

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

    def test_alternate_sample_and_switch_back(self):
        # Keep R1 distinct from the injected read into the alternate accumulator.
        setup = [0xb9, 0x37, 5, 0xb8, 9, 0xf0, 0xbf, 0xf9]
        for switch, expected in [([], 'a6'), ([0x43], '37')]:
            args = FORWARD + TRACE + ['--second-f9bf', 'a6']
            tail = setup + switch + [9, 0xf1, 1, 0xf8]
            status, log = probe(args, [(i, 0) for i in range(5)], tail)
            self.assertEqual(status, 1)
            self.assertEqual(injected_samples(log), ['00', 'a6'])
            self.assertIn(f'data=f801 write={expected} stop=unmapped', log)

    def test_register_ram_is_opt_in(self):
        # Write bank 7's A via short addressing from bank 0, select bank 7,
        # then attempt an unmapped write so the probe reports the accumulator.
        tail = [0x3a, 0x81, 0x73, 5, 0xaf, 9, 0xf1, 1, 0xf8]
        for extra, value in [([], '00'), (['--register-ram'], '73')]:
            status, log = probe(FORWARD + extra, [], tail)
            self.assertEqual(status, 1)
            self.assertIn(f'data=f801 write={value} stop=unmapped', log)
            self.assertEqual('Experimental register RAM' in log, bool(extra))
        self.assertEqual(probe(FORWARD + ['--register-ram'] * 2, [], tail)[0], 2)

    def test_register_comparison_finds_transient_change(self):
        # The write changes inactive RB7 only in the mapped model. Both
        # executions clear that byte again and would stop identically.
        tail = [0x40] * 70 + [0x3a, 0x81, 0x73, 0x3a, 0x81, 0, 9, 0xf0, 1, 0xf8]
        flag = ['--compare-register-ram']
        baseline, original = probe(FORWARD, [], tail)
        status, log = probe(FORWARD + flag, [], tail)
        self.assertEqual(status, baseline)
        self.assertEqual(status, 1)
        message = 'Register RAM difference step=72 PC=014e field=registers'
        self.assertEqual(log.count('Register RAM'), 1)
        self.assertIn(message, log)
        self.assertEqual(log.replace(message + '\n', ''), original)
        for extra in [flag, ['--register-ram']]:
            self.assertEqual(probe(FORWARD + flag + extra, [])[0], 2)
            self.assertEqual(probe(FORWARD + extra + flag, [])[0], 2)

    def test_register_comparison_matches_poll_and_retry(self):
        read = [9, 0xf0, 0xbf, 0xf9]
        batch = [byte for i in range(5) for byte in (9, 0xf1, i, 0xf8)]
        opts = FORWARD + TRACE + ['--f8-retries', '1', '--f9bf-polls', '2',
                                  '--after-f9bf', '00', '--forward-after-f9bf']
        tail = (batch + read) * 2 + read + [3, 0xb9, 0xf9, 9, 0xf1, 0, 0xf8] + read
        baseline, original = probe(opts, [], tail)
        status, log = probe(opts + ['--compare-register-ram'], [], tail)
        self.assertEqual(status, baseline)
        self.assertEqual(status, 1)
        self.assertIn('data=f9bf read stop=unmapped', log)
        self.assertEqual(log.count('F800 follow-up'), 1)
        self.assertEqual(log.count('Register RAM'), 1)
        self.assertIn('Register RAM matched through stop', log)
        self.assertEqual(log.replace('Register RAM matched through stop\n', ''), original)

    def test_register_comparison_stop_and_limit(self):
        opts = FORWARD + ['--compare-register-ram', '--trace-e7']
        # One E7 event, then an unsupported instruction in both executions.
        status, log = probe(opts, [], [9, 0xf1, 2, 0xe7] + UNSUPPORTED)
        self.assertEqual(status, 0)
        self.assertEqual(log.count('ignored write address=e702'), 1)
        self.assertIn('Register RAM matched through stop', log)
        self.assertIn('stop=unsupported', log)
        status, log = probe(opts, [], [0x14, 0xfe])
        self.assertEqual(status, 3)
        self.assertNotIn('matched through stop', log)

    def test_register_comparison_collision(self):
        # Active C is a transfer destination only in the mapped layout.
        tail = [0x65, 0xf2, 0xfe, 0xba, 1, 0x15, 0, 9, 0xf0, 1, 0xf8]
        status, log = probe(FORWARD + ['--compare-register-ram'], [], tail)
        self.assertEqual(status, 1)
        self.assertIn('Register RAM difference step=4 PC=010d field=status', log)
        self.assertIn('data=f801 read stop=unmapped', log)

    def test_guards(self):
        self.assertEqual(probe(TRACE, [])[0], 2)
        self.assertIn('data=f9bf read stop=unmapped', probe([], [])[1])
        self.assertIn('data=f800 write=01 stop=unmapped', probe(FORWARD, [(0, 1)])[1])
        self.assertIn('data=f801 write=00 stop=unmapped', probe(FORWARD + TRACE, [(1, 0)])[1])
        self.assertIn('data=f800 read stop=unmapped', probe(FORWARD + TRACE, [])[1])


if __name__ == '__main__':
    unittest.main()
