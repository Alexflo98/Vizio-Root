#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
owner_ird.py — Native Vizio NEC IR Remote Control Daemon for MG186 Alpine OS.

Reads the MediaTek MT5886 PDWNC hardware IRRX block at 0xf0028200 via /dev/mem
(already initialized to Vizio NEC protocol by stock firmware before warm handoff):
  +0x200 IRCNT   : [7:0] bit count (0x20 = 32-bit NEC frame)
  +0x204 IRDATA0 : 32-bit NEC frame (~cmd << 24 | cmd << 16 | ~addr << 8 | addr)
  +0x214 IRCLR   : write 1 to clear hardware FIFO for the next keypress

Key mappings (Vizio NEC address 0x04):
  LEFT / RIGHT / CH- / CH+  -> cycle 1080p display modes
  OK / INFO                 -> jump to Wall Dashboard
  BACK / EXIT               -> toggle Night Clock <-> Wall Dashboard
  POWER (double-press < 3s) -> clean reboot-stock back to Vizio Bedroom Home
"""
from __future__ import annotations

import json
import mmap
import os
import struct
import subprocess
import time
from pathlib import Path

PDWNC_BASE = 0xF0028000
OFF_INTSTA = 0x040
OFF_INTCLR = 0x048
IRRX_IRQ_BIT = 0x2000
OFF_IRCNT = 0x200
OFF_IRDATA0 = 0x204
OFF_IRCLR = 0x218

MODE_FILE = Path("/tmp/owner-screen-mode")
IR_LAST_FILE = Path("/tmp/owner-ir-last.json")
MODES = ["dashboard", "night", "matrix", "starfield", "aurora", "photo", "terminal"]

# Standard Vizio NEC command codes (addr=0x04, ~addr=0xfb)
VIZIO_KEYS = {
    0x08: "POWER",
    0x45: "UP",
    0x46: "DOWN",
    0x47: "LEFT",
    0x48: "RIGHT",
    0x44: "OK",
    0x28: "BACK",
    0x2F: "EXIT",
    0x43: "MENU_HOME",
    0x00: "CH_UP",
    0x01: "CH_DOWN",
    0x02: "VOL_UP",
    0x03: "VOL_DOWN",
    0x09: "MUTE",
    0xAA: "INFO",
}


def read_mode() -> str:
    try:
        m = MODE_FILE.read_text(encoding="utf-8").strip()
        if m in MODES:
            return m
    except OSError:
        pass
    return "dashboard"


def write_mode(m: str) -> None:
    MODE_FILE.write_text(m + "\n", encoding="utf-8")
    subprocess.run(["/usr/local/bin/stay-awake", "on"], check=False, timeout=5)


def main() -> None:
    fd = os.open("/dev/mem", os.O_RDWR | os.O_SYNC)
    mm = mmap.mmap(fd, 4096, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=PDWNC_BASE)
    last_ts = 0.0
    last_power_ts = 0.0
    print("owner-ird: listening on PDWNC IRRX 0xf0028200 (Vizio NEC)", flush=True)
    try:
        # Clear any stale latch/IRQ on startup
        mm[OFF_IRCLR : OFF_IRCLR + 4] = struct.pack("<I", 1)
        mm[OFF_INTCLR : OFF_INTCLR + 4] = struct.pack("<I", IRRX_IRQ_BIT)
        while True:
            intsta = struct.unpack("<I", mm[OFF_INTSTA : OFF_INTSTA + 4])[0]
            cnt_reg = struct.unpack("<I", mm[OFF_IRCNT : OFF_IRCNT + 4])[0]
            bit_cnt = cnt_reg & 0xFF
            raw = struct.unpack("<I", mm[OFF_IRDATA0 : OFF_IRDATA0 + 4])[0]
            if (intsta & IRRX_IRQ_BIT) or bit_cnt != 0 or raw != 0:
                # Always clear BOTH IRCLR (+0x218) and PDWNC_INTCLR bit 13 (+0x048)
                # so 1-bit NEC repeat frames never wedge the hardware receiver.
                mm[OFF_IRCLR : OFF_IRCLR + 4] = struct.pack("<I", 1)
                mm[OFF_INTCLR : OFF_INTCLR + 4] = struct.pack("<I", IRRX_IRQ_BIT)
                now = time.monotonic()
                if bit_cnt >= 32 and raw != 0 and (now - last_ts >= 0.25):
                    last_ts = now
                    addr = raw & 0xFF
                    naddr = (raw >> 8) & 0xFF
                    cmd = (raw >> 16) & 0xFF
                    ncmd = (raw >> 24) & 0xFF
                    valid_nec = ((addr ^ naddr) == 0xFF) and ((cmd ^ ncmd) == 0xFF)
                    name = VIZIO_KEYS.get(cmd, f"KEY_0x{cmd:02X}") if valid_nec else "RAW"
                    action = "logged"

                    if valid_nec and addr == 0x04:
                        cur = read_mode()
                        idx = MODES.index(cur)
                        if name in ("RIGHT", "CH_UP", "DOWN"):
                            nxt = MODES[(idx + 1) % len(MODES)]
                            write_mode(nxt)
                            action = f"mode -> {nxt}"
                        elif name in ("LEFT", "CH_DOWN", "UP"):
                            nxt = MODES[(idx - 1) % len(MODES)]
                            write_mode(nxt)
                            action = f"mode -> {nxt}"
                        elif name in ("OK", "INFO"):
                            write_mode("dashboard")
                            action = "mode -> dashboard"
                        elif name in ("BACK", "EXIT"):
                            nxt = "night" if cur != "night" else "dashboard"
                            write_mode(nxt)
                            action = f"mode -> {nxt}"
                        elif name in ("POWER", "MENU_HOME"):
                            if now - last_power_ts < 3.0:
                                action = "reboot-stock"
                                IR_LAST_FILE.write_text(json.dumps({
                                    "ts": int(time.time()), "raw": f"0x{raw:08x}",
                                    "cmd": f"{cmd:02x}", "name": name, "action": action,
                                }), encoding="utf-8")
                                subprocess.run(["/usr/local/bin/reboot-stock"], check=False)
                                return
                            last_power_ts = now
                            action = "press again within 3s for reboot-stock"

                    info = {
                        "ts": int(time.time()),
                        "raw": f"0x{raw:08x}",
                        "addr": f"{addr:02x}",
                        "cmd": f"{cmd:02x}",
                        "name": name,
                        "action": action,
                    }
                    try:
                        IR_LAST_FILE.write_text(json.dumps(info), encoding="utf-8")
                    except OSError:
                        pass
                    print(f"IR {info}", flush=True)
            time.sleep(0.05)
    finally:
        mm.close()
        os.close(fd)


if __name__ == "__main__":
    main()
