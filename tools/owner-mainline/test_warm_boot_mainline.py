#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline unit tests for warm_boot_mainline.py (OSD parsing, OLOG decoder)."""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import warm_boot_mainline as wbm


def test_extract_active_fb_planes_3_planes():
    txt = (
        "0xf0068308 0x00000000\n"
        "0xf006830c 0x00000000\n"
        "0xf0021100 0x0120c001\n"
        "0xf0021124 0x04d70500\n"
        "0xf0021200 0x0020c001\n"
        "0xf0021224 0x04deee00\n"
        "0xf0021300 0x00000000\n"
        "0xf0021324 0x00000000\n"
    )
    regs = wbm.parse_register_lines(txt)
    planes = wbm.extract_active_fb_planes(regs)
    assert planes == [0x4D705000, 0x4DEEE000], f"got {planes}"


def test_extract_rejects_osd_mmu():
    regs = {0xF0068308: 0x1, 0xF006830C: 0}
    try:
        wbm.extract_active_fb_planes(regs)
        raise AssertionError("expected OSD MMU rejection")
    except ValueError as exc:
        assert "OSD MMU" in str(exc)


def test_decode_owner_log():
    msg = b"[    0.000000] Linux version 6.12.21\nMG186_MAINLINE_6X_CHECK: PASS (PID 1 reached)\n"
    raw = struct.pack("<4I", wbm.OLOG_MAGIC, 60, len(msg), 0) + msg + b"\x00" * (65536 - 16 - len(msg))
    info = wbm.decode_owner_log(raw)
    assert info["magic_ok"] is True
    assert info["stage"] == 60
    assert info["used"] == len(msg)
    assert "Linux version 6.12.21" in info["text"]


if __name__ == "__main__":
    test_extract_active_fb_planes_3_planes()
    test_extract_rejects_osd_mmu()
    test_decode_owner_log()
    print("test_warm_boot_mainline: ALL PASS")
