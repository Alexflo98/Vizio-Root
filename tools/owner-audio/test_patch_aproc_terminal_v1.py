#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Payload-free terminal-packer rejection tests and modeled filesystem tests.

No proprietary image or extension is embedded. Synthetic filesystem tests
explicitly replace build_bundle; their output is not a supported artifact.
Exact accepted-input integration belongs in a separate owner-held test.
"""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

HERE = Path(__file__).resolve().parent
PATCHER = HERE / "patch_aproc_terminal_v1.py"
spec = importlib.util.spec_from_file_location("terminal_patcher", PATCHER)
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)

BASE_BYTES = 578048
EXTENSION_BYTES = 128 * 1024
BASE_NAME = "aproc-owner-terminal-v1.bin"
EXTENSION_NAME = "aproc-terminal-extension-v1.bin"
PROFILE_NAME = "compound-profile.json"


class RealValidationGuards(unittest.TestCase):
    """All actual validators remain active; every fixture is unsupported."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="terminal-patcher-test-")
        self.root = Path(self.temp.name)
        self.base = self.root / "input-base.bin"
        self.extension = self.root / "extension.bin"
        self.output = self.root / "new-bundle"
        self.base.write_bytes(bytes(BASE_BYTES))
        self.extension.write_bytes(bytes(EXTENSION_BYTES))

    def tearDown(self):
        self.temp.cleanup()

    def reject_cli(self, optimize=False, output_absent=True):
        command = [sys.executable] + (["-O"] if optimize else [])
        command += [str(PATCHER), "--input-base", str(self.base),
                    "--extension", str(self.extension),
                    "--output-dir", str(self.output)]
        result = subprocess.run(command, capture_output=True, text=True,
                                timeout=5)
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertFalse(result.stdout.strip(), result.stdout)
        self.assertIn("error:", result.stderr)
        if output_absent:
            self.assertFalse(self.output.exists())
            self.assertFalse(self.output.is_symlink())
        return result.stderr

    def test_exact_length_wrong_hash_rejected_in_normal_and_optimized_python(self):
        before = self.base.read_bytes(), self.extension.read_bytes()
        for optimized in (False, True):
            with self.subTest(optimized=optimized):
                self.reject_cli(optimized)
                self.assertEqual((self.base.read_bytes(), self.extension.read_bytes()), before)

    def test_each_input_wrong_length(self):
        for name in ("base", "extension"):
            for length in (0, 1, (BASE_BYTES if name == "base" else EXTENSION_BYTES) + 1):
                with self.subTest(input=name, bytes=length):
                    target = getattr(self, name)
                    saved = target.read_bytes()
                    target.write_bytes(bytes(length))
                    self.reject_cli()
                    self.assertEqual(target.read_bytes(), bytes(length))
                    target.write_bytes(saved)

    def test_each_missing_input(self):
        for name in ("base", "extension"):
            with self.subTest(input=name):
                target = getattr(self, name)
                saved = target.read_bytes()
                target.unlink()
                self.reject_cli()
                self.assertFalse(target.exists())
                target.write_bytes(saved)

    def test_each_directory_input(self):
        for name in ("base", "extension"):
            with self.subTest(input=name):
                target = getattr(self, name)
                saved = target.read_bytes()
                target.unlink()
                target.mkdir()
                self.reject_cli()
                self.assertTrue(target.is_dir())
                target.rmdir()
                target.write_bytes(saved)

    def test_each_symlink_input_including_dangling(self):
        for name in ("base", "extension"):
            for dangling in (False, True):
                with self.subTest(input=name, dangling=dangling):
                    target = getattr(self, name)
                    saved = target.read_bytes()
                    backing = self.root / "symlink-target"
                    if not dangling:
                        backing.write_bytes(saved)
                    target.unlink()
                    target.symlink_to(backing)
                    error = self.reject_cli()
                    self.assertTrue("regular" in error.lower() or "symlink" in error.lower())
                    self.assertTrue(target.is_symlink())
                    if dangling:
                        self.assertFalse(backing.exists())
                    else:
                        self.assertEqual(backing.read_bytes(), saved)
                        backing.unlink()
                    target.unlink()
                    target.write_bytes(saved)

    @unittest.skipUnless(hasattr(os, "mkfifo"), "FIFO creation unavailable")
    def test_each_fifo_is_rejected_without_blocking(self):
        for name in ("base", "extension"):
            with self.subTest(input=name):
                target = getattr(self, name)
                saved = target.read_bytes()
                target.unlink()
                os.mkfifo(target)
                self.reject_cli()
                target.unlink()
                target.write_bytes(saved)

    def test_existing_file_directory_and_symlink_outputs_are_preserved(self):
        for kind in ("file", "directory", "symlink", "dangling"):
            with self.subTest(kind=kind):
                destination = self.root / "prior-artifact"
                if kind == "file":
                    self.output.write_bytes(b"prior bundle artifact\n")
                elif kind == "directory":
                    self.output.mkdir()
                    (self.output / "sentinel").write_bytes(b"prior child\n")
                else:
                    if kind == "symlink":
                        destination.mkdir()
                        (destination / "sentinel").write_bytes(b"prior target\n")
                    self.output.symlink_to(destination, target_is_directory=True)
                stamp = self.output.lstat().st_mtime_ns
                self.reject_cli(output_absent=False)
                self.assertEqual(self.output.lstat().st_mtime_ns, stamp)
                if kind == "file":
                    self.assertEqual(self.output.read_bytes(), b"prior bundle artifact\n")
                    self.output.unlink()
                elif kind == "directory":
                    self.assertEqual(list(self.output.iterdir()), [self.output / "sentinel"])
                    self.assertEqual((self.output / "sentinel").read_bytes(), b"prior child\n")
                    (self.output / "sentinel").unlink()
                    self.output.rmdir()
                else:
                    self.assertTrue(self.output.is_symlink())
                    self.output.unlink()
                    if kind == "symlink":
                        self.assertEqual((destination / "sentinel").read_bytes(), b"prior target\n")
                        (destination / "sentinel").unlink()
                        destination.rmdir()
                    else:
                        self.assertFalse(destination.exists())

    def test_input_cannot_be_selected_as_output(self):
        self.output = self.base
        before = self.base.read_bytes()
        stamp = self.base.stat().st_mtime_ns
        self.reject_cli(output_absent=False)
        self.assertEqual(self.base.read_bytes(), before)
        self.assertEqual(self.base.stat().st_mtime_ns, stamp)

    def test_rejected_bytearray_is_unchanged(self):
        data = bytearray(BASE_BYTES)
        before = hashlib.sha256(data).digest()
        with self.assertRaises(ValueError):
            patch.patch_base(data)
        self.assertEqual(hashlib.sha256(data).digest(), before)

    def test_base_api_rejects_wrong_sizes_and_hash(self):
        for size in (0, 1, BASE_BYTES - 1, BASE_BYTES, BASE_BYTES + 1):
            with self.subTest(bytes=size):
                with self.assertRaises(ValueError):
                    patch.patch_base(bytes(size))

    def test_invalid_bundle_rejected_before_output_creation(self):
        base, extension = self.base.read_bytes(), self.extension.read_bytes()
        with self.assertRaises(ValueError):
            patch.build_bundle(base, extension)
        with self.assertRaises(ValueError):
            patch.write_bundle(base, extension, self.output)
        self.assertFalse(self.output.exists())
        self.assertEqual(self.base.read_bytes(), base)
        self.assertEqual(self.extension.read_bytes(), extension)

    @unittest.skipUnless(hasattr(os, "O_NOFOLLOW") and hasattr(os, "mkfifo"),
                         "POSIX descriptor checks required")
    def test_replacement_at_open_cannot_substitute_symlink_fifo_or_wrong_size(self):
        original_open = os.open
        for kind in ("symlink", "fifo", "directory", "wrong-size"):
            with self.subTest(kind=kind):
                path = self.root / "raced-input"
                backing = self.root / "raced-backing"
                path.write_bytes(b"a" * 16)
                backing.write_bytes(b"b" * 16)
                descriptors = []

                def replaced_open(candidate, flags, *args, **kwargs):
                    self.assertEqual(Path(candidate), path)
                    self.assertTrue(flags & os.O_NOFOLLOW)
                    self.assertTrue(flags & os.O_NONBLOCK)
                    path.unlink()
                    if kind == "symlink":
                        path.symlink_to(backing)
                    elif kind == "fifo":
                        os.mkfifo(path)
                    elif kind == "directory":
                        path.mkdir()
                    else:
                        path.write_bytes(b"short")
                    descriptor = original_open(candidate, flags, *args, **kwargs)
                    descriptors.append(descriptor)
                    return descriptor

                leaked = []
                try:
                    with mock.patch.object(os, "open", side_effect=replaced_open):
                        with self.assertRaises((ValueError, OSError)):
                            patch._read_input(path, 16, "synthetic input")
                finally:
                    for descriptor in descriptors:
                        try:
                            os.fstat(descriptor)
                        except OSError:
                            pass
                        else:
                            leaked.append(descriptor)
                            os.close(descriptor)
                    self.assertEqual(backing.read_bytes(), b"b" * 16)
                    backing.unlink()
                    if kind == "directory":
                        path.rmdir()
                    else:
                        path.unlink()
                self.assertFalse(leaked, "Rejected input leaked its opened descriptor")

    def test_input_growth_is_bounded_and_remains_visible_to_content_validation(self):
        path = self.root / "growing-file"
        path.write_bytes(b"a" * 16)
        original_fstat = os.fstat

        def grow_after_stat(descriptor):
            opened = original_fstat(descriptor)
            with path.open("ab") as stream:
                stream.write(b"b" * 100)
            return opened

        with mock.patch.object(os, "fstat", side_effect=grow_after_stat):
            data = patch._read_input(path, 16, "synthetic input")
        self.assertEqual(data, b"a" * 16 + b"b")

    def test_short_reads_accumulate_and_read_error_closes_descriptor(self):
        path = self.root / "chunked-input"
        path.write_bytes(b"0123456789abcdef")
        original_read = os.read
        descriptors = []

        def short_read(descriptor, count):
            descriptors.append(descriptor)
            self.assertLessEqual(count, 17)
            return original_read(descriptor, min(count, 3))

        with mock.patch.object(os, "read", side_effect=short_read):
            self.assertEqual(patch._read_input(path, 16, "synthetic input"),
                             b"0123456789abcdef")
        self.assertGreater(len(descriptors), 1)
        with self.assertRaises(OSError):
            os.fstat(descriptors[-1])

        def failed_read(descriptor, count):
            descriptors.append(descriptor)
            raise OSError("modeled descriptor read error")

        with mock.patch.object(os, "read", side_effect=failed_read):
            with self.assertRaisesRegex(OSError, "modeled descriptor read error"):
                patch._read_input(path, 16, "synthetic input")
        with self.assertRaises(OSError):
            os.fstat(descriptors[-1])


