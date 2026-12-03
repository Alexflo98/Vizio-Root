#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Real collector composition with synthetic remote IO; never invoke SSH."""
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import capture_mute as S
import test_collect_ram_log as L
import test_collect_tv_context as T
import test_assemble_mute as F


class CombinedReader:
    kind = "rehearsal"

    def __init__(self):
        self.first, self.last, self.context = L.FakeReader(), L.FakeReader(), T.FakeReader()
        for reader in (self.first, self.last):
            reader.responses[2] = reader.responses[7] = L.raw_snapshot(tag=F.TAG)
            reader.responses[3] = reader.responses[4] = F.TAG.encode()*2048
        self.calls, self.phases = [], []
        self.fail_at = None; self.clock = 100; self.advance = 0

    def run(self, argv, *, max_bytes, timeout):
        self.calls.append((list(argv), max_bytes, timeout)); self.clock += self.advance
        if len(self.calls)-1 == self.fail_at:
            raise TimeoutError("Synthetic session timeout")
        if argv == ["cat", *S.R.SNAPSHOT_PATHS] or argv[0] in [x["path"] for x in L.READERS.values()] or (
                argv[0] == "sha256sum" and argv[1] in [x["path"] for x in L.READERS.values()]):
            reader = self.first if len(self.first.calls) < 8 else self.last
            self.phases.append("logger-before" if reader is self.first else "logger-after")
        else:
            reader = self.context; self.phases.append("context")
        return reader.run(argv, max_bytes=max_bytes, timeout=timeout)


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name); self.reader = CombinedReader()

    def collect(self, **changes):
        args = dict(factory=T.factory(), expected_boot_id=F.BOOT, expected_run=F.RUN,
            expected_tag=F.TAG, expected_usb_trial=F.USB_TRIAL,
            cached_reader=copy.deepcopy(L.READERS["cached"]), uncached_reader=copy.deepcopy(L.READERS["uncached"]),
            metadata_reader=copy.deepcopy(T.READERS["metadata"]), register_reader=copy.deepcopy(T.READERS["registers"]),
            usb_mount=T.MOUNT, usb_device=T.DEVICE, supplemental_spans=[],
            wall=lambda: F.NOW + self.reader.clock - 100, monotonic=lambda: self.reader.clock)
        args.update(changes)
        return S.collect(self.reader, self.root / "capture", **args)

    def reject(self, exception=ValueError, **changes):
        with self.assertRaises(exception):
            self.collect(**changes)
        self.assertFalse((self.root / "capture/capture.json").exists())
        failure = json.loads((self.root / "capture/failure.json").read_text())
        self.assertFalse(failure["launch_ready"])
        return failure

    def sealed_bindings(self):
        roles=("cached","uncached","metadata","registers")
        specs=(L.READERS['cached'],L.READERS['uncached'],T.READERS['metadata'],T.READERS['registers'])
        self.reader.reader_bindings={role:S.R.reader_spec(**spec) for role,spec in zip(roles,specs)}
        canonical='profile=mg186-sealed-readers-v1\n'+''.join(role+'='+spec['path']+' '+spec['sha256']+'\n'
            for role,spec in self.reader.reader_bindings.items())
        self.reader.reader_binding_sha256=S.R.sha(canonical.encode())

    def test_session_records_sealed_copy_digest_scope_and_exact_bindings(self):
        self.sealed_bindings();_,session=self.collect()
        self.assertEqual(session['reader_digest_scope'],'sealed-executable-copy')
        self.assertEqual(session['sealed_reader_copies'],self.reader.reader_bindings)
        self.assertEqual(session['sealed_reader_bundle_sha256'],self.reader.reader_binding_sha256)
        self.assertEqual(session['read_commands'],54)

    def test_incomplete_or_wrong_sealed_bindings_refused_before_io(self):
        for value in (None,'0'*64):
            self.sealed_bindings();self.reader.reader_binding_sha256=value
            with self.assertRaises(ValueError):self.collect()
            self.assertEqual(self.reader.calls,[])
            self.assertFalse((self.root/'capture').exists())

    def test_changed_sealed_binding_during_capture_cannot_commit(self):
        self.sealed_bindings();original=self.reader.run
        def change(*args,**kwargs):
            result=original(*args,**kwargs)
            if len(self.reader.calls)==54:self.reader.reader_binding_sha256='0'*64
            return result
        self.reader.run=change
        self.reject()

    def test_capture_brackets_context_with_both_complete_logger_reads(self):
        capture, session = self.collect()
        self.assertEqual(self.reader.phases, ["logger-before"]*8 + ["context"]*38 + ["logger-after"]*8)
        self.assertEqual(session["read_commands"], 54)
        self.assertEqual(set(capture["artifacts"]), S.A.CAPTURE_KEYS)
        self.assertEqual(capture["kind"], "rehearsal")
        self.assertEqual(capture["expires_at"], F.NOW+60)
        self.assertEqual(session["capture_sha256"], S.R.sha((self.root / "capture/capture.json").read_bytes()))
        self.assertEqual(capture, json.loads((self.root / "capture/capture.json").read_text()))
        for field in ("launch_ready", "protected_inventory_complete", "layout_and_exclusive_lifetime_verified", "physical_retention_verified"):
            self.assertIs(session[field], False)
        self.assertTrue(all(row["path"].startswith(("logger-after/", "context/")) for row in capture["artifacts"].values()))

    def test_actual_capture_files_consumed_by_existing_assembler(self):
        inventory = [{"name": "observed-example", "kind": "other", "start": 0x1a000000, "length": 4096}]
        capture, session = self.collect(supplemental_spans=inventory)
        # Use the same descriptor-based input path as the real assembler CLI.
        loaded = S.A.read_manifest(self.root / "capture/capture.json", session["capture_sha256"])
        blobs = S.A.read_artifacts(loaded, self.root / "capture", S.A.CAPTURE_KEYS)
        f = self.reader.context.fixture
        blobs.update({name: f.blobs[name] for name in S.A.BUILD_KEYS})
        with mock.patch.object(S.A, "EXPECTED_MODULE_SHA256", F.sha(f.blobs["module"])):
            _, report = S.A.assemble_bytes(f.build, loaded, blobs,
                expected_run=F.RUN, expected_boot_id=F.BOOT, expected_tag=F.TAG, now=F.NOW, rehearsal=True)
        self.assertEqual(capture["supplemental_spans"], inventory)
        self.assertEqual(report["status"], "OFFLINE_REHEARSAL")
        self.assertFalse(report["launch_ready"])
        self.assertEqual(report["DT_changes"]["supplemental_reservations_added"],
                         [dict(name="observed-example", start=0x1a000000, length=4096)])

    def test_changed_allocation_between_individually_valid_collectors_is_rejected(self):
        for field, value in (("physical", str(0x18010000)), ("attempts", "3")):
            with self.subTest(field=field), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = CombinedReader()
                self.reader.last.responses[2] = self.reader.last.responses[7] = L.raw_snapshot(tag=F.TAG, **{field: value})
                failure = self.reject()
                self.assertEqual(failure["completed_components"], ["logger-before", "context", "logger-after"])

    def test_global_deadline_does_not_restart_between_components(self):
        self.reader.advance = 1.2
        self.reject()
        self.assertLess(len(self.reader.calls), 54)
        self.assertGreater(len(self.reader.calls), 46)
        self.assertLess(self.reader.calls[-1][2], 10)

    def test_valid_elapsed_session_keeps_earliest_expiry(self):
        self.reader.advance = 0.5
        capture, session = self.collect()
        self.assertEqual(session["elapsed_seconds"], 27)
        self.assertEqual(capture["expires_at"], F.NOW+60)
        last = json.loads((self.root / "capture/logger-after/observation.json").read_text())
        self.assertGreater(last["expires_at"], capture["expires_at"])

    def test_every_transport_failure_prevents_parent_capture_without_retry(self):
        for step in range(54):
            with self.subTest(step=step), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = CombinedReader(); self.reader.fail_at = step
                self.reject(TimeoutError)
                self.assertEqual(len(self.reader.calls), step+1)

    def test_changed_provenance_is_not_promoted_to_a_real_capture(self):
        original = self.reader.run
        def change(*args, **kwargs):
            data = original(*args, **kwargs)
            if len(self.reader.calls) == 8:
                self.reader.kind = "captured"
            return data
        self.reader.run = change
        self.reject()
        self.assertEqual(len(self.reader.calls), 8)

    def test_changed_component_file_or_record_is_refused(self):
        original = S.C.collect
        for name in ("osd_table_before.bin", "observation.json"):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = CombinedReader()
                def change(transport, output, **kwargs):
                    report = original(transport, output, **kwargs)
                    path = output / name; data = path.read_bytes(); path.write_bytes(b"x"+data[1:])
                    return report
                with mock.patch.object(S.C, "collect", side_effect=change):
                    self.reject()

    def test_component_symlink_cannot_replace_a_used_artifact(self):
        original = S.C.collect
        def replace(transport, output, **kwargs):
            report = original(transport, output, **kwargs)
            path = output / "osd_table_before.bin"; data = path.read_bytes(); path.unlink()
            (output / "replacement").write_bytes(data); path.symlink_to("replacement")
            return report
        with mock.patch.object(S.C, "collect", side_effect=replace):
            self.reject()

    def test_inventory_overlap_and_display_label_collision_are_refused(self):
        for item in ({"name": "held", "kind": "other", "start": 0x18000000, "length": 65536},
                     {"name": "osd-table", "kind": "other", "start": 0x1a000000, "length": 4096}):
            with self.subTest(item=item), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = CombinedReader()
                self.reject(supplemental_spans=[item])

    def test_logger_must_fit_context_memory_and_avoid_display_table(self):
        for memory in (F.be32(0, 0x14000000),):
            self.reader.context.fixture.put("memory_reg", memory, captured=True)
            self.reject()
        with tempfile.TemporaryDirectory() as d:
            self.root = Path(d); self.reader = CombinedReader()
            for reader in (self.reader.first, self.reader.last):
                reader.responses[2] = reader.responses[7] = L.raw_snapshot(tag=F.TAG, physical=str(0x12000000))
            self.reject()

    def test_parent_publication_failure_retains_children_without_commit_record(self):
        original = S.os.link
        def fail_parent(source, destination):
            if destination.name == "capture.json":
                raise OSError("Synthetic parent publication failure")
            return original(source, destination)
        with mock.patch.object(S.os, "link", side_effect=fail_parent):
            self.reject(OSError)
        self.assertTrue((self.root / "capture/logger-after/observation.json").exists())
        self.assertTrue((self.root / "capture/session.json").exists())

    def test_bad_request_and_existing_output_make_no_reads(self):
        for changes in ({"expected_run": "bad"}, {"expected_boot_id": "bad"},
                {"supplemental_spans": None}, {"supplemental_spans": [{"name": "bad"}]},
                {"metadata_reader": L.READERS["cached"]}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                self.collect(**changes)
            self.assertEqual(self.reader.calls, [])
        (self.root / "capture").mkdir()
        with self.assertRaises(FileExistsError):
            self.collect()
        self.assertEqual(self.reader.calls, [])

    def test_cli_validates_explicit_inventory_pin_and_uses_no_ssh(self):
        module = self.root / "factory.ko"; raw = T.synthetic_module(); module.write_bytes(raw)
        inventory = self.root / "inventory.json"; inventory.write_bytes(b"[]\n")
        args = ["--host", "tv.invalid", "--identity", "unused", "--known-hosts", "unused",
                "--factory-module", str(module), "--boot-id", F.BOOT, "--run", F.RUN,
                "--tag", F.TAG, "--usb-trial", F.USB_TRIAL, "--usb-mount", T.MOUNT,
                "--usb-device", T.DEVICE, "--inventory", str(inventory), "--inventory-sha256",
                S.R.sha(inventory.read_bytes()), "--output", str(self.root / "capture")]
        for role, spec in (("cached", L.READERS["cached"]), ("uncached", L.READERS["uncached"]),
                           ("metadata", T.READERS["metadata"]), ("register", T.READERS["registers"])):
            args += ["--"+role+"-reader", spec["path"], "--"+role+"-reader-sha256", spec["digest"]]
        with mock.patch.object(S.C, "FACTORY_SHA256", S.R.sha(raw)), \
                mock.patch.object(S.R, "SSHReader", return_value=self.reader), \
                mock.patch.object(S.R, "bounded_process", side_effect=AssertionError("No SSH")), \
                mock.patch("builtins.print") as output:
            S.main(args)
        summary = json.loads(output.call_args.args[0])
        self.assertEqual(summary["kind"], "rehearsal")
        self.assertFalse(summary["launch_ready"])


if __name__ == "__main__":
    unittest.main()
