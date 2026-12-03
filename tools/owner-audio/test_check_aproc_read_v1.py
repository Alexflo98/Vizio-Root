#!/usr/bin/env python3
"""Focused CLI/API checks; temporary files stay beside this development test."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
VERIFIER = HERE / 'check_aproc_read_v1.py'
PAYLOAD = None


def load():
    spec = importlib.util.spec_from_file_location('owner_read_verifier_test', VERIFIER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Tests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(dir=HERE, prefix='cli-test-')
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)
        self.output = self.directory / 'proof.json'

    def run_cli(self, payload=None, optimized=False):
        command = [sys.executable, '-B'] + (['-O'] if optimized else [])
        command += [str(VERIFIER), '--payload', str(payload or PAYLOAD), '--output', str(self.output)]
        return subprocess.run(command, capture_output=True, text=True, timeout=30)

    def test_optimized_valid_payload_runs_all_cases(self):
        result = self.run_cli(optimized=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        proof = json.loads(self.output.read_text())
        self.assertEqual(proof['status'], 'PASS')
        self.assertEqual(proof['cases'], 18)
        self.assertEqual(proof['payload_sha256'], load().EXPECTED_SHA256)

    def test_wrong_size_does_not_create_output(self):
        bad = self.directory / 'small.bin'
        bad.write_bytes(b'not a payload')
        result = self.run_cli(bad)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(self.output.exists())

    def test_full_size_corruption_refused_before_machine_creation(self):
        module = load()
        corrupted = bytearray(PAYLOAD.read_bytes())
        corrupted[0] ^= 1
        def forbidden(*args):
            raise RuntimeError('Machine must not be created for unsupported input')
        module.Machine = forbidden
        with self.assertRaisesRegex(ValueError, 'Unsupported'):
            module.check(bytes(corrupted))

    def test_optimized_require_and_corruption_refusal_still_active(self):
        code = (
            'import importlib.util,sys; from pathlib import Path; '
            's=importlib.util.spec_from_file_location("v",sys.argv[1]); '
            'v=importlib.util.module_from_spec(s);s.loader.exec_module(v); '
            'b=bytearray(Path(sys.argv[2]).read_bytes());b[0]^=1; '
            'v.check(bytes(b))'
        )
        result = subprocess.run([sys.executable, '-B', '-O', '-c', code,
                                 str(VERIFIER), str(PAYLOAD)], capture_output=True, text=True, timeout=30)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Unsupported owner-read-v1', result.stderr)

    def test_existing_output_preserved(self):
        self.output.write_text('keep me')
        result = self.run_cli()
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.output.read_text(), 'keep me')

    def test_symlink_to_payload_refused(self):
        before = hashlib.sha256(PAYLOAD.read_bytes()).hexdigest()
        self.output.symlink_to(PAYLOAD.resolve())
        result = self.run_cli()
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(self.output.is_symlink())
        self.assertEqual(hashlib.sha256(PAYLOAD.read_bytes()).hexdigest(), before)

    def test_dangling_output_symlink_refused(self):
        target = self.directory / 'absent'
        self.output.symlink_to(target)
        result = self.run_cli()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(target.exists())
        self.assertTrue(self.output.is_symlink())

    def test_import_does_not_run_or_create_files(self):
        before = sorted(path.name for path in HERE.iterdir())
        module = load()
        self.assertTrue(callable(module.check))
        self.assertEqual(sorted(path.name for path in HERE.iterdir()), before)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--payload', type=Path, required=True)
    args = parser.parse_args()
    PAYLOAD = args.payload.resolve()
    unittest.main(argv=[sys.argv[0]], verbosity=2)
