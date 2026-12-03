#!/usr/bin/env python3
"""Focused offline generator/CLI checks; no kernel execution or transport.

Supply the exact original module and stock symbol map locally. Neither vendor
input is copied into the public tree. Normal and -O invocations are supported.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import generate_audio_metadata_profile as G


class ProfileTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='audio-metadata-profile-')
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)

    def cli(self, candidate=None, stock=None, output=None, success=False):
        output = output or self.directory / 'profile.inc'
        command = [sys.executable]
        if sys.flags.optimize:
            command.append('-O')
        command += [str(Path(G.__file__).resolve()), str(candidate or CANDIDATE),
                    str(stock or STOCK), str(output)]
        result = subprocess.run(command, capture_output=True, timeout=3)
        self.assertEqual(result.returncode == 0, success, result.stderr.decode())
        return result

    def test_exact_selected_profile_and_relative_capture_anchors(self):
        p = G.build_profile(CANDIDATE_BYTES, STOCK_BYTES)
        self.assertEqual((len(p['sections']), len(p['symbols']), len(p['rows'])), (6, 25, 5))
        self.assertEqual(sum(r['size'] for r in p['rows']), 536)
        self.assertEqual(sum(len(r['relocs']) for r in p['rows']), 39)
        self.assertEqual([(s['name'], s['value']) for s in p['symbols'][:5]], [
            ('mtk_mod:__this_module', 0), ('mtk_mod:_u4DspMemBufAddr', 0x8a8),
            ('mtk_mod:_u4DspMemBufSize', 0x8ac), ('mtk_mod:_gu4AprocMemMap', 0x1694),
            ('mtk_mod:_u4DspCmptBuf', 0xaf0)])
        # This is the real tail branch that differs from the older USB profile.
        jumps = [(row['label'], r['offset'], p['symbols'][r['symbol']]['name'])
                 for row in p['rows'] for r in row['relocs'] if r['type'] == 29]
        self.assertEqual(jumps, [('u4GetDspWorkBuf', 276, 'mtk_mod:VIRTUAL')])
        imports = [s['name'] for s in p['symbols'] if s['section'] == G.STOCK]
        self.assertEqual(imports, ['__memzero'])

    def test_deterministic_render_and_cli(self):
        first = G.render(G.build_profile(CANDIDATE_BYTES, STOCK_BYTES))
        self.assertEqual(first, G.render(G.build_profile(CANDIDATE_BYTES, STOCK_BYTES)))
        result = self.cli(success=True)
        self.assertEqual((self.directory / 'profile.inc').read_bytes(), first)
        receipt = json.loads(result.stdout)
        self.assertEqual(receipt['output_sha256'], hashlib.sha256(first).hexdigest())
        self.assertFalse(receipt['hardware_access'])

    def test_candidate_pin_refusal_before_output(self):
        bad = self.directory / 'module.bin'
        bad.write_bytes(CANDIDATE_BYTES[:-1] + bytes([CANDIDATE_BYTES[-1] ^ 1]))
        self.cli(candidate=bad)
        self.assertFalse((self.directory / 'profile.inc').exists())

    def test_symbol_pin_refusal_before_output(self):
        bad = self.directory / 'symbols'
        bad.write_bytes(STOCK_BYTES + b'\n')
        self.cli(stock=bad)
        self.assertFalse((self.directory / 'profile.inc').exists())

    def test_bounded_input(self):
        path = self.directory / 'large'
        with path.open('wb') as stream:
            stream.truncate(16 * 1024 * 1024 + 1)
        self.cli(candidate=path)
        self.assertFalse((self.directory / 'profile.inc').exists())

    def test_input_fifo_does_not_block(self):
        path = self.directory / 'fifo'
        os.mkfifo(path)
        self.cli(candidate=path)
        self.assertFalse((self.directory / 'profile.inc').exists())

    def test_input_symlink_refused(self):
        path = self.directory / 'link'
        path.symlink_to(CANDIDATE)
        self.cli(candidate=path)

    def test_input_directory_refused(self):
        self.cli(candidate=self.directory)

    def test_existing_output_preserved(self):
        path = self.directory / 'profile.inc'
        path.write_bytes(b'keep\x00unchanged')
        self.cli(output=path)
        self.assertEqual(path.read_bytes(), b'keep\x00unchanged')

    def test_dangling_output_symlink_preserved(self):
        path = self.directory / 'profile.inc'
        path.symlink_to('absent-target')
        self.cli(output=path)
        self.assertTrue(path.is_symlink())
        self.assertFalse((self.directory / 'absent-target').exists())

    def test_output_fifo_preserved(self):
        path = self.directory / 'profile.inc'
        os.mkfifo(path)
        self.cli(output=path)
        self.assertTrue(path.exists())

    def test_input_output_alias_refused(self):
        path = self.directory / 'hardlink'
        os.link(CANDIDATE, path)
        self.cli(output=path)
        self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), G.CANDIDATE_SHA256)

    def test_direct_input_overwrite_refused(self):
        self.cli(output=CANDIDATE)
        self.assertEqual(hashlib.sha256(CANDIDATE.read_bytes()).hexdigest(), G.CANDIDATE_SHA256)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('stock_symbols', type=Path)
    args = parser.parse_args()
    CANDIDATE, STOCK = args.candidate.resolve(), args.stock_symbols.resolve()
    CANDIDATE_BYTES = G.bounded_read(CANDIDATE, 16 * 1024 * 1024)
    STOCK_BYTES = G.bounded_read(STOCK, 2 * 1024 * 1024)
    G.build_profile(CANDIDATE_BYTES, STOCK_BYTES)
    unittest.main(argv=[sys.argv[0]], verbosity=2)
