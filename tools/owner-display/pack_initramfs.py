"""Build a deterministic newc archive, preserving the proven USB diagnostic."""
from pathlib import Path
import argparse
import struct


def entry(name, data=b"", mode=0o100755, rdevmajor=0, rdevminor=0, inode=1):
    name = name.encode() + b"\0"
    fields = (inode, mode, 0, 0, 1, 0, len(data), 0, 0,
              rdevmajor, rdevminor, len(name), 0)
    header = b"070701" + b"".join(f"{v:08x}".encode() for v in fields)
    head = header + name
    head += b"\0" * (-len(head) % 4)
    return head + data + b"\0" * (-len(data) % 4)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("artifacts", type=Path)
    p.add_argument("usb_init", type=Path)
    args = p.parse_args()
    b = args.artifacts
    files = {"init": (b / "display-init").read_bytes(),
             "usb-init": args.usb_init.read_bytes(),
             "simplefb.ko": (b / "simplefb.ko").read_bytes(),
             "owner_scanout.ko": (b / "owner_scanout.ko").read_bytes()}
    for name, data in files.items():
        assert data[:6] == b"\x7fELF\x01\x01", name
        assert struct.unpack_from("<H", data, 18)[0] == 40, name
    data = entry("dev", mode=0o40755) + entry("sys", mode=0o40755)
    data += entry("dev/console", mode=0o20600, rdevmajor=5, rdevminor=1)
    for i, (name, contents) in enumerate(files.items(), 4):
        data += entry(name, contents, inode=i)
    data += entry("TRAILER!!!", mode=0, inode=8)
    data += b"\0" * (-len(data) % 512)
    (b / "display-initramfs.cpio").write_bytes(data)
    print(f"Packed {len(data)} bytes with display init and original USB init")
