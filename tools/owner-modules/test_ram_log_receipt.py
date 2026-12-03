"""Payload-free tests for captured logger identity and full-block readback."""
import unittest
from ram_log_receipt import LENGTH, PROFILE, validate_capture


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        self.boot = "11111111-2222-3333-4444-555555555555"
        self.tag = "0123456789abcdef" * 2
        self.before = dict(boot_id=self.boot + "\n", module_loaded=True,
                           profile=PROFILE + "\n", tag=self.tag + "\n",
                           physical=str(0x18000000) + "\n", length="65536\n",
                           retained="Y\n", attempts="3\n")
        self.after = dict(self.before)
        self.data = self.tag.encode() * 2048

    def check(self, **changes):
        args = dict(expected_boot_id=self.boot, expected_tag=self.tag,
                    cached_bytes=self.data, uncached_bytes=self.data)
        args.update(changes)
        return validate_capture(self.before, self.after, **args)

    def test_valid_is_only_consistency_not_launch_or_retention(self):
        receipt = self.check()
        self.assertEqual(receipt["physical"], "0x18000000")
        self.assertTrue(receipt["cached_uncached_tag_match"])
        for field in ("launch_ready", "physical_retention_verified",
                      "layout_and_exclusive_lifetime_verified"):
            self.assertIs(receipt[field], False)

    def test_both_window_boundaries_and_attempt_limits(self):
        for address, attempts in ((0x10000000, 1), (0x1EFF0000, 32)):
            self.before.update(physical=str(address), attempts=str(attempts))
            self.after = dict(self.before)
            self.assertEqual(self.check()["physical"], hex(address))

    def test_old_high_window_and_partial_overlaps_rejected(self):
        for address in (0x0FFF0000, 0x0FFF8000, 0x1EFF8000, 0x1F000000,
                        0x21000000, 0x6B000000, 0xFFFF0000):
            with self.subTest(address=address):
                self.before["physical"] = self.after["physical"] = str(address)
                with self.assertRaises(ValueError):
                    self.check()

    def test_each_snapshot_field_is_checked(self):
        bad = dict(boot_id="22222222-2222-3333-4444-555555555555",
                   module_loaded=False, profile="legacy", tag="f" * 32,
                   physical="0", length="4096", retained="N", attempts="0")
        for side in (self.before, self.after):
            for field, value in bad.items():
                with self.subTest(side=id(side), field=field):
                    old = side[field]
                    side[field] = value
                    with self.assertRaises(ValueError):
                        self.check()
                    side[field] = old

    def test_valid_but_changed_address_or_attempts_rejected(self):
        for field, value in (("physical", str(0x18010000)), ("attempts", "4")):
            self.after = dict(self.before)
            self.after[field] = value
            with self.assertRaises(ValueError):
                self.check()

    def test_decimal_input_has_no_hex_sign_whitespace_or_overflow(self):
        for value in ("0x18000000", "-1", "+1", " 402653184", "402653184 ",
                      "0402653184", "4294967296", "1\n\n", "9" * 129, 1, True):
            self.after["physical"] = value
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.check()

    def test_missing_unknown_and_boolean_presence_fields(self):
        self.after.pop("retained")
        with self.assertRaises(ValueError):
            self.check()
        self.after = dict(self.before, extra="ignored?")
        with self.assertRaises(ValueError):
            self.check()
        for value in (1, "True", "Y", None):
            self.after = dict(self.before, module_loaded=value)
            with self.assertRaises(ValueError):
                self.check()

    def test_exact_full_block_readback_required_for_both_paths(self):
        for field in ("cached_bytes", "uncached_bytes"):
            for value in (b"", self.data[:-1], self.data + b"x",
                          self.data[:-1] + b"x", bytearray(self.data)):
                with self.subTest(field=field, length=len(value)):
                    with self.assertRaises(ValueError):
                        self.check(**{field: value})

    def test_expected_identity_must_be_well_formed(self):
        for field, values in (("expected_boot_id", ("", self.boot + "\n", 7)),
                              ("expected_tag", ("", self.tag.upper(), "f" * 33, 7))):
            for value in values:
                with self.assertRaises(ValueError):
                    self.check(**{field: value})

    def test_attempts_above_cap_rejected(self):
        self.after["attempts"] = "33"
        with self.assertRaises(ValueError):
            self.check()


if __name__ == "__main__":
    unittest.main()
