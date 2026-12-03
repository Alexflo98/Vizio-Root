"""Boot-input regressions; no VM, TV, native parser or private fixtures needed."""
import copy
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import reserve_dtb as d


def fixture():
    return d.Tree(d.Node("", {
        "compatible": b"Mediatek,MT53xx\0", "#address-cells": d.word(1),
        "#size-cells": d.word(1),
    }, [d.Node("chosen", {"bootargs": b"unchanged=1\0", "opaque": b"\xff\x00\x01"}),
        d.Node("memory@0", {"device_type": b"memory\0",
                           "reg": d.word(0) + d.word(0x30000000)}),
        d.Node("existing", {"phandle": d.word(17), "linux,phandle": d.word(17)})]),
        [(0, 0x1000000), (0x12300000, 8192)], 3)


class ReservationTests(unittest.TestCase):
    def test_exclusive_owner_arena(self):
        src = fixture().encode()
        generic = d.parse(d.reserve(src)[0])
        output, report = d.reserve(src, owner_arena=True)
        dedicated = d.parse(output)
        self.assertTrue(report["exclusive_owner_arena"])
        self.assertEqual(dedicated.nodes()[d.POOL].props["compatible"], b"owner,mg186-aproc-ram\0")
        generic.nodes()[d.POOL].props["compatible"] = b"owner,mg186-aproc-ram\0"
        self.assertEqual(generic.encode(), output)
        self.assertEqual(dedicated.nodes()[d.DEVICE].props["status"], b"disabled\0")

    def test_preservation_and_determinism(self):
        src = fixture().encode()
        output, report = d.reserve(src)
        self.assertEqual((output, report), d.reserve(src))
        old, new = d.parse(src), d.parse(output)
        self.assertEqual(new.boot_cpu, old.boot_cpu)
        self.assertEqual(new.reservations, old.reservations)
        for path, node in old.nodes().items():
            self.assertEqual(new.nodes()[path].props, node.props)
        pool, device = new.nodes()[d.POOL], new.nodes()[d.DEVICE]
        self.assertEqual(pool.props["no-map"], b"")
        self.assertNotIn("reg", pool.props)
        self.assertNotIn("reusable", pool.props)
        self.assertEqual(d.scalar(pool.props["size"]), 32 * 1024 * 1024)
        self.assertEqual(d.scalar(pool.props["alignment"]), 16 * 1024 * 1024)
        self.assertEqual(device.props["memory-region"], pool.props["phandle"])
        self.assertEqual(device.props["status"], b"disabled\0")
        self.assertEqual(report["phandle"], 18)
        self.assertFalse(report["dynamic_allocation_verified"])
        with self.assertRaises(d.InvalidTree):
            d.reserve(output)

    def test_existing_reserved_memory(self):
        t = fixture()
        parent = d.Node("reserved-memory", {"#address-cells": d.word(1),
                         "#size-cells": d.word(1), "ranges": b""}, [
                         d.Node("display@21000000", {"reg": d.word(0x21000000) + d.word(0x100000)})])
        t.root.children.append(parent)
        new = d.parse(d.reserve(t.encode())[0])
        self.assertEqual(new.nodes()["/reserved-memory/display@21000000"].props,
                         parent.children[0].props)

    def test_rejected_board_geometry_and_identity(self):
        mutations = [
            lambda t: t.root.props.update({"compatible": b"other,board\0"}),
            lambda t: t.root.props.update({"#address-cells": d.word(2)}),
            lambda t: t.root.props.pop("#size-cells"),
            lambda t: t.nodes()["/memory@0"].props.update({"reg": d.word(0) + d.word(0x1000000)}),
            lambda t: t.nodes()["/memory@0"].props.update({"reg": d.word(0xffff0000) + d.word(0x100000)}),
            lambda t: t.nodes()["/memory@0"].props.update({"reg": d.word(1)}),
            lambda t: t.nodes()["/memory@0"].props.update({"status": b"disabled\0"}),
            lambda t: t.root.children.append(copy.deepcopy(t.nodes()["/memory@0"])),
            lambda t: t.nodes()["/existing"].props.update({"phandle": d.word(0)}),
            lambda t: t.nodes()["/existing"].props.update({"phandle": d.word(18)}),
            lambda t: t.nodes()["/existing"].props.update({"phandle": b"\x01"}),
            lambda t: t.root.children.append(d.Node("duplicate-handle", {"phandle": d.word(17)})),
            lambda t: t.root.children.append(d.Node("exhausted", {"phandle": d.word(0xfffffffe)})),
            lambda t: t.root.children.append(d.Node("owner-aproc")),
        ]
        for change in mutations:
            with self.subTest(change=mutations.index(change)):
                t = fixture()
                change(t)
                with self.assertRaises(d.InvalidTree):
                    d.reserve(t.encode())

    def test_reserved_table_and_root_failures(self):
        for count in (0, 15, 16, 17):
            t = fixture()
            parent = d.Node("reserved-memory", {"#address-cells": d.word(1),
                            "#size-cells": d.word(1), "ranges": b""},
                            [d.Node("pool%d" % i, {"size": d.word(4096)}) for i in range(count)])
            t.root.children.append(parent)
            if count < 16:
                d.reserve(t.encode())
            else:
                with self.assertRaises(d.InvalidTree):
                    d.reserve(t.encode())
        for key, value in [("ranges", d.word(0)), ("#address-cells", d.word(2)),
                           ("#size-cells", b""), ("status", b"disabled\0")]:
            t = fixture()
            props = {"#address-cells": d.word(1), "#size-cells": d.word(1), "ranges": b""}
            props[key] = value
            t.root.children.append(d.Node("reserved-memory", props))
            with self.assertRaises(d.InvalidTree):
                d.reserve(t.encode())

    def test_binary_bounds_and_grammar(self):
        data = fixture().encode()
        for length in range(len(data)):
            with self.assertRaises(d.InvalidTree):
                d.parse(data[:length])
        for index, value in [(0, 0), (4, len(data) + 1), (8, 0xffffffff),
                             (12, 0xffffffff), (16, 0xffffffff), (20, 16),
                             (24, 17), (32, 0xffffffff), (36, 0xffffffff),
                             (8, 40)]:
            damaged = bytearray(data)
            struct.pack_into(">I", damaged, index, value)
            with self.assertRaises(d.InvalidTree):
                d.parse(bytes(damaged))
        st, ss = struct.unpack_from(">II", data, 8)
        for offset, value in [(st, 2), (st + 8, 99), (st + 12, 0xffffffff),
                              (st + 16, 0xffffffff), (ss - 4, 4)]:
            damaged = bytearray(data)
            struct.pack_into(">I", damaged, offset, value)
            with self.assertRaises(d.InvalidTree):
                d.parse(bytes(damaged))
        with self.assertRaises(d.InvalidTree):
            d.parse(data + b"extra")

    def test_cli_never_replaces_input_or_output(self):
        script = Path(d.__file__).resolve()
        with tempfile.TemporaryDirectory() as tmp:
            src, dst = Path(tmp) / "input.dtb", Path(tmp) / "output.dtb"
            original = fixture().encode()
            src.write_bytes(original)
            for output in [src, dst, dst]:
                expected = 0 if not output.exists() else 1
                result = subprocess.run([sys.executable, str(script), str(src), str(output)],
                                        capture_output=True)
                self.assertEqual(result.returncode, expected, result.stderr)
                self.assertEqual(src.read_bytes(), original)
            self.assertEqual(dst.read_bytes(), d.reserve(original)[0])
            link = Path(tmp) / "symlink.dtb"
            link.symlink_to(src)
            result = subprocess.run([sys.executable, str(script), str(src), str(link)], capture_output=True)
            self.assertEqual(result.returncode, 1)
            self.assertEqual(src.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
