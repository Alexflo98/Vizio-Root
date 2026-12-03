#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fixed retained-profile boot-input tests. No hardware or private input needed."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import reserve_dtb as dt
import retain_dtb as retained
from test_reserve_dtb import fixture


BASE = 0x50000000  # Synthetic backing outside fixture /memory, not a TV address.
RAW = retained.MIN_RAW_BYTES
COVER = 0x1048000


class RetainedProfileTests(unittest.TestCase):
    def test_fixed_profile_outside_ram_and_semantic_preservation(self):
        original = fixture()
        output, report = retained.retain(original.encode(), BASE, RAW)
        parsed = dt.parse(output)
        self.assertEqual(parsed.boot_cpu, original.boot_cpu)
        for path, node in original.nodes().items():
            self.assertEqual(parsed.nodes()[path].props, node.props)
        self.assertEqual(parsed.reservations, original.reservations + [(BASE, COVER)])
        pool = parsed.nodes()[report["pool_path"]]
        self.assertEqual(pool.props, {
            "compatible": retained.POOL_COMPAT,
            "reg": dt.word(BASE) + dt.word(COVER), "no-map": b"",
            "owner,raw-bytes": dt.word(RAW), "phandle": dt.word(18),
        })
        consumer = parsed.nodes()[retained.DEVICE]
        self.assertEqual(consumer.props["compatible"], retained.DEVICE_COMPAT)
        self.assertEqual(consumer.props["memory-region"], pool.props["phandle"])
        self.assertEqual(consumer.props["status"], b"disabled\0")
        self.assertEqual(report["raw_bytes"], RAW)
        self.assertEqual(report["reserved_bytes"], COVER)
        self.assertEqual(report["padding_bytes"], 0x400)
        for flag in ("backing_verified", "boot_exclusion_verified", "package_coverage_verified",
                     "hardware_access", "boot_image_assembled"):
            self.assertIs(report[flag], False)
        self.assertEqual(retained.retain(original.encode(), BASE, RAW), (output, report))

    def test_inside_ram_is_not_mistaken_for_boot_exclusion(self):
        output, report = retained.retain(fixture().encode(), 0x20000000, RAW)
        self.assertEqual(dt.parse(output).reservations[-1], (0x20000000, COVER))
        self.assertFalse(report["boot_exclusion_verified"])

    def test_page_aligned_extent_and_upper_boundary(self):
        output, report = retained.retain(fixture().encode(), 0x7e000000, 0x2000000)
        self.assertEqual(report["padding_bytes"], 0)
        self.assertEqual(dt.parse(output).reservations[-1], (0x7e000000, 0x2000000))

    def test_invalid_allocation_tuples(self):
        for base, raw in ((BASE, RAW - 4), (BASE + 4, RAW), (0, RAW),
                          (0x80000000, RAW), (0x7f000000, RAW), (BASE, RAW + 1),
                          (BASE, -1), (BASE, 1 << 32), (True, RAW), (BASE, 3.0)):
            with self.subTest(base=base, raw=raw), self.assertRaises(dt.InvalidTree):
                retained.retain(fixture().encode(), base, raw)

    def test_reserve_map_overlap_including_padding(self):
        for base, size in ((BASE, COVER), (BASE - 1, 2), (BASE + RAW, 1),
                           (BASE + COVER - 1, 2)):
            tree = fixture()
            tree.reservations.append((base, size))
            with self.subTest(base=base), self.assertRaisesRegex(dt.InvalidTree, "reserve-map"):
                retained.retain(tree.encode(), BASE, RAW)

    def test_package_footprints_and_adjacent_ranges(self):
        with self.assertRaisesRegex(dt.InvalidTree, "package footprint"):
            retained.retain(fixture().encode(), BASE, RAW, [(BASE + RAW, 1)])
        protected = [(BASE - 4096, 4096), (BASE + COVER, 4096)]
        _, report = retained.retain(fixture().encode(), BASE, RAW, protected)
        self.assertEqual(report["supplied_protected_ranges"], protected)
        self.assertFalse(report["package_coverage_verified"])

    def test_u64_reserve_map_cannot_alias_after_target_truncation(self):
        for base, size in (((1 << 32) + BASE, COVER), (BASE, (1 << 32) + COVER),
                           (0, 1 << 32), (0xfffff000, 8192)):
            tree = fixture()
            tree.reservations.append((base, size))
            with self.subTest(base=base, size=size), self.assertRaisesRegex(dt.InvalidTree, "32-bit"):
                retained.retain(tree.encode(), BASE, RAW)

    def test_initrd_collision_and_malformed_pair(self):
        for start, end in ((BASE - 4096, BASE + 4), (BASE + RAW, BASE + COVER),
                           (BASE, BASE - 1)):
            tree = fixture()
            tree.nodes()["/chosen"].props.update({"linux,initrd-start": dt.word(start),
                                                "linux,initrd-end": dt.word(end)})
            with self.subTest(start=start), self.assertRaises(dt.InvalidTree):
                retained.retain(tree.encode(), BASE, RAW)
        tree = fixture()
        tree.nodes()["/chosen"].props["linux,initrd-start"] = dt.word(BASE)
        with self.assertRaises(dt.InvalidTree):
            retained.retain(tree.encode(), BASE, RAW)

    def reserved_tree(self, children):
        tree = fixture()
        tree.root.children.append(dt.Node("reserved-memory", {
            "#address-cells": dt.word(1), "#size-cells": dt.word(1), "ranges": b"",
        }, children))
        return tree

    def test_static_reserved_collision_and_dynamic_preservation(self):
        node = dt.Node("foreign", {"reg": dt.word(BASE + RAW) + dt.word(4)})
        with self.assertRaisesRegex(dt.InvalidTree, "overlaps /reserved-memory/foreign"):
            retained.retain(self.reserved_tree([node]).encode(), BASE, RAW)
        # Dynamic allocations must respect the new memreserve entry at boot;
        # they do not yet have physical spans for this offline editor to reject.
        node = dt.Node("dynamic", {"size": dt.word(4096), "alignment": dt.word(4096)})
        source = self.reserved_tree([node]).encode()
        output, _ = retained.retain(source, BASE, RAW)
        self.assertEqual(dt.parse(output).nodes()["/reserved-memory/dynamic"].props, node.props)

    def test_reserved_root_and_nested_refusals(self):
        for props in ({"ranges": dt.word(0)}, {"status": b"disabled\0"},
                      {"#address-cells": dt.word(2)}):
            tree = self.reserved_tree([])
            tree.nodes()["/reserved-memory"].props.update(props)
            with self.subTest(props=props), self.assertRaises(dt.InvalidTree):
                retained.retain(tree.encode(), BASE, RAW)
        tree = self.reserved_tree([dt.Node("nested", {}, [dt.Node("child")])])
        with self.assertRaisesRegex(dt.InvalidTree, "nested"):
            retained.retain(tree.encode(), BASE, RAW)

    def test_full_table_and_bad_static_extent(self):
        tree = self.reserved_tree([dt.Node(f"slot{i}") for i in range(16)])
        with self.assertRaisesRegex(dt.InvalidTree, "free slot"):
            retained.retain(tree.encode(), BASE, RAW)
        for reg in (b"", dt.word(BASE), dt.word(BASE) + dt.word(0),
                    dt.word(0xfffff000) + dt.word(8192)):
            tree = self.reserved_tree([dt.Node("bad", {"reg": reg})])
            with self.subTest(reg=reg), self.assertRaises(dt.InvalidTree):
                retained.retain(tree.encode(), BASE, RAW)

    def test_duplicate_profiles_and_phandles(self):
        original = fixture().encode()
        for data in (retained.retain(original, BASE, RAW)[0],
                     dt.reserve(original, owner_arena=True)[0], dt.reserve(original)[0]):
            with self.assertRaisesRegex(dt.InvalidTree, "profile already exists"):
                retained.retain(data, BASE, RAW)
        tree = fixture()
        tree.root.children.append(dt.Node("duplicate", {"phandle": dt.word(17)}))
        with self.assertRaisesRegex(dt.InvalidTree, "phandle"):
            retained.retain(tree.encode(), BASE, RAW)


class CLITests(unittest.TestCase):
    def test_new_output_and_refusal_preservation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, target = root / "input.dtb", root / "output.dtb"
            source.write_bytes(fixture().encode())
            command = [sys.executable, str(Path(retained.__file__)), str(source), str(target),
                       "--base", hex(BASE), "--raw-bytes", hex(RAW)]
            done = subprocess.run(command, capture_output=True, text=True, timeout=5)
            self.assertEqual(done.returncode, 0, done.stderr)
            before = target.read_bytes()
            refused = subprocess.run(command, capture_output=True, text=True, timeout=5)
            self.assertNotEqual(refused.returncode, 0)
            self.assertEqual(target.read_bytes(), before)
            target.unlink()
            target.symlink_to(root / "missing")
            refused = subprocess.run(command, capture_output=True, text=True, timeout=5)
            self.assertNotEqual(refused.returncode, 0)
            self.assertTrue(target.is_symlink())
            self.assertFalse((root / "missing").exists())
            target.unlink()
            source.unlink()
            os.mkfifo(source)
            refused = subprocess.run(command, capture_output=True, text=True, timeout=5)
            self.assertNotEqual(refused.returncode, 0)
            self.assertFalse(target.exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
