#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Zero-compile per-boot binder for MG186 Mainline Linux 6.x (pure Python).

Prepares a bound zImage + appended FDT v17 ready for stock owner_handoff.ko:
  1. Verifies OWNDCFG1 magic in zImage and patches log_phys (refuses
     already-bound images so stale per-boot addresses are never reused).
  2. Rewrites /memory@1000000/reg with the target RAM banks strictly clipped
     to >= 0x01000000 (protecting 0..16 MiB low RAM).
  3. Adds mandatory /memreserve/ entries:
       - [0x00000000, 0x01000000) protected low RAM
       - [log_phys, 64 KiB)       DRAM boot-log ring buffer
       - [osd_page, 8 KiB)        OSD descriptor table (if --osd-table given)
  4. Optionally injects a /chosen/framebuffer@<fb_phys> simple-framebuffer node
     (1920x1080, stride 7680, a8r8g8b8) so mainline simpledrm lights up the
     TV panel natively on boot.
  5. Rewrites /chosen/bootargs with ownerlog=0x<log_phys> and console flags,
     appends the rewritten DTB to zImage, and enforces total size < 4 MiB - 4096.
"""
import argparse
from pathlib import Path
import struct
import sys

FDT_MAGIC = 0xD00DFEED
FDT_BEGIN_NODE = 1
FDT_END_NODE = 2
FDT_PROP = 3
FDT_NOP = 4
FDT_END = 9

LOW_RAM_END = 0x01000000
RAM_LOG_SIZE = 0x00010000
OSD_RES_SIZE = 0x00002000
FRAME_BYTES = 1920 * 1080 * 4
MAX_BOUND_BYTES = 4 * 1024 * 1024 - 4096
OWNDCFG1_MAGIC = b"OWNDCFG1"

# Default real-TV RAM banks above 16 MiB (verified on Vizio V505-G9 / MG186)
DEFAULT_TV_BANKS = [
    (0x01000000, 0x31F30000),  # Bank 0 above 16 MiB (799 MiB)
    (0x40000000, 0x06A02000),  # Bank 1 (~106 MiB)
    (0x66808000, 0x097F8000),  # Bank 2 (~152 MiB)
]


def align4(buf: bytearray):
    rem = len(buf) & 3
    if rem:
        buf.extend(b"\x00" * (4 - rem))


class StrTab:
    def __init__(self):
        self.buf = bytearray()
        self.offsets: dict[str, int] = {}

    def add(self, name: str) -> int:
        if name in self.offsets:
            return self.offsets[name]
        off = len(self.buf)
        self.buf.extend(name.encode("ascii") + b"\x00")
        self.offsets[name] = off
        return off


def emit_prop(tok: bytearray, st: StrTab, name: str, val: bytes):
    tok.extend(struct.pack(">III", FDT_PROP, len(val), st.add(name)))
    tok.extend(val)
    align4(tok)


def emit_begin(tok: bytearray, name: str):
    tok.extend(struct.pack(">I", FDT_BEGIN_NODE))
    tok.extend(name.encode("ascii") + b"\x00")
    align4(tok)


def emit_end(tok: bytearray):
    tok.extend(struct.pack(">I", FDT_END_NODE))


def clip_banks_above_low_ram(banks: list[tuple[int, int]]) -> list[tuple[int, int]]:
    out = []
    for base, size in banks:
        end = base + size
        if end <= LOW_RAM_END:
            continue
        if base < LOW_RAM_END:
            base = LOW_RAM_END
        if end > base:
            out.append((base, end - base))
    if not out:
        raise ValueError("No System RAM remains above 0x01000000")
    return out


def patch_zimage_owndcfg1(zimg: bytearray, log_phys: int) -> int:
    idx = zimg.find(OWNDCFG1_MAGIC)
    if idx < 0:
        raise ValueError("OWNDCFG1 header not found in zImage")
    if zimg.find(OWNDCFG1_MAGIC, idx + 8) >= 0:
        raise ValueError("Multiple OWNDCFG1 headers found in zImage")
    cur, = struct.unpack_from("<I", zimg, idx + 8)
    if cur != 0:
        raise ValueError(f"zImage already bound (OWNDCFG1 log_phys={cur:#010x}); refuse reuse")
    struct.pack_into("<I", zimg, idx + 8, log_phys)
    return idx


def rewrite_fdt(
    in_dtb: bytes,
    ram_banks: list[tuple[int, int]],
    log_phys: int,
    bootargs: str,
    osd_table_phys: int = 0,
    fb_phys: int | list[int] = 0,
    disable_arch_timer: bool = False,
    disable_system_timer: bool = False,
    enable_xhci: bool = False,
    enable_mali: bool = False,
    enable_musb: bool = False,
    enable_eth: bool = False,
    enable_ir: bool = False,
) -> bytes:
    fb_list = (
        [p for p in fb_phys if p]
        if isinstance(fb_phys, list)
        else ([fb_phys] if fb_phys else [])
    )
    if len(in_dtb) < 40:
        raise ValueError("Input DTB too small")
    (
        magic,
        total,
        off_struct,
        off_strings,
        off_rsv,
        _ver,
        _last_comp,
        boot_cpu,
        sz_strings,
        sz_struct,
    ) = struct.unpack_from(">10I", in_dtb, 0)
    if magic != FDT_MAGIC or total > len(in_dtb):
        raise ValueError("Invalid FDT header")

    # Build memreserve table
    req_rsv = [(0, LOW_RAM_END)]
    if log_phys:
        req_rsv.append((log_phys, RAM_LOG_SIZE))
    if osd_table_phys:
        req_rsv.append((osd_table_phys & ~0xFFF, OSD_RES_SIZE))

    rsv_list: list[tuple[int, int]] = []
    pos = off_rsv
    while pos + 16 <= total:
        a, s = struct.unpack_from(">2Q", in_dtb, pos)
        pos += 16
        if a == 0 and s == 0:
            break
        rsv_list.append((a, s))
    for entry in req_rsv:
        if entry not in rsv_list:
            rsv_list.append(entry)

    rsv_bytes = bytearray()
    for a, s in rsv_list:
        rsv_bytes.extend(struct.pack(">2Q", a, s))
    rsv_bytes.extend(struct.pack(">2Q", 0, 0))

    # Walk and rewrite structure block
    tok = bytearray()
    st = StrTab()
    sp = off_struct
    se = off_struct + sz_struct
    depth = 0
    in_memory = False
    in_chosen = False
    in_arch_timer = False
    in_sys_timer = False
    enable_soc_nodes = set()
    if enable_xhci:
        enable_soc_nodes.add("usb@f00d4000")
    if enable_mali:
        enable_soc_nodes.add("gpu@f0100000")
    if enable_musb:
        enable_soc_nodes.add("usb@f0051000")
    if enable_eth:
        enable_soc_nodes.add("ethernet@f0032000")
    if enable_ir:
        enable_soc_nodes.add("ir@f0028200")
    in_enable_soc = False
    saw_memory = False
    saw_chosen = False

    clipped_banks = clip_banks_above_low_ram(ram_banks)
    mem_reg = b"".join(struct.pack(">2I", b, s) for b, s in clipped_banks)

    def read_str(off: int) -> str:
        end = in_dtb.index(b"\x00", off_strings + off)
        return in_dtb[off_strings + off : end].decode("ascii")

    while sp + 4 <= se:
        tag, = struct.unpack_from(">I", in_dtb, sp)
        sp += 4
        if tag == FDT_NOP:
            continue
        if tag == FDT_END:
            tok.extend(struct.pack(">I", FDT_END))
            break
        if tag == FDT_BEGIN_NODE:
            end = in_dtb.index(b"\x00", sp)
            name = in_dtb[sp:end].decode("ascii")
            sp = (end + 4) & ~3

            if depth == 1 and name.startswith("memory@"):
                in_memory = True
                saw_memory = True
            if depth == 1 and name == "chosen":
                in_chosen = True
                saw_chosen = True
            if depth == 1 and name == "timer":
                in_arch_timer = True
            if depth == 1 and name == "timer@f0008000":
                in_sys_timer = True
            if depth == 2 and name in enable_soc_nodes:
                in_enable_soc = True
            depth += 1

            emit_begin(tok, name)
            if in_memory and depth == 2:
                emit_prop(tok, st, "reg", mem_reg)
            if in_arch_timer and depth == 2 and disable_arch_timer:
                emit_prop(tok, st, "status", b"disabled\x00")
            if in_sys_timer and depth == 2 and disable_system_timer:
                emit_prop(tok, st, "status", b"disabled\x00")
            if in_enable_soc and depth == 3:
                emit_prop(tok, st, "status", b"okay\x00")
            if in_chosen and depth == 2:
                emit_prop(tok, st, "bootargs", bootargs.encode("ascii") + b"\x00")
                if fb_list:
                    emit_prop(tok, st, "#address-cells", struct.pack(">I", 1))
                    emit_prop(tok, st, "#size-cells", struct.pack(">I", 1))
                    emit_prop(tok, st, "ranges", b"")
                if osd_table_phys:
                    emit_prop(tok, st, "owner,display-test", b"")
                    emit_prop(tok, st, "owner,osd-table", struct.pack(">I", osd_table_phys))
        elif tag == FDT_END_NODE:
            # Inject simple-framebuffer child node(s) right before closing /chosen
            if in_chosen and depth == 2 and fb_list:
                for fb_addr in fb_list:
                    emit_begin(tok, f"framebuffer@{fb_addr:x}")
                    emit_prop(tok, st, "compatible", b"simple-framebuffer\x00")
                    emit_prop(tok, st, "reg", struct.pack(">2I", fb_addr, FRAME_BYTES))
                    emit_prop(tok, st, "width", struct.pack(">I", 1920))
                    emit_prop(tok, st, "height", struct.pack(">I", 1080))
                    emit_prop(tok, st, "stride", struct.pack(">I", 1920 * 4))
                    emit_prop(tok, st, "format", b"a8r8g8b8\x00")
                    emit_end(tok)
            depth -= 1
            if depth == 1:
                in_memory = False
                in_chosen = False
                in_arch_timer = False
                in_sys_timer = False
            if depth == 2:
                in_enable_soc = False
            emit_end(tok)
        elif tag == FDT_PROP:
            plen, noff = struct.unpack_from(">2I", in_dtb, sp)
            sp += 8
            pname = read_str(noff)
            pval = in_dtb[sp : sp + plen]
            sp = (sp + plen + 3) & ~3

            if in_memory and depth == 2 and pname == "reg":
                continue
            if in_arch_timer and depth == 2 and disable_arch_timer and pname == "status":
                continue
            if in_sys_timer and depth == 2 and disable_system_timer and pname == "status":
                continue
            if in_enable_soc and depth == 3 and pname == "status":
                continue
            if in_chosen and depth == 2 and pname in {
                "bootargs",
                "#address-cells",
                "#size-cells",
                "ranges",
                "owner,display-test",
                "owner,osd-table",
            }:
                continue
            emit_prop(tok, st, pname, pval)
        else:
            raise ValueError(f"Unknown FDT token {tag:#x}")

    if not saw_memory or not saw_chosen:
        raise ValueError("Input DTB missing /memory@* or /chosen node")

    off_rsv_out = 40
    off_struct_out = off_rsv_out + len(rsv_bytes)
    off_strings_out = off_struct_out + len(tok)
    total_out = off_strings_out + len(st.buf)

    hdr = struct.pack(
        ">10I",
        FDT_MAGIC,
        total_out,
        off_struct_out,
        off_strings_out,
        off_rsv_out,
        17,
        16,
        boot_cpu,
        len(st.buf),
        len(tok),
    )
    return bytes(hdr) + bytes(rsv_bytes) + bytes(tok) + bytes(st.buf)


def parse_hex(s: str) -> int:
    return int(s, 0)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--zimage", required=True, type=Path)
    ap.add_argument("--dtb", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--log-phys", type=parse_hex, default=0, help="64 KiB aligned ownerlog phys addr")
    ap.add_argument("--osd-table", type=parse_hex, default=0, help="Live stock OSD descriptor table phys")
    ap.add_argument(
        "--fb-phys",
        default="",
        help="Active 1080p ARGB8888 OSD bitmap phys address(es), comma-separated (1..3 planes)",
    )
    ap.add_argument(
        "--mode",
        choices=["renode", "tv"],
        default="tv",
        help="RAM map preset: renode (240 MiB) or tv (MG186 full RAM banks)",
    )
    ap.add_argument(
        "--mem-reg-file",
        type=Path,
        default=None,
        help="Optional raw binary /sys/firmware/devicetree/base/memory@0/reg from live TV",
    )
    ap.add_argument(
        "--enable-xhci",
        action="store_true",
        help="Flip /soc/usb@f00d4000 status to 'okay' for M3 xHCI + internal MT7612U probe",
    )
    ap.add_argument(
        "--enable-mali",
        action="store_true",
        help="Flip /soc/gpu@f0100000 status to 'okay' for M4 ARM Mali-450 MP4 lima GPU",
    )
    ap.add_argument(
        "--enable-musb",
        action="store_true",
        help="Flip /soc/usb@f0051000 status to 'okay' for M5 side USB 2.0 MUSB host",
    )
    ap.add_argument(
        "--enable-eth",
        action="store_true",
        help="Flip /soc/ethernet@f0032000 status to 'okay' for M5 MediaTek STAR Ethernet",
    )
    ap.add_argument(
        "--enable-ir",
        action="store_true",
        help="Flip /soc/ir@f0028200 status to 'okay' for M5 native Vizio NEC IR remote",
    )
    ap.add_argument(
        "--extra-cmdline",
        default="",
        help="Extra kernel command-line parameters",
    )
    args = ap.parse_args()

    if args.log_phys:
        if (args.log_phys & (RAM_LOG_SIZE - 1)) or not (0x00800000 <= args.log_phys < 0x27000000):
            raise SystemExit(f"Invalid --log-phys {args.log_phys:#x}")

    fb_list: list[int] = []
    if args.fb_phys.strip():
        for part in args.fb_phys.split(","):
            addr = parse_hex(part.strip())
            if not (0x471F5000 <= addr <= 0x4EEC0000 - FRAME_BYTES) or (addr & 0xFFF):
                raise SystemExit(f"Invalid --fb-phys {addr:#x} (outside OSD graphics pool)")
            fb_list.append(addr)
        if len(fb_list) > 3:
            raise SystemExit("At most 3 OSD planes supported")

    zimg = bytearray(args.zimage.read_bytes())
    if args.log_phys:
        off = patch_zimage_owndcfg1(zimg, args.log_phys)
        print(f"Patched OWNDCFG1 at zImage+{off:#x} -> log_phys={args.log_phys:#010x}")

    if args.mem_reg_file is not None:
        raw = args.mem_reg_file.read_bytes()
        if len(raw) == 0 or (len(raw) % 8) != 0:
            raise SystemExit(f"Invalid --mem-reg-file length: {len(raw)}")
        banks = [
            struct.unpack_from(">2I", raw, off)
            for off in range(0, len(raw), 8)
        ]
    elif args.mode == "renode":
        banks = [(0x01000000, 0x0F000000)]
    else:
        banks = DEFAULT_TV_BANKS
    parts = [
        "earlycon=mg186,0xf000c000",
        "keep_bootcon",
        "loglevel=7",
        "ignore_loglevel",
        "printk.devkmsg=on",
    ]
    if args.mode == "renode":
        parts.append("maxcpus=1")
    if args.log_phys:
        parts.append(f"ownerlog={args.log_phys:#x}")
    if args.extra_cmdline.strip():
        parts.append(args.extra_cmdline.strip())
    bootargs = " ".join(parts)

    dtb_out = rewrite_fdt(
        args.dtb.read_bytes(),
        ram_banks=banks,
        log_phys=args.log_phys,
        bootargs=bootargs,
        osd_table_phys=args.osd_table,
        fb_phys=fb_list,
        disable_arch_timer=(args.mode == "renode"),
        disable_system_timer=(args.mode == "tv"),
        enable_xhci=args.enable_xhci,
        enable_mali=args.enable_mali,
        enable_musb=args.enable_musb,
        enable_eth=args.enable_eth,
        enable_ir=args.enable_ir,
    )

    bound = bytes(zimg) + dtb_out
    if len(bound) > MAX_BOUND_BYTES:
        raise SystemExit(
            f"ERROR: bound image {len(bound)} bytes exceeds owner_handoff limit {MAX_BOUND_BYTES}"
        )

    args.out.write_bytes(bound)
    print(
        f"Wrote {args.out}: zImage={len(zimg)} + dtb={len(dtb_out)} = {len(bound)} bytes "
        f"(limit {MAX_BOUND_BYTES})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
