#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Focused public CLI/file guards; no firmware payload or device is needed."""
import contextlib
import importlib.util
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


CHECKERS = tuple(
    Path(__file__).with_name(f"check_aproc_mixer_{kind}.py")
    for kind in ("reset", "consumer")
)


def load_checker(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class FileAndCLIGuards(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.payload = self.root / "payload.bin"
        self.output = self.root / "proof.json"
        self.payload.write_bytes(b"unsupported")

    def tearDown(self):
        self.temp.cleanup()

    def refused(self, expected=None, optimize=False):
        for checker in CHECKERS:
            with self.subTest(checker=checker.name, optimize=optimize):
                argv = [sys.executable] + (["-O"] if optimize else [])
                argv += [str(checker), "--payload", str(self.payload),
                         "--output", str(self.output)]
                # A FIFO-opening regression fails by timeout, not an endless test.
                result = subprocess.run(argv, capture_output=True, text=True,
                                        timeout=5)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn("PASS", result.stdout)
                if expected:
                    self.assertIn(expected, result.stderr)

    def test_wrong_size(self):
        self.refused("regular 578048-byte")
        self.assertFalse(self.output.exists())

    def test_wrong_hash(self):
        self.payload.write_bytes(bytes(578048))
        self.refused("hash mismatch")
        self.assertFalse(self.output.exists())

    def test_optimized_rejection_checks_remain_active(self):
        self.payload.write_bytes(bytes(578048))
        self.refused("hash mismatch", optimize=True)
        self.assertFalse(self.output.exists())

    def test_missing_input(self):
        self.payload.unlink()
        self.refused()
        self.assertFalse(self.output.exists())

    def test_directory_input(self):
        self.payload.unlink()
        self.payload.mkdir()
        self.refused()
        self.assertFalse(self.output.exists())

    def test_fifo_input_does_not_wait_for_writer(self):
        self.payload.unlink()
        os.mkfifo(self.payload)
        self.refused("regular 578048-byte")
        self.assertFalse(self.output.exists())

    def test_input_symlink(self):
        target = self.root / "target.bin"
        target.write_bytes(bytes(578048))
        self.payload.unlink()
        self.payload.symlink_to(target)
        self.refused()
        self.assertTrue(self.payload.is_symlink())
        self.assertFalse(self.output.exists())

    def test_existing_output_preserved(self):
        self.output.write_bytes(b"prior proof\n")
        before = self.output.stat()
        self.refused("already exists")
        self.assertEqual(self.output.read_bytes(), b"prior proof\n")
        self.assertEqual(self.output.stat().st_mtime_ns, before.st_mtime_ns)

    def test_dangling_output_symlink_preserved(self):
        target = self.root / "absent.json"
        self.output.symlink_to(target)
        self.refused("already exists")
        self.assertTrue(self.output.is_symlink())
        self.assertFalse(target.exists())

    def test_fifo_output_preserved(self):
        os.mkfifo(self.output)
        before = self.output.lstat()
        self.refused("already exists")
        self.assertEqual(self.output.lstat().st_ino, before.st_ino)

    def test_same_input_output_preserved(self):
        self.output = self.payload
        self.refused("already exists")
        self.assertEqual(self.payload.read_bytes(), b"unsupported")

    def test_model_failure_publishes_nothing(self):
        # File guards are exercised above. Inject only a failing model here;
        # neither proprietary bytes nor emulated execution are needed.
        for path in CHECKERS:
            with self.subTest(checker=path.name):
                checker = load_checker(path)
                with mock.patch.object(checker, "read_payload", return_value=b"fixture"), \
                     mock.patch.object(checker, "check", side_effect=RuntimeError("model refusal")), \
                     contextlib.redirect_stderr(io.StringIO()), \
                     self.assertRaises(SystemExit) as failure:
                    checker.main(["--payload", str(self.payload),
                                  "--output", str(self.output)])
                self.assertEqual(failure.exception.code, 2)
                self.assertFalse(self.output.exists())

    def test_late_output_creation_cannot_be_overwritten(self):
        for path in CHECKERS:
            with self.subTest(checker=path.name):
                checker = load_checker(path)

                def model(_):
                    self.output.write_bytes(b"concurrent writer\n")
                    return {"cases": 0}

                with mock.patch.object(checker, "read_payload", return_value=b"fixture"), \
                     mock.patch.object(checker, "check", side_effect=model), \
                     contextlib.redirect_stderr(io.StringIO()), \
                     self.assertRaises(SystemExit) as failure:
                    checker.main(["--payload", str(self.payload),
                                  "--output", str(self.output)])
                self.assertEqual(failure.exception.code, 2)
                self.assertEqual(self.output.read_bytes(), b"concurrent writer\n")
                self.output.unlink()

    def test_exclusive_writer_rejects_late_dangling_symlink(self):
        for path in CHECKERS:
            with self.subTest(checker=path.name):
                checker = load_checker(path)
                target = self.root / "absent.json"
                self.output.symlink_to(target)
                with self.assertRaises(FileExistsError):
                    checker.write_proof(self.output, {"cases": 0})
                self.assertTrue(self.output.is_symlink())
                self.assertFalse(target.exists())
                self.output.unlink()


if __name__ == "__main__":
    unittest.main(verbosity=2)
