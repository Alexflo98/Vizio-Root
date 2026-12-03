#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Payload-free terminal-checker CLI/API guards; no instruction case replay.

Requires the checker's Unicorn/Capstone dependencies. Hash-gate isolation uses
explicit synthetic predecessor pins and never treats a fixture as an accepted
artifact. No vendor bytes, physical inputs or private paths are included.
"""
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
CHECKER = HERE / "check_aproc_terminal_v1.py"


def load():
    spec = importlib.util.spec_from_file_location("terminal_checker_guards", CHECKER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


checker = load()


class CheckerGuards(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="terminal-checker-guards-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.paths = {"base": self.root / "base.bin",
                      "extension": self.root / "extension.bin",
                      "elf": self.root / "resident.elf"}
        self.sizes = {"base": 578048, "extension": 0x20000, "elf": 52}
        self.limits = {"base": 578048, "extension": 0x20000, "elf": 0x100000}
        for name, path in self.paths.items():
            path.write_bytes(bytes(self.sizes[name]))
        self.output = self.root / "proof.json"

    def arguments(self):
        args = []
        for name, path in self.paths.items():
            args += ["--" + name, str(path)]
        return args + ["--output", str(self.output)]

    def reject_cli(self, optimized=False, output_absent=True):
        command = [sys.executable, "-B"] + (["-O"] if optimized else [])
        result = subprocess.run(command + [str(CHECKER)] + self.arguments(),
                                capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertTrue(result.stderr.startswith("FAIL:"), result.stderr)
        self.assertFalse(result.stdout.strip())
        if output_absent:
            self.assertFalse(self.output.exists())
            self.assertFalse(self.output.is_symlink())
        return result.stderr

    def test_import_is_inert(self):
        before = sorted(path.name for path in HERE.iterdir())
        module = load()
        self.assertTrue(callable(module.main) and callable(module.check))
        self.assertEqual(sorted(path.name for path in HERE.iterdir()), before)

    def test_wrong_hash_rejected_in_normal_and_optimized_python(self):
        before = {name: path.read_bytes() for name, path in self.paths.items()}
        for optimized in (False, True):
            with self.subTest(optimized=optimized):
                self.assertIn("Unsupported combined base", self.reject_cli(optimized))
                self.assertEqual({name: path.read_bytes() for name, path in self.paths.items()}, before)

    def test_missing_inputs(self):
        for name, path in self.paths.items():
            with self.subTest(input=name):
                data = path.read_bytes(); path.unlink()
                self.reject_cli()
                self.assertFalse(path.exists())
                path.write_bytes(data)

    def test_empty_and_oversized_inputs(self):
        for name, path in self.paths.items():
            for size in (0, self.limits[name] + 1):
                with self.subTest(input=name, bytes=size):
                    data = path.read_bytes(); path.write_bytes(bytes(size))
                    self.assertIn("regular file", self.reject_cli())
                    self.assertEqual(path.stat().st_size, size)
                    path.write_bytes(data)

    def test_directory_inputs(self):
        for name, path in self.paths.items():
            with self.subTest(input=name):
                data = path.read_bytes(); path.unlink(); path.mkdir()
                self.assertIn("regular file", self.reject_cli())
                self.assertTrue(path.is_dir())
                path.rmdir(); path.write_bytes(data)

    def test_symlink_inputs_including_dangling(self):
        for name, path in self.paths.items():
            for dangling in (False, True):
                with self.subTest(input=name, dangling=dangling):
                    data = path.read_bytes()
                    backing = self.root / "symlink-target"
                    if not dangling:
                        backing.write_bytes(data)
                    path.unlink(); path.symlink_to(backing)
                    self.assertIn("symlink", self.reject_cli().lower())
                    self.assertTrue(path.is_symlink())
                    path.unlink()
                    if dangling:
                        self.assertFalse(backing.exists())
                    else:
                        self.assertEqual(backing.read_bytes(), data)
                        backing.unlink()
                    path.write_bytes(data)

    @unittest.skipUnless(hasattr(os, "mkfifo"), "FIFO creation unavailable")
    def test_fifo_inputs_reject_without_blocking(self):
        for name, path in self.paths.items():
            with self.subTest(input=name):
                data = path.read_bytes(); path.unlink(); os.mkfifo(path)
                self.assertIn("regular file", self.reject_cli())
                path.unlink(); path.write_bytes(data)

    def test_existing_output_file_directory_and_symlink_preserved(self):
        for kind in ("file", "directory", "symlink", "dangling"):
            with self.subTest(kind=kind):
                backing = self.root / "prior-target"
                if kind == "file":
                    self.output.write_bytes(b"existing proof")
                elif kind == "directory":
                    self.output.mkdir()
                    (self.output / "marker").write_bytes(b"prior directory")
                else:
                    if kind == "symlink":
                        backing.write_bytes(b"prior target")
                    self.output.symlink_to(backing)
                stamp = self.output.lstat().st_mtime_ns
                self.assertIn("Output already exists", self.reject_cli(output_absent=False))
                self.assertEqual(self.output.lstat().st_mtime_ns, stamp)
                if kind == "file":
                    self.assertEqual(self.output.read_bytes(), b"existing proof")
                    self.output.unlink()
                elif kind == "directory":
                    self.assertEqual(list(self.output.iterdir()), [self.output / "marker"])
                    self.assertEqual((self.output / "marker").read_bytes(), b"prior directory")
                    (self.output / "marker").unlink(); self.output.rmdir()
                else:
                    self.assertTrue(self.output.is_symlink()); self.output.unlink()
                    if kind == "symlink":
                        self.assertEqual(backing.read_bytes(), b"prior target")
                        backing.unlink()
                    else:
                        self.assertFalse(backing.exists())

    def test_each_input_cannot_be_overwritten_as_output(self):
        for name, path in self.paths.items():
            with self.subTest(input=name):
                before = path.read_bytes(), path.stat().st_mtime_ns
                self.output = path
                self.reject_cli(output_absent=False)
                self.assertEqual((path.read_bytes(), path.stat().st_mtime_ns), before)

    def test_require_checks_remain_runtime_checks(self):
        with self.assertRaisesRegex(ValueError, "explicit failure"):
            checker.require(False, "explicit failure")

    def test_truncated_and_unsupported_elf_api_rejected_cleanly(self):
        for size in (0, 1, 6, 16, 51, 52):
            with self.subTest(bytes=size):
                with self.assertRaises(ValueError):
                    checker.Elf(bytes(size))

    def test_file_helper_bounds_and_nonempty_requirement(self):
        path = self.root / "bounded-file"
        for size in (0, 17):
            path.write_bytes(bytes(size))
            with self.assertRaises(ValueError):
                checker.regular(path, 16)
        path.write_bytes(b"a" * 16)
        self.assertEqual(checker.regular(path, 16), b"a" * 16)

    def test_hash_gates_with_explicit_synthetic_predecessor_pins(self):
        # This isolates each rejection gate; it never accepts a synthetic
        # compound input or invokes the instruction checker/ELF parser.
        pins = {}
        expected = ("Unsupported combined base", "Unsupported resident extension", "Unsupported resident ELF")
        for name, message in zip(("base", "extension", "elf"), expected):
            with self.subTest(gate=name):
                with mock.patch.multiple(checker, **pins) if pins else mock.patch.object(checker, "BASE_SHA", checker.BASE_SHA):
                    with mock.patch.object(checker, "Elf", side_effect=AssertionError("ELF must not be parsed")), \
                         mock.patch.object(checker, "check", side_effect=AssertionError("No execution cases allowed")):
                        with self.assertRaisesRegex(ValueError, message):
                            checker.main(self.arguments())
                self.assertFalse(self.output.exists())
            if name == "base":
                pins["BASE_SHA"] = hashlib.sha256(self.paths[name].read_bytes()).hexdigest()
            elif name == "extension":
                pins["EXTENSION_SHA"] = hashlib.sha256(self.paths[name].read_bytes()).hexdigest()
        short_base = self.paths["base"].read_bytes()[:-1]
        self.paths["base"].write_bytes(short_base)
        with mock.patch.object(checker, "BASE_SHA", hashlib.sha256(short_base).hexdigest()):
            with self.assertRaisesRegex(ValueError, "Unsupported combined base"):
                checker.main(self.arguments())
        self.assertFalse(self.output.exists())

    @unittest.skipUnless(hasattr(os, "O_NOFOLLOW") and hasattr(os, "mkfifo"), "POSIX input guards required")
    def test_substitution_at_open_rejects_and_closes_descriptors(self):
        original_open = os.open
        for kind in ("symlink", "fifo", "directory"):
            with self.subTest(kind=kind):
                path = self.root / "raced-file"; path.write_bytes(b"a" * 16)
                backing = self.root / "backing"; backing.write_bytes(b"b" * 16)
                opened, leaked = [], []

                def race(candidate, flags, *args, **kwargs):
                    self.assertTrue(flags & os.O_NOFOLLOW and flags & os.O_NONBLOCK)
                    path.unlink()
                    if kind == "symlink": path.symlink_to(backing)
                    elif kind == "fifo": os.mkfifo(path)
                    else: path.mkdir()
                    fd = original_open(candidate, flags, *args, **kwargs)
                    opened.append(fd)
                    return fd

                try:
                    with mock.patch.object(os, "open", side_effect=race):
                        with self.assertRaises((ValueError, OSError)):
                            checker.regular(path, 16)
                finally:
                    for fd in opened:
                        try: os.fstat(fd)
                        except OSError: pass
                        else: leaked.append(fd); os.close(fd)
                    if kind == "directory": path.rmdir()
                    else: path.unlink()
                    self.assertEqual(backing.read_bytes(), b"b" * 16); backing.unlink()
                self.assertFalse(leaked, "Rejected descriptor remained open")

    def test_input_growth_after_stat_rejected(self):
        path = self.root / "growing-file"; path.write_bytes(b"a" * 16)
        original_fstat = os.fstat

        def grow(fd):
            st = original_fstat(fd)
            with path.open("ab") as stream: stream.write(b"b" * 100)
            return st

        with mock.patch.object(os, "fstat", side_effect=grow):
            with self.assertRaisesRegex(ValueError, "changed during read"):
                checker.regular(path, 16)

    def test_read_error_closes_descriptor(self):
        opened = []

        def fail(fd, count):
            opened.append(fd)
            raise OSError("modeled read failure")

        with mock.patch.object(os, "read", side_effect=fail):
            with self.assertRaisesRegex(OSError, "modeled read failure"):
                checker.regular(self.paths["base"], 578048)
        self.assertEqual(len(opened), 1)
        with self.assertRaises(OSError):
            os.fstat(opened[0])


if __name__ == "__main__":
    unittest.main(verbosity=2)