class IndependentInstructionAndMetadataChecks(unittest.TestCase):
    def test_four_byte_unconditional_branch_reaches_declared_entry(self):
        self.assertEqual(patch.PATCH_OFFSET, 0xd760)
        self.assertEqual(len(patch.PATCH), 4)
        instruction = struct.unpack("<I", patch.PATCH)[0]
        self.assertEqual(instruction >> 24, 0xea)  # ARM B, unconditional, no link.
        displacement = instruction & 0xffffff
        if displacement & 0x800000:
            displacement -= 0x1000000
        self.assertEqual(0xd760 + 8 + 4 * displacement, 0x01800000)
        self.assertEqual(patch.ENTRY_ADDRESS, 0x01800000)

    def test_fixed_image_identities_layout_and_filenames(self):
        self.assertEqual(patch.INPUT_BASE_BYTES, BASE_BYTES)
        self.assertEqual(patch.INPUT_BASE_SHA256,
                         "48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f")
        self.assertEqual(patch.OUTPUT_BASE_SHA256,
                         "d1e95ed00fef67a265a5ffda8b5b29b32695c5c369501dcd86d0adde6ecf69de")
        self.assertNotEqual(patch.INPUT_BASE_SHA256, patch.OUTPUT_BASE_SHA256)
        self.assertEqual(patch.EXTENSION_BYTES, EXTENSION_BYTES)
        self.assertEqual(patch.EXTENSION_ARENA_OFFSET, 0x01841000)
        self.assertEqual(patch.EXTENSION_ARENA_OFFSET - patch.ENTRY_ADDRESS, 0x41000)
        self.assertLessEqual(patch.FACTORY_POOL_BYTES, patch.EXTENSION_ARENA_OFFSET)
        self.assertLessEqual(patch.EXTENSION_ARENA_OFFSET + EXTENSION_BYTES, patch.OWNER_ARENA_BYTES)
        self.assertEqual((patch.BASE_OUTPUT_NAME, patch.EXTENSION_OUTPUT_NAME, patch.PROFILE_OUTPUT_NAME),
                         (BASE_NAME, EXTENSION_NAME, PROFILE_NAME))

    def test_canonical_metadata_is_key_order_independent_ascii(self):
        first = {"z": [2, 1], "a": {"unicode": "\u00e9", "flag": False}}
        second = {"a": {"flag": False, "unicode": "\u00e9"}, "z": [2, 1]}
        expected = b'{"a":{"flag":false,"unicode":"\\u00e9"},"z":[2,1]}'
        self.assertEqual(patch.canonical(first), expected)
        self.assertEqual(patch.canonical(second), expected)


