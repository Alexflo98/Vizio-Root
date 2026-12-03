#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read a retained logger allocation; never load, allocate, write RAM or launch.

Requires already installed, independently reviewed readers with the interface
`reader PHYSICAL_HEX` -> exactly 65536 raw bytes. File hashes do not establish
their behavior or prevent replacement. The caller must separately own the
module/readers throughout preparation; matching snapshots are not a lease.
"""
import argparse
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path, PurePosixPath
import re
import selectors
import shlex
import subprocess
import sys
import time

sys.dont_write_bytecode = True
SPEC = importlib.util.spec_from_file_location(
    "logger_receipt", Path(__file__).resolve().parents[1] / "owner-modules/ram_log_receipt.py")
RAM = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(RAM)
BOOT = "/proc/sys/kernel/random/boot_id"
STATE = "/sys/module/ram_log_probe/initstate"
PARAMETERS = ("profile", "tag", "physical", "length", "retained", "attempts")
SNAPSHOT_PATHS = [BOOT, STATE] + [
    "/sys/module/ram_log_probe/parameters/" + field for field in PARAMETERS] + [BOOT, STATE]
MAX_SECONDS = 60


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def bounded_process(argv, *, max_bytes, timeout):
    """Bound both output pipes and elapsed time, reap the local child on failure.

    Killing SSH does not prove a remote reader has exited. No retries follow a
    timeout. Commands in this collector are reads only under the reader contract.
    """
    started = time.monotonic()
    proc = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE)
    streams = {proc.stdout: bytearray(), proc.stderr: bytearray()}
    try:
        with selectors.DefaultSelector() as selector:
            for stream in streams:
                os.set_blocking(stream.fileno(), False)
                selector.register(stream, selectors.EVENT_READ)
            while selector.get_map():
                remaining = timeout - (time.monotonic() - started)
                if remaining <= 0:
                    raise TimeoutError("Read command timed out")
                for key, _ in selector.select(remaining):
                    data = os.read(key.fileobj.fileno(), 4096)
                    if not data:
                        selector.unregister(key.fileobj)
                        continue
                    streams[key.fileobj].extend(data)
                    limit = max_bytes if key.fileobj is proc.stdout else 4096
                    require(len(streams[key.fileobj]) <= limit, "Read command output exceeded limit")
            remaining = timeout - (time.monotonic() - started)
            if remaining <= 0:
                raise TimeoutError("Read command timed out")
            code = proc.wait(timeout=remaining)
            require(code == 0, "Read command failed with status " + str(code))
            return bytes(streams[proc.stdout])
    finally:
        if proc.poll() is None:
            proc.kill()
        proc.wait()
        proc.stdout.close()
        proc.stderr.close()


class SSHReader:
    kind = "captured"

    def __init__(self, host, identity, known_hosts):
        require(type(host) is str and re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9.:-]{0,252}", host),
                "Expected a hostname or IP, without a user or SSH options")
        identity, known_hosts = Path(identity).resolve(strict=True), Path(known_hosts).resolve(strict=True)
        require(identity.is_file() and known_hosts.is_file(), "SSH identity/known-hosts must be files")
        self.argv = ["ssh", "-F", "/dev/null", "-T", "-n", "-i", str(identity),
                     "-o", "BatchMode=yes", "-o", "IdentitiesOnly=yes",
                     "-o", "StrictHostKeyChecking=yes", "-o", "UpdateHostKeys=no",
                     "-o", "UserKnownHostsFile=" + str(known_hosts),
                     "-o", "GlobalKnownHostsFile=/dev/null", "-o", "ConnectTimeout=3",
                     "-o", "ConnectionAttempts=1", "-o", "ClearAllForwardings=yes",
                     "root@" + host]

    def run(self, argv, *, max_bytes, timeout):
        return bounded_process(self.argv + [shlex.join(argv)], max_bytes=max_bytes, timeout=timeout)


def reader_spec(path, digest):
    require(type(path) is str and len(path) <= 192 and
            re.fullmatch(r"/tmp/[A-Za-z0-9_./-]+", path) and
            str(PurePosixPath(path)) == path and ".." not in PurePosixPath(path).parts,
            "Reader must have a canonical absolute /tmp path")
    require(type(digest) is str and re.fullmatch(r"[0-9a-f]{64}", digest), "Invalid reader SHA256")
    return {"path": path, "sha256": digest}


def parse_snapshot(raw, boot_id, tag):
    require(type(raw) is bytes and len(raw) <= 1290, "Invalid snapshot bytes")
    lines = raw.decode("ascii").splitlines(keepends=True)
    require(len(lines) == len(SNAPSHOT_PATHS) and
            all(line.endswith("\n") and len(line) <= 129 and "\r" not in line for line in lines),
            "Incomplete snapshot lines")
    require(lines[0] == lines[-2] == boot_id + "\n", "Boot changed during snapshot")
    require(lines[1] == lines[-1] == "live\n", "Logger module is not live")
    snapshot = dict(zip(PARAMETERS, lines[2:8]))
    snapshot.update(boot_id=lines[0], module_loaded=True)
    # Reuse the existing versioned snapshot parser before passing any address
    # to a reader. Full readback validation still happens after actual reads.
    physical, _, _ = RAM._snapshot(snapshot, boot_id, tag)
    return snapshot, physical


def write_new(path, data):
    with path.open("xb") as stream:
        stream.write(data)


def json_bytes(value):
    return (json.dumps(value, indent=2, sort_keys=True) + "\n").encode()


def collect(transport, output, *, expected_boot_id, expected_tag, cached_reader,
            uncached_reader, wall=time.time, monotonic=time.monotonic):
    """One observation, with all raw inputs saved; failed directories are retained.

    The transport must label simulated/replayed input as `kind=rehearsal`.
    This is a logger subrecord, not the full mute capture/launch workflow.
    """
    require(type(expected_boot_id) is str and re.fullmatch(
        r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", expected_boot_id), "Invalid boot ID")
    require(type(expected_tag) is str and re.fullmatch(r"[0-9a-f]{32}", expected_tag), "Invalid tag")
    readers = {"cached": reader_spec(**cached_reader), "uncached": reader_spec(**uncached_reader)}
    require(readers["cached"]["path"] != readers["uncached"]["path"], "Reader paths must differ")
    kind = transport.kind
    require(kind in ("captured", "rehearsal"), "Unspecified capture provenance")
    started_wall, started = wall(), monotonic()
    require(math.isfinite(started_wall) and started_wall >= 0 and math.isfinite(started), "Invalid clock")
    output = Path(output)
    output.mkdir(mode=0o700)  # Existing/partial directories are never reused.
    operations, files = [], {}

    def invoke(label, argv, limit):
        remaining = MAX_SECONDS - (monotonic() - started)
        require(remaining > 0, "Capture deadline expired")
        data = transport.run(argv, max_bytes=limit, timeout=min(10, remaining))
        require(type(data) is bytes and len(data) <= limit, "Invalid transport output")
        require(0 <= monotonic() - started < MAX_SECONDS, "Capture deadline expired")
        filename = label + ".bin"
        write_new(output / filename, data)
        record = {"path": filename, "bytes": len(data), "sha256": sha(data)}
        files[label] = record
        operations.append({"operation": label, "argv": argv, **record})
        return data

    def check_readers(phase):
        for kind, reader in readers.items():
            data = invoke("reader_" + kind + "_" + phase,
                          ["sha256sum", reader["path"]], 512)
            require(data == (reader["sha256"] + "  " + reader["path"] + "\n").encode(),
                    "Reader file hash mismatch: " + kind)

    try:
        check_readers("before")
        before_raw = invoke("snapshot_before", ["cat", *SNAPSHOT_PATHS], 1290)
        before, address = parse_snapshot(before_raw, expected_boot_id, expected_tag)
        cached = invoke("ram_cached", [readers["cached"]["path"], hex(address)], RAM.LENGTH)
        uncached = invoke("ram_uncached", [readers["uncached"]["path"], hex(address)], RAM.LENGTH)
        check_readers("after")
        after_raw = invoke("snapshot_after", ["cat", *SNAPSHOT_PATHS], 1290)
        after, _ = parse_snapshot(after_raw, expected_boot_id, expected_tag)
        receipt = RAM.validate_capture(before, after, expected_boot_id=expected_boot_id,
            expected_tag=expected_tag, cached_bytes=cached, uncached_bytes=uncached)
        finished, elapsed = wall(), monotonic() - started
        require(math.isfinite(finished) and 0 <= elapsed < MAX_SECONDS and
                started_wall <= finished <= int(started_wall) + MAX_SECONDS and
                abs(finished - started_wall - elapsed) <= 2,
                "Capture clock changed or deadline expired")
        report = {"schema": "mg186-ram-log-observation-v1", "kind": kind,
                  "boot_id": expected_boot_id, "tag": expected_tag,
                  "captured_at": int(started_wall), "finished_at": finished,
                  "expires_at": int(started_wall) + MAX_SECONDS,
                  "elapsed_seconds": elapsed, "ram_before": before, "ram_after": after,
                  "readers": readers, "files": files, "operations": operations,
                  "artifacts": {key: files[key] for key in ("ram_cached", "ram_uncached")},
                  "receipt": receipt, "launch_ready": False,
                  "layout_and_exclusive_lifetime_verified": False,
                  "physical_retention_verified": False,
                  "limits": ["Matching snapshots and file hashes do not establish exclusive lifetime",
                             "Reader pins require independent binary/behavior review",
                             "Validity interval is not an allocation lease or permission to launch",
                             "Memory/display inventory, USB identity and recovery integration remain separate"]}
        write_new(output / ".observation.pending", json_bytes(report))
        # Commit last: no fallible cleanup after publishing the complete record.
        # Keep the identical pending file as part of the retained evidence.
        os.link(output / ".observation.pending", output / "observation.json")
        return report
    except Exception as error:
        write_new(output / "failure.json", json_bytes({"status": "FAILED", "kind": kind,
                  "error": str(error), "operations": operations, "launch_ready": False}))
        raise


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "identity", "known-hosts", "boot-id", "tag", "cached-reader",
                 "cached-reader-sha256", "uncached-reader", "uncached-reader-sha256", "output"):
        parser.add_argument("--" + name, required=True)
    args = parser.parse_args(argv)
    transport = SSHReader(args.host, args.identity, args.known_hosts)
    report = collect(transport, args.output, expected_boot_id=args.boot_id, expected_tag=args.tag,
        cached_reader={"path": args.cached_reader, "digest": args.cached_reader_sha256},
        uncached_reader={"path": args.uncached_reader, "digest": args.uncached_reader_sha256})
    print(json.dumps({"output": str(Path(args.output).resolve()), "kind": report["kind"],
                      "cached_uncached_tag_match": True, "launch_ready": False}))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, TimeoutError, subprocess.SubprocessError) as error:
        sys.exit("Logger collection failed: " + str(error))
