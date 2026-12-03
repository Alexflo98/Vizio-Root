#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare exact mute-package bytes while one caller-owned held reader stays open.

No connection setup, upload, module loading or launch. The result records the
session observed through its final heartbeat; it is not a durable lease or a
hardware-readiness approval. The caller must keep the same reader context open.
"""
import copy
import math
import os
from pathlib import Path
import time

import capture_mute as C
from held_reader import HeldReader

A, R = C.A, C.R
require = R.require


def prepare(reader, output, *, build_path, build_sha256, capture_options,
            rehearsal=False, wall=time.time):
    """Return a preparation observation; leave the reader open only on success.

    Every failure poisons/closes the reader, including invalid prerequisites.
    A new output directory retains partial evidence. Only prepared.json commits
    success; package.json by itself does not establish held-session completion.
    """
    created = False
    directory = None
    process = None
    phase = "prerequisites"
    try:
        require(isinstance(reader, HeldReader), "Expected an actual HeldReader")
        require(type(rehearsal) is bool, "Explicit rehearsal boolean required")
        kind = "rehearsal" if rehearsal else "captured"
        require(reader.kind == kind, "Held reader provenance differs from preparation mode")
        require(type(capture_options) is dict, "Expected explicit capture options")
        options = dict(capture_options)
        require(options.get("expected_run") == reader.run_id, "Capture and held reader run differ")
        for name in ("cached_reader", "uncached_reader", "metadata_reader", "register_reader", "supplemental_spans"):
            if name in options:
                options[name] = copy.deepcopy(options[name])
        require(reader.calls == 0, "Preparation requires an unused command budget")
        process, run = reader.proc, reader.run_id
        started, deadline = reader.started, reader.deadline
        reader_bindings, reader_bundle = reader.reader_bindings, reader.reader_binding_sha256
        require(deadline == started + R.MAX_SECONDS, "Held session deadline was extended")

        def held():
            require(reader.proc is process and reader.run_id == run and reader.kind == kind and
                    reader.started == started and reader.deadline == deadline,
                    "Held transport identity or deadline changed")
            require(reader.reader_bindings == reader_bindings and reader.reader_binding_sha256 == reader_bundle,
                    "Held reader content bindings changed")
            require(not reader.closed and not reader.failed and not reader.eof,
                    "Held reader is closed or poisoned")
            require(process.poll() is None, "Held transport process exited")
            reader._remaining(deadline)

        def current():
            value = wall()
            require(type(value) in (int, float) and math.isfinite(value) and value >= 0,
                    "Invalid preparation clock")
            return value

        held()
        began = current()
        directory = Path(output)
        directory.mkdir(mode=0o700)
        created = True
        phase = "build inputs"
        build_path = Path(build_path)
        build = A.read_manifest(build_path, build_sha256)
        A.keys(build, {"schema", "boot_id", "run", "usb_trial", "artifacts", "decompressor"}, "build")
        require(build["schema"] == "mg186-mute-build-v1", "Unsupported build schema")
        require(build["run"] == run and build["boot_id"] == options.get("expected_boot_id") and
                build["usb_trial"] == options.get("expected_usb_trial"), "Build and expected capture identities differ")
        blobs = A.read_artifacts(build, build_path.parent, A.BUILD_KEYS)
        A.artifact_bytes(build["artifacts"], A.BUILD_KEYS, blobs)
        held()

        phase = "held capture"
        captured, session = reader.capture(directory / "capture", **options)
        held()
        require(reader.calls == session["read_commands"] == 54,
                "Capture did not complete the fixed command sequence")
        require(session["kind"] == kind and session["run"] == run, "Capture session identity changed")
        session_raw = A.read_regular(directory / "capture/session.json", 1024*1024)
        require(session_raw == R.json_bytes(session), "Serialized capture session changed")
        capture = A.read_manifest(directory / "capture/capture.json", session["capture_sha256"])
        require(capture == captured and capture["kind"] == kind and capture["run"] == run,
                "Serialized capture differs from the held acquisition")
        capture_blobs = A.read_artifacts(capture, directory / "capture", A.CAPTURE_KEYS)
        A.artifact_bytes(capture["artifacts"], A.CAPTURE_KEYS, capture_blobs)
        blobs.update(capture_blobs)

        def fresh():
            held()
            now = current()
            require(began <= now and capture["captured_at"] <= now <= capture["expires_at"],
                    "Preparation expired or wall clock changed")
            return now

        phase = "assembly"
        package, report = A.assemble_bytes(build, capture, blobs,
            expected_run=run, expected_boot_id=options["expected_boot_id"],
            expected_tag=options["expected_tag"], now=int(fresh()), rehearsal=rehearsal)
        report["build_binding_sha256"] = build_sha256
        report["capture_binding_sha256"] = session["capture_sha256"]
        phase = "package publication"
        A.publish(directory / "package", package, report)
        package_raw = A.read_regular(directory / "package/zImage-mute")
        report_raw = A.read_regular(directory / "package/package.json", 1024*1024)
        require(package_raw == package and len(package_raw) == report["bytes"] and
                R.sha(package_raw) == report["sha256"], "Published package bytes changed")
        require(report_raw == R.json_bytes(report), "Published package report changed")
        fresh()
        phase = "final heartbeat"
        reader.heartbeat()
        final_heartbeat = fresh()
        prepared = {"schema": "mg186-held-mute-preparation-v1", "kind": kind,
            "run": run, "boot_id": capture["boot_id"], "tag": capture["tag"],
            "usb_trial": capture["usb_trial"], "captured_at": capture["captured_at"],
            "expires_at": capture["expires_at"], "final_heartbeat_at": final_heartbeat,
            "local_transport_pid": process.pid, "read_commands": reader.calls,
            "same_transport_process_observed": True,
            "sealed_reader_bundle_sha256": reader_bundle,
            "sealed_reader_copies": reader_bindings,
            "sealed_reader_copies_acknowledged": reader_bundle is not None,
            "valid_only_while_same_reader_remains_open": True,
            "build_binding_sha256": build_sha256,
            "capture_binding_sha256": session["capture_sha256"],
            "capture_session_sha256": R.sha(session_raw),
            "capture_path": "capture/capture.json",
            "package": {"path": "package/zImage-mute", "bytes": len(package_raw), "sha256": R.sha(package_raw)},
            "package_report": {"path": "package/package.json", "bytes": len(report_raw), "sha256": R.sha(report_raw)},
            "launch_ready": False, "protected_inventory_complete": False,
            "exclusive_driver_state_verified": False, "layout_and_exclusive_lifetime_verified": False,
            "physical_retention_verified": False, "keeper_lifetime_hardware_verified": False,
            "reader_files_pinned": False, "handoff": False,
            "limits": ["The final heartbeat observes this stream only; closing, failure or expiry ends its usable session",
                       "A local transport PID is not a remote-worker identity or physical module-lifetime proof",
                       "Rehearsal inputs and process models never establish real device observations",
                       "Sealed-copy acknowledgement binds those executable copies only, not their source paths, worker bootstrap or BusyBox",
                       "Exclusive driver/DMA state and complete protected inventory remain separate",
                       "No loader, actual staging allocation, watchdog, recovery or launch approval"]}
        phase = "preparation publication"
        R.write_new(directory / ".prepared.pending", R.json_bytes(prepared))
        fresh()
        os.link(directory / ".prepared.pending", directory / "prepared.json")
        return prepared
    except BaseException as error:
        if isinstance(reader, HeldReader):
            reader.failed = True
            try:
                if process is not None and reader.proc is not process:
                    # Never lose the originally held process during cleanup.
                    # A substituted process remains its own caller's concern.
                    reader.proc = process
                    reader.closed = False
                reader.close()
            except BaseException:
                pass  # Preserve the primary failure; no remote-exit claim.
        if created:
            try:
                R.write_new(directory / "failure.json", R.json_bytes({
                    "schema": "mg186-held-mute-preparation-failure-v1", "status": "FAILED",
                    "phase": phase, "error_type": type(error).__name__, "error": str(error)[:4096],
                    "launch_ready": False, "reader_poisoned": True}))
            except (OSError, ValueError, TypeError):
                pass
        raise