class SyntheticFilesystemBoundaries(unittest.TestCase):
    """Only filesystem mechanics: validation is explicitly mocked out here."""

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="terminal-io-model-")
        self.root = Path(self.temp.name)
        self.output = self.root / "bundle"
        self.profile = {"scope": "SYNTHETIC IO TEST ONLY", "hardware_access": False}
        self.mock_build = mock.patch.object(patch, "build_bundle", return_value=(
            b"synthetic base output", b"synthetic extension output", self.profile))
        self.build = self.mock_build.start()

    def tearDown(self):
        self.mock_build.stop()
        self.temp.cleanup()

    def write(self):
        return patch.write_bundle(b"unsupported base model", b"unsupported extension model", self.output)

    def assert_binaries(self):
        self.assertEqual((self.output / BASE_NAME).read_bytes(), b"synthetic base output")
        self.assertEqual((self.output / EXTENSION_NAME).read_bytes(), b"synthetic extension output")

    def test_profile_published_last_without_replacement(self):
        original_link = os.link
        observations = []

        def checked_link(source, destination, *args, **kwargs):
            destination = Path(destination)
            self.assertEqual(destination, self.output / PROFILE_NAME)
            self.assertFalse(destination.exists())
            self.assert_binaries()
            self.assertEqual(json.loads(Path(source).read_text()), self.profile)
            observations.append(destination)
            return original_link(source, destination, *args, **kwargs)

        with mock.patch.object(os, "link", side_effect=checked_link):
            result = self.write()
        self.assertEqual(result, self.profile)
        self.assertEqual(observations, [self.output / PROFILE_NAME])
        self.assertEqual(json.loads((self.output / PROFILE_NAME).read_text()), self.profile)
        self.assertEqual({p.name for p in self.output.iterdir()},
                         {BASE_NAME, EXTENSION_NAME, PROFILE_NAME})

    def test_existing_directory_is_not_reused(self):
        self.output.mkdir()
        marker = self.output / "sentinel"
        marker.write_bytes(b"existing directory")
        with self.assertRaises(OSError):
            self.write()
        self.assertEqual(list(self.output.iterdir()), [marker])
        self.assertEqual(marker.read_bytes(), b"existing directory")

    def test_missing_parent_not_created(self):
        self.output = self.root / "missing" / "bundle"
        with self.assertRaises(OSError):
            self.write()
        self.assertFalse(self.output.parent.exists())

    def test_binary_creation_is_exclusive(self):
        original_open = Path.open

        def raced_open(path, mode="r", *args, **kwargs):
            if Path(path).name == EXTENSION_NAME:
                self.assertEqual(mode, "xb")
                with original_open(path, "xb") as stream:
                    stream.write(b"intervening file")
            return original_open(path, mode, *args, **kwargs)

        with mock.patch.object(Path, "open", new=raced_open):
            with self.assertRaises(FileExistsError):
                self.write()
        self.assertEqual((self.output / BASE_NAME).read_bytes(), b"synthetic base output")
        self.assertEqual((self.output / EXTENSION_NAME).read_bytes(), b"intervening file")
        self.assertFalse((self.output / PROFILE_NAME).exists())

    def test_partial_binary_error_keeps_incomplete_output_without_profile(self):
        original_open = Path.open

        def failed_open(path, mode="r", *args, **kwargs):
            if Path(path).name == EXTENSION_NAME:
                raise OSError("modeled disk error")
            return original_open(path, mode, *args, **kwargs)

        with mock.patch.object(Path, "open", new=failed_open):
            with self.assertRaisesRegex(OSError, "modeled disk error"):
                self.write()
        self.assertTrue(self.output.is_dir())
        self.assertEqual((self.output / BASE_NAME).read_bytes(), b"synthetic base output")
        self.assertFalse((self.output / PROFILE_NAME).exists())
        with self.assertRaises(OSError):
            self.write()

    def test_partial_write_effect_is_retained_without_profile(self):
        original_open = Path.open

        class FailedWriter:
            def __init__(self, stream):
                self.stream = stream

            def __enter__(self):
                return self

            def __exit__(self, *unused):
                self.stream.close()

            def write(self, data):
                self.stream.write(data[:3])
                self.stream.flush()
                raise OSError("modeled write failed after effect")

        def failed_open(path, mode="r", *args, **kwargs):
            stream = original_open(path, mode, *args, **kwargs)
            if Path(path).name == EXTENSION_NAME and mode == "xb":
                return FailedWriter(stream)
            return stream

        with mock.patch.object(Path, "open", new=failed_open):
            with self.assertRaisesRegex(OSError, "modeled write failed after effect"):
                self.write()
        self.assertEqual((self.output / EXTENSION_NAME).read_bytes(), b"syn")
        self.assertFalse((self.output / PROFILE_NAME).exists())

    def test_profile_sync_failure_prevents_final_publication(self):
        original_fsync = os.fsync
        calls = []

        def fail_third_sync(descriptor):
            calls.append(descriptor)
            if len(calls) == 3:
                raise OSError("modeled profile sync failure")
            return original_fsync(descriptor)

        with mock.patch.object(os, "fsync", side_effect=fail_third_sync):
            with self.assertRaisesRegex(OSError, "modeled profile sync failure"):
                self.write()
        self.assertEqual(len(calls), 3)
        self.assert_binaries()
        self.assertFalse((self.output / PROFILE_NAME).exists())

    def test_profile_link_collision_preserves_existing_marker(self):
        original_link = os.link

        def raced_link(source, destination, *args, **kwargs):
            Path(destination).write_bytes(b"intervening profile marker")
            return original_link(source, destination, *args, **kwargs)

        with mock.patch.object(os, "link", side_effect=raced_link):
            with self.assertRaises(FileExistsError):
                self.write()
        self.assert_binaries()
        self.assertEqual((self.output / PROFILE_NAME).read_bytes(), b"intervening profile marker")

    def test_profile_link_error_never_publishes_profile(self):
        with mock.patch.object(os, "link", side_effect=OSError("modeled link failure")):
            with self.assertRaisesRegex(OSError, "modeled link failure"):
                self.write()
        self.assert_binaries()
        self.assertFalse((self.output / PROFILE_NAME).exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
