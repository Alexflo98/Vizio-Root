#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a disabled, fixed retained-audio DT profile from supplied allocation data.

Offline only. Base/extent must come from independently verified stock allocation
provenance; this editor does not establish that backing or a live ownership lease.
It does not map, clear, copy, initialize or connect to hardware. The cold dynamic
profile in reserve_dtb.py remains separate and unchanged.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct

import reserve_dtb as dt

POOL_COMPAT = b"owner,mg186-aproc-retained-ram-v1\0"
DEVICE_COMPAT = b"owner,mg186-aproc-retained-v1\0"
DEVICE = "/owner-aproc-retained"
PAGE_BYTES = 0x1000
MIN_RAW_BYTES = 0x1047c00
MIN_PHYSICAL = 0x01000000
PHYSICAL_END = 0x80000000


def overlap(a, n, b, m):
    return a < b + m and b < a + n


def span(base, size):
    dt.require(type(base) is int and type(size) is int and
               0 <= base < 1 << 32 and 0 < size < 1 << 32 and
               size <= (1 << 32) - base,
               "invalid 32-bit physical span")
    return base, size


def layout(physical, raw_bytes):
    span(physical, raw_bytes)
    dt.require(physical >= MIN_PHYSICAL and physical % PAGE_BYTES == 0,
               "retained base must be page aligned and at least 0x01000000")
    dt.require(raw_bytes >= MIN_RAW_BYTES and raw_bytes % 4 == 0,
               "raw extent must cover the known layout and be word aligned")
    reserved_bytes = (raw_bytes + PAGE_BYTES - 1) & -PAGE_BYTES
    dt.require(physical + reserved_bytes <= PHYSICAL_END,
               "retained page cover exceeds supported physical range")
    return reserved_bytes


