#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic byte-only mute result checks; never opens any device or transport."""
import copy
import json
import struct
import unittest

import mute_result_log as M


RUN = "0123456789abcdef" * 2
USB_TRIAL = "fedcba9876543210" * 2


def success_events(run):
    """15 plain target messages; the final close message is RAM-only."""
    return [
        M.PID + f"BEGIN run={run}; bounded digital mute register diagnostic; watchdog remains armed",
        M.PID + "USB log setup rc=0 errno=0",
        M.DIAG + "BEGIN deadline_ns=5000000; digital observations only, valid bits required",
        M.DIAG + "CLAIM rc=0 generation=1",
        M.DIAG + "ASSERT rc=0 core_ran=1 writes=6 deadline=0 core_rc=0",
        M.DIAG + "PREFLIGHT valid=1f output=12340820 direction=12340820 input=12340000 mux205=10000000 mux211=80000000",
        M.DIAG + "AMP gpio=205 requested=0 phase=3 drive_rc=0 valid=f mismatched=0 route=0 direction=1 output=0 input=0",
        M.DIAG + "CODEC gpio=211 requested=1 phase=3 drive_rc=0 valid=f mismatched=0 route=0 direction=1 output=1 input=1",
        M.DIAG + "RELEASE rc=-16 retained=1",
        M.DIAG + "END assert_rc=0 release_rc=-16; digital checks only, electrical/acoustic mute and audio readiness unverified",
        M.PID + "init_module attempted=1 rc=0 errno=0",
        M.PID + "RESULT module_loaded=1; register/pad checks do not prove electrical/acoustic mute",
        M.PID + "USB snapshot rc=0 errno=0",
        M.PID + f"FINAL run={run} module_loaded=1",
        M.PID + "USB log close rc=0 errno=0",
    ]


def ram_from_text(text):
    data = text.encode("ascii") if isinstance(text, str) else text
    if not 0 < len(data) < M.RAM_TEXT_BYTES:
        raise ValueError("fixture RAM text size")
    return struct.pack("<4I", M.MAGIC, 2, len(data), 0) + data + bytes(M.RAM_TEXT_BYTES - len(data))


def kmsg(message, sequence, priority=None, flag="-"):
    if priority is None:
        priority = 14 if message.startswith(M.PID) else 6
    escaped = "".join(chr(c) if 32 <= c < 127 and c != 92 else f"\\x{c:02x}"
                      for c in message.encode("ascii"))
    return f"{priority},{sequence},{100000 + sequence},{flag};{escaped}\n".encode()


def fixture(run, usb_trial, events=None):
    """Build byte fixtures from 15 plain target messages (last is RAM-only)."""
    messages = success_events(run) if events is None else list(events)
    boot = "Booting synthetic fixture; path=\\tmp\t(no hardware)"
    ram = ram_from_text("[    0.000000] " + boot + "\n" + "".join(
        f"[    1.{index:06d}] {message}\n" for index, message in enumerate(messages)))
    usb = f"OWNER USB BOOT LOG\nrun={run}\nusb_trial={usb_trial}\n".encode()
    usb += kmsg(boot, 0)
    usb += b" SUBSYSTEM=fixture\n DEVICE=+fixture:0\n"
    usb += b"".join(kmsg(message, i + 1) for i, message in enumerate(messages[:-1]))
    return ram, usb


def failed_events(*, rc, core_ran, writes, deadline, core_rc, preflight=None,
                  amp=None, codec=None):
    events = success_events(RUN)
    events[4] = M.DIAG + f"ASSERT rc={rc} core_ran={core_ran} writes={writes} deadline={deadline} core_rc={core_rc}"
    if preflight is not None:
        events[5] = M.DIAG + "PREFLIGHT " + preflight
    if not core_ran:
        zero = "phase=0 drive_rc=0 valid=0 mismatched=0 route=0 direction=0 output=0 input=0"
        amp = codec = zero
    if amp is not None:
        events[6] = M.DIAG + "AMP gpio=205 requested=0 " + amp
    if codec is not None:
        events[7] = M.DIAG + "CODEC gpio=211 requested=1 " + codec
    release_rc = -16 if writes else 0
    events[8] = M.DIAG + f"RELEASE rc={release_rc} retained={int(bool(writes))}"
    events[9] = M.DIAG + f"END assert_rc={rc} release_rc={release_rc}; digital checks only, electrical/acoustic mute and audio readiness unverified"
    return events


