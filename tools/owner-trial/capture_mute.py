#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Collect one bounded mute-capture record; never allocate, write TV RAM or launch.

Runs the existing collectors directly in a shared session, not a merger of saved
observations. Logger reads bracket context acquisition. Exclusive helper/reader
ownership and complete memory inventory remain external prerequisites.
"""
import argparse
import copy
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import time

import collect_ram_log as R
import collect_tv_context as C

A = C.A
require = R.require
LOGGER_KEYS = {"ram_cached", "ram_uncached"}
CONTEXT_KEYS = A.CAPTURE_KEYS - LOGGER_KEYS


class SessionReader:
    """Apply one outer deadline without renewing it at component boundaries."""
    def __init__(self, reader, started, monotonic):
        self.reader, self.started, self.monotonic = reader, started, monotonic
        self.kind = reader.kind
        require(self.kind in ("captured", "rehearsal"), "Unspecified session provenance")
        self.calls = 0

    def run(self, argv, *, max_bytes, timeout):
        require(self.reader.kind == self.kind, "Transport provenance changed")
        elapsed = self.monotonic() - self.started
        require(0 <= elapsed < R.MAX_SECONDS, "Session deadline expired")
        self.calls += 1
        data = self.reader.run(argv, max_bytes=max_bytes, timeout=min(timeout, R.MAX_SECONDS-elapsed))
        require(self.reader.kind == self.kind and 0 <= self.monotonic()-self.started < R.MAX_SECONDS,
                "Session deadline or provenance changed")
        return data


def inventory_snapshot(entries):
    require(type(entries) is list and len(entries) <= 32, "Expected a bounded explicit supplemental inventory")
    entries = copy.deepcopy(entries)
    for entry in entries:
        require(type(entry) is dict and entry.get("kind") in ("audio", "module", "other"),
                "Invalid supplemental inventory kind")
    A.canonical_spans(entries)
    return entries


def load_observation(directory, report, names):
    """Read complete component outputs by descriptor and verify every used byte."""
    raw = A.read_regular(directory / "observation.json", 1024*1024)
    require(raw == R.json_bytes(report), "Component record changed after acquisition")
    blobs = A.read_artifacts(report, directory, names)
    A.artifact_bytes(report["artifacts"], names, blobs)
    return blobs, R.sha(raw)


def collect(reader, output, *, factory, expected_boot_id, expected_run, expected_tag,
            expected_usb_trial, cached_reader, uncached_reader, metadata_reader,
            register_reader, usb_mount, usb_device, supplemental_spans,
            wall=time.time, monotonic=time.monotonic):
    for label, value in (("run", expected_run), ("tag", expected_tag), ("USB", expected_usb_trial)):
        require(type(value) is str and re.fullmatch(r"[0-9a-f]{32}", value), "Invalid " + label + " identity")
    require(type(expected_boot_id) is str and re.fullmatch(
        r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", expected_boot_id), "Invalid boot ID")
    require(isinstance(factory, C.FactoryLayout), "Missing reviewed factory layout")
    specs = [R.reader_spec(**value) for value in
             (cached_reader, uncached_reader, metadata_reader, register_reader)]
    require(len({spec["path"] for spec in specs}) == 4, "Each reader role needs a distinct path")
    reader_copies = copy.deepcopy(getattr(reader, "reader_bindings", None))
    reader_bundle = getattr(reader, "reader_binding_sha256", None)
    require((reader_copies is None) == (reader_bundle is None), "Incomplete sealed reader binding")
    if reader_copies is not None:
        roles = ("cached", "uncached", "metadata", "registers")
        require(reader_copies == dict(zip(roles, specs)), "Capture readers differ from sealed copies")
        canonical = "profile=mg186-sealed-readers-v1\n" + "".join(
            role+"="+spec["path"]+" "+spec["sha256"]+"\n" for role, spec in zip(roles, specs))
        require(reader_bundle == R.sha(canonical.encode("ascii")), "Invalid sealed reader bundle")
    C.usb_spec(usb_mount, usb_device)
    inventory = inventory_snapshot(supplemental_spans)
    started_wall, started = wall(), monotonic()
    require(math.isfinite(started_wall) and started_wall >= 0 and math.isfinite(started), "Invalid clock")
    transport = SessionReader(reader, started, monotonic)
    output = Path(output); output.mkdir(mode=0o700)
    reports = {}
    try:
        logger_args = dict(expected_boot_id=expected_boot_id, expected_tag=expected_tag,
                           cached_reader=cached_reader, uncached_reader=uncached_reader,
                           wall=wall, monotonic=monotonic)
        reports["logger-before"] = R.collect(transport, output / "logger-before", **logger_args)
        reports["context"] = C.collect(transport, output / "context", factory=factory,
            expected_boot_id=expected_boot_id, expected_usb_trial=expected_usb_trial,
            metadata_reader=metadata_reader, register_reader=register_reader,
            usb_mount=usb_mount, usb_device=usb_device, wall=wall, monotonic=monotonic)
        reports["logger-after"] = R.collect(transport, output / "logger-after", **logger_args)

        blobs, record_pins = {}, {}
        for name, report in reports.items():
            require(report["kind"] == transport.kind and report["boot_id"] == expected_boot_id,
                    "Mixed component identity or provenance")
            data, pin = load_observation(output / name, report,
                                         CONTEXT_KEYS if name == "context" else LOGGER_KEYS)
            record_pins[name] = pin
            if name != "logger-before":
                blobs.update(data)
        first, last, context = reports["logger-before"], reports["logger-after"], reports["context"]
        require(first["tag"] == last["tag"] == expected_tag and context["usb_trial"] == expected_usb_trial,
                "Mixed tag or USB identity")
        require(first["ram_before"] == first["ram_after"] == last["ram_before"] == last["ram_after"],
                "Logger allocation changed across context acquisition")
        receipt = R.RAM.validate_capture(first["ram_before"], last["ram_after"],
            expected_boot_id=expected_boot_id, expected_tag=expected_tag,
            cached_bytes=blobs["ram_cached"], uncached_bytes=blobs["ram_uncached"])
        require(blobs["usb_marker"] == expected_usb_trial.encode()+b"\n", "USB marker changed")
        memory = A.memory_ranges(blobs["memory_reg"])
        _, display = A.captured_osd(context, blobs, memory)
        log = (int(receipt["physical"], 16), int(receipt["physical"], 16) + receipt["length"])
        require(A.contains(memory, log), "Logger allocation outside captured RAM")
        for entry in display + inventory:
            require(not A.overlap(log, A.span(entry["start"], entry["length"], entry["name"])),
                    "Logger overlaps captured protected span: " + entry["name"])
        known = [{"name": "fixed-low-boot-kernel", "kind": "fixed", "start": 0, "length": 0x10000000}]
        protected = A.canonical_spans(known + display + inventory)

        finished, elapsed = wall(), monotonic() - started
        expires = min([int(started_wall) + R.MAX_SECONDS] + [r["expires_at"] for r in reports.values()])
        require(math.isfinite(finished) and 0 <= elapsed < R.MAX_SECONDS and
                started_wall <= finished <= expires and abs(finished-started_wall-elapsed) <= 2,
                "Session expired or clock changed")
        require(all(int(started_wall) <= r["captured_at"] <= r["finished_at"] <= finished
                    for r in reports.values()), "Component time outside session")
        artifacts = {}
        for prefix in ("logger-after", "context"):
            for name, row in reports[prefix]["artifacts"].items():
                artifacts[name] = dict(row, path=prefix + "/" + row["path"])
        capture = {"schema": "mg186-mute-capture-v1", "kind": transport.kind,
                   "boot_id": expected_boot_id, "run": expected_run, "tag": expected_tag,
                   "usb_trial": expected_usb_trial, "captured_at": int(started_wall), "expires_at": expires,
                   "artifacts": artifacts, "ram_before": first["ram_before"], "ram_after": last["ram_after"],
                   "registers_before": context["registers_before"], "registers_after": context["registers_after"],
                   "supplemental_spans": inventory}
        A.artifact_bytes(artifacts, A.CAPTURE_KEYS, blobs)
        raw = R.json_bytes(capture)
        require(getattr(reader, "reader_bindings", None) == reader_copies and
                getattr(reader, "reader_binding_sha256", None) == reader_bundle,
                "Reader content binding changed during capture")
        session = {"schema": "mg186-mute-capture-session-v1", "kind": transport.kind,
                   "run": expected_run, "boot_id": expected_boot_id, "tag": expected_tag,
                   "usb_trial": expected_usb_trial, "captured_at": int(started_wall),
                   "finished_at": finished, "expires_at": expires, "elapsed_seconds": elapsed,
                   "read_commands": transport.calls, "component_record_sha256": record_pins,
                   "capture_sha256": R.sha(raw), "commit_record": "capture.json",
                   "ram_receipt": receipt, "known_protected_union": protected,
                   "reader_digest_scope": "sealed-executable-copy" if reader_copies is not None else "source-path-at-query",
                   "sealed_reader_bundle_sha256": reader_bundle, "sealed_reader_copies": reader_copies,
                   "launch_ready": False, "protected_inventory_complete": False,
                   "layout_and_exclusive_lifetime_verified": False, "physical_retention_verified": False,
                   "limits": ["Only capture.json commits a complete acquisition; component outputs may survive failure",
                              "Bracketing observations do not exclude unload/reload or memory changes between reads",
                              "Under sealed-executable-copy scope, hash command paths are source labels; digests describe copies used for exec, not fresh hashes of those paths",
                              "Supplemental inventory is explicit but not asserted complete or owned",
                              "Build/DT/decompressor binding, upload, actual staging and recovery remain separate"]}
        R.write_new(output / "session.json", R.json_bytes(session))
        R.write_new(output / ".capture.pending", raw)
        os.link(output / ".capture.pending", output / "capture.json")
        return capture, session
    except Exception as error:
        R.write_new(output / "failure.json", R.json_bytes({"status": "FAILED", "kind": transport.kind,
                    "error": str(error), "read_commands": transport.calls,
                    "completed_components": list(reports), "launch_ready": False}))
        raise


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "identity", "known-hosts", "factory-module", "boot-id", "run", "tag", "usb-trial",
                 "cached-reader", "cached-reader-sha256", "uncached-reader", "uncached-reader-sha256",
                 "metadata-reader", "metadata-reader-sha256", "register-reader", "register-reader-sha256",
                 "usb-mount", "usb-device", "inventory", "inventory-sha256", "output"):
        parser.add_argument("--" + name, required=True)
    args = parser.parse_args(argv)
    factory = C.FactoryLayout(A.read_regular(Path(args.factory_module)))
    inventory = A.read_manifest(Path(args.inventory), args.inventory_sha256)
    options = {name + "_reader": {"path": getattr(args, name + "_reader"),
                                  "digest": getattr(args, name + "_reader_sha256")}
               for name in ("cached", "uncached", "metadata", "register")}
    _, session = collect(R.SSHReader(args.host, args.identity, args.known_hosts), args.output,
        factory=factory, expected_boot_id=args.boot_id, expected_run=args.run, expected_tag=args.tag,
        expected_usb_trial=args.usb_trial, usb_mount=args.usb_mount, usb_device=args.usb_device,
        supplemental_spans=inventory, **options)
    print(json.dumps({"output": str(Path(args.output).resolve()), "kind": session["kind"],
                      "capture_sha256": session["capture_sha256"], "launch_ready": False}))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, TimeoutError, subprocess.SubprocessError) as error:
        sys.exit("Mute capture failed: " + str(error))
