#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Unit tests for bind_mainline.py (FDT v17 rewriting, OWNDCFG1, simple-framebuffer)."""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bind_mainline as bm


def build_minimal_dtb() -> bytes:
    st = bm.StrTab()
    tok = bytearray()
    bm.emit_begin(tok, "")
    bm.emit_prop(tok, st, "#address-cells", struct.pack(">I", 1))
    bm.emit_prop(tok, st, "#size-cells", struct.pack(">I", 1))
    bm.emit_begin(tok, "chosen")
    bm.emit_prop(tok, st, "bootargs", b"old-args\x00")
    bm.emit_end(tok)
    bm.emit_begin(tok, "memory@1000000")
    bm.emit_prop(tok, st, "device_type", b"memory\x00")
    bm.emit_prop(tok, st, "reg", struct.pack(">2I", 0x01000000, 0x0F000000))
    bm.emit_end(tok)
    bm.emit_begin(tok, "soc")
    bm.emit_begin(tok, "usb@f00d4000")
    bm.emit_prop(tok, st, "status", b"disabled\x00")
    bm.emit_end(tok)
    bm.emit_begin(tok, "usb@f0051000")
    bm.emit_prop(tok, st, "status", b"disabled\x00")
    bm.emit_end(tok)
    bm.emit_begin(tok, "ethernet@f0032000")
    bm.emit_prop(tok, st, "status", b"disabled\x00")
    bm.emit_end(tok)
    bm.emit_begin(tok, "ir@f0028200")
    bm.emit_prop(tok, st, "status", b"disabled\x00")
    bm.emit_end(tok)
    bm.emit_begin(tok, "gpu@f0100000")
    bm.emit_prop(tok, st, "status", b"disabled\x00")
    bm.emit_end(tok)
    bm.emit_end(tok)
    bm.emit_end(tok)
    tok.extend(struct.pack(">I", bm.FDT_END))

    rsv = struct.pack(">2Q", 0, 0)
    hdr = struct.pack(
        ">10I",
        bm.FDT_MAGIC,
        40 + len(rsv) + len(tok) + len(st.buf),
        40 + len(rsv),
        40 + len(rsv) + len(tok),
        40,
        17,
        16,
        0,
        len(st.buf),
        len(tok),
    )
    return hdr + rsv + bytes(tok) + bytes(st.buf)


def test_owndcfg1_patch_and_refuse_reuse():
    zimg = bytearray(b"\x00" * 64 + b"OWNDCFG1" + struct.pack("<2I", 0, 0) + b"\x00" * 32)
    off = bm.patch_zimage_owndcfg1(zimg, 0x12340000)
    assert off == 64
    assert struct.unpack_from("<I", zimg, 72)[0] == 0x12340000
    try:
        bm.patch_zimage_owndcfg1(zimg, 0x12350000)
        raise AssertionError("Expected reuse refusal")
    except ValueError as exc:
        assert "already bound" in str(exc)


def test_fdt_rewrite_with_simplefb():
    dtb = build_minimal_dtb()
    out = bm.rewrite_fdt(
        dtb,
        ram_banks=[(0x00000000, 0x32F30000), (0x40000000, 0x06A02000)],
        log_phys=0x15000000,
        bootargs="earlycon=mg186,0xf000c000 ownerlog=0x15000000",
        osd_table_phys=0x17168040,
        fb_phys=[0x4D705000, 0x4DEEE000, 0x4AF78000],
    )
    assert struct.unpack_from(">I", out, 0)[0] == bm.FDT_MAGIC
    assert b"simple-framebuffer\x00" in out
    assert b"framebuffer@4d705000\x00" in out
    assert b"framebuffer@4deee000\x00" in out
    assert b"framebuffer@4af78000\x00" in out
    assert b"a8r8g8b8\x00" in out
    assert b"ownerlog=0x15000000\x00" in out
    assert b"old-args" not in out

    # Check memreserve entries: low RAM, log_phys, page-aligned osd_table
    off_rsv = struct.unpack_from(">I", out, 16)[0]
    rsvs = []
    pos = off_rsv
    while True:
        a, s = struct.unpack_from(">2Q", out, pos)
        pos += 16
        if a == 0 and s == 0:
            break
        rsvs.append((a, s))
    assert (0, 0x01000000) in rsvs
    assert (0x15000000, 0x00010000) in rsvs
    assert (0x17168000, 0x00002000) in rsvs


def test_clip_low_ram():
    clipped = bm.clip_banks_above_low_ram([(0x0, 0x32F30000), (0x00100000, 0x00200000)])
    assert clipped == [(0x01000000, 0x31F30000)]


def test_enable_xhci_mali_musb_eth_ir():
    dtb = build_minimal_dtb()
    out_off = bm.rewrite_fdt(
        dtb, ram_banks=[(0x01000000, 0x0F000000)], log_phys=0x08000000,
        bootargs="earlycon=mg186,0xf000c000",
    )
    assert out_off.count(b"disabled\x00") == 5
    assert b"okay\x00" not in out_off

    out_partial = bm.rewrite_fdt(
        dtb, ram_banks=[(0x01000000, 0x0F000000)], log_phys=0x08000000,
        bootargs="earlycon=mg186,0xf000c000", enable_xhci=True, enable_mali=True,
    )
    assert out_partial.count(b"okay\x00") == 2
    assert out_partial.count(b"disabled\x00") == 3

    out_all = bm.rewrite_fdt(
        dtb, ram_banks=[(0x01000000, 0x0F000000)], log_phys=0x08000000,
        bootargs="earlycon=mg186,0xf000c000",
        enable_xhci=True, enable_mali=True, enable_musb=True, enable_eth=True, enable_ir=True,
    )
    assert b"disabled\x00" not in out_all
    assert out_all.count(b"okay\x00") == 5


if __name__ == "__main__":
    test_owndcfg1_patch_and_refuse_reuse()
    test_fdt_rewrite_with_simplefb()
    test_clip_low_ram()
    test_enable_xhci_mali_musb_eth_ir()
    print("test_bind_mainline: ALL PASS")
