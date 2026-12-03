#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline result integration with actual assembler and synthetic log records."""
import copy
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import verify_mute_result as V
import test_assemble_mute as F
from test_mute_result_log import fixture, success_events

AFTER = "12345678-9abc-def0-1234-56789abcdef0"
RELEASE = "3.18.24"


def encoded(value):
    return (json.dumps(value, sort_keys=True)+"\n").encode()


def failed_events():
    """Complete preflight refusal; the claimed module still reports loaded."""
    events = success_events(F.RUN)
    replacements = {
        "owner-mute-diag: ASSERT ": "owner-mute-diag: ASSERT rc=-1 core_ran=0 writes=0 deadline=0 core_rc=0",
        "owner-mute-diag: PREFLIGHT ": "owner-mute-diag: PREFLIGHT valid=1f output=00000000 direction=00000000 input=00000000 mux205=00000000 mux211=00000000",
        "owner-mute-diag: AMP ": "owner-mute-diag: AMP gpio=205 requested=0 phase=0 drive_rc=0 valid=0 mismatched=0 route=0 direction=0 output=0 input=0",
        "owner-mute-diag: CODEC ": "owner-mute-diag: CODEC gpio=211 requested=1 phase=0 drive_rc=0 valid=0 mismatched=0 route=0 direction=0 output=0 input=0",
        "owner-mute-diag: RELEASE ": "owner-mute-diag: RELEASE rc=0 retained=0",
    }
    return [next((v for k,v in replacements.items() if event.startswith(k)),
                 event.replace("END assert_rc=0 release_rc=-16;", "END assert_rc=-1 release_rc=0;"))
            for event in events]


class ResultTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        f = F.Fixture(); f.capture["kind"] = "rehearsal"
        with mock.patch.object(V.A, "EXPECTED_MODULE_SHA256", F.sha(f.blobs["module"])):
            self.package, self.report = V.A.assemble_bytes(f.build, f.capture, f.blobs,
                expected_run=F.RUN, expected_boot_id=F.BOOT, expected_tag=F.TAG, now=F.NOW, rehearsal=True)
        ram, usb = fixture(F.RUN, F.USB_TRIAL)
        self.blobs = {"ram_cached": ram, "ram_uncached": ram, "usb_log": usb,
            "boot_id_first": (AFTER+"\n").encode(), "boot_id_last": (AFTER+"\n").encode(),
            "kernel_release": (RELEASE+"\n").encode(), "cpu_online": b"0-3\n",
            "modules": b"driver_cli 856402 0 [permanent], Live 0xbfad5000 (PO)\n"
                       b"mtk_mod 12743831 20 driver_cli,[permanent], Live 0xbeeac000 (PO)\n"}
        self.recovery = {"schema": "mg186-mute-recovery-v1", "kind": "rehearsal", "run": F.RUN,
            "boot_id_before": F.BOOT, "usb_trial": F.USB_TRIAL, "package_sha256": F.sha(self.package),
            "logger_physical": f.log, "launch_count": 1, "started_at_ms": F.NOW*1000,
            "recovered_at_ms": F.NOW*1000+93829, "captured_at_ms": F.NOW*1000+95000,
            "artifacts": {}}
        self.options = dict(expected_run=F.RUN, expected_boot_id=F.BOOT,
            expected_usb_trial=F.USB_TRIAL, expected_stock_release=RELEASE, rehearsal=True)
        self.repin()

    def repin(self):
        self.recovery["artifacts"] = {name:{"path":name+".bin", "bytes":len(data), "sha256":F.sha(data)}
                                      for name,data in self.blobs.items()}

    def verify(self, **changes):
        report_raw, recovery_raw = encoded(self.report), encoded(self.recovery)
        arguments = dict(expected_package_report_sha256=F.sha(report_raw),
                         expected_recovery_sha256=F.sha(recovery_raw), **self.options)
        arguments.update(changes)
        return V.verify_bytes(report_raw, self.package, recovery_raw, self.blobs, **arguments)

    def write(self):
        for name,data in self.blobs.items():
            (self.root/self.recovery["artifacts"][name]["path"]).write_bytes(data)
        (self.root/"package.json").write_bytes(encoded(self.report))
        (self.root/"package.bin").write_bytes(self.package)
        (self.root/"recovery.json").write_bytes(encoded(self.recovery))

    def files(self, **changes):
        args = dict(package_report_path=self.root/"package.json", package_path=self.root/"package.bin",
            recovery_path=self.root/"recovery.json", output=self.root/"result",
            expected_package_report_sha256=F.sha(encoded(self.report)),
            expected_recovery_sha256=F.sha(encoded(self.recovery)), **self.options)
        args.update(changes)
        return V.verify_files(**args)

    def test_actual_assembled_package_and_complete_digital_result(self):
        result = self.verify()
        self.assertEqual(result["status"], "REHEARSAL_DIGITAL_CHECKS_PASSED")
        self.assertTrue(result["diagnostic"]["digital_checks_passed"])
        self.assertTrue(result["recovery_observations_consistent"])
        self.assertEqual(result["recorded_recovery_elapsed_ms"], 93829)
        self.assertEqual(result["recovery_observations"]["boot_id_after"], AFTER)
        for key in ("launch_ready", "watchdog_causality_verified", "kernel_identity_cryptographically_verified",
                    "electrical_acoustic_mute_verified", "audio_playback_verified", "device_access_by_verifier"):
            self.assertIs(result[key], False)

    def test_successful_module_load_with_failed_assertion_stays_failed(self):
        ram,usb = fixture(F.RUN,F.USB_TRIAL,failed_events())
        self.blobs.update(ram_cached=ram,ram_uncached=ram,usb_log=usb);self.repin()
        result = self.verify()
        self.assertEqual(result["status"], "REHEARSAL_DIGITAL_CHECKS_FAILED")
        self.assertFalse(result["diagnostic"]["digital_checks_passed"])
        self.assertTrue(result["recovery_observations_consistent"])

    def test_explicit_captured_provenance_is_still_only_saved_consistency(self):
        self.report["status"] = "OFFLINE_CAPTURE_CONSISTENT";self.recovery["kind"] = "captured"
        # Synthetic fixture exercises schema labels; it is not physical evidence.
        result = self.verify(rehearsal=False)
        self.assertEqual(result["status"], "CAPTURED_DIGITAL_CHECKS_PASSED")
        self.assertFalse(result["watchdog_causality_verified"])

    def test_no_rehearsal_downgrade_or_mixed_provenance(self):
        with self.assertRaises(ValueError):self.verify(rehearsal=False)
        self.recovery["kind"] = "captured"
        with self.assertRaises(ValueError):self.verify()

    def test_expected_identity_and_independent_pins(self):
        for key,value in (("expected_run","a"*32),("expected_boot_id",AFTER),
            ("expected_usb_trial","b"*32),("expected_stock_release","different"),
            ("expected_package_report_sha256","0"*64),("expected_recovery_sha256","0"*64),
            ("rehearsal",1)):
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify(**{key:value})

    def test_mutated_package_binary_or_report_binding(self):
        original = self.package;self.package += b"changed"
        with self.assertRaises(ValueError):self.verify()
        self.package = original
        for key,value in (("run","f"*32),("usb_trial","f"*32),("boot_id",AFTER),
                          ("launch_ready",True),("bytes",True),("loader_profile","unknown")):
            previous = self.report[key];self.report[key] = value
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            self.report[key] = previous

    def test_changed_recovery_fields_and_single_launch(self):
        for key,value in (("run","f"*32),("usb_trial","f"*32),("boot_id_before",AFTER),
                          ("package_sha256","0"*64),("logger_physical",0x18010000),
                          ("logger_physical",True),("launch_count",0),("launch_count",2),
                          ("launch_count",True),("schema","other")):
            previous = self.recovery[key];self.recovery[key] = value
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            self.recovery[key] = previous

    def test_package_allocation_binding_and_window(self):
        receipt = self.report["ram_receipt"]
        for key,value in (("tag","f"*32),("boot_id",AFTER),("length",65535),
                          ("physical","0x18000001"),("physical","0x1f000000"),("profile","unknown")):
            previous = receipt[key];receipt[key] = value
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            receipt[key] = previous

    def test_recovery_times_ordered_and_not_bool_or_float(self):
        start = self.recovery["started_at_ms"]
        for key,value in (("started_at_ms",0),("started_at_ms",True),("recovered_at_ms",start),
                          ("recovered_at_ms",start-1),("captured_at_ms",start),("captured_at_ms",1.0)):
            previous = self.recovery[key];self.recovery[key] = value
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            self.recovery[key] = previous

    def test_recovery_boot_changed_and_stable(self):
        for key,value in (("boot_id_first",(F.BOOT+"\n").encode()),
                          ("boot_id_last",(F.BOOT+"\n").encode()),("boot_id_first",AFTER.encode())):
            old = self.blobs[key];self.blobs[key] = value;self.repin()
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            self.blobs[key] = old;self.repin()

    def test_stock_observations_are_not_assumed_from_boot_id(self):
        for key,value in (("kernel_release",b"other\n"),("cpu_online",b"0\n"),
                          ("modules",b"other 1 0 - Live 0xbee00000\n"),
                          ("modules",b"mtk_mod 1 0 - Loading 0xbee00000\n")):
            old = self.blobs[key];self.blobs[key] = value;self.repin()
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            self.blobs[key] = old;self.repin()

    def test_leftover_trial_modules_duplicates_and_truncated_rows_refused(self):
        old = self.blobs["modules"]
        for module in ("owner_mute_diag","owner_clock_diag","owner_handoff_lowlog","owner_trial_lease",
                       "ram_log_probe","ram_probe","mtk_mod"):
            self.blobs["modules"] = old+(module+" 1 0 - Live 0xbee00000\n").encode();self.repin()
            with self.subTest(module=module),self.assertRaises(ValueError):self.verify()
        for value in (old[:-1],old+b"malformed\n",old+b"\xff\n"):
            self.blobs["modules"] = value;self.repin()
            with self.assertRaises(ValueError):self.verify()

    def test_exact_artifact_inventory_hashes_lengths_and_limits(self):
        for name in V.ARTIFACTS:
            old = self.blobs[name];self.blobs[name] += b"x"
            with self.subTest(name=name),self.assertRaises(ValueError):self.verify()
            self.blobs[name] = old
        self.blobs["modules"] = b"x"*(V.LIMITS["modules"]+1);self.repin()
        with self.assertRaises(ValueError):self.verify()

    def test_strict_json_duplicate_keys_and_missing_fields(self):
        raw = encoded(self.report);raw = b'{"schema":"duplicate",'+raw[1:]
        with self.assertRaisesRegex(ValueError,"Duplicate"):
            V.verify_bytes(raw,self.package,encoded(self.recovery),self.blobs,
                expected_package_report_sha256=F.sha(raw),expected_recovery_sha256=F.sha(encoded(self.recovery)),**self.options)
        for key in V.RECOVERY_FIELDS:
            old = self.recovery.pop(key)
            with self.subTest(key=key),self.assertRaises(ValueError):self.verify()
            self.recovery[key] = old

    def test_local_files_publish_only_complete_result_and_preserve_existing(self):
        self.write();result = self.files()
        self.assertEqual(json.loads((self.root/"result/result.json").read_text()),result)
        self.assertFalse((self.root/"result/result.pending.json").exists())
        with self.assertRaises(FileExistsError):self.files()
        self.assertEqual(json.loads((self.root/"result/result.json").read_text()),result)

    def test_file_tamper_refused_without_committed_output(self):
        self.write();(self.root/"ram_cached.bin").write_bytes(b"wrong")
        with self.assertRaises(ValueError):self.files()
        self.assertFalse((self.root/"result").exists())

    def test_symlink_fifo_and_unsafe_relative_artifact_refused(self):
        self.write();target=self.root/"ram_cached.bin";saved=target.read_bytes();target.unlink()
        target.symlink_to(self.root/"ram_uncached.bin")
        with self.assertRaises((ValueError,OSError)):self.files()
        target.unlink();os.mkfifo(target)
        with self.assertRaises(ValueError):self.files()
        target.unlink();target.write_bytes(saved)
        for path in ("../outside",str(target)):
            self.recovery["artifacts"]["ram_cached"]["path"] = path
            (self.root/"recovery.json").write_bytes(encoded(self.recovery))
            with self.assertRaises(ValueError):self.files()

    def test_bad_manifest_pin_precedes_artifact_reads(self):
        self.write()
        with mock.patch.object(V.A,"read_regular",wraps=V.A.read_regular) as reads:
            with self.assertRaises(ValueError):self.files(expected_recovery_sha256="0"*64)
        self.assertEqual(reads.call_count,2)

    def test_partial_publication_cannot_commit_result(self):
        self.write()
        with mock.patch.object(V.os,"link",side_effect=OSError("publication fault")):
            with self.assertRaises(OSError):self.files()
        self.assertFalse((self.root/"result/result.json").exists())
        self.assertTrue((self.root/"result/result.pending.json").is_file())

    def test_serialized_result_corruption_cannot_commit(self):
        self.write();original=V.A.read_regular
        def changed(path,*args):
            data=original(path,*args)
            return data+b"changed" if path.name=="result.pending.json" else data
        with mock.patch.object(V.A,"read_regular",side_effect=changed):
            with self.assertRaises(ValueError):self.files()
        self.assertFalse((self.root/"result/result.json").exists())

    def test_cli_success_failure_and_malformed_exit_status(self):
        def run(name):
            argv=[sys.executable,str(Path(V.__file__).resolve()),"--package-report",str(self.root/"package.json"),
                "--package",str(self.root/"package.bin"),"--recovery",str(self.root/"recovery.json"),
                "--output",str(self.root/name),"--package-report-sha256",F.sha(encoded(self.report)),
                "--recovery-sha256",F.sha(encoded(self.recovery)),"--run",F.RUN,"--boot-id",F.BOOT,
                "--usb-trial",F.USB_TRIAL,"--stock-release",RELEASE,"--rehearsal"]
            return subprocess.run(argv,capture_output=True,text=True,timeout=15)
        self.write();passed=run("passed");self.assertEqual(passed.returncode,0,passed.stderr)
        ram,usb=fixture(F.RUN,F.USB_TRIAL,failed_events())
        self.blobs.update(ram_cached=ram,ram_uncached=ram,usb_log=usb);self.repin();self.write()
        failed=run("failed");self.assertEqual(failed.returncode,1,failed.stderr)
        self.assertTrue((self.root/"failed/result.json").exists())
        (self.root/"recovery.json").write_bytes(b"{}")
        bad=run("invalid");self.assertEqual(bad.returncode,2,bad.stderr)
        self.assertFalse((self.root/"invalid").exists())


if __name__ == "__main__":
    unittest.main()
