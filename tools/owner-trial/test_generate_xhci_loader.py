"""Explicit xHCI generation policy and preservation; no generated C execution."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from generate_lowlog_loader import generate

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / 'owner-handoff/owner_handoff.c'
DEFAULT_SHA = 'a5920d35438bb8991d7ab43b9f554486f99047ab88a263a66678aed0fb55f4f9'
INTEGRATED_SHA = 'bec95bfd56191f85c92ac2e7dab491903163f1da17cafff3154b1862354574e9'


class XhciGenerationTests(unittest.TestCase):
    def test_default_stays_byte_identical(self):
        self.assertEqual(hashlib.sha256(generate(SOURCE.read_bytes())).hexdigest(), DEFAULT_SHA)

    def test_explicit_fixture_matches_compiled_source(self):
        before = SOURCE.read_bytes()
        out = generate(before, xhci_halt=True, xhci_budget_ns=20000000,
                       xhci_max_polls=1000000)
        self.assertEqual(hashlib.sha256(out).hexdigest(), INTEGRATED_SHA)
        self.assertEqual(SOURCE.read_bytes(), before)

    def test_explicit_limits_and_rejections(self):
        base = SOURCE.read_bytes()
        for budget, polls in ((1, 1), (100000000, 1000000)):
            with self.subTest(budget=budget, polls=polls):
                out = generate(base, xhci_halt=True, xhci_budget_ns=budget,
                               xhci_max_polls=polls)
                self.assertIn(('OWNER_LOWLOG_XHCI_BUDGET_NS %dull' % budget).encode(), out)
                self.assertIn(('OWNER_LOWLOG_XHCI_MAX_POLLS %du' % polls).encode(), out)
        for budget, polls in ((None, 1), (1, None), (0, 1), (-1, 1),
                              (100000001, 1), (1, 0), (1, -1), (1, 1000001),
                              (True, 1), (1, True), (1.0, 1)):
            with self.subTest(budget=budget, polls=polls), self.assertRaises(ValueError):
                generate(base, xhci_halt=True, xhci_budget_ns=budget, xhci_max_polls=polls)

    def test_policy_arguments_do_not_implicitly_enable_mode(self):
        for options in ({'xhci_budget_ns': 1}, {'xhci_max_polls': 1},
                        {'xhci_budget_ns': 1, 'xhci_max_polls': 1}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                generate(SOURCE.read_bytes(), **options)

    def test_cli_bad_policy_has_no_output_and_valid_output_is_exclusive(self):
        with tempfile.TemporaryDirectory(prefix='mg186-xhci-generation-') as folder:
            target = Path(folder) / 'generated.c'
            command = [sys.executable, '-B', *(['-O'] if sys.flags.optimize else []),
                       str(HERE / 'generate_lowlog_loader.py'), '--source', str(SOURCE),
                       '--output', str(target), '--xhci-halt']
            bad = subprocess.run(command, capture_output=True, timeout=5)
            self.assertNotEqual(bad.returncode, 0)
            self.assertFalse(target.exists())
            command += ['--xhci-budget-ns', '20000000', '--xhci-max-polls', '1000000']
            good = subprocess.run(command, capture_output=True, timeout=5)
            self.assertEqual(good.returncode, 0, good.stderr)
            original = target.read_bytes()
            self.assertEqual(hashlib.sha256(original).hexdigest(), INTEGRATED_SHA)
            again = subprocess.run(command, capture_output=True, timeout=5)
            self.assertNotEqual(again.returncode, 0)
            self.assertEqual(target.read_bytes(), original)


if __name__ == '__main__':
    unittest.main()