class MuteLogTests(unittest.TestCase):
    def parse(self, events=None, *, ram=None, usb=None, uncached=None, **options):
        baseline_ram, baseline_usb = fixture(RUN, USB_TRIAL, events)
        ram = baseline_ram if ram is None else ram
        usb = baseline_usb if usb is None else usb
        options.setdefault("expected_run", RUN); options.setdefault("expected_usb_trial", USB_TRIAL)
        return M.parse_logs(ram, ram if uncached is None else uncached, usb, **options)

    def reject_event(self, index, old, new, events=None):
        events = success_events(RUN) if events is None else copy.deepcopy(events)
        self.assertIn(old, events[index]); events[index] = events[index].replace(old, new)
        with self.assertRaises(ValueError):
            self.parse(events)

    def test_success_is_digital_only_and_json_compatible(self):
        result = self.parse()
        self.assertIs(result["digital_checks_passed"], True)
        self.assertEqual(result["outcome"], "digital_checks_passed")
        self.assertEqual(result["target_events"], {"ram": 15, "usb": 14})
        self.assertEqual(result["assertion"]["writes"], 6)
        self.assertEqual(result["release"], {"rc": -16, "retained": 1})
        self.assertEqual(result["preflight"]["output"], 0x12340820)
        for name in ("electrical_mute_verified", "acoustic_mute_verified", "audio_ready",
                     "kernel_identity_cryptographically_verified"):
            self.assertIs(result[name], False)
        self.assertEqual(json.loads(json.dumps(result)), result)

    def test_plain_console_and_kmsg_continuation_flags(self):
        ram = ram_from_text("\n".join(success_events(RUN)) + "\n")
        _, usb = fixture(RUN, USB_TRIAL)
        usb = usb.replace(b",-;", b",+;")
        self.assertTrue(self.parse(ram=ram, usb=usb)["digital_checks_passed"])

    def test_observed_vendor_usb_ansi_reset_is_allowed_but_not_removed(self):
        ram, usb = fixture(RUN, USB_TRIAL)
        used = struct.unpack_from("<I", ram, 8)[0]
        vendor = "[usb_init][1218] ssusb_adb_flag = 0x0  ssusb_adb_port = 0xff\x1b[0m"
        extended = ram_from_text(ram[16:16 + used] + vendor.encode() + b"\n")
        self.assertTrue(self.parse(ram=extended, usb=usb + kmsg(vendor, 15))["digital_checks_passed"])
        for terminal_control in ("\x1b[31m", "\x1b[2J", "\x1b[0", "\x07"):
            with self.subTest(control=terminal_control), self.assertRaises(ValueError):
                self.parse(ram=ram_from_text(ram[16:16 + used] + terminal_control.encode() + b"\n"))
            with self.subTest(usb_control=terminal_control), self.assertRaises(ValueError):
                self.parse(usb=usb + kmsg(terminal_control, 15))
        self.reject_event(4, "ASSERT ", "\x1b[0mASSERT ")

    def test_reset_cannot_hide_extra_target_events_or_dictionary_injection(self):
        ram, usb = fixture(RUN, USB_TRIAL)
        used = struct.unpack_from("<I", ram, 8)[0]
        for hidden in ("owner-\x1b[0mmute-diag: ASSERT hidden",
                       "owner-mute-\x1b[0mdiag-init: BEGIN hidden"):
            with self.subTest(ram_hidden=hidden), self.assertRaises(ValueError):
                self.parse(ram=ram_from_text(ram[16:16 + used] + hidden.encode() + b"\n"))
            with self.subTest(usb_hidden=hidden), self.assertRaises(ValueError):
                self.parse(usb=usb + kmsg(hidden, 15, priority=6))
            encoded = hidden.encode().replace(b"\x1b", b"\\x1b")
            with self.subTest(dictionary_hidden=hidden), self.assertRaises(ValueError):
                self.parse(usb=usb.replace(b" SUBSYSTEM=fixture", b" " + encoded))

    def test_input_types_and_expected_id_formats(self):
        ram, usb = fixture(RUN, USB_TRIAL)
        for value in ("", "g" * 32, "A" * 32, RUN + "\n", 42, None):
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.parse(expected_run=value)
            with self.subTest(trial=value), self.assertRaises(ValueError):
                self.parse(expected_usb_trial=value)
        for values in ((bytearray(ram), ram, usb), (ram, ram, usb.decode())):
            with self.assertRaises(ValueError):
                M.parse_logs(*values, expected_run=RUN, expected_usb_trial=USB_TRIAL)

    def test_ram_length_and_cached_uncached_equality(self):
        ram, _ = fixture(RUN, USB_TRIAL)
        for bad in (ram[:-1], ram + b"\0", ram[:40] + b"x" + ram[41:]):
            with self.subTest(length=len(bad)), self.assertRaises(ValueError):
                self.parse(uncached=bad)

    def test_ram_header_and_tail(self):
        ram, _ = fixture(RUN, USB_TRIAL)
        for index, value in ((0, 0), (1, 0), (1, 1), (1, 3), (2, 0),
                             (2, M.RAM_TEXT_BYTES), (2, 0xffffffff), (3, 1)):
            bad = bytearray(ram); struct.pack_into("<I", bad, index * 4, value)
            with self.subTest(index=index, value=value), self.assertRaises(ValueError):
                self.parse(ram=bytes(bad))
        with self.assertRaises(ValueError):
            self.parse(ram=ram[:-1] + b"x")

    def test_ram_strict_text_and_incomplete_lines(self):
        for suffix in (b"\0\n", b"\r\n", b"\x80\n", b"\x1b\n", b"partial"):
            data = ("\n".join(success_events(RUN)) + "\n").encode() + suffix
            with self.subTest(suffix=suffix), self.assertRaises(ValueError):
                self.parse(ram=ram_from_text(data))

    def test_usb_exact_header_id_and_size_bound(self):
        _, usb = fixture(RUN, USB_TRIAL)
        for bad in (usb.replace(b"OWNER USB BOOT LOG", b"OWNER USB BOOT LOG "),
                    usb.replace(RUN.encode(), ("a" * 32).encode(), 1),
                    usb.replace(USB_TRIAL.encode(), ("a" * 32).encode(), 1),
                    usb + b"6,999,0,-;" + b"x" * M.USB_BODY_LIMIT + b"\n",
                    usb[:usb.index(b"6,0,")], usb[:-1]):
            with self.subTest(length=len(bad)), self.assertRaises(ValueError):
                self.parse(usb=bad)

    def test_usb_malformed_records_and_numeric_overflow(self):
        _, usb = fixture(RUN, USB_TRIAL)
        for old, new in ((b"6,0,100000,-;", b"6,0,100000,?;"),
                         (b"6,0,100000,-;", b"06,0,100000,-;"),
                         (b"6,0,100000,-;", b"4294967296,0,100000,-;"),
                         (b"6,0,100000,-;", b"6,18446744073709551616,100000,-;"),
                         (b"6,0,100000,-;", b"6,0,18446744073709551616,-;"),
                         (b"6,0,100000,-;", b"Booting "),
                         (b"\\x5c", b"\\tmp"), (b"\\x5c", b"\\x41"),
                         (b"\\x5c", b"\\x5C"), (b"\\x5c", b"\\x00")):
            with self.subTest(new=new), self.assertRaises(ValueError):
                self.parse(usb=usb.replace(old, new, 1))

    def test_usb_sequence_reorder_duplicate_and_missing(self):
        _, usb = fixture(RUN, USB_TRIAL)
        for old, new in ((b"14,1,", b"14,0,"), (b"14,1,", b"14,2,"),
                         (b"14,2,", b"14,1,")):
            with self.subTest(new=new), self.assertRaises(ValueError):
                self.parse(usb=usb.replace(old, new, 1))

    def test_usb_target_priority_and_dictionary_injection(self):
        _, usb = fixture(RUN, USB_TRIAL)
        for bad in (usb.replace(b"14,1,", b"6,1,"), usb.replace(b"6,3,", b"14,3,"),
                    usb.replace(b" SUBSYSTEM=fixture", b" owner-mute-diag: hidden"),
                    usb.replace(b"6,0,", b" orphan\n6,0,", 1)):
            with self.assertRaises(ValueError): self.parse(usb=bad)

    def test_usb_payload_cannot_embed_event_or_fake_console_prefix(self):
        _, usb = fixture(RUN, USB_TRIAL)
        for addition in (b"[    1.000000] ", b"prefix ", b"\\x0a"):
            with self.subTest(addition=addition), self.assertRaises(ValueError):
                self.parse(usb=usb.replace(b";owner-mute-diag-init: BEGIN", b";" + addition + b"owner-mute-diag-init: BEGIN"))

    def test_missing_extra_duplicate_and_reordered_targets(self):
        for i in range(15):
            events = success_events(RUN); del events[i]
            with self.subTest(missing=i), self.assertRaises(ValueError): self.parse(events)
        events = success_events(RUN); events.insert(4, events[3])
        with self.assertRaises(ValueError): self.parse(events)
        events = success_events(RUN); events[6], events[7] = events[7], events[6]
        with self.assertRaises(ValueError): self.parse(events)
        events = success_events(RUN); events.insert(10, M.DIAG + "unexpected extra status")
        with self.assertRaises(ValueError): self.parse(events)

    def test_ram_usb_difference_and_ram_only_close(self):
        ram, usb = fixture(RUN, USB_TRIAL)
        with self.assertRaises(ValueError): self.parse(usb=usb.replace(b"generation=1", b"generation=2"))
        with self.assertRaises(ValueError):
            self.parse(usb=usb + kmsg(success_events(RUN)[-1], 15))
        for old, new in (("rc=0 errno=0", "rc=-1 errno=5"), ("errno=0", "errno=9")):
            self.reject_event(14, old, new)

    def test_faults_anywhere_in_either_log(self):
        ram, usb = fixture(RUN, USB_TRIAL)
        used = struct.unpack_from("<I", ram, 8)[0]
        for fault in ("Kernel panic - not syncing: test", "Oops: 5", "BUG: test",
                      "Unable to handle kernel paging request", "Internal error: test",
                      "watchdog: BUG: soft lockup", "Kernel \x1b[0mpanic: test",
                      "B\x1b[0mUG: test", "Oo\x1b[0mps: 5"):
            with self.subTest(fault=fault), self.assertRaises(ValueError):
                self.parse(ram=ram_from_text(ram[16:16 + used] + fault.encode() + b"\n"))
            with self.subTest(usb_fault=fault), self.assertRaises(ValueError):
                self.parse(usb=usb + kmsg(fault, 15))

    def test_identity_deadline_and_fixed_diagnostic_parameters(self):
        for index, old, new in ((0, RUN, "a" * 32), (13, RUN, "a" * 32),
                               (2, "5000000", "5000001"), (6, "gpio=205", "gpio=211"),
                               (7, "requested=1", "requested=0")):
            self.reject_event(index, old, new)

    def test_pid1_and_claim_success_required(self):
        for index, old, new in ((1, "rc=0 errno=0", "rc=-1 errno=5"),
                               (12, "rc=0 errno=0", "rc=-1 errno=5"),
                               (3, "rc=0", "rc=-16"), (3, "generation=1", "generation=0"),
                               (10, "attempted=1", "attempted=0"), (10, "rc=0", "rc=-1"),
                               (10, "errno=0", "errno=5"), (11, "loaded=1", "loaded=0"),
                               (13, "loaded=1", "loaded=0")):
            self.reject_event(index, old, new)

    def test_all_report_number_forms_are_strict(self):
        for index, old, new in ((3, "generation=1", "generation=4294967296"),
                               (3, "generation=1", "generation=+1"),
                               (3, "generation=1", "generation=01"),
                               (4, "rc=0", "rc=-0"), (4, "core_ran=1", "core_ran=2"),
                               (4, "deadline=0", "deadline=2"), (4, "writes=6", "writes=7"),
                               (5, "valid=1f", "valid=1F"), (5, "valid=1f", "valid=01f"),
                               (5, "output=12340820", "output=1234082"),
                               (5, "output=12340820", "output=123408200")):
            self.reject_event(index, old, new)

    def test_preflight_every_gate_and_valid_bit(self):
        for old, new in (("valid=1f", "valid=f"), ("valid=1f", "valid=1e"),
                         ("direction=12340820", "direction=12340800"),
                         ("direction=12340820", "direction=12340020"),
                         ("mux205=10000000", "mux205=10008000"),
                         ("mux211=80000000", "mux211=80000040")):
            self.reject_event(5, old, new)

    def test_success_requires_every_pin_field(self):
        for index in (6, 7):
            for old, new in (("phase=3", "phase=2"), ("phase=3", "phase=4"),
                             ("drive_rc=0", "drive_rc=-2"), ("valid=f", "valid=7"),
                             ("valid=f", "valid=1f"), ("mismatched=0", "mismatched=1"),
                             ("route=0", "route=1"), ("route=0", "route=8"),
                             ("direction=1", "direction=0"), ("direction=1", "direction=2")):
                self.reject_event(index, old, new)
        self.reject_event(6, "output=0", "output=1"); self.reject_event(6, "input=0", "input=1")
        self.reject_event(7, "output=1", "output=0"); self.reject_event(7, "input=1", "input=0")

    def test_end_release_and_write_count_consistency(self):
        for index, old, new in ((4, "writes=6", "writes=5"), (4, "core_rc=0", "core_rc=-2"),
                               (8, "rc=-16", "rc=0"), (8, "retained=1", "retained=0"),
                               (9, "assert_rc=0", "assert_rc=-5"),
                               (9, "release_rc=-16", "release_rc=0")):
            self.reject_event(index, old, new)

    def test_coherent_preflight_refusal_is_not_mute(self):
        events = failed_events(rc=-1, core_ran=0, writes=0, deadline=0, core_rc=0,
            preflight="valid=1f output=12345678 direction=00000000 input=87654321 mux205=00000000 mux211=00000000")
        result = self.parse(events)
        self.assertIs(result["digital_checks_passed"], False)
        self.assertIs(result["module_loaded"], True)
        self.assertEqual(result["outcome"], "preflight_refused")
        self.assertEqual(result["release"], {"rc": 0, "retained": 0})

    def test_partial_preflight_deadline_accepts_failed_read_value(self):
        keys = ("output", "direction", "input", "mux205", "mux211")
        for count in range(5):
            values = [0x12345678] * (count + 1) + [0] * (4 - count)
            preflight = f"valid={(1 << count) - 1:x}" + "".join(f" {k}={v:08x}" for k, v in zip(keys, values))
            events = failed_events(rc=-110, core_ran=0, writes=0, deadline=1, core_rc=0, preflight=preflight)
            result = self.parse(events)
            self.assertFalse(result["digital_checks_passed"])
            self.assertEqual(result["outcome"], "preflight_deadline")
            self.assertEqual(result["preflight"][keys[count]], 0x12345678)

    def test_deadline_report_rejects_unread_later_data(self):
        events = failed_events(rc=-110, core_ran=0, writes=0, deadline=1, core_rc=0,
            preflight="valid=0 output=12345678 direction=00000001 input=00000000 mux205=00000000 mux211=00000000")
        with self.assertRaises(ValueError): self.parse(events)

    def test_complete_admission_refusal(self):
        for rc in (-1, -11, -16, -114):
            events = failed_events(rc=rc, core_ran=0, writes=0, deadline=0, core_rc=0,
                preflight="valid=0 output=00000000 direction=00000000 input=00000000 mux205=00000000 mux211=00000000")
            self.assertEqual(self.parse(events)["outcome"], "admission_refused")

    def test_core_io_and_deadline_keep_partial_write_ownership(self):
        # AMP completed before the deadline; CODEC wrote its output, then its
        # verification read expired. All subsequent independent reads fail.
        pin = "phase=0 drive_rc=-2 valid=0 mismatched=0 route=0 direction=0 output=0 input=0"
        for rc, deadline, outcome in ((-110, 1, "core_deadline"), (-5, 0, "core_io_failure")):
            events = failed_events(rc=rc, core_ran=1, writes=4, deadline=deadline, core_rc=-2, codec=pin)
            result = self.parse(events)
            self.assertFalse(result["digital_checks_passed"])
            self.assertEqual(result["outcome"], outcome)
            self.assertEqual(result["release"], {"rc": -16, "retained": 1})

    def test_core_deadline_before_any_write_is_not_fake_pin_success(self):
        pin = "phase=0 drive_rc=-2 valid=0 mismatched=0 route=0 direction=0 output=0 input=0"
        events = failed_events(rc=-110, core_ran=1, writes=0, deadline=1, core_rc=-2, amp=pin, codec=pin)
        result = self.parse(events)
        self.assertFalse(result["digital_checks_passed"])
        self.assertEqual(result["release"], {"rc": 0, "retained": 0})

    def test_complete_readback_mismatch_and_drive_mismatch(self):
        events = failed_events(rc=-5, core_ran=1, writes=6, deadline=0, core_rc=-3,
            amp="phase=3 drive_rc=0 valid=f mismatched=8 route=0 direction=1 output=0 input=1")
        self.assertEqual(self.parse(events)["outcome"], "core_mismatch")
        events = failed_events(rc=-5, core_ran=1, writes=4, deadline=0, core_rc=-3,
            amp="phase=0 drive_rc=-3 valid=f mismatched=0 route=0 direction=1 output=0 input=0")
        self.assertEqual(self.parse(events)["outcome"], "core_mismatch")
        self.reject_event(4, "writes=4", "writes=3", events)

    def test_missing_readback_and_invalid_nonzero_value(self):
        events = failed_events(rc=-5, core_ran=1, writes=6, deadline=0, core_rc=-2,
            codec="phase=3 drive_rc=0 valid=7 mismatched=0 route=0 direction=1 output=1 input=0")
        self.assertEqual(self.parse(events)["outcome"], "core_io_failure")
        self.reject_event(7, "input=0", "input=1", events)

    def test_incoherent_failure_is_rejected(self):
        events = failed_events(rc=-110, core_ran=1, writes=6, deadline=1, core_rc=0)
        with self.assertRaises(ValueError): self.parse(events)
        events = failed_events(rc=-1, core_ran=0, writes=0, deadline=0, core_rc=0)
        with self.assertRaises(ValueError): self.parse(events)  # admitted gate cannot refuse
        events = failed_events(rc=-5, core_ran=1, writes=6, deadline=0, core_rc=-3)
        with self.assertRaises(ValueError): self.parse(events)  # no actual mismatch

    def test_module_load_alone_never_passes(self):
        events = success_events(RUN)
        del events[2:10]
        with self.assertRaises(ValueError): self.parse(events)


if __name__ == "__main__":
    unittest.main()
