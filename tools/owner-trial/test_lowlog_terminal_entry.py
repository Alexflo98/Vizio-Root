"""Compile actual generated guard/call/cleanup slices with focused host mocks."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from generate_lowlog_loader import generate

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / "owner-handoff/owner_handoff.c"


def injected_host_header():
    text = generate(SOURCE.read_bytes()).decode()
    symbols = text[text.index("\t/* The checked terminal route requires"):
                   text.index('\tpr_info("owner_handoff: soft_restart=%pK')]
    guard = text[text.index("static noinline int park_secondaries(void)"):
                 text.index("\nstatic int __init handoff_init(void)")]
    tail = text[text.index("\t/* Precommit errors remain normal loader-owned"):
                text.index("\nstatic void __exit handoff_exit")]
    return ("static int resolve_generated_cpu_symbols(void)\n{\n" + symbols +
            "\nreturn 0;\n}\n" + guard + "\nstatic int run_generated_entry(void)\n{\n" +
            "int ret=0; struct page *pg=(struct page *)2; unsigned int order=9;\n" +
            "void *img=(void *)3; u32 shim_phys=0x12340000;\n" +
            "if (!img) goto free_img; /* Earlier generated init also targets this label. */\n" + tail)


class TerminalEntryTests(unittest.TestCase):
    def test_actual_generated_c_sanitized_and_optimized(self):
        compiler = shutil.which(os.environ.get("CC", "clang"))
        self.assertIsNotNone(compiler, "Host C compiler required")
        with tempfile.TemporaryDirectory(prefix="mg186-terminal-host-") as directory:
            path = Path(directory)
            header = injected_host_header().encode()
            (path / "generated_terminal_guard.h").write_bytes(header)
            for mode, flags in (
                ("sanitized", ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]),
                ("optimized", ["-O2", "-DNDEBUG"]),
            ):
                with self.subTest(mode=mode):
                    binary = path / mode
                    command = [compiler, "-std=gnu99", "-Wall", "-Wextra", "-Werror", *flags,
                               "-I", str(path), str(HERE / "test_lowlog_terminal_entry.c"), "-o", str(binary)]
                    compiled = subprocess.run(command, capture_output=True, text=True, timeout=30)
                    self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
                    result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("PASS generated terminal C: 35 cases /", result.stdout)
                    print(mode + ": " + result.stdout.strip(), flush=True)
            print("injected C SHA256 " + hashlib.sha256(header).hexdigest(), flush=True)


if __name__ == "__main__":
    unittest.main()
