#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Local scripted transports and real recovery parser; never invoke SSH."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import collect_recovery_status as C

BEFORE = "01234567-89ab-cdef-0123-456789abcdef"
AFTER = "fedcba98-7654-3210-fedc-ba9876543210"
OTHER = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"
RUN = "0123456789abcdef" * 2
RELEASE = "3.18.25+"
MODULES = b"mtk_mod 12743831 20 driver_cli,[permanent], Live 0xbeeac000 (PO)\nusb_storage 37183 1 - Live 0xbee14000\n"
COMMANDS = [["cat", path] for _, path in C.READS]
DATA = [(AFTER + "\n").encode(), (RELEASE + "\n").encode(), b"0-3\n", MODULES, (AFTER + "\n").encode()]


class Clock:
    def __init__(self):
        self.now = 100
        self.calls = 0
        self.overrides = {}

    def __call__(self):
        self.calls += 1
        if self.calls in self.overrides:
            self.now = self.overrides[self.calls]
        return self.now


class Reader:
    kind = "rehearsal"

    def __init__(self, clock):
        self.clock = clock
        self.responses = list(DATA)
        self.calls = []
        self.delay = 1
        self.effect = None

    def run(self, argv, *, max_bytes, timeout):
        index = len(self.calls)
        self.calls.append((list(argv), max_bytes, timeout))
        self.clock.now += self.delay
        if self.effect:
            self.effect(index)
        value = self.responses[index]
        if isinstance(value, BaseException):
            raise value
        return value


class RecoveryStatusTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.reset()

    def reset(self):
        self.clock = Clock()
        self.reader = Reader(self.clock)
        self.output = self.directory / ("capture-" + str(len(list(self.directory.iterdir()))))

    def collect(self, **changes):
        options = dict(expected_boot_id=BEFORE, expected_run=RUN,
                       expected_stock_release=RELEASE, monotonic=self.clock)
        options.update(changes)
        return C.collect(self.reader, self.output, **options)

    def failure(self, error=ValueError, **changes):
        with self.assertRaises(error):
            self.collect(**changes)
        self.assertFalse((self.output / "observation.json").exists())
        raw = (self.output / "failure.json").read_bytes()
        result = json.loads(raw)
        self.assertTrue(result["status_only"])
        self.assertFalse(result["launch_ready"])
        return result

    def test_fixed_commands_exact_bounds_and_complete_artifacts(self):
        report = self.collect()
        self.assertEqual([row[0] for row in self.reader.calls], COMMANDS)
        self.assertEqual([row[1] for row in self.reader.calls], [37, 128, 32, 131072, 37])
        self.assertEqual([row[2] for row in self.reader.calls], [10] * 5)
        self.assertEqual(report["read_commands"], 5)
        self.assertEqual(report["elapsed_seconds"], 5)
        self.assertIn("before manifest serialization", report["elapsed_scope"])
        self.assertEqual(report["kind"], "rehearsal")
        self.assertEqual(report["run"], RUN)
        self.assertEqual(report["boot_id_before"], BEFORE)
        for name, raw in zip((name for name, _ in C.READS), DATA):
            record = report["artifacts"][name]
            self.assertEqual((self.output / record["path"]).read_bytes(), raw)
            self.assertEqual(record["bytes"], len(raw))
            self.assertEqual(record["sha256"], hashlib.sha256(raw).hexdigest())
        self.assertEqual(json.loads((self.output / "observation.json").read_bytes()), report)
        self.assertEqual((self.output / "observation.json").stat().st_ino,
                         (self.output / ".observation.pending").stat().st_ino)
        self.assertFalse((self.output / "failure.json").exists())

    def test_actual_recovery_parser_and_limited_claims(self):
        report = self.collect()
        blobs = {name: (self.output / record["path"]).read_bytes()
                 for name, record in report["artifacts"].items()}
        self.assertEqual(report["recovery_observations"], C.V.recovery_observations(
            blobs, before=BEFORE, expected_stock_release=RELEASE))
        for flag in ("complete_recovery_record", "watchdog_causality_verified",
                     "kernel_identity_cryptographically_verified", "physical_retention_verified", "launch_ready"):
            self.assertIs(report[flag], False)
        for forbidden in ("launch_count", "started_at_ms", "recovered_at_ms", "captured_at_ms", "expires_at"):
            self.assertNotIn(forbidden, report)
        self.assertIn("these five status reads only", " ".join(report["limits"]))
        self.assertFalse((self.output / "recovery.json").exists())

    def test_transport_label_is_preserved_without_hardware_claim(self):
        self.reader.kind = "captured"  # Label propagation model, not device acquisition.
        report = self.collect()
        self.assertEqual(report["kind"], "captured")
        self.assertFalse(report["kernel_identity_cryptographically_verified"])

    def test_expected_identities_and_unknown_kind_refuse_before_io(self):
        for changes in ({"expected_boot_id": "bad"}, {"expected_boot_id": BEFORE.upper()},
                        {"expected_run": "a" * 31}, {"expected_run": RUN + "\n"},
                        {"expected_stock_release": "3.18;echo x"}, {"expected_stock_release": ""}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.collect(**changes)
            self.assertFalse(self.output.exists())
            self.assertEqual(self.reader.calls, [])
            self.assertEqual(self.clock.calls, 0)
        for kind in (None, "", "unknown", True):
            self.reader.kind = kind
            with self.subTest(kind=kind), self.assertRaises(ValueError):
                self.collect()
            self.assertEqual(self.reader.calls, [])
            self.assertFalse(self.output.exists())

    def test_initial_bad_clock_refuses_before_directory_or_reads(self):
        for value in (float("nan"), float("inf"), -1, True, "100", 10 ** 400):
            with self.subTest(value=str(value)[:30]), self.assertRaises(ValueError):
                self.collect(monotonic=lambda: value)
            self.assertFalse(self.output.exists())
            self.assertEqual(self.reader.calls, [])

    def test_existing_directory_and_symlink_unchanged_no_commands(self):
        self.output.mkdir()
        sentinel = self.output / "keep"; sentinel.write_bytes(b"existing")
        with self.assertRaises(FileExistsError):
            self.collect()
        self.assertEqual(self.reader.calls, [])
        self.assertEqual(list(self.output.iterdir()), [sentinel])
        self.output = self.directory / "link"
        self.output.symlink_to(sentinel.parent, target_is_directory=True)
        with self.assertRaises(FileExistsError):
            self.collect()
        self.assertEqual(self.reader.calls, [])
        self.assertEqual(sentinel.read_bytes(), b"existing")

    def test_each_transport_failure_preserves_prior_raw_bytes_without_retry(self):
        for index in range(5):
            with self.subTest(index=index):
                self.reset(); self.reader.responses[index] = TimeoutError("synthetic timeout")
                failure = self.failure(TimeoutError)
                self.assertEqual(len(self.reader.calls), index + 1)
                self.assertEqual(len(failure["artifacts"]), index)
                for prior in range(index):
                    self.assertEqual((self.output / (C.READS[prior][0] + ".bin")).read_bytes(), DATA[prior])

    def test_bounded_output_and_wrong_type_refuse_without_further_reads(self):
        for index in range(5):
            for bad in (b"x" * (C.V.LIMITS[C.READS[index][0]] + 1), "not bytes"):
                with self.subTest(index=index, size=len(bad)):
                    self.reset(); self.reader.responses[index] = bad
                    result = self.failure()
                    self.assertEqual(len(self.reader.calls), index + 1)
                    self.assertEqual(len(result["artifacts"]), index)

    def test_empty_or_malformed_raw_data_remains_saved_on_parser_failure(self):
        for index, raw in ((0, b""), (1, b"3.18.25+"), (2, b"0-2\n"),
                           (3, b"malformed\n"), (4, b"not-a-uuid\n")):
            with self.subTest(index=index):
                self.reset(); self.reader.responses[index] = raw
                result = self.failure()
                self.assertEqual(result["phase"], "status validation")
                self.assertEqual(len(self.reader.calls), 5)
                self.assertEqual((self.output / (C.READS[index][0] + ".bin")).read_bytes(), raw)

    def test_unchanged_or_unstable_recovered_boot_refuses(self):
        for first, last in ((BEFORE, BEFORE), (AFTER, OTHER), (AFTER, BEFORE)):
            with self.subTest(first=first, last=last):
                self.reset()
                self.reader.responses[0] = (first + "\n").encode()
                self.reader.responses[4] = (last + "\n").encode()
                self.failure()

    def test_actual_parser_rejects_release_and_module_state_faults(self):
        variants = [(1, b"3.18.99\n"), (3, MODULES.replace(b" Live ", b" Loading ", 1)),
                    (3, MODULES.replace(b"mtk_mod ", b"other_mod ", 1)),
                    (3, MODULES + MODULES.splitlines(keepends=True)[0])]
        for name in ("ram_probe", "ram_log_probe", "owner_trial_lease", "owner_handoff_lowlog", "owner_mute_diag", "owner_clock_diag"):
            variants.append((3, MODULES + (name + " 4096 0 - Live 0xd0000000\n").encode()))
        for index, raw in variants:
            with self.subTest(raw=raw[:50]):
                self.reset(); self.reader.responses[index] = raw
                self.failure()

    def test_clock_regression_nonfinite_and_expiry_during_reads(self):
        for override in (99, float("nan"), float("inf"), 160):
            with self.subTest(override=override):
                self.reset(); self.clock.overrides[3] = override
                result = self.failure()
                self.assertEqual(len(self.reader.calls), 1)
                self.assertEqual(len(result["artifacts"]), 1)
                self.assertEqual((self.output / "boot_id_first.bin").read_bytes(), DATA[0])
        self.reset(); self.clock.overrides[2] = 160
        self.failure(); self.assertEqual(self.reader.calls, [])

    def test_per_command_deadline_is_enforced_even_before_global_expiry(self):
        self.reader.delay = 10
        result = self.failure()
        self.assertEqual(len(self.reader.calls), 1)
        self.assertIn("Read command deadline", result["error"])
        self.assertEqual(len(result["artifacts"]), 1)

    def test_single_global_deadline_reduces_remaining_command_timeouts(self):
        self.clock.overrides[2] = 154
        report = self.collect()
        self.assertEqual([call[2] for call in self.reader.calls], [6, 5, 4, 3, 2])
        self.assertEqual(report["elapsed_seconds"], 59)
        self.reset(); self.clock.overrides[4] = 160
        self.failure(); self.assertEqual(len(self.reader.calls), 1)

    def test_provenance_change_refuses_and_preserves_returned_evidence(self):
        self.reader.effect = lambda index: setattr(self.reader, "kind", "captured") if index == 2 else None
        result = self.failure()
        self.assertEqual(len(self.reader.calls), 3)
        self.assertEqual(len(result["artifacts"]), 3)
        self.assertEqual(result["kind"], "rehearsal")

    def test_saved_artifact_corruption_or_symlink_refuses_commit(self):
        for symlink in (False, True):
            with self.subTest(symlink=symlink):
                self.reset()
                def corrupt(index):
                    if index != 4: return
                    path = self.output / "boot_id_first.bin"
                    if symlink:
                        path.unlink(); path.symlink_to("kernel_release.bin")
                    else:
                        path.write_bytes((OTHER + "\n").encode())
                self.reader.effect = corrupt
                result = self.failure(OSError if symlink else ValueError)
                self.assertEqual(result["phase"], "artifact verification")

    def test_manifest_corruption_and_publication_failure_preserve_raw_files(self):
        original = C.R.write_new
        def corrupt(path, raw):
            original(path, raw + b" " if path.name == ".observation.pending" else raw)
        with mock.patch.object(C.R, "write_new", side_effect=corrupt):
            result = self.failure()
        self.assertEqual(len(result["artifacts"]), 5)
        self.reset()
        with mock.patch.object(C.os, "link", side_effect=OSError("synthetic publication failure")):
            result = self.failure(OSError)
        self.assertEqual(len(result["artifacts"]), 5)
        self.assertTrue((self.output / ".observation.pending").exists())

    def test_deadline_and_provenance_checked_through_publication(self):
        original = C.R.write_new
        for clock in (True, False):
            with self.subTest(clock=clock):
                self.reset()
                def late(path, raw):
                    original(path, raw)
                    if path.name == ".observation.pending":
                        if clock: self.clock.now = 160
                        else: self.reader.kind = "captured"
                with mock.patch.object(C.R, "write_new", side_effect=late):
                    result = self.failure()
                self.assertEqual(result["phase"], "manifest publication")

    def test_failure_record_write_error_does_not_hide_transport_error(self):
        self.reader.responses[0] = TimeoutError("original failure")
        with mock.patch.object(C.R, "write_new", side_effect=OSError("disk failure")):
            with self.assertRaisesRegex(TimeoutError, "original failure"):
                self.collect()
        self.assertFalse((self.output / "observation.json").exists())
        self.assertEqual(len(self.reader.calls), 1)

    def test_cli_uses_existing_transport_with_explicit_connection_inputs(self):
        with mock.patch.object(C.R, "SSHReader", return_value=self.reader) as constructor, \
             mock.patch.object(C, "collect", wraps=lambda reader, output, **kw: C_collect(reader, output, monotonic=self.clock, **kw)), \
             contextlib.redirect_stdout(io.StringIO()) as stdout:
            C.main(["--host", "192.0.2.1", "--identity", "/fixture/key", "--known-hosts", "/fixture/hosts",
                    "--boot-id", BEFORE, "--run", RUN, "--stock-release", RELEASE, "--output", str(self.output)])
        constructor.assert_called_once_with("192.0.2.1", "/fixture/key", "/fixture/hosts")
        self.assertTrue(json.loads(stdout.getvalue())["status_only"])
        self.assertEqual([row[0] for row in self.reader.calls], COMMANDS)


C_collect = C.collect
if __name__ == "__main__":
    unittest.main()
