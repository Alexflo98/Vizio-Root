#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""One bounded process/SSH stream to the keeper-holding read worker.

No upload, module load or launch. Optional reader bindings require the sealed
worker protocol: immutable private copies are verified before acknowledgement.
The caller still installs/reviews the worker itself; its path hash is not a lease.
A failed stream is poisoned permanently. Killing local SSH does not establish
remote termination; a surviving worker/child can continue to retain the keeper.
"""
import math
import os
from pathlib import Path
import selectors
import shlex
import struct
import subprocess
import time

import collect_ram_log as R

require = R.require
MAX_OUTPUT = 131072
MAX_ERROR = 4096
MAX_FRAME = 12 + MAX_OUTPUT + MAX_ERROR
ROLES = ("cached", "uncached", "metadata", "registers")
ROLE_OPTIONS = ("cached_reader", "uncached_reader", "metadata_reader", "register_reader")


def binding_spec(bindings):
    """Bind fixed roles, source labels and reviewed content pins canonically."""
    require(type(bindings) is dict and set(bindings) == set(ROLES), "Expected four reader roles")
    rows = []
    for role in ROLES:
        require(type(bindings[role]) is dict, "Invalid reader binding")
        spec = R.reader_spec(**bindings[role])
        rows.append((role, spec["path"], spec["sha256"]))
    require(len({row[1] for row in rows}) == 4, "Reader source labels must differ")
    raw = "profile=mg186-sealed-readers-v1\n" + "".join(
        role+"="+path+" "+pin+"\n" for role, path, pin in rows)
    return tuple(rows), R.sha(raw.encode("ascii"))


class HeldReader:
    """Read-command interface compatible with both existing collectors.

    Construction starts a process. Use as a context manager and keep it open
    through preparation; collection completion alone does not close the lease.
    Both local and remote deadlines run from startup and are never extended.
    """
    def __init__(self, argv, expected_run, *, rehearsal, monotonic=time.monotonic,
                 reader_bindings=None):
        import re
        require(type(expected_run) is str and re.fullmatch(r"[0-9a-f]{32}", expected_run),
                "Invalid held-session run")
        require(type(rehearsal) is bool, "Explicit transport provenance required")
        self._reader_records, self._reader_binding_sha256 = \
            binding_spec(reader_bindings) if reader_bindings is not None else (None, None)
        self._kind = "rehearsal" if rehearsal else "captured"
        self.monotonic = monotonic
        self.started = monotonic()
        require(math.isfinite(self.started), "Invalid session clock")
        self.deadline = self.started + R.MAX_SECONDS
        self.failed = False
        self.closed = False
        self.calls = 0
        self.run_id = expected_run
        self.stdout = bytearray()
        self.stderr = bytearray()
        self.eof = False
        self.proc = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.PIPE, bufsize=0)
        self.selector = selectors.DefaultSelector()
        try:
            for stream in (self.proc.stdin, self.proc.stdout, self.proc.stderr):
                os.set_blocking(stream.fileno(), False)
            self.selector.register(self.proc.stdout, selectors.EVENT_READ)
            self.selector.register(self.proc.stderr, selectors.EVENT_READ)
            prefix = "MG186-HELD-READ-REHEARSAL-1" if rehearsal else "MG186-HELD-READ-1"
            suffix = expected_run
            if self._reader_records is not None:
                prefix = "MG186-HELD-READ-SEALED-REHEARSAL-2" if rehearsal else "MG186-HELD-READ-SEALED-2"
                suffix += " " + self._reader_binding_sha256
            expected = (prefix + " " + suffix + "\n").encode("ascii")
            actual = bytearray()
            while len(actual) < len(expected) and not actual.endswith(b"\n"):
                actual.extend(self._read_exact(1, min(self.deadline, self.started+10)))
            require(actual == expected and not self.stdout, "Wrong worker handshake/run/provenance")
        except BaseException:
            self.failed = True
            self.close()
            raise

    @property
    def kind(self):
        return self._kind

    @property
    def reader_binding_sha256(self):
        return self._reader_binding_sha256

    @property
    def reader_bindings(self):
        return None if self._reader_records is None else {
            role: {"path": path, "sha256": pin} for role, path, pin in self._reader_records}

    @classmethod
    def ssh(cls, host, identity, known_hosts, *, worker, worker_sha256, expected_run,
            reader_bindings=None):
        """Start only an already installed pinned worker; no fallback/reconnect."""
        spec = R.reader_spec(worker, worker_sha256)
        connection = R.SSHReader(host, identity, known_hosts)
        argv = [arg for arg in connection.argv if arg != "-n"]  # This protocol needs stdin.
        # Values are validated and separately quoted. The equality includes the
        # filename as sha256sum prints it. This check is not an execution lease.
        path = spec["path"]
        digest_line = spec["sha256"] + "  " + path
        worker_args = [path, expected_run]
        extra = {}
        if reader_bindings is not None:
            records, _ = binding_spec(reader_bindings)
            for _, source, pin in records:
                worker_args.extend((source, pin))
            # Freeze caller-owned dictionaries before starting the process.
            extra["reader_bindings"] = {role: {"path": source, "digest": pin}
                                       for role, source, pin in records}
        remote = ('test "$(sha256sum ' + shlex.quote(path) + ')" = ' + shlex.quote(digest_line) +
                  ' && exec ' + shlex.join(worker_args))
        return cls(argv + [remote], expected_run, rehearsal=False, **extra)

    def _remaining(self, deadline):
        now = self.monotonic()
        require(math.isfinite(now) and self.started <= now < min(deadline, self.deadline),
                "Held session deadline expired or clock changed")
        return min(deadline, self.deadline) - now

    def _pump(self, deadline, pending=None):
        remaining = self._remaining(deadline)
        events = self.selector.select(remaining)
        if not events:
            raise TimeoutError("Held reader timed out")
        written = 0
        for key, mask in events:
            if key.fileobj is self.proc.stdin:
                require(pending is not None, "Unexpected writable stream")
                try:
                    written = os.write(self.proc.stdin.fileno(), pending)
                except BlockingIOError:
                    pass
                continue
            try:
                raw = os.read(key.fileobj.fileno(), 4096)
            except BlockingIOError:
                continue
            if not raw:
                self.selector.unregister(key.fileobj)
                if key.fileobj is self.proc.stdout:
                    self.eof = True
                continue
            target = self.stdout if key.fileobj is self.proc.stdout else self.stderr
            target.extend(raw)
            require(len(target) <= (MAX_FRAME if target is self.stdout else MAX_ERROR),
                    "Held worker stream overflow")
        require(not self.stderr, "Worker/SSH emitted unframed diagnostic output")
        return written

    def _read_exact(self, count, deadline):
        while len(self.stdout) < count:
            require(not self.eof, "Held worker closed the stream")
            self._pump(deadline)
        data = bytes(self.stdout[:count])
        del self.stdout[:count]
        return data

    def _exchange(self, body, limit, timeout):
        require(not self.closed and not self.failed and not self.eof, "Held reader is closed or poisoned")
        require(not self.stdout, "Unsolicited worker output")
        require(type(timeout) in (int, float) and math.isfinite(timeout) and 0 < timeout <= 10,
                "Invalid request timeout")
        deadline = min(self.deadline, self.monotonic()+timeout)
        self._remaining(deadline)
        millis = min(10000, int(self._remaining(deadline)*1000))
        require(millis > 0, "Insufficient request deadline")
        packet = struct.pack("!III", len(body), limit, millis) + body
        view = memoryview(packet)
        self.selector.register(self.proc.stdin, selectors.EVENT_WRITE)
        try:
            while view:
                written = self._pump(deadline, view)
                require(not self.eof, "Worker closed while sending request")
                view = view[written:]
        finally:
            self.selector.unregister(self.proc.stdin)
        status, output_bytes, error_bytes = struct.unpack("!III", self._read_exact(12, deadline))
        require(output_bytes <= limit and error_bytes <= MAX_ERROR, "Worker response exceeds requested limit")
        payload = self._read_exact(output_bytes+error_bytes, deadline)
        require(not self.stdout, "Unexpected trailing worker output")
        require(status == 0 and error_bytes == 0, "Held worker command failed (status %d)" % status)
        self._remaining(deadline)
        return payload

    def run(self, argv, *, max_bytes, timeout):
        try:
            require(type(argv) in (list, tuple) and 1 <= len(argv) <= 20, "Invalid argv count")
            require(all(type(arg) is str and arg and "\0" not in arg for arg in argv), "Invalid argv value")
            body = b"".join(arg.encode("ascii")+b"\0" for arg in argv)
            require(len(body) <= 8192, "Command frame too large")
            require(type(max_bytes) is int and 0 <= max_bytes <= MAX_OUTPUT, "Invalid output bound")
            require(self.calls < 54, "Command budget exhausted")
            self.calls += 1
            return self._exchange(body, max_bytes, timeout)
        except BaseException:
            self.failed = True
            self.close()
            raise

    def heartbeat(self, timeout=1):
        """Acknowledge a still-open worker; never renew either deadline."""
        try:
            require(self._exchange(b"", 0, timeout) == b"", "Nonempty heartbeat")
        except BaseException:
            self.failed = True
            self.close()
            raise

    def capture(self, output, **options):
        """Collect this run and confirm the worker still answers afterward.

        A failed final heartbeat can leave a valid acquisition on disk, but
        the held session is failed and must never be used for preparation.
        The context manager deliberately remains open after success.
        """
        import capture_mute
        try:
            require(options.get("expected_run") == self.run_id, "Capture and keeper run differ")
            if self._reader_records is not None:
                records, digest = binding_spec({role: options.get(option)
                                               for role, option in zip(ROLES, ROLE_OPTIONS)})
                require(records == self._reader_records and digest == self._reader_binding_sha256,
                        "Capture readers differ from the sealed copies")
            self.heartbeat()
            result = capture_mute.collect(self, output, **options)
            self.heartbeat()
            return result
        except BaseException:
            self.failed = True
            self.close()
            raise

    def close(self):
        if self.closed:
            return
        self.closed = True
        self.selector.close()
        # EOF is the normal remote close request. Reap the local process after
        # a short bounded grace; remote exit is deliberately not inferred.
        self.proc.stdin.close()
        try:
            self.proc.wait(timeout=0.5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=2)
        finally:
            self.proc.stdout.close()
            self.proc.stderr.close()

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()
