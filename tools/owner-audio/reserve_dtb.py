#!/usr/bin/env python3
"""Build a separate, offline MG186 DTB with a dynamic DSP RAM reservation.

Standard-library only. No image assembly, device access or boot metadata renewal.
The consumer stays disabled. A successful edit is not a successful allocation.
"""
import argparse
from dataclasses import dataclass, field
import hashlib
import json
from pathlib import Path
import struct

MAGIC = 0xD00DFEED
MAX_BYTES = 1024 * 1024
POOL = "/reserved-memory/owner-aproc-dma"
DEVICE = "/owner-aproc"
POOL_BYTES = 0x02000000
ALIGNMENT = 0x01000000
ALLOC_START = 0x01000000
ALLOC_END = 0x80000000
WORKSPACE_BYTES = 0x01048000


class InvalidTree(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise InvalidTree(message)


def word(value):
    return struct.pack(">I", value)


def scalar(value):
    require(value is not None and len(value) == 4, "expected one 32-bit cell")
    return struct.unpack(">I", value)[0]


@dataclass
class Node:
    name: str
    props: dict = field(default_factory=dict)
    children: list = field(default_factory=list)


@dataclass
class Tree:
    root: Node
    reservations: list
    boot_cpu: int = 0

    def nodes(self):
        def walk(node, path):
            yield path, node
            for child in node.children:
                yield from walk(child, path.rstrip("/") + "/" + child.name)
        return dict(walk(self.root, "/"))

    def encode(self):
        strings = bytearray()
        offsets = {}
        tokens = bytearray()

        def padded(data):
            return data + b"\0" * (-len(data) % 4)

        def emit(node):
            tokens.extend(word(1) + padded(node.name.encode("ascii") + b"\0"))
            for name, value in node.props.items():
                if name not in offsets:
                    offsets[name] = len(strings)
                    strings.extend(name.encode("ascii") + b"\0")
                tokens.extend(word(3) + word(len(value)) + word(offsets[name]))
                tokens.extend(padded(value))
            for child in node.children:
                emit(child)
            tokens.extend(word(2))

        emit(self.root)
        tokens.extend(word(9))
        reserve = b"".join(struct.pack(">QQ", *r) for r in self.reservations)
        reserve += b"\0" * 16
        off_struct = 40 + len(reserve)
        off_strings = off_struct + len(tokens)
        header = struct.pack(">10I", MAGIC, off_strings + len(strings), off_struct,
                             off_strings, 40, 17, 16, self.boot_cpu,
                             len(strings), len(tokens))
        result = header + reserve + tokens + strings
        # Apply the same strict bounds and grammar checks to generated output.
        parse(result)
        return result


def parse(data):
    """Strict, bounded FDT v17 reader; reject ambiguous or unsupported inputs.

    Preserve every property byte, node order, reserve-map entry and boot CPU.
    Padding, NOP tokens and string-table storage order are not semantic data.
    No native parser sees an unchecked pointer from the input.
    """
    require(40 <= len(data) <= MAX_BYTES, "DTB size outside supported bounds")
    magic, total, st, ss, rs, version, last, cpu, ns, nt = struct.unpack_from(">10I", data)
    require(magic == MAGIC and total == len(data), "expected exactly one standalone DTB")
    require(version == 17 and last == 16, "only FDT version 17/16 is supported")
    require(st % 4 == 0 and rs % 8 == 0 and nt % 4 == 0, "misaligned DTB block")
    require(st >= 40 and ss >= 40 and rs >= 40 and ns > 0 and nt >= 16,
            "invalid DTB block")
    require(st + nt <= total and ss + ns <= total, "DTB block extends past input")
    reservations = []
    pos = rs
    while True:
        require(pos + 16 <= total, "unterminated reserve map")
        base, size = struct.unpack_from(">QQ", data, pos)
        pos += 16
        if not size:
            require(base == 0, "invalid reserve-map terminator")
            break
        require(base + size <= 1 << 64, "reserve-map address overflow")
        reservations.append((base, size))
    blocks = sorted([(0, 40), (rs, pos), (st, st + nt), (ss, ss + ns)])
    require(all(a[1] <= b[0] for a, b in zip(blocks, blocks[1:])), "overlapping DTB blocks")
    strings = data[ss:ss + ns]
    pos, end = st, st + nt
    stack, child_started = [], []
    root = None

    def cstring(buf, start, limit):
        zero = buf.find(b"\0", start, limit)
        require(zero >= 0, "unterminated name")
        try:
            name = buf[start:zero].decode("ascii")
        except UnicodeDecodeError as exc:
            raise InvalidTree("non-ASCII name") from exc
        require(all(33 <= ord(c) <= 126 for c in name) and "/" not in name,
                "unsupported name")
        return name, zero + 1

    while pos < end:
        token = struct.unpack_from(">I", data, pos)[0]
        pos += 4
        if token == 1:
            require(len(stack) < 64, "excessive tree depth")
            name, pos = cstring(data, pos, end)
            pos = (pos + 3) & ~3
            require(pos <= end, "truncated node padding")
            node = Node(name)
            if stack:
                require(name and all(c.name != name for c in stack[-1].children),
                        "empty or duplicate child name")
                stack[-1].children.append(node)
                child_started[-1] = True
            else:
                require(root is None and name == "", "invalid root node")
                root = node
            stack.append(node)
            child_started.append(False)
        elif token == 2:
            require(bool(stack), "unmatched end-node")
            stack.pop()
            child_started.pop()
        elif token == 3:
            require(bool(stack) and not child_started[-1], "property outside node or after children")
            require(pos + 8 <= end, "truncated property header")
            length, nameoff = struct.unpack_from(">II", data, pos)
            pos += 8
            require(nameoff < ns and pos + length <= end, "property outside DTB bounds")
            name, _ = cstring(strings, nameoff, ns)
            require(name and name not in stack[-1].props, "empty or duplicate property")
            stack[-1].props[name] = data[pos:pos + length]
            pos = (pos + length + 3) & ~3
            require(pos <= end, "truncated property padding")
        elif token == 4:
            continue
        elif token == 9:
            require(root is not None and not stack and pos == end, "invalid end of tree")
            return Tree(root, reservations, cpu)
        else:
            raise InvalidTree("unknown FDT token")
    raise InvalidTree("missing end-of-tree token")


def reserve(data, owner_arena=False):
    tree = parse(data)
    nodes = tree.nodes()
    before = {p: dict(n.props) for p, n in nodes.items()}
    require(scalar(tree.root.props.get("#address-cells")) == 1 and
            scalar(tree.root.props.get("#size-cells")) == 1,
            "MG186 builder requires explicit 32-bit root address and size cells")
    # Do not silently manufacture a reservation on an unrelated board.
    require(b"Mediatek,MT53xx" in tree.root.props.get("compatible", b"").split(b"\0"),
            "expected the archived MT53xx board compatible")
    require(POOL not in nodes and DEVICE not in nodes, "owner audio nodes already exist")
    phandles = set()
    for node in nodes.values():
        handles = [scalar(node.props[p]) for p in ("phandle", "linux,phandle") if p in node.props]
        if handles:
            require(len(set(handles)) == 1 and 0 < handles[0] < 0xffffffff and
                    handles[0] not in phandles, "invalid, conflicting or duplicate phandle")
            phandles.add(handles[0])
    phandle = max(phandles, default=0) + 1
    require(phandle < 0xffffffff, "phandle namespace exhausted")
    ram = []
    for path, node in nodes.items():
        if node.props.get("device_type") != b"memory\0":
            continue
        require(path.count("/") == 1 and node.props.get("status", b"okay\0") in
                (b"okay\0", b"ok\0"), "unsupported memory node placement or status")
        reg = node.props.get("reg", b"")
        require(reg and len(reg) % 8 == 0, "invalid memory reg")
        for base, size in struct.iter_unpack(">II", reg):
            require(size > 0 and base + size <= 1 << 32, "invalid RAM range")
            ram.append((base, size))
    require(bool(ram), "no RAM ranges")
    ranges = sorted(ram)
    require(all(a + n <= b for (a, n), (b, _) in zip(ranges, ranges[1:])), "overlapping RAM ranges")
    # Only a necessary fit check. Boot memblock owns the final allocation decision.
    require(any(((max(base, ALLOC_START) + ALIGNMENT - 1) & -ALIGNMENT) + POOL_BYTES <=
                min(base + size, ALLOC_END) for base, size in ram), "no RAM range can fit the pool")
    reserved = nodes.get("/reserved-memory")
    if reserved is None:
        reserved = Node("reserved-memory", {"#address-cells": word(1),
                        "#size-cells": word(1), "ranges": b""})
        tree.root.children.append(reserved)
    else:
        require(scalar(reserved.props.get("#address-cells")) == 1 and
                scalar(reserved.props.get("#size-cells")) == 1 and
                reserved.props.get("ranges") == b"", "unsupported reserved-memory root")
        require(reserved.props.get("status", b"okay\0") in (b"okay\0", b"ok\0"),
                "disabled reserved-memory root")
    # The exact 3.18 scanner does not skip grandchildren. Conservatively count
    # every existing descendant toward its fixed 16-entry array.
    existing = sum(p.startswith("/reserved-memory/") for p in nodes)
    require(existing < 16, "kernel reserved-memory table has no guaranteed free slot")
    reserved.children.append(Node("owner-aproc-dma", {
        "compatible": b"owner,mg186-aproc-ram\0" if owner_arena else b"shared-dma-pool\0", "no-map": b"",
        "size": word(POOL_BYTES), "alignment": word(ALIGNMENT),
        "alloc-ranges": word(ALLOC_START) + word(ALLOC_END - ALLOC_START),
        "phandle": word(phandle),
    }))
    tree.root.children.append(Node("owner-aproc", {
        "compatible": b"owner,mg186-aproc\0", "status": b"disabled\0",
        "memory-region": word(phandle), "owner,layout": b"mg186-primary-v1\0",
    }))
    result = tree.encode()
    after = parse(result)
    require(all(after.nodes()[p].props == props for p, props in before.items()),
            "existing properties changed")
    require(after.reservations == tree.reservations, "reserve map changed")
    report = dict(input_sha256=hashlib.sha256(data).hexdigest(),
                  output_sha256=hashlib.sha256(result).hexdigest(),
                  input_bytes=len(data), output_bytes=len(result),
                  pool_bytes=POOL_BYTES, alignment=ALIGNMENT,
                  alloc_range=[ALLOC_START, ALLOC_END], workspace_bytes=WORKSPACE_BYTES,
                  phandle=phandle, preserved_nodes=len(before),
                  preserved_reserve_entries=len(tree.reservations),
                  ram_ranges=ram, consumer_disabled=True, dynamic_allocation_verified=False,
                  hardware_access=False, boot_image_assembled=False)
    if owner_arena:
        report["exclusive_owner_arena"] = True
    return result, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="standalone FDT v17 DTB")
    parser.add_argument("output", type=Path, help="new DTB; existing paths are rejected")
    parser.add_argument("--owner-arena", action="store_true",
                        help="dedicated owner RAM API pool; requires kernel/install_ram.py")
    args = parser.parse_args()
    try:
        # Bound the read itself, including a concurrently growing input file.
        with args.input.open("rb") as stream:
            data = stream.read(MAX_BYTES + 1)
        result, report = reserve(data, owner_arena=args.owner_arena)
        with args.output.open("xb") as stream:
            stream.write(result)
    except (OSError, ValueError) as exc:
        parser.exit(1, str(exc) + "\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
