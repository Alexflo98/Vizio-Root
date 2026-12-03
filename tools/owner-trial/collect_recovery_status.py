#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Observe recovered stock status with five bounded reads; never launch or repair.

This produces a status subrecord, not recovery.json. It neither waits for a TV
to reboot nor obtains RAM/USB diagnostic logs. Replayed input must be labeled
rehearsal by its transport; provenance is not device authentication.
"""
import argparse
import math
import os
from pathlib import Path
import subprocess
import sys
import time

import collect_ram_log as R
import verify_mute_result as V

MAX_SECONDS = 60
READS = (("boot_id_first", R.BOOT),
         ("kernel_release", "/proc/sys/kernel/osrelease"),
         ("cpu_online", "/sys/devices/system/cpu/online"),
         ("modules", "/proc/modules"),
         ("boot_id_last", R.BOOT))


def clock_value(value):
    try:
        valid = type(value) in (int, float) and math.isfinite(value) and value >= 0
    except (TypeError, ValueError, OverflowError):
        valid = False
    R.require(valid, "Invalid monotonic clock")
    return value


def collect(transport, output, *, expected_boot_id, expected_run,
            expected_stock_release, monotonic=time.monotonic):
    """Collect once; retain partial files on failure and never reuse an output.

The transport follows SSHReader.run(argv, max_bytes=..., timeout=...) and labels
its bytes captured/rehearsal. Each command must obey that time/output contract;
the outer checks cannot interrupt a misbehaving transport callback. Only bytes
returned within the output bound can be saved; exceptions may omit partial data.
    Success retains the identical pending manifest, avoiding fallible cleanup
    after the final observation.json hardlink commits the result.
"""
    V.token(expected_boot_id, V.BOOT_PATTERN, "original boot ID")
    V.token(expected_run, r"[0-9a-f]{32}", "run")
    V.token(expected_stock_release, r"[A-Za-z0-9._+-]{1,127}", "expected stock release")
    kind = getattr(transport, "kind", None)
    R.require(type(kind) is str and kind in ("captured", "rehearsal") and
              callable(getattr(transport, "run", None)) and callable(monotonic),
              "Invalid transport provenance or callback")
    started = last = clock_value(monotonic())
    output = Path(output)
    output.mkdir(mode=0o700)
    artifacts, operations, blobs = {}, [], {}
    phase = "starting"

    def check():
        nonlocal last
        now = clock_value(monotonic())
        R.require(now >= last, "Monotonic clock moved backward")
        last = now
        R.require(now - started < MAX_SECONDS, "Recovery status deadline expired")
        R.require(getattr(transport, "kind", None) == kind, "Transport provenance changed")
        return now - started

    try:
        for name, path in READS:
            phase = name
            before = check()
            remaining = MAX_SECONDS - before
            argv, limit, timeout = ["cat", path], V.LIMITS[name], min(10, remaining)
            data = transport.run(list(argv), max_bytes=limit, timeout=timeout)
            R.require(type(data) is bytes and len(data) <= limit, "Invalid/oversized read: " + name)
            # Preserve returned bounded evidence even when the time/provenance
            # check or semantic validation immediately following it fails.
            filename = name + ".bin"
            R.write_new(output / filename, data)
            blobs[name] = data
            artifacts[name] = {"path": filename, "bytes": len(data), "sha256": R.sha(data)}
            operations.append({"operation": name, "argv": argv, "max_bytes": limit,
                               "timeout_seconds": timeout, **artifacts[name]})
            R.require(check() - before < timeout, "Read command deadline expired: " + name)

        phase = "status validation"
        observed = V.recovery_observations(blobs, before=expected_boot_id,
                                          expected_stock_release=expected_stock_release)
        phase = "artifact verification"
        for name, raw in blobs.items():
            check()
            R.require(V.A.read_regular(output / artifacts[name]["path"], V.LIMITS[name]) == raw,
                      "Saved status artifact changed: " + name)
        elapsed = check()
        report = {"schema": "mg186-recovery-status-observation-v1", "kind": kind,
                  "run": expected_run, "boot_id_before": expected_boot_id,
                  "expected_stock_release": expected_stock_release,
                  "recovery_observations": observed, "status_observations_consistent": True,
                  "read_commands": len(operations), "elapsed_seconds": elapsed,
                  "elapsed_scope": "through artifact verification, before manifest serialization",
                  "deadline_seconds": MAX_SECONDS, "artifacts": artifacts, "operations": operations,
                  "status_only": True, "complete_recovery_record": False,
                  "watchdog_causality_verified": False, "kernel_identity_cryptographically_verified": False,
                  "physical_retention_verified": False, "launch_ready": False,
                  "limits": ["Five saved status reads only; no RAM/USB log acquisition or launch attempt",
                             "Run and original boot ID are caller bindings; captured provenance is not TV authentication",
                             "A changed stable boot ID and matching stock observations do not prove watchdog causality",
                             "Rehearsal bytes never become hardware observations",
                             "No launch/recovery timeline, memory retention, current device state or launch approval follows",
                             "Boot bracketing covers these five status reads only; separate RAM/USB acquisition needs its own complete joined bracketing and launch binding",
                             "The identical pending manifest is intentionally retained after success",
                             "Command exceptions may not expose their partial output; earlier returned bytes are retained"]}
        phase = "manifest publication"
        raw = R.json_bytes(report)
        pending = output / ".observation.pending"
        R.write_new(pending, raw)
        R.require(V.A.read_regular(pending, 1024 * 1024) == raw, "Serialized status manifest changed")
        check()
        os.link(pending, output / "observation.json")
        return report
    except BaseException as error:
        try:
            R.write_new(output / "failure.json", R.json_bytes({
                "schema": "mg186-recovery-status-failure-v1", "status": "FAILED",
                "kind": kind, "run": expected_run, "boot_id_before": expected_boot_id,
                "phase": phase, "error_type": type(error).__name__, "error": str(error)[:4096],
                "artifacts": artifacts, "operations": operations,
                "status_only": True, "complete_recovery_record": False, "launch_ready": False}))
        except (OSError, ValueError, TypeError):
            pass  # Preserve the original failure when evidence storage also fails.
        raise


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "identity", "known-hosts", "boot-id", "run", "stock-release", "output"):
        parser.add_argument("--" + name, required=True)
    args = parser.parse_args(argv)
    reader = R.SSHReader(args.host, args.identity, args.known_hosts)
    report = collect(reader, args.output, expected_boot_id=args.boot_id,
                     expected_run=args.run, expected_stock_release=args.stock_release)
    print(R.json_bytes({"output": str(Path(args.output).resolve()), "kind": report["kind"],
                       "status_only": True, "launch_ready": False}).decode(), end="")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, TimeoutError, subprocess.SubprocessError) as error:
        sys.exit("Recovery status collection failed: " + str(error))
