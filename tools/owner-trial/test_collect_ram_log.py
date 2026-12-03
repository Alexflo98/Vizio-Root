#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline collection protocol and real local process tests; never invoke SSH."""
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

import collect_ram_log as C

BOOT = "01234567-89ab-cdef-0123-456789abcdef"
TAG = "0123456789abcdef0123456789abcdef"
DATA = TAG.encode() * 2048
READERS = {kind: {"path": "/tmp/owner-test-" + kind, "digest": digit * 64}
           for kind, digit in (("cached", "1"), ("uncached", "2"))}


def raw_snapshot(**fields):
    values = dict(boot_id=BOOT, state="live", profile=C.RAM.PROFILE, tag=TAG,
                  physical=str(0x18000000), length="65536", retained="Y", attempts="2")
    values.update(fields)
    return ("\n".join([values["boot_id"], values["state"]] +
                     [values[key] for key in C.PARAMETERS] +
                     [values["boot_id"], values["state"]]) + "\n").encode()


class FakeReader:
    kind = "rehearsal"

    def __init__(self):
        self.calls = []
        self.responses = [
            (READERS[k]["digest"] + "  " + READERS[k]["path"] + "\n").encode()
            for k in ("cached", "uncached")]
        self.responses += [raw_snapshot(), DATA, DATA]
        self.responses += self.responses[:2]
        self.responses += [raw_snapshot()]

    def run(self, argv, *, max_bytes, timeout):
        self.calls.append((list(argv), max_bytes, timeout))
        response = self.responses[len(self.calls) - 1]
        if isinstance(response, Exception):
            raise response
        return response


class CollectorTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.transport = FakeReader()

    def run_capture(self, **changes):
        args = dict(expected_boot_id=BOOT, expected_tag=TAG,
                    cached_reader=copy.deepcopy(READERS["cached"]),
                    uncached_reader=copy.deepcopy(READERS["uncached"]),
                    wall=lambda: 1800000000, monotonic=lambda: 100)
        args.update(changes)
        return C.collect(self.transport, self.directory / "capture", **args)

    def failure(self, error=ValueError, **changes):
        with self.assertRaises(error):
            self.run_capture(**changes)
        self.assertFalse((self.directory / "capture/observation.json").exists())
        failure = json.loads((self.directory / "capture/failure.json").read_text())
        self.assertFalse(failure["launch_ready"])
        return failure

    def test_complete_order_raw_files_and_unproved_flags(self):
        report = self.run_capture()
        calls = [call[0] for call in self.transport.calls]
        self.assertEqual(calls, [
            ["sha256sum", READERS["cached"]["path"]],
            ["sha256sum", READERS["uncached"]["path"]],
            ["cat", *C.SNAPSHOT_PATHS],
            [READERS["cached"]["path"], "0x18000000"],
            [READERS["uncached"]["path"], "0x18000000"],
            ["sha256sum", READERS["cached"]["path"]],
            ["sha256sum", READERS["uncached"]["path"]],
            ["cat", *C.SNAPSHOT_PATHS]])
        self.assertEqual(report["kind"], "rehearsal")
        self.assertEqual(report["expires_at"], 1800000060)
        self.assertEqual(len(report["files"]), 8)
        for value in report["files"].values():
            data = (self.directory / "capture" / value["path"]).read_bytes()
            self.assertEqual(len(data), value["bytes"])
            self.assertEqual(hashlib.sha256(data).hexdigest(), value["sha256"])
        self.assertEqual(report, json.loads((self.directory / "capture/observation.json").read_text()))
        for record in (report, report["receipt"]):
            for key in ("launch_ready", "physical_retention_verified", "layout_and_exclusive_lifetime_verified"):
                self.assertIs(record[key], False)

    def test_hash_mismatch_before_memory_or_after_collection(self):
        for step in (0, 1, 5, 6):
            with self.subTest(step=step), tempfile.TemporaryDirectory() as directory:
                self.directory = Path(directory); self.transport = FakeReader()
                self.transport.responses[step] = b"0" + self.transport.responses[step][1:]
                self.failure()
                self.assertEqual(len(self.transport.calls), step + 1)

    def test_invalid_first_snapshot_prevents_any_memory_read(self):
        for field, value in (("boot_id", "f" * 36), ("state", "coming"),
                ("profile", "old"), ("tag", "f" * 32), ("physical", str(0x1f000000)),
                ("physical", "0x18000000"), ("length", "4096"), ("retained", "N"),
                ("attempts", "33")):
            with self.subTest(field=field, value=value), tempfile.TemporaryDirectory() as directory:
                self.directory = Path(directory); self.transport = FakeReader()
                self.transport.responses[2] = raw_snapshot(**{field: value})
                self.failure()
                self.assertEqual(len(self.transport.calls), 3)

    def test_changed_or_missing_final_snapshot_refuses_publication(self):
        for raw in (raw_snapshot(physical=str(0x18010000)), raw_snapshot(attempts="3"),
                    raw_snapshot(state="going"), raw_snapshot(tag="f" * 32), b"", raw_snapshot()[:-1]):
            with self.subTest(raw=raw[:30]), tempfile.TemporaryDirectory() as directory:
                self.directory = Path(directory); self.transport = FakeReader()
                self.transport.responses[7] = raw
                self.failure()

    def test_boot_or_state_change_within_one_snapshot_is_rejected(self):
        for index, value in ((8, "f" * 36), (9, "going")):
            lines = raw_snapshot().decode().splitlines(); lines[index] = value
            with self.subTest(index=index), self.assertRaises(ValueError):
                C.parse_snapshot(("\n".join(lines) + "\n").encode(), BOOT, TAG)

    def test_complete_readbacks_required_in_both_modes(self):
        for step in (3, 4):
            for raw in (DATA[:-1], DATA + b"x", b"x" + DATA[1:], DATA[:-1] + b"x", b""):
                with self.subTest(step=step, size=len(raw)), tempfile.TemporaryDirectory() as directory:
                    self.directory = Path(directory); self.transport = FakeReader()
                    self.transport.responses[step] = raw
                    self.failure()

    def test_each_transport_failure_stops_without_retry(self):
        for step in range(8):
            with self.subTest(step=step), tempfile.TemporaryDirectory() as directory:
                self.directory = Path(directory); self.transport = FakeReader()
                self.transport.responses[step] = TimeoutError("synthetic timeout")
                self.failure(TimeoutError)
                self.assertEqual(len(self.transport.calls), step + 1)

    def test_identity_and_reader_paths_rejected_before_io(self):
        changes = [{"expected_boot_id": "bad"}, {"expected_tag": "bad"},
                   {"uncached_reader": READERS["cached"]}]
        for path in ("-option", "/tmp/../etc/a", "/tmp/a;touch-b", "/tmp/a$(x)",
                     "/tmp/a\nb", "/tmp/a//b", "/tmp/a/./b", "/etc/a"):
            changes.append({"cached_reader": dict(path=path, digest="1" * 64)})
        changes.append({"cached_reader": dict(path="/tmp/ok", digest="1" * 63)})
        for change in changes:
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.run_capture(**change)
            self.assertEqual(self.transport.calls, [])
            self.assertFalse((self.directory / "capture").exists())

    def test_existing_directory_is_untouched_and_makes_no_reads(self):
        output = self.directory / "capture"; output.mkdir()
        (output / "sentinel").write_bytes(b"keep")
        with self.assertRaises(FileExistsError):
            self.run_capture()
        self.assertEqual(self.transport.calls, [])
        self.assertEqual(list(output.iterdir()), [output / "sentinel"])

    def test_elapsed_and_wall_clock_changes_refuse_success(self):
        for timer, wall in ((iter([100, 100, 161]), iter([1800000000])),
                            (None, iter([1800000000, 1800001000])),
                            (None, iter([1800000000, 1799999999]))):
            with self.subTest(timer=timer), tempfile.TemporaryDirectory() as directory:
                self.directory = Path(directory); self.transport = FakeReader()
                self.failure(monotonic=(lambda: next(timer)) if timer else lambda: 100,
                             wall=lambda: next(wall))

    def test_publication_failure_keeps_raw_evidence_and_no_success_file(self):
        with mock.patch.object(C.os, "link", side_effect=OSError("synthetic disk failure")):
            failure = self.failure(OSError)
        self.assertEqual(len(failure["operations"]), 8)
        self.assertTrue((self.directory / "capture/ram_uncached.bin").exists())

    def test_subrecord_matches_existing_receipt_contract(self):
        report = self.run_capture()
        artifacts = {key: (self.directory / "capture" / row["path"]).read_bytes()
                     for key, row in report["artifacts"].items()}
        receipt = C.RAM.validate_capture(report["ram_before"], report["ram_after"],
            expected_boot_id=BOOT, expected_tag=TAG,
            cached_bytes=artifacts["ram_cached"], uncached_bytes=artifacts["ram_uncached"])
        self.assertEqual(receipt, report["receipt"])

    def test_subrecord_joins_full_assembler_synthetic_fixture(self):
        import test_assemble_mute as fixtures
        f = fixtures.Fixture()
        # Keep the existing synthetic build/run identities, and collect its tag.
        data = fixtures.TAG.encode() * 2048
        self.transport.responses[2] = self.transport.responses[7] = raw_snapshot(tag=fixtures.TAG)
        self.transport.responses[3] = self.transport.responses[4] = data
        report = self.run_capture(expected_tag=fixtures.TAG)
        f.capture.update(kind="rehearsal", ram_before=report["ram_before"],
                         ram_after=report["ram_after"], captured_at=report["captured_at"],
                         expires_at=report["expires_at"])
        for key, record in report["artifacts"].items():
            f.put(key, (self.directory / "capture" / record["path"]).read_bytes(), captured=True)
        assembler = fixtures.load_assembler()
        # Same single synthetic module-hash substitution as assembler's own suite.
        with mock.patch.object(assembler, "EXPECTED_MODULE_SHA256", C.sha(f.blobs["module"])):
            _, result = assembler.assemble_bytes(f.build, f.capture, f.blobs,
                expected_run=fixtures.RUN, expected_boot_id=fixtures.BOOT,
                expected_tag=fixtures.TAG, now=fixtures.NOW, rehearsal=True)
        self.assertFalse(result["launch_ready"])
        self.assertFalse(result["physical_retention_verified"])

    def test_cli_with_injected_rehearsal_transport_never_calls_ssh(self):
        args = ["--host", "tv.invalid", "--identity", "unused", "--known-hosts", "unused",
                "--boot-id", BOOT, "--tag", TAG, "--output", str(self.directory / "capture")]
        for kind in ("cached", "uncached"):
            args += ["--" + kind + "-reader", READERS[kind]["path"],
                     "--" + kind + "-reader-sha256", READERS[kind]["digest"]]
        with mock.patch.object(C, "SSHReader", return_value=self.transport), \
                mock.patch.object(C, "bounded_process", side_effect=AssertionError("No SSH in tests")), \
                mock.patch("builtins.print") as output:
            C.main(args)
        result = json.loads(output.call_args.args[0])
        self.assertEqual(result["kind"], "rehearsal")
        self.assertFalse(result["launch_ready"])

    def test_ssh_transport_has_fixed_identity_host_checks_and_read_command(self):
        identity = self.directory / "owner key"; identity.write_text("synthetic")
        hosts = self.directory / "known hosts"; hosts.write_text("synthetic")
        reader = C.SSHReader("tv.invalid", identity, hosts)
        with mock.patch.object(C, "bounded_process", return_value=b"ok") as run:
            self.assertEqual(reader.run(["cat", C.BOOT], max_bytes=128, timeout=3), b"ok")
            argv = run.call_args.args[0]
            self.assertEqual(argv[-2:], ["root@tv.invalid", "cat " + C.BOOT])
            self.assertIn("StrictHostKeyChecking=yes", argv)
            self.assertIn("BatchMode=yes", argv)
            self.assertIn("UpdateHostKeys=no", argv)
            self.assertEqual(argv[1:3], ["-F", "/dev/null"])
        for host in ("-oProxyCommand=x", "root@tv", "tv;echo", "tv\nother"):
            with self.assertRaises(ValueError):
                C.SSHReader(host, identity, hosts)


class ProcessTests(unittest.TestCase):
    def run_code(self, code, limit=64, timeout=2):
        return C.bounded_process([sys.executable, "-c", code], max_bytes=limit, timeout=timeout)

    def test_binary_stdout_and_nonzero_exit(self):
        self.assertEqual(self.run_code("import os; os.write(1, b'\\x00\\xff')"), b"\0\xff")
        with self.assertRaises(ValueError):
            self.run_code("import sys; sys.exit(7)")

    def test_stdout_and_stderr_limits(self):
        for fd in (1, 2):
            with self.subTest(fd=fd), self.assertRaises(ValueError):
                self.run_code("import os; os.write(%d, b'x' * 20000)" % fd)

    def test_timeout_reaps_local_child_including_closed_pipes(self):
        for code in ("import time; time.sleep(30)",
                     "import os,time; os.close(1); os.close(2); time.sleep(30)"):
            start = time.monotonic()
            with self.subTest(code=code), self.assertRaises((TimeoutError, subprocess.TimeoutExpired)):
                self.run_code(code, timeout=0.1)
            self.assertLess(time.monotonic() - start, 3)


if __name__ == "__main__":
    unittest.main()