def retain(data, physical, raw_bytes, protected=()):
    """Preserve old DT semantics; add a fixed no-map pool and matching reservation.

    protected contains caller-supplied (physical,size) package footprints. It is
    not a complete package inventory unless the caller establishes that. Backing
    outside /memory is allowed; native setup must still verify real boot exclusion.
    """
    reserved_bytes = layout(physical, raw_bytes)
    protected = [span(*item) for item in protected]
    tree = dt.parse(data)
    nodes = tree.nodes()
    before = {p: dict(n.props) for p, n in nodes.items()}
    old_reservations = list(tree.reservations)
    # FDT reserve-map cells are u64, but this pinned non-LPAE ARM kernel passes
    # them to 32-bit phys_addr_t parameters. Reject values that would truncate
    # before comparing overlap in the target's address domain.
    for item in old_reservations:
        span(*item)
    dt.require(dt.scalar(tree.root.props.get("#address-cells")) == 1 and
               dt.scalar(tree.root.props.get("#size-cells")) == 1,
               "expected explicit 32-bit root address and size cells")
    dt.require(b"Mediatek,MT53xx" in tree.root.props.get("compatible", b"").split(b"\0"),
               "expected the archived MT53xx board compatible")
    dt.require(DEVICE not in nodes and dt.DEVICE not in nodes and dt.POOL not in nodes,
               "owner audio profile already exists")
    for path, node in nodes.items():
        compatibles = node.props.get("compatible", b"").split(b"\0")
        dt.require(POOL_COMPAT[:-1] not in compatibles and
                   DEVICE_COMPAT[:-1] not in compatibles and
                   b"owner,mg186-aproc-ram" not in compatibles and
                   b"owner,mg186-aproc" not in compatibles,
                   "owner audio profile already exists")

    phandles = set()
    ram = []
    for path, node in nodes.items():
        handles = [dt.scalar(node.props[p]) for p in ("phandle", "linux,phandle")
                   if p in node.props]
        if handles:
            dt.require(len(set(handles)) == 1 and 0 < handles[0] < 0xffffffff and
                       handles[0] not in phandles, "invalid or duplicate phandle")
            phandles.add(handles[0])
        if node.props.get("device_type") == b"memory\0":
            dt.require(path.count("/") == 1 and
                       node.props.get("status", b"okay\0") in (b"okay\0", b"ok\0"),
                       "unsupported memory placement or status")
            reg = node.props.get("reg", b"")
            dt.require(reg and len(reg) % 8 == 0, "invalid memory reg")
            ram.extend(span(*item) for item in struct.iter_unpack(">II", reg))
    dt.require(bool(ram), "no RAM ranges")
    ranges = sorted(ram)
    dt.require(all(a + n <= b for (a, n), (b, _) in zip(ranges, ranges[1:])),
               "overlapping RAM ranges")
    phandle = max(phandles, default=0) + 1
    dt.require(phandle < 0xffffffff, "phandle namespace exhausted")

    reserved = nodes.get("/reserved-memory")
    if reserved is None:
        reserved = dt.Node("reserved-memory", {"#address-cells": dt.word(1),
                           "#size-cells": dt.word(1), "ranges": b""})
        tree.root.children.append(reserved)
    else:
        dt.require(dt.scalar(reserved.props.get("#address-cells")) == 1 and
                   dt.scalar(reserved.props.get("#size-cells")) == 1 and
                   reserved.props.get("ranges") == b"" and
                   reserved.props.get("status", b"okay\0") in (b"okay\0", b"ok\0"),
                   "unsupported reserved-memory root")
    descendants = [p for p in nodes if p.startswith("/reserved-memory/")]
    dt.require(len(descendants) < 16, "reserved-memory table has no guaranteed free slot")
    dt.require(all(p.count("/") == 2 for p in descendants),
               "nested reserved-memory nodes are unsupported")

    conflicts = [(a, n, "reserve-map entry") for a, n in old_reservations]
    conflicts += [(a, n, "supplied package footprint") for a, n in protected]
    for path in descendants:
        reg = nodes[path].props.get("reg")
        if reg is not None:
            dt.require(reg and len(reg) % 8 == 0, "invalid reserved-memory reg")
            for item in struct.iter_unpack(">II", reg):
                a, n = span(*item)
                conflicts.append((a, n, path))
    chosen = nodes.get("/chosen")
    if chosen and ("linux,initrd-start" in chosen.props or "linux,initrd-end" in chosen.props):
        start = dt.scalar(chosen.props.get("linux,initrd-start"))
        end = dt.scalar(chosen.props.get("linux,initrd-end"))
        a, n = span(start, end - start)
        conflicts.append((a, n, "chosen initrd"))
    for a, n, origin in conflicts:
        dt.require(not overlap(physical, reserved_bytes, a, n),
                   "retained page cover overlaps " + origin)

    pool_name = f"owner-aproc-retained@{physical:x}"
    pool_path = "/reserved-memory/" + pool_name
    dt.require(pool_path not in nodes, "retained node already exists")
    reserved.children.append(dt.Node(pool_name, {
        "compatible": POOL_COMPAT, "reg": dt.word(physical) + dt.word(reserved_bytes),
        "no-map": b"", "owner,raw-bytes": dt.word(raw_bytes), "phandle": dt.word(phandle),
    }))
    tree.root.children.append(dt.Node(DEVICE[1:], {
        "compatible": DEVICE_COMPAT, "status": b"disabled\0",
        "memory-region": dt.word(phandle),
    }))
    # The static no-map scanner removes /memory coverage but does not itself
    # supply the dynamic allocator's memblock reservation. Keep both records.
    tree.reservations.append((physical, reserved_bytes))
    output = tree.encode()
    after = dt.parse(output)
    dt.require(all(after.nodes()[p].props == props for p, props in before.items()),
               "existing properties changed")
    dt.require(after.reservations == old_reservations + [(physical, reserved_bytes)],
               "unexpected reserve-map change")
    report = {
        "profile": "owner-aproc-retained-v1", "physical": physical,
        "raw_bytes": raw_bytes, "reserved_bytes": reserved_bytes,
        "padding_bytes": reserved_bytes - raw_bytes,
        "pool_path": pool_path, "phandle": phandle,
        "input_sha256": hashlib.sha256(data).hexdigest(),
        "output_sha256": hashlib.sha256(output).hexdigest(),
        "input_bytes": len(data), "output_bytes": len(output),
        "preserved_nodes": len(before), "preserved_reserve_entries": len(old_reservations),
        "ram_ranges": ram, "supplied_protected_ranges": protected,
        "consumer_disabled": True, "backing_verified": False,
        "boot_exclusion_verified": False, "package_coverage_verified": False,
        "hardware_access": False, "boot_image_assembled": False,
    }
    return output, report


def parse_span(text):
    try:
        a, n = text.split(":")
        return span(int(a, 0), int(n, 0))
    except (ValueError, TypeError) as error:
        raise argparse.ArgumentTypeError("expected BASE:BYTES physical span") from error


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, help="new standalone DTB; never overwritten")
    parser.add_argument("--base", required=True, type=lambda s: int(s, 0))
    parser.add_argument("--raw-bytes", required=True, type=lambda s: int(s, 0))
    parser.add_argument("--exclude", action="append", default=[], type=parse_span,
                        help="known package footprint BASE:BYTES; repeat as needed")
    args = parser.parse_args(argv)
    try:
        if os.path.lexists(args.output):
            raise ValueError("output already exists")
        flags = os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW | os.O_CLOEXEC
        with os.fdopen(os.open(args.input, flags), "rb") as source:
            info = os.fstat(source.fileno())
            if not stat.S_ISREG(info.st_mode) or not 40 <= info.st_size <= dt.MAX_BYTES:
                raise ValueError("expected bounded regular DTB input")
            data = source.read(dt.MAX_BYTES + 1)
        output, report = retain(data, args.base, args.raw_bytes, args.exclude)
        flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_CLOEXEC
        with os.fdopen(os.open(args.output, flags, 0o600), "wb") as target:
            target.write(output)
    except (OSError, ValueError) as error:
        parser.exit(1, str(error) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
