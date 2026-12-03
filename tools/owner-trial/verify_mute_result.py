#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check saved mute logs and recovery observations; perform no device IO.

Independent pins identify the reviewed package report and acquired recovery
record. They do not authenticate the device or prove watchdog causality. This
verifier never turns an offline package or a rehearsal into launch authority.
"""
import argparse
import json
import os
from pathlib import Path
import re

import assemble_mute as A
from mute_result_log import parse_logs

ARTIFACTS = frozenset(("ram_cached", "ram_uncached", "usb_log", "boot_id_first",
                       "boot_id_last", "kernel_release", "cpu_online", "modules"))
LIMITS = {"ram_cached": 65536, "ram_uncached": 65536, "usb_log": 1024*1024,
          "boot_id_first": 37, "boot_id_last": 37, "kernel_release": 128,
          "cpu_online": 32, "modules": 128*1024}
RECOVERY_FIELDS = frozenset(("schema", "kind", "run", "boot_id_before", "usb_trial",
    "package_sha256", "logger_physical", "launch_count", "started_at_ms",
    "recovered_at_ms", "captured_at_ms", "artifacts"))
BOOT_PATTERN = r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}"
TRIAL_MODULES = frozenset(("ram_probe", "ram_log_probe", "owner_trial_lease"))


def token(value, pattern, label):
    A.need(type(value) is str and re.fullmatch(pattern, value), "Invalid " + label)
    return value


def text_line(data, pattern, label):
    A.need(type(data) is bytes, "Expected bytes: " + label)
    try:
        value = data.decode("ascii")
    except UnicodeError as exc:
        raise ValueError("Invalid ASCII: " + label) from exc
    A.need(value.endswith("\n"), "Missing line terminator: " + label)
    return token(value[:-1], pattern, label)


def recovery_observations(blobs, *, before, expected_stock_release):
    """Check saved observations only; the acquisition order is a caller premise."""
    after = text_line(blobs["boot_id_first"], BOOT_PATTERN, "first recovered boot ID")
    last = text_line(blobs["boot_id_last"], BOOT_PATTERN, "last recovered boot ID")
    A.need(after == last and after != before, "Recovery boot unchanged or unstable")
    release = text_line(blobs["kernel_release"], r"[A-Za-z0-9._+-]{1,127}", "kernel release")
    A.need(release == expected_stock_release, "Recovered kernel release differs")
    A.need(blobs["cpu_online"] == b"0-3\n", "All four recovered CPUs required")
    try:
        modules = blobs["modules"].decode("ascii")
    except UnicodeError as exc:
        raise ValueError("Invalid module text") from exc
    A.need(modules.endswith("\n"), "Incomplete module snapshot")
    rows = {}
    for line in modules[:-1].split("\n"):
        match = re.fullmatch(r"([A-Za-z0-9_]{1,64}) ([0-9]{1,10}) ([0-9]{1,10}) "
            r"([^\s]{1,4096}) (Live|Loading|Unloading) (0x[0-9a-f]{1,8})(?: \([A-Z]+\))?", line)
        A.need(match is not None, "Malformed module snapshot row")
        name, size, refs, users, state, address = match.groups()
        A.need(name not in rows, "Duplicate module row")
        A.uint(int(size), "module size"); A.uint(int(refs), "module references")
        A.need(name not in TRIAL_MODULES and not name.startswith(
            ("owner_handoff", "owner_mute", "owner_clock")), "Trial module remains after recovery")
        rows[name] = state
    A.need(rows.get("mtk_mod") == "Live", "Expected live factory driver after recovery")
    return {"boot_id_after": after, "kernel_release": release,
            "all_four_cpus_observed": True, "factory_driver_live_observed": True,
            "trial_modules_absent_observed": True}


def verify_bytes(package_report_raw, package_bytes, recovery_raw, artifacts, *,
                 expected_package_report_sha256, expected_recovery_sha256,
                 expected_run, expected_boot_id, expected_usb_trial,
                 expected_stock_release, rehearsal=False):
    """Return digital results plus consistency checks of already acquired bytes.

