#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile actual metadata reader source through an explicit host syscall model.

No real /dev/kmem path, memory read, TV, SSH or VM is executed. The production
source is included in the harness with open/pread/close/write replaced by mocks.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("sanitize", "optimized"), default="sanitize")
    parser.add_argument("--output", type=Path, help="Optional new JSON result; never overwritten")
    args = parser.parse_args()
    if args.output and (args.output.exists() or args.output.is_symlink()):
        parser.error("Output already exists")
    here = Path(__file__).resolve().parent
    source, harness = here / "read_kmeta.c", here / "test_read_kmeta.c"
    compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
    if not compiler:
        parser.error("A C compiler is required")
    common = ["-std=c99", "-Wall", "-Wextra", "-Werror"]
    flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"] \
        if args.mode == "sanitize" else ["-O2"]
    with tempfile.TemporaryDirectory(prefix="kmeta-syscall-test-") as temp:
        binary = Path(temp) / "test-read-kmeta"
        command = [compiler, *common, *flags, str(harness), "-o", str(binary)]
        build = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if build.returncode:
            raise RuntimeError(build.stdout + build.stderr)
        run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=15,
                             env=dict(os.environ, ASAN_OPTIONS="abort_on_error=1",
                                      UBSAN_OPTIONS="halt_on_error=1"))
        if run.returncode or run.stderr:
            raise RuntimeError(repr((run.returncode, run.stdout, run.stderr)))
    print(run.stdout, end="")
    result = {"schema": "mg186-kmeta-syscall-model-tests-v1", "result": "PASS",
              "mode": args.mode, "compiler": compiler, "flags": common + flags,
              "compiler_version": subprocess.run([compiler, "--version"], check=True,
                  capture_output=True, text=True, timeout=10).stdout.strip(),
              "stdout": run.stdout,
              "sources": {p.name: {"bytes": p.stat().st_size,
                          "sha256": hashlib.sha256(p.read_bytes()).hexdigest()}
                          for p in (source, harness, Path(__file__))},
              "modeled_services": ["open", "single pread", "close", "write"],
              "limits": ["All production IO syscalls replaced by explicit mocks",
                         "No real device, kernel memory, hardware, SSH or VM access",
                         "No proof of running stock kernel access behavior or cache coherency"]}
    if args.output:
        with args.output.open("x") as stream:
            json.dump(result, stream, indent=2, sort_keys=True)
            stream.write("\n")


if __name__ == "__main__":
    main()
