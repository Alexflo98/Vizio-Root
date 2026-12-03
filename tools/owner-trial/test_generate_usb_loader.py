"""Focused source-generation checks only; no generated C/hardware execution."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from generate_lowlog_loader import generate

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCE = ROOT / 'tools/owner-handoff/owner_handoff.c'
DEFAULT_SHA = 'a5920d35438bb8991d7ab43b9f554486f99047ab88a263a66678aed0fb55f4f9'
XHCI_SHA = 'bec95bfd56191f85c92ac2e7dab491903163f1da17cafff3154b1862354574e9'
JOINED_SHA = '76d6b1c46be85bd6a9dd7108922f70a62ccc43ad9fb4343bee4ca4e93aa057dd'
POLICY = dict(usb_stop=True, usb_budget_ns=25000000,
              xhci_max_polls=1000000, musb_max_polls=128)


def joined(**changes):
    policy = dict(POLICY)
    policy.update(changes)
    return generate(SOURCE.read_bytes(), **policy).decode()


def ordered(test, text, terms):
    positions = [text.index(term) for term in terms]
    test.assertEqual(positions, sorted(positions))
    test.assertEqual(len(set(positions)), len(positions))


class JoinedGenerationTests(unittest.TestCase):
    def test_01_preserve_both_previous_modes(self):
        before = SOURCE.read_bytes()
        self.assertEqual(hashlib.sha256(generate(before)).hexdigest(), DEFAULT_SHA)
        self.assertEqual(hashlib.sha256(generate(before, xhci_halt=True,
            xhci_budget_ns=20000000, xhci_max_polls=1000000)).hexdigest(), XHCI_SHA)
        self.assertEqual(SOURCE.read_bytes(), before)

    def test_02_explicit_joined_policy(self):
        text = joined()
        self.assertEqual(hashlib.sha256(text.encode()).hexdigest(), JOINED_SHA)
        self.assertIn('#define OWNER_LOWLOG_USB_BUDGET_NS 25000000ull', text)
        self.assertIn('#define OWNER_LOWLOG_XHCI_MAX_POLLS 1000000u', text)
        self.assertIn('#define OWNER_LOWLOG_MUSB_MAX_POLLS 128u', text)
        self.assertNotIn('OWNER_LOWLOG_XHCI_BUDGET_NS', text)
        for budget, xhci, musb in ((1, 1, 1), (100000000, 1000000, 128)):
            self.assertIn('OWNER_LOWLOG_USB_BUDGET_NS', joined(
                usb_budget_ns=budget, xhci_max_polls=xhci, musb_max_polls=musb))

    def test_03_bad_missing_and_irrelevant_policy(self):
        bad = [dict(usb_stop=1), dict(xhci_halt=True), dict(xhci_budget_ns=1)]
        for key, maximum in [('usb_budget_ns', 100000000), ('xhci_max_polls', 1000000),
                             ('musb_max_polls', 128)]:
            bad += [{key: value} for value in (None, 0, -1, maximum + 1, True, 1.0)]
        for changes in bad:
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                joined(**changes)
        for kwargs in (dict(usb_budget_ns=1), dict(musb_max_polls=1),
                       dict(xhci_halt=True, xhci_budget_ns=1,
                            xhci_max_polls=1, musb_max_polls=1)):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                generate(SOURCE.read_bytes(), **kwargs)

    def test_04_preparation_order_and_fresh_shared_clock(self):
        text = joined()
        guard = text[text.index('static noinline int park_secondaries(void)'):]
        guard = guard[:guard.index('static int __init handoff_init(void)')]
        ordered(self, guard, ['mutex_trylock(p_pm_mutex)', 'set_cpus_allowed_ptr(',
            'owner_xhci_binding_prepare_stock(', 'owner_usb_binding_prepare_stock(',
            'owner_terminal_clock_prepare_stock(', 'owner_xhci_io_prepare_stock(',
            'owner_musb_io_prepare_stock(', 'ret = p_disable_nonboot_cpus();'])
        self.assertIn('owner_usb_binding_prepare_stock(&lowlog_musb_binding, 2)', guard)
        for function in ('owner_terminal_clock_prepare_stock', 'owner_xhci_io_prepare_stock',
                         'owner_musb_io_prepare_stock'):
            self.assertEqual(text.count(function + '('), 1)
        self.assertNotIn('owner_terminal_clock_now_ns(', guard)

    def test_05_reverse_independent_cleanup_and_one_pin(self):
        text = joined()
        cleanup = text[text.index('static int lowlog_usb_cleanup_precommit(void)'):]
        cleanup = cleanup[:cleanup.index('static pgd_t *reset_pgd;')]
        ordered(self, cleanup, ['owner_usb_binding_release_preterminal_stock(',
            'owner_xhci_binding_release_preterminal_stock(', '__module_get(THIS_MODULE)'])
        self.assertEqual(cleanup.count('__module_get(THIS_MODULE)'), 1)
        for phase in ('FRESH', 'FAILED', 'RELEASED'):
            self.assertIn('OWNER_USB_BINDING_' + phase, cleanup)
            self.assertIn('OWNER_XHCI_BINDING_' + phase, cleanup)
        self.assertEqual(cleanup.count('return OWNER_LOWLOG_RETAINED_FAILURE;'), 1)
        self.assertNotIn('owner_lowlog_terminal_park()', cleanup)
        self.assertNotIn('return', cleanup[:cleanup.index('owner_xhci_binding_release_preterminal_stock(')])
        self.assertIn('lowlog_musb_binding.static_handle.bytes', text)
        self.assertIn('lowlog_musb_binding.binding.devices[id].locked', text)

    def test_06_unwind_sentinel_and_pm_order(self):
        text = joined()
        unwind = text[text.index('unlock_pm:'):]
        unwind = unwind[:unwind.index('static int __init handoff_init(void)')]
        ordered(self, unwind, ['if (ret > 0)', 'ret = -EIO;',
            'lowlog_usb_cleanup_precommit()', 'ret = OWNER_LOWLOG_RETAINED_FAILURE;',
            'mutex_unlock(p_pm_mutex)', 'return ret;'])
        self.assertIn('if (ret == OWNER_LOWLOG_RETAINED_FAILURE)\n\t\treturn 0;', text)
        ordered(self, text, ['arch_local_irq_restore(saved_flags);',
                            'preempt_enable();', 'unlock_pm:'])

    def test_07_terminal_both_retains_before_shared_epoch(self):
        text = joined()
        terminal = text[text.index('\tif (owner_xhci_binding_retain_for_terminal_stock('):]
        terminal = terminal[:terminal.index('\tdo_handoff_jump(shim_phys);')]
        ordered(self, terminal, ['owner_xhci_binding_retain_for_terminal_stock(',
            'owner_usb_binding_retain_for_terminal_stock(', 'owner_terminal_clock_now_ns(',
            'deadline = now + OWNER_LOWLOG_USB_BUDGET_NS;',
            'owner_xhci_io_halt_terminal_once(', 'owner_musb_stop_terminal_once('])
        self.assertEqual(terminal.count('owner_terminal_clock_now_ns('), 1)
        self.assertIn('now > ~0ull - OWNER_LOWLOG_USB_BUDGET_NS', terminal)
        self.assertIn('OWNER_LOWLOG_XHCI_MAX_POLLS, deadline, &lowlog_xhci_report', terminal)
        self.assertIn('OWNER_LOWLOG_MUSB_MAX_POLLS, deadline, &lowlog_musb_report', terminal)
        for forbidden in ('release_preterminal', 'mutex_unlock(', 'free_pages(',
                          'vfree(', 'pr_err(', 'preempt_enable(', 'arch_local_irq_restore('):
            self.assertNotIn(forbidden, terminal)

    def test_08_empty_is_explicit_and_errors_park(self):
        text = joined()
        self.assertIn('if (musb_result != OWNER_MUSB_IO_OK && musb_result != OWNER_MUSB_IO_EMPTY)\n'
                      '\t\t\towner_lowlog_terminal_park();', text)
        self.assertIn('EMPTY retains an observation-only report with sequence_ran0', text)
        self.assertIn('\tdo_handoff_jump(shim_phys);\n\towner_lowlog_terminal_park();', text)
        main = text[text.index('static int __init handoff_init(void)'):]
        ordered(self, main, ['if (!arm)', 'ret = park_secondaries();',
                            'hook_abort_tables();', 'owner_xhci_binding_retain_for_terminal_stock('])

    def test_09_source_pin_and_closed_insertion_points(self):
        bad = bytearray(SOURCE.read_bytes()); bad[-1] ^= 1
        with self.assertRaises(ValueError):
            generate(bad, **POLICY)
        text = joined()
        for name in ('lowlog_clock', 'lowlog_musb_binding', 'lowlog_musb_io', 'lowlog_musb_report'):
            self.assertEqual(text.count(' ' + name + ';'), 1)

    def test_10_cli_exclusive_output_and_invalid_no_output(self):
        with tempfile.TemporaryDirectory(prefix='mg186-joined-usb-generator-') as folder:
            output = Path(folder) / 'joined.c'
            command = [sys.executable, '-B', *(['-O'] if sys.flags.optimize else []),
                       str(HERE / 'generate_lowlog_loader.py'), '--source', str(SOURCE),
                       '--output', str(output), '--usb-stop']
            bad = subprocess.run(command, capture_output=True, timeout=5)
            self.assertNotEqual(bad.returncode, 0); self.assertFalse(output.exists())
            command += ['--usb-budget-ns', '25000000', '--xhci-max-polls', '1000000',
                        '--musb-max-polls', '128']
            good = subprocess.run(command, capture_output=True, timeout=5)
            self.assertEqual(good.returncode, 0, good.stderr)
            self.assertEqual(output.read_text(), joined())
            original = output.read_bytes()
            again = subprocess.run(command, capture_output=True, timeout=5)
            self.assertNotEqual(again.returncode, 0)
            self.assertEqual(output.read_bytes(), original)


if __name__ == '__main__':
    unittest.main(verbosity=2)
