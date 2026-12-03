#!/usr/bin/env python3
"""Offline receipt integrity tests with synthetic snapshots, not a TV result."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import audio_metadata_receipt as R

RUN = '0123456789abcdef' * 2


def receipt(**changes):
    sample = struct.pack('<21I', *range(21)).hex()
    fields = dict(format=R.FORMAT, profile=R.PROFILE, run=RUN, status='PASS',
                  stage='complete', errno='0', reference='released', captured='1',
                  different='0', first=sample, second=sample, readiness='0', mmio='none')
    fields.update(changes)
    return (' '.join('%s=%s' % item for item in fields.items()) + '\n').encode('ascii')


class ReceiptTests(unittest.TestCase):
    def reject(self, data):
        with self.assertRaises(ValueError):
            R.decode_receipt(data, RUN)

    def test_raw_byte_order_and_field_boundaries(self):
        d = R.decode_receipt(receipt(), RUN)
        self.assertTrue(d['acquisition_succeeded'])
        self.assertFalse(d['different'])
        self.assertFalse(d['readiness'])
        self.assertFalse(d['origin_authenticated'])
        first = d['snapshots']['first']
        self.assertEqual(first['fbm_row'], list(range(10)))
        self.assertEqual(first['audio_cache'], [10, 11, 12])
        self.assertEqual(first['aproc_map'], list(range(13, 20)))
        self.assertEqual(first['component_anchor'], 20)

    def test_unequal_and_zero_are_observations(self):
        zero = '00' * 84
        for raw in [receipt(first=zero, second=zero), receipt(second=zero, different='1')]:
            d = R.decode_receipt(raw, RUN)
            self.assertTrue(d['acquisition_succeeded'])
            self.assertFalse(d['allocation_binding_proved'])
        self.reject(receipt(second=zero))
        self.reject(receipt(different='1'))

    def test_failures_require_cleanup_and_no_partial_output(self):
        for stage in ['admission', 'pin', 'profile', 'capture']:
            changes = dict(status='FAIL', stage=stage, errno='-14', captured='0',
                           reference='none' if stage in ('admission', 'pin') else 'released',
                           first='none', second='none', different='-1')
            d = R.decode_receipt(receipt(**changes), RUN)
            self.assertFalse(d['acquisition_succeeded'])
            self.assertIsNone(d['snapshots'])
            changes['reference'] = 'held'
            self.reject(receipt(**changes))
        self.reject(receipt(status='FAIL', stage='capture', errno='-14'))

    def test_stale_incomplete_poisoned_or_wrong_scope(self):
        for changes in [dict(run='0'*32), dict(run='invalid'), dict(status='NOT_RUN'),
                        dict(format='other'), dict(profile='other'), dict(readiness='1'),
                        dict(mmio='read'), dict(reference='none'), dict(errno='-1'),
                        dict(captured='0'), dict(stage='capture')]:
            self.reject(receipt(**changes))
        self.reject(receipt() + b'run=' + RUN.encode())
        self.reject(receipt().replace(b' captured=1', b''))
        self.reject(receipt().replace(b' captured=1', b' surprise=1'))
        self.reject(receipt().replace(b' captured=1', b' captured=1 captured=1'))

    def test_malformed_and_truncated_data(self):
        for raw in [b'', b'x'*769, b'\xff', receipt()[:-10], receipt()+b'\n',
                    receipt().replace(b' ', b'\t', 1), receipt(first='00'*83),
                    receipt(first='AB'*84), receipt(first='none')]:
            self.reject(raw)
        with self.assertRaises(ValueError):
            R.decode_receipt(receipt(), 'A'*32)
        for value in ['0', '-0', '+1', '-4096', '-0001', '-99999']:
            self.reject(receipt(status='FAIL', stage='pin', errno=value,
                                reference='none', captured='0', different='-1',
                                first='none', second='none'))

    def test_saved_file_limits_and_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root/'receipt'
            source.write_bytes(receipt())
            self.assertEqual(R.read_receipt(source), receipt())
            args = [sys.executable] + (['-O'] if sys.flags.optimize else [])
            args += [str(Path(R.__file__).resolve()), str(source), '--run', RUN]
            result = subprocess.run(args, capture_output=True, timeout=3)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(b'"acquisition_succeeded": true', result.stdout)
            source.write_bytes(b'')
            with self.assertRaises(ValueError): R.read_receipt(source)
            source.write_bytes(b'x'*769)
            with self.assertRaises(ValueError): R.read_receipt(source)
            link = root/'link'; link.symlink_to(source)
            with self.assertRaises(OSError): R.read_receipt(link)
            fifo = root/'fifo'; os.mkfifo(fifo)
            with self.assertRaises(ValueError): R.read_receipt(fifo)
            with self.assertRaises(ValueError): R.read_receipt(root)


if __name__ == '__main__':
    unittest.main(verbosity=2)
