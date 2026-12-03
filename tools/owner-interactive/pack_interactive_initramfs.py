#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a deterministic newc CPIO initramfs for the MG186 interactive owner kernel."""
import argparse
from pathlib import Path
import struct

BUSYBOX_APPLETS = (
    "sh", "ash", "ls", "cat", "dmesg", "echo", "ps", "top", "uname", "uptime",
    "free", "df", "mount", "umount", "mkdir", "rm", "cp", "mv", "grep", "head",
    "tail", "wc", "hexdump", "ip", "ifconfig", "udhcpc", "ping", "clear", "vi",
    "sleep", "sync", "find", "chmod", "id", "pwd", "env", "date", "kill",
)

REBOOT_STOCK_SCRIPT = b"""#!/bin/sh
echo "Flushing filesystems and returning to stock Vizio firmware..."
sync
if [ -w /sys/module/owner_watchdog/parameters/action ]; then
    echo reboot > /sys/module/owner_watchdog/parameters/action
    sleep 5
fi
echo "owner_watchdog not available; waiting for hardware watchdog."
"""


def cpio_entry(name, mode, data=b"", *, rdev_major=0, rdev_minor=0, ino=1):
    name_bytes = name.encode("ascii") + b"\x00"
    header = (
        f"070701{ino:08x}{mode:08x}{0:08x}{0:08x}{1:08x}{0:08x}"
        f"{len(data):08x}{0:08x}{0:08x}{rdev_major:08x}{rdev_minor:08x}"
        f"{len(name_bytes):08x}{0:08x}"
    ).encode("ascii")
    out = bytearray(header + name_bytes)
    while len(out) % 4:
        out.append(0)
    out.extend(data)
    while len(out) % 4:
        out.append(0)
    return bytes(out)


def build_cpio(*, init_bin, fbterm_bin, busybox_bin, simplefb_ko, scanout_ko, watchdog_ko):
    entries = []
    ino = 1

    def add_dir(name, mode=0o040755):
        nonlocal ino
        entries.append(cpio_entry(name, mode, ino=ino))
        ino += 1

    def add_file(name, data, mode=0o100755):
        nonlocal ino
        entries.append(cpio_entry(name, mode, data, ino=ino))
        ino += 1

    def add_symlink(name, target):
        nonlocal ino
        entries.append(cpio_entry(name, 0o120777, target.encode("ascii"), ino=ino))
        ino += 1

    for d in ("dev", "proc", "sys", "tmp", "usb", "bin", "sbin", "usr", "usr/bin", "usr/sbin"):
        add_dir(d, 0o041777 if d == "tmp" else 0o040755)

    entries.append(cpio_entry("dev/console", 0o020600, rdev_major=5, rdev_minor=1, ino=ino))
    ino += 1

    add_file("init", Path(init_bin).read_bytes(), 0o100755)
    if fbterm_bin:
        add_file("bin/owner-fbterm", Path(fbterm_bin).read_bytes(), 0o100755)
    add_file("bin/busybox", Path(busybox_bin).read_bytes(), 0o100755)
    add_file("bin/reboot-stock", REBOOT_STOCK_SCRIPT, 0o100755)

    for applet in BUSYBOX_APPLETS:
        add_symlink(f"bin/{applet}", "busybox")

    add_file("simplefb.ko", Path(simplefb_ko).read_bytes(), 0o100644)
    add_file("owner_scanout.ko", Path(scanout_ko).read_bytes(), 0o100644)
    add_file("owner_watchdog.ko", Path(watchdog_ko).read_bytes(), 0o100644)

    entries.append(cpio_entry("TRAILER!!!", 0, ino=0))
    return b"".join(entries)


def main():
    p = argparse.ArgumentParser(description="Pack MG186 interactive owner initramfs")
    p.add_argument("--init", required=True)
    p.add_argument("--fbterm", default=None)
    p.add_argument("--busybox", required=True)
    p.add_argument("--simplefb", required=True)
    p.add_argument("--scanout", required=True)
    p.add_argument("--watchdog", required=True)
    p.add_argument("--output", required=True)
    args = p.parse_args()

    blob = build_cpio(
        init_bin=args.init,
        fbterm_bin=args.fbterm,
        busybox_bin=args.busybox,
        simplefb_ko=args.simplefb,
        scanout_ko=args.scanout,
        watchdog_ko=args.watchdog,
    )
    Path(args.output).write_bytes(blob)
    print(f"Packed {args.output}: {len(blob)} bytes")


if __name__ == "__main__":
    main()
