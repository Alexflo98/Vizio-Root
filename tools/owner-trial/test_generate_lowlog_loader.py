"""Check pinned-source generation and bounded, exclusive file handling."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from generate_lowlog_loader import BASE_SHA256, generate

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / "owner-handoff/owner_handoff.c"


class GeneratorTests(unittest.TestCase):
    def run_cli(self, source, output):
        optimized = ["-O"] if sys.flags.optimize else []
        return subprocess.run([sys.executable, "-B", *optimized, str(HERE / "generate_lowlog_loader.py"),
                               "--source", str(source), "--output", str(output)],
                              capture_output=True, timeout=5)

    def test_generated_scope_and_input_preservation(self):
        before = SOURCE.read_bytes()
        self.assertEqual(hashlib.sha256(before).hexdigest(), BASE_SHA256)
        result = generate(before).decode()
        self.assertEqual(SOURCE.read_bytes(), before)
        self.assertEqual(result.count("alloc_pages(GFP_KERNEL, order)"), 1)
        self.assertEqual(result.count("order = OWNER_LOWLOG_STAGE_ORDER;"), 1)
        self.assertLess(result.index("if (owner_lowlog_stage(stage_phys"),
                        result.index("memcpy(stage, img, img_len)"))
        self.assertLess(result.index("if (owner_lowlog_image(img_len"),
                        result.index("pg = alloc_pages"))
        self.assertIn("goto free_pages;", result[result.index("if (owner_lowlog_stage"):])

    def test_wrong_base_rejected(self):
        for data in (b"", SOURCE.read_bytes() + b"\n", SOURCE.read_bytes()[:-1]):
            with self.assertRaises(ValueError):
                generate(data)

    def test_terminal_guard_has_no_fallback_or_return_cleanup(self):
        result = generate(SOURCE.read_bytes()).decode()
        self.assertNotIn("p_cpu_down", result)
        self.assertNotIn('kallsyms_lookup_name("cpu_down")', result)
        self.assertNotIn("enable_nonboot_cpus(", result.replace("disable_nonboot_cpus", ""))
        self.assertIn('kallsyms_lookup_name("pm_mutex")', result)
        self.assertIn("static noinline int park_secondaries(void)", result)
        tail = result[result.index("\t/* Precommit errors remain normal loader-owned"):
                      result.index("\nfree_pages:\n")]
        after_success = tail[tail.index("\tif (trace_reset)"):]
        self.assertNotIn("pr_", after_success)
        self.assertNotIn("trace_checkpoint", after_success)
        self.assertNotIn("enable", after_success)
        self.assertNotIn("restore_abort_tables", after_success)
        self.assertIn("do_handoff_jump(shim_phys);\n\towner_lowlog_terminal_park();", after_success)

    def test_return_park_is_fixed_data_free_arm_assembly(self):
        result = generate(SOURCE.read_bytes()).decode()
        park = result[result.index('"owner_lowlog_terminal_park:\\n"'):
                      result.index('".size owner_lowlog_terminal_park')]
        self.assertEqual(park, '"owner_lowlog_terminal_park:\\n"\n"cpsid if\\n"\n"1: b 1b\\n"\n')

    def test_cli_exact_output_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "owner_handoff_lowlog.c"
            run = self.run_cli(SOURCE, output)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(output.read_bytes(), generate(SOURCE.read_bytes()))
            original = output.read_bytes()
            self.assertNotEqual(self.run_cli(SOURCE, output).returncode, 0)
            self.assertEqual(output.read_bytes(), original)

    def test_nonregular_symlink_and_oversized_inputs_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            (base / "link").symlink_to(SOURCE)
            os.mkfifo(base / "fifo")
            (base / "large").write_bytes(b"x" * 65537)
            for name in ("link", "fifo", "large", "."):
                output = base / "output"
                with self.subTest(name=name):
                    self.assertNotEqual(self.run_cli(base / name, output).returncode, 0)
                    self.assertFalse(output.exists())

    def test_output_symlink_preserves_target(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            target = base / "target"
            target.write_bytes(b"preserve me")
            output = base / "output"
            output.symlink_to(target)
            self.assertNotEqual(self.run_cli(SOURCE, output).returncode, 0)
            self.assertEqual(target.read_bytes(), b"preserve me")


if __name__ == "__main__":
    unittest.main()
