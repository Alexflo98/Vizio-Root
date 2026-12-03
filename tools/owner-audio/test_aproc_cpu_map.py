#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Public CLI rejection tests; no proprietary payload or device is required."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

CHECKER = Path(__file__).with_name("check_aproc_cpu_map.py")


class InputAndOutputGuards(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.payload = self.root / "payload.bin"
        self.output = self.root / "proof.json"
        self.payload.write_bytes(b"unsupported")

    def tearDown(self):
        self.temp.cleanup()

    def run_cli(self, optimize=False):
        args = [sys.executable] + (["-O"] if optimize else [])
        args += [str(CHECKER), "--payload", str(self.payload), "--output", str(self.output)]
        run = subprocess.run(args, capture_output=True, text=True, timeout=20)
        self.assertNotEqual(run.returncode, 0)
        self.assertNotIn("PASS", run.stdout)
        return run.stderr

    def test_wrong_size_rejected_without_output(self):
        self.assertIn("578048-byte", self.run_cli())
        self.assertFalse(self.output.exists())

    def test_wrong_hash_rejected_without_output(self):
        self.payload.write_bytes(bytes(578048))
        self.assertIn("hash mismatch", self.run_cli())
        self.assertFalse(self.output.exists())

    def test_missing_input_rejected_without_output(self):
        self.payload.unlink()
        self.assertIn("regular", self.run_cli())
        self.assertFalse(self.output.exists())

    def test_directory_input_rejected_without_output(self):
        self.payload.unlink()
        self.payload.mkdir()
        self.assertIn("regular", self.run_cli())
        self.assertFalse(self.output.exists())

    def test_existing_proof_is_preserved(self):
        self.output.write_bytes(b"prior proof\n")
        before = self.output.stat()
        self.assertIn("already exists", self.run_cli())
        self.assertEqual(self.output.read_bytes(), b"prior proof\n")
        self.assertEqual(self.output.stat().st_mtime_ns, before.st_mtime_ns)

    def test_dangling_output_symlink_is_preserved(self):
        target = self.root / "absent.json"
        self.output.symlink_to(target)
        self.assertIn("already exists", self.run_cli())
        self.assertTrue(self.output.is_symlink())
        self.assertFalse(target.exists())

    def test_input_cannot_be_overwritten_as_output(self):
        self.output = self.payload
        self.assertIn("already exists", self.run_cli())
        self.assertEqual(self.payload.read_bytes(), b"unsupported")

    def test_optimized_execution_cannot_claim_pass(self):
        self.assertIn("Assertions are required", self.run_cli(optimize=True))
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
