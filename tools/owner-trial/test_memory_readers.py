#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Test actual RAM/register reader sources with explicit host syscall mocks.

No production device branch is executed: open/mmap/munmap/close/write are
replaced in each harness. Both fixed RAM modes are compiled and checked.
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
    parser.add_argument("--output", type=Path, help="Optional new JSON evidence file; never overwritten")
    args = parser.parse_args()
    if args.output and (args.output.exists() or args.output.is_symlink()):
        parser.error("Output already exists")
    here = Path(__file__).resolve().parent
    compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
    if not compiler:
        parser.error("A C compiler is required")
    common = ["-std=c99", "-Wall", "-Wextra", "-Werror"]
    flags = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"] \
        if args.mode == "sanitize" else ["-O2"]
    variants = [("ram-cached", "test_read_ram.c", ["-DOWNER_READ_RAM_UNCACHED=0"]),
                ("ram-uncached", "test_read_ram.c", ["-DOWNER_READ_RAM_UNCACHED=1"]),
                ("registers", "test_read_registers.c", [])]
    results = []
    with tempfile.TemporaryDirectory(prefix="memory-readers-host-test-") as temp:
        for name, harness, defines in variants:
            binary = Path(temp) / name
            command = [compiler, *common, *flags, *defines, str(here / harness), "-o", str(binary)]
            build = subprocess.run(command, capture_output=True, text=True, timeout=30)
            if build.returncode:
                raise RuntimeError(build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=15,
                                 env=dict(os.environ, ASAN_OPTIONS="abort_on_error=1",
                                          UBSAN_OPTIONS="halt_on_error=1"))
            if run.returncode or run.stderr:
                raise RuntimeError(repr((name, run.returncode, run.stdout, run.stderr)))
            print(run.stdout, end="")
            results.append({"variant": name, "defines": defines, "stdout": run.stdout})
    sources = [here / name for name in ("read_ram.c", "read_registers.c", "test_read_ram.c",
                                        "test_read_registers.c", "test_memory_readers.py")]
    result = {"schema": "mg186-memory-readers-syscall-model-tests-v1", "result": "PASS",
              "mode": args.mode, "compiler": compiler, "flags": common + flags,
              "compiler_version": subprocess.run([compiler, "--version"], check=True,
                  capture_output=True, text=True, timeout=10).stdout.strip(),
              "variants": results,
              "sources": {p.name: {"bytes": p.stat().st_size,
                          "sha256": hashlib.sha256(p.read_bytes()).hexdigest()} for p in sources},
              "modeled_services": ["open", "mmap", "munmap", "close", "write"],
              "limits": ["Production IO syscalls replaced by explicit host mocks",
                         "No actual device, kernel memory, hardware, SSH or VM access",
                         "No proof of stock mapping attributes, cache coherency or MMIO safety"]}
    if args.output:
        with args.output.open("x") as stream:
            json.dump(result, stream, indent=2, sort_keys=True)
            stream.write("\n")


if __name__ == "__main__":
    main()
