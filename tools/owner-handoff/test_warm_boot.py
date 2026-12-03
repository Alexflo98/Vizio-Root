#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline unit tests for tools/owner-handoff/warm_boot.py (zero device IO)."""
from pathlib import Path
import struct
import sys
import unittest

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools/owner-handoff"))
sys.path.insert(0, str(REPO_ROOT / "tools/owner-audio"))

import reserve_dtb as FDT  # noqa: E402
import warm_boot as WB  # noqa: E402


class WarmBootTests(unittest.TestCase):
    def setUp(self):
        self.stock_dtb = (REPO_ROOT / "tools/owner-handoff/kernel-build/stock.dtb").read_bytes()
        self.mem_reg = bytes.fromhex("0000000032f300004000000006a0200066808000097f8000")
        self.cmdline = (
            "root=/dev/mmcblk0p8 vmalloc=512mb usbportusing=0,1,1,0 "
            "usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1 usbocgpio=-1:-1,404:0,-1:-1,-1:-1 "
            "usbhubrstgpio=-1:-1 debug"
        )
        self.trial = "0123456789abcdef0123456789abcdef"
        self.run_id = "a1b2c3d4e5f60718293a4b5c6d7e8f90"

    def test_bind_zimage_owndcfg1(self):
        fake = b"\x00" * 128 + b"OWNDCFG1" + struct.pack("<6I", 0, 0, 0, 0, 0, 0) + b"\xff" * 64
        sha = WB.sha256_bytes(fake)
        bound, off = WB.bind_zimage_log_phys(
            fake, 0x18200000, expected_offset=128, expected_unpatched_sha256=sha
        )
        self.assertEqual(off, 128)
        self.assertEqual(struct.unpack_from("<I", bound, 136)[0], 0x18200000)
        # All other bytes must be byte-identical.
        self.assertEqual(bound[:136], fake[:136])
        self.assertEqual(bound[140:], fake[140:])

        # Refuses re-patching an already-bound image!
        with self.assertRaises(ValueError):
            WB.bind_zimage_log_phys(bound, 0x19000000)

        # Refuses unaligned or out-of-range log_phys.
        with self.assertRaises(ValueError):
            WB.bind_zimage_log_phys(fake, 0x18201000)
        with self.assertRaises(ValueError):
            WB.bind_zimage_log_phys(fake, 0x00100000)

    def test_build_zerobase_dtb_roundtrip(self):
        dtb, bootargs, res = WB.build_zerobase_dtb(
            self.stock_dtb,
            memory_reg_bytes=self.mem_reg,
            log_phys=0x18200000,
            osd_table_phys=0x17168000,
            stock_cmdline=self.cmdline,
            usb_trial=self.trial,
            run_id=self.run_id,
            owner_ip="192.0.2.10/24",
        )
        parsed = FDT.parse(dtb)
        nodes = parsed.nodes()
        self.assertEqual(nodes["/memory@0"].props["reg"], self.mem_reg)
        chosen = nodes["/chosen"].props
        self.assertNotIn("linux,initrd-start", chosen)
        self.assertNotIn("linux,initrd-end", chosen)
        self.assertEqual(chosen["owner,display-test"], b"")
        self.assertEqual(chosen["owner,osd-table"], struct.pack(">I", 0x17168000))
        self.assertIn((0, 0x01000000), parsed.reservations)
        self.assertIn((0x18200000, 0x10000), parsed.reservations)
        self.assertIn((0x17168000, 0x2000), parsed.reservations)
        self.assertIn("ownerlog=0x18200000", bootargs)
        self.assertIn(f"owner_run={self.run_id}", bootargs)
        self.assertIn("owner_ip=192.0.2.10/24", bootargs)
        self.assertIn("usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1", bootargs)
        self.assertEqual(len(res), 3)

    def test_build_zerobase_dtb_rejects_overlaps(self):
        # RAM log overlapping OSD table must fail closed.
        with self.assertRaises(ValueError):
            WB.build_zerobase_dtb(
                self.stock_dtb,
                memory_reg_bytes=self.mem_reg,
                log_phys=0x17160000,
                osd_table_phys=0x17168000,
                stock_cmdline=self.cmdline,
                usb_trial=self.trial,
                run_id=self.run_id,
            )
        # RAM log overlapping protected low RAM 0..0x01000000 must fail closed.
        with self.assertRaises(ValueError):
            WB.build_zerobase_dtb(
                self.stock_dtb,
                memory_reg_bytes=self.mem_reg,
                log_phys=0x00F00000,
                osd_table_phys=0x17168000,
                stock_cmdline=self.cmdline,
                usb_trial=self.trial,
                run_id=self.run_id,
            )

    def test_decode_ram_log(self):
        msg = b"Booting Linux on physical CPU 0x0\n"
        buf = struct.pack("<4I", 0x474F4C4F, 2, len(msg), 0) + msg
        buf = buf.ljust(WB.RAM_LOG_SIZE, b"\x00")
        dec = WB.decode_ram_log(buf)
        self.assertEqual(dec["kind"], "OLOG")
        self.assertEqual(dec["stage"], 2)
        self.assertEqual(dec["text"], msg.decode("utf-8"))

        nonce = "0123456789abcdef0123456789abcdef"
        unchanged = nonce.encode("ascii") * (WB.RAM_LOG_SIZE // 32)
        self.assertEqual(WB.decode_ram_log(unchanged, expected_nonce=nonce)["kind"], "UNCHANGED_NONCE")

        shm = struct.pack("<4I", 0x314D4853, 1, 0, 0).ljust(WB.RAM_LOG_SIZE, b"\x00")
        self.assertEqual(WB.decode_ram_log(shm)["kind"], "SHM1")

    def test_parse_ram_probe_sysfs(self):
        ok = WB.parse_ram_probe_sysfs("physical=404750336\nlength=65536\nretained=Y\nattempts=3\n")
        self.assertEqual(ok["physical"], 0x18200000)
        self.assertEqual(ok["attempts"], 3)
        with self.assertRaises(RuntimeError):
            WB.parse_ram_probe_sysfs("physical=0\nlength=0\nretained=N\nattempts=32\n")


if __name__ == "__main__":
    unittest.main()
