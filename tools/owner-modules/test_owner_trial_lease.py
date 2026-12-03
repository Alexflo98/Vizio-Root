#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile the real module keeper source with an explicit host-only kernel shim.

No TV, kernel module, device mapping or VM is used. Temporary empty Linux
headers select the API models in test_owner_trial_lease.c; production source is
included unchanged. These tests establish control flow, not kernel behavior.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("sanitize", "optimized"), default="sanitize")
    parser.add_argument("--output", type=Path, help="Optional new JSON result file; never overwritten")
    args = parser.parse_args()
    if args.output and (args.output.exists() or args.output.is_symlink()):
        parser.error("Output already exists")
    here = Path(__file__).resolve().parent
    source = here / "owner_trial_lease.c"
    harness = here / "test_owner_trial_lease.c"
    compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
    if not compiler:
        parser.error("A C compiler is required")
    common = ["-std=gnu11", "-Wall", "-Wextra", "-Werror"]
    flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"] \
        if args.mode == "sanitize" else ["-O2"]
    headers = re.findall(r"^#include\s+<([^>]+)>", source.read_text(), re.MULTILINE)
    if not headers or any(not name.startswith(("linux/", "asm/")) or ".." in name for name in headers):
        raise RuntimeError("Unexpected production include boundary")
    with tempfile.TemporaryDirectory(prefix="trial-lease-host-test-") as temp:
        temp = Path(temp)
        for name in headers:
            header = temp / name
            header.parent.mkdir(parents=True, exist_ok=True)
            header.write_text("/* Host fixture supplies the explicit API model. */\n")
        binary = temp / "test-owner-trial-lease"
        command = [compiler, *common, *flags, "-I", str(temp), str(harness), "-o", str(binary)]
        build = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if build.returncode:
            raise RuntimeError(build.stdout + build.stderr)
        run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=15,
                             env=dict(os.environ, ASAN_OPTIONS="abort_on_error=1",
                                      UBSAN_OPTIONS="halt_on_error=1"))
        if run.returncode or run.stderr:
            raise RuntimeError(repr((run.returncode, run.stdout, run.stderr)))
    print(run.stdout, end="")
    result = {"schema": "mg186-trial-lease-host-shim-tests-v1", "result": "PASS",
              "mode": args.mode, "compiler": compiler, "flags": common + flags,
              "compiler_version": subprocess.run([compiler, "--version"],
                  check=True, capture_output=True, text=True, timeout=10).stdout.strip(),
              "stdout": run.stdout,
              "sources": {p.name: {"bytes": p.stat().st_size,
                          "sha256": hashlib.sha256(p.read_bytes()).hexdigest()}
                          for p in (source, harness, Path(__file__))},
              "modeled_services": ["module list and mutex", "module references and normal unload",
                                   "misc registration and VFS owner references", "read-buffer helper"],
              "limits": ["No real kernel module loader, misc/VFS execution or device FD",
                         "No physical retention, handoff, DMA exclusion or deployed module proof"]}
    if args.output:
        with args.output.open("x") as stream:
            json.dump(result, stream, indent=2, sort_keys=True)
            stream.write("\n")


if __name__ == "__main__":
    main()