Malformed, incomplete or differently bound evidence raises ValueError. Coherent
reported assertion failures remain failures even when module loading succeeded.
No time freshness or current device state is inferred from these saved files.
"""
    A.need(type(rehearsal) is bool, "Explicit rehearsal boolean required")
    for value, label in ((expected_run, "run"), (expected_usb_trial, "USB trial")):
        token(value, r"[0-9a-f]{32}", label)
    token(expected_boot_id, BOOT_PATTERN, "expected boot ID")
    token(expected_stock_release, r"[A-Za-z0-9._+-]{1,127}", "expected stock release")
    for raw, pin in ((package_report_raw, expected_package_report_sha256),
                     (recovery_raw, expected_recovery_sha256)):
        A.need(type(raw) is bytes and A.sha(raw) == A.digest(pin), "Independent JSON pin differs")
    package, recovery = A.strict_json(package_report_raw), A.strict_json(recovery_raw)
    A.need(type(package) is dict and package.get("schema") == "mg186-mute-package-v1",
           "Unsupported package report")
    required = {"run", "boot_id", "usb_trial", "tag", "status", "sha256", "bytes",
                "ram_receipt", "loader_profile", "launch_ready", "hardware_access"}
    A.need(required <= set(package), "Incomplete package binding")
    kind = "rehearsal" if rehearsal else "captured"
    status = "OFFLINE_REHEARSAL" if rehearsal else "OFFLINE_CAPTURE_CONSISTENT"
    A.need(package["status"] == status, "Package provenance differs")
    A.need(package["run"] == expected_run and package["boot_id"] == expected_boot_id and
           package["usb_trial"] == expected_usb_trial, "Package identity differs")
    token(package["tag"], r"[0-9a-f]{32}", "package tag")
    A.need(package["loader_profile"] == "mg186-mute-lowlog-v1" and
           package["launch_ready"] is False and package["hardware_access"] is False,
           "Unsupported package producer/profile")
    A.uint(package["bytes"], "package length", A.STAGE_BYTES)
    A.need(type(package_bytes) is bytes and 0 < len(package_bytes) == package["bytes"] and
           A.sha(package_bytes) == A.digest(package["sha256"]), "Package binary differs")
    receipt = package["ram_receipt"]
    A.need(type(receipt) is dict and {"profile", "physical", "length", "boot_id", "tag"} <= set(receipt),
           "Incomplete package logger binding")
    A.need(receipt["profile"] == A.RAM.PROFILE and receipt["boot_id"] == expected_boot_id and
           receipt["tag"] == package["tag"] and type(receipt["length"]) is int and
           receipt["length"] == 65536, "Package logger binding differs")
    physical = int(token(receipt["physical"], r"0x[0-9a-f]{8}", "logger address"), 16)
    A.need(physical % 65536 == 0 and A.RAM.WINDOW_START <= physical and
           physical + 65536 <= A.RAM.WINDOW_END, "Logger outside reviewed window")

    A.keys(recovery, RECOVERY_FIELDS, "recovery record")
    A.need(recovery["schema"] == "mg186-mute-recovery-v1" and recovery["kind"] == kind,
           "Recovery provenance differs")
    A.need(recovery["run"] == expected_run and recovery["boot_id_before"] == expected_boot_id and
           recovery["usb_trial"] == expected_usb_trial and
           recovery["package_sha256"] == package["sha256"], "Recovery/package identity differs")
    A.uint(recovery["logger_physical"], "recovered logger address")
    A.need(recovery["logger_physical"] == physical, "Recovered logger address differs")
    A.need(type(recovery["launch_count"]) is int and recovery["launch_count"] == 1,
           "Exactly one recorded launch required")
    times = [A.uint(recovery[k], k, (1 << 53)-1) for k in
             ("started_at_ms", "recovered_at_ms", "captured_at_ms")]
    A.need(0 < times[0] < times[1] <= times[2], "Recovery times are unordered")
    A.keys(artifacts, ARTIFACTS, "recovery artifacts")
    A.artifact_bytes(recovery["artifacts"], ARTIFACTS, artifacts)
    for name, data in artifacts.items():
        A.need(0 < len(data) <= LIMITS[name], "Recovery artifact too large: " + name)
    observed = recovery_observations(artifacts, before=expected_boot_id,
                                    expected_stock_release=expected_stock_release)
    diagnostic = parse_logs(artifacts["ram_cached"], artifacts["ram_uncached"],
        artifacts["usb_log"], expected_run=expected_run, expected_usb_trial=expected_usb_trial)
    A.need(type(diagnostic) is dict and type(diagnostic.get("digital_checks_passed")) is bool,
           "Invalid diagnostic parser result")
    outcome = "DIGITAL_CHECKS_PASSED" if diagnostic["digital_checks_passed"] else "DIGITAL_CHECKS_FAILED"
    return {"schema": "mg186-mute-result-v1", "status": kind.upper()+"_"+outcome,
        "kind": kind, "run": expected_run, "boot_id_before": expected_boot_id,
        "usb_trial": expected_usb_trial, "package_sha256": package["sha256"],
        "package_report_sha256": expected_package_report_sha256,
        "recovery_record_sha256": expected_recovery_sha256,
        "artifact_hashes": {k: A.sha(v) for k,v in sorted(artifacts.items())},
        "diagnostic": diagnostic, "recovery_observations": observed,
        "recorded_recovery_elapsed_ms": times[1]-times[0],
        "recovery_observations_consistent": True, "watchdog_causality_verified": False,
        "kernel_identity_cryptographically_verified": False,
        "electrical_acoustic_mute_verified": False, "audio_playback_verified": False,
        "launch_ready": False, "device_access_by_verifier": False,
        "limits": ["Only saved byte consistency is checked; pins require independent review and trusted acquisition.",
            "Captured provenance is a caller assertion, not authentication of a TV or proof of acquisition order.",
            "A changed stable boot ID and stock observations do not prove watchdog causality or exclude manual power cycling.",
            "Rehearsal evidence must remain rehearsal even when every digital field matches.",
            "No electrical/acoustic mute, current state, complete memory inventory or future launch approval follows."]}


def verify_files(*, package_report_path, package_path, recovery_path, output,
                 expected_package_report_sha256, expected_recovery_sha256, **options):
    """Read bounded local files and publish result.json last in a new directory."""
    report_raw = A.read_regular(Path(package_report_path), 1024*1024)
    recovery_raw = A.read_regular(Path(recovery_path), 1024*1024)
    # Authenticate manifests before following any artifact paths.
    A.need(A.sha(report_raw) == A.digest(expected_package_report_sha256) and
           A.sha(recovery_raw) == A.digest(expected_recovery_sha256), "Independent JSON pin differs")
    recovery = A.strict_json(recovery_raw)
    A.keys(recovery, RECOVERY_FIELDS, "recovery record")
    A.keys(recovery["artifacts"], ARTIFACTS, "artifact inventory")
    blobs = {}
    for name, row in recovery["artifacts"].items():
        A.keys(row, {"path", "bytes", "sha256"}, name)
        A.need(type(row["path"]) is str and 0 < len(row["path"]) <= 256, "Invalid artifact path")
        relative = Path(row["path"])
        A.need(not relative.is_absolute() and relative.parts and
               all(part not in (".", "..") for part in relative.parts), "Unsafe artifact path")
        path = Path(recovery_path).parent
        for part in relative.parts:
            path = path/part
            A.need(not path.is_symlink(), "Symlink artifact path refused")
        blobs[name] = A.read_regular(path, LIMITS[name])
    result = verify_bytes(report_raw, A.read_regular(Path(package_path), A.STAGE_BYTES),
        recovery_raw, blobs, expected_package_report_sha256=expected_package_report_sha256,
        expected_recovery_sha256=expected_recovery_sha256, **options)
    directory = Path(output)
    directory.mkdir(mode=0o700)
    payload = (json.dumps(result, indent=2, sort_keys=True)+"\n").encode()
    pending = directory/"result.pending.json"
    with pending.open("xb") as stream:
        stream.write(payload)
    A.need(A.read_regular(pending, 1024*1024) == payload, "Serialized result changed")
    os.link(pending, directory/"result.json")
    pending.unlink()
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("package-report", "package", "recovery", "output"):
        parser.add_argument("--"+name, type=Path, required=True)
    for name in ("package-report-sha256", "recovery-sha256", "run", "boot-id", "usb-trial", "stock-release"):
        parser.add_argument("--"+name, required=True)
    parser.add_argument("--rehearsal", action="store_true")
    args = parser.parse_args(argv)
    try:
        result = verify_files(package_report_path=args.package_report, package_path=args.package,
            recovery_path=args.recovery, output=args.output,
            expected_package_report_sha256=args.package_report_sha256,
            expected_recovery_sha256=args.recovery_sha256, expected_run=args.run,
            expected_boot_id=args.boot_id, expected_usb_trial=args.usb_trial,
            expected_stock_release=args.stock_release, rehearsal=args.rehearsal)
    except (ValueError, OSError) as exc:
        parser.exit(2, "Mute evidence refused: "+str(exc)+"\n")
    print(result["status"])
    return 0 if result["diagnostic"]["digital_checks_passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
