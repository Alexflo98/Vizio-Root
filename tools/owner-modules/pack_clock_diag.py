#!/usr/bin/env python3
"""Pack one static ARM32 PID 1 and one ARM32 calibration module into fixed newc entries."""
import argparse
import stat
import struct
from pathlib import Path


INIT_NAME = "clock-diag-init"
MODULE_NAME = "owner_clock_diag.ko"
OUTPUT_NAME = "clock-diag-initramfs.cpio"
MODULE_LIMIT = 1048576
INIT_LIMIT = 16 * 1048576


def _bounded(data, offset, size, label):
    if offset > len(data) or size > len(data) - offset:
        raise ValueError(f"ELF {label} lies outside the file")


def validate_elf(data, kind):
    """Validate little-endian ELF32 ARM headers and all declared file ranges.

    PID 1 must be self-contained ET_EXEC; this archive provides no interpreter
    or shared libraries. Module validation checks ELF structure, not the kernel
    ABI, relocation support, module signature, or the diagnostic's behavior.
    """
    if kind not in (1, 2) or len(data) < 52:
        raise ValueError("Expected ELF32 ET_REL or ET_EXEC with a complete header")
    if data[:7] != b"\x7fELF\x01\x01\x01":
        raise ValueError("Expected little-endian ELF32 version 1")
    (etype, machine, version, entry_point, phoff, shoff, _flags, ehsize,
     phentsize, phnum, shentsize, shnum, shstrndx) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    if (etype, machine, version, ehsize) != (kind, 40, 1, 52):
        raise ValueError(f"Expected ARM32 ELF type {kind}, version 1, header size 52")
    if phnum == 0xFFFF or shstrndx == 0xFFFF:
        raise ValueError("Extended ELF table numbering is unsupported")
    if phnum:
        if phentsize != 32 or phoff < 52:
            raise ValueError("Malformed ELF program table")
        _bounded(data, phoff, phnum * phentsize, "program table")
    elif phoff:
        raise ValueError("ELF program offset without entries")
    if shnum:
        if shentsize != 40 or shoff < 52 or shstrndx >= shnum:
            raise ValueError("Malformed ELF section table")
        _bounded(data, shoff, shnum * shentsize, "section table")
    elif shoff or shstrndx:
        raise ValueError("Missing or extended ELF section table")

    executable_entry = False
    for i in range(phnum):
        ptype, offset, vaddr, _paddr, filesz, memsz, flags, align = struct.unpack_from(
            "<IIIIIIII", data, phoff + i * phentsize)
        _bounded(data, offset, filesz, "segment")
        if filesz > memsz or vaddr + memsz > 0x100000000:
            raise ValueError("Malformed ELF segment sizes")
        if align not in (0, 1) and (align & (align - 1) or (offset - vaddr) % align):
            raise ValueError("Malformed ELF segment alignment")
        if kind == 2 and ptype in (2, 3):
            raise ValueError("PID 1 must be static: dynamic/interpreter segments are forbidden")
        address = entry_point & ~1  # ARM or Thumb entry.
        if ptype == 1 and flags & 1 and vaddr <= address < vaddr + filesz:
            executable_entry = True
    if kind == 2 and (not phnum or not executable_entry):
        raise ValueError("PID 1 entry must lie in a file-backed executable load segment")
    if kind == 1 and (phnum or entry_point or not shnum or not shstrndx):
        raise ValueError("Module requires sections/names and no program table or entry point")

    sections = []
    for i in range(shnum):
        section = struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize)
        name, stype, _flags, _addr, offset, size, link, _info, align, entsize = section
        if stype != 8:  # SHT_NOBITS occupies memory, not file bytes.
            _bounded(data, offset, size, "section")
        if align and align & (align - 1):
            raise ValueError("Malformed ELF section alignment")
        if link >= shnum or (entsize and size % entsize):
            raise ValueError("Malformed ELF section link or entry size")
        if i == 0 and any(section):
            raise ValueError("Unsupported nonempty ELF null section")
        sections.append(section)
    if shstrndx:
        names = sections[shstrndx]
        if names[1] != 3 or not names[5]:
            raise ValueError("Section names must use a nonempty string table")
        strings = data[names[4]:names[4] + names[5]]
        if strings[0] != 0:
            raise ValueError("Malformed ELF section-name string table")
        for section in sections:
            name = section[0]
            if name >= len(strings) or b"\0" not in strings[name:]:
                raise ValueError("ELF section name is outside its string table")


def _input(directory, name, limit, kind):
    path = directory / name
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= limit:
        raise ValueError(f"Expected regular {name}, 1..{limit} bytes")
    data = path.read_bytes()
    if len(data) != info.st_size:
        raise ValueError(f"Input size changed while reading {name}")
    validate_elf(data, kind)
    return data


def entry(name, data=b"", mode=0o100755, major=0, minor=0, inode=1):
    """Encode one internal fixed-name entry, with reproducible zero metadata."""
    if name not in {"dev", "sys", "dev/console", "init", MODULE_NAME, "TRAILER!!!"}:
        raise ValueError("Unexpected archive entry name")
    encoded = name.encode("ascii") + b"\0"
    fields = (inode, mode, 0, 0, 1, 0, len(data), 0, 0,
              major, minor, len(encoded), 0)
    head = b"070701" + b"".join(f"{value:08x}".encode("ascii") for value in fields) + encoded
    return head + b"\0" * (-len(head) % 4) + data + b"\0" * (-len(data) % 4)


def pack(directory):
    directory = Path(directory)
    init = _input(directory, INIT_NAME, INIT_LIMIT, 2)
    module = _input(directory, MODULE_NAME, MODULE_LIMIT, 1)
    archive = entry("dev", mode=0o40755, inode=1)
    archive += entry("sys", mode=0o40755, inode=2)
    archive += entry("dev/console", mode=0o20600, major=5, minor=1, inode=3)
    archive += entry("init", init, inode=4)
    archive += entry(MODULE_NAME, module, mode=0o100644, inode=5)
    archive += entry("TRAILER!!!", mode=0, inode=6)
    return archive + b"\0" * (-len(archive) % 512)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    archive = pack(args.directory)
    output = args.directory / OUTPUT_NAME
    output.write_bytes(archive)
    print(f"Packed {len(archive)} bytes: /init and /{MODULE_NAME}; fixed console/directories")
