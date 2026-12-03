#!/usr/bin/env python3
"""Pack only the read-only clock probe and its PID 1 into a deterministic newc."""
import argparse
import struct
from pathlib import Path


def entry(name, data=b"", mode=0o100755, major=0, minor=0, inode=1):
    name = name.encode() + b"\0"
    fields = (inode, mode, 0, 0, 1, 0, len(data), 0, 0,
              major, minor, len(name), 0)
    head = b"070701" + b"".join(f"{n:08x}".encode() for n in fields) + name
    return head + b"\0" * (-len(head) % 4) + data + b"\0" * (-len(data) % 4)


def pack(directory):
    files = [("init", directory / "clock-init", 2),
             ("owner_clock_status.ko", directory / "owner_clock_status.ko", 1)]
    archive = entry("dev", mode=0o40755, inode=1)
    archive += entry("sys", mode=0o40755, inode=2)
    archive += entry("dev/console", mode=0o20600, major=5, minor=1, inode=3)
    for inode, (name, path, kind) in enumerate(files, 4):
        data = path.read_bytes()
        if (data[:6] != b"\x7fELF\x01\x01" or len(data) < 52 or
                struct.unpack_from("<HH", data, 16) != (kind, 40)):
            raise ValueError(f"Expected ARM32 ELF type {kind}: {path}")
        archive += entry(name, data, inode=inode)
    archive += entry("TRAILER!!!", mode=0, inode=6)
    return archive + b"\0" * (-len(archive) % 512)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    data = pack(args.directory)
    (args.directory / "clock-initramfs.cpio").write_bytes(data)
    print(f"Packed {len(data)} bytes: PID 1 and read-only clock module")
