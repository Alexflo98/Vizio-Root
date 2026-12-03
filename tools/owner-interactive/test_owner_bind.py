#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host integration test for owner_bind.c: compiles with ASan/UBSan and
round-trip validates its generated FDT v17 against reserve_dtb.parse()."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools/owner-audio"))
import reserve_dtb as FDT  # noqa: E402


def main():
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        bin_path = tmp / "owner-bind"
        subprocess.run(
            [
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O1",
                "-fsanitize=address,undefined",
                str(REPO_ROOT / "tools/owner-interactive/owner_bind.c"),
                "-o", str(bin_path),
            ],
            check=True,
        )

        fake_zimg = b"\xaa" * 256 + b"OWNDCFG1" + struct.pack("<6I", 0, 0, 0, 0, 0, 0) + b"\xbb" * 128
        z_path = tmp / "zImage"
        z_path.write_bytes(fake_zimg)

        mem_reg = bytes.fromhex("0000000032f300004000000006a0200066808000097f8000")
        m_path = tmp / "mem.reg"
        m_path.write_bytes(mem_reg)

        c_path = tmp / "cmdline"
        c_path.write_text(
            "root=/dev/mmcblk0p8 usbportusing=0,1,1,0 "
            "usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1 usbocgpio=-1:-1,404:0,-1:-1,-1:-1 "
            "usbhubrstgpio=-1:-1 debug\n"
        )

        out_path = tmp / "zImage-bound"
        stock_dtb = REPO_ROOT / "tools/owner-handoff/kernel-build/stock.dtb"
        trial = "0123456789abcdef0123456789abcdef"
        run_id = "0123456789abcdef0123456789abcdef"

        res = subprocess.run(
            [
                str(bin_path), "bind", str(z_path), str(stock_dtb),
                "0x17000000", "0x12258040", str(m_path), str(c_path),
                trial, run_id, str(out_path),
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        print(res.stdout.strip())

        bound = out_path.read_bytes()
        assert len(bound) > len(fake_zimg)
        assert struct.unpack_from("<I", bound, 256 + 8)[0] == 0x17000000
        assert bound[:264] == fake_zimg[:264]
        assert bound[268:len(fake_zimg)] == fake_zimg[268:]

        dtb_bytes = bound[len(fake_zimg):]
        parsed = FDT.parse(dtb_bytes)
        nodes = parsed.nodes()
        assert nodes["/memory@0"].props["reg"] == mem_reg
        chosen = nodes["/chosen"].props
        assert chosen["owner,display-test"] == b""
        assert chosen["owner,osd-table"] == struct.pack(">I", 0x12258040)
        assert "linux,initrd-start" not in chosen
        assert "linux,initrd-end" not in chosen
        bootargs = chosen["bootargs"].rstrip(b"\x00").decode("ascii")
        assert "ownerlog=0x17000000" in bootargs
        assert f"owner_run={run_id}" in bootargs
        assert "usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1" in bootargs
        assert (0, 0x01000000) in parsed.reservations
        assert (0x17000000, 0x10000) in parsed.reservations
        assert (0x12258000, 0x2000) in parsed.reservations

        # Verify refusing already-bound zImage
        bad = subprocess.run(
            [
                str(bin_path), "bind", str(out_path), str(stock_dtb),
                "0x18000000", "0x12258040", str(m_path), str(c_path),
                trial, run_id, str(tmp / "should-fail"),
            ],
            capture_output=True,
        )
        assert bad.returncode != 0
        print("owner_bind: all checks PASS (ASan+UBSan + FDT v17 round-trip)")


if __name__ == "__main__":
    main()
