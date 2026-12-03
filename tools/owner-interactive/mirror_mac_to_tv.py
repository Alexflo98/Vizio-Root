#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
mirror_mac_to_tv.py — Zero-dependency live screen mirroring from the owner's Mac
to a 50" Vizio V505-G9 running Alpine Owner Linux + owner-webd (http://<TV_IP>:8080).

Usage:
  python3 tools/owner-interactive/mirror_mac_to_tv.py --host <TV_IP>
  python3 tools/owner-interactive/mirror_mac_to_tv.py --host <TV_IP> --fps 4 --display 1
  python3 tools/owner-interactive/mirror_mac_to_tv.py --host <TV_IP> --once

Press Ctrl+C to stop mirroring and return the TV to the Wall Dashboard.
"""
from __future__ import annotations

import argparse
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import urllib.request

STOP = False


def on_sig(_sig, _frame) -> None:
    global STOP
    STOP = True


def post_json(url: str, obj: dict) -> None:
    data = json.dumps(obj).encode("utf-8")
    req = urllib.request.Request(url, data=data, headers={"Content-Type": "application/json"}, method="POST")
    with urllib.request.urlopen(req, timeout=5) as resp:
        resp.read()


def main() -> int:
    ap = argparse.ArgumentParser(description="Live Mac screen mirroring to MG186 Alpine TV")
    ap.add_argument("--host", required=True, help="TV IP address (e.g. <TV_IP>)")
    ap.add_argument("--port", type=int, default=8080, help="owner-webd port (default: 8080)")
    ap.add_argument("--display", type=int, default=1, help="macOS display index for screencapture -D (default: 1)")
    ap.add_argument("--fps", type=float, default=3.0, help="target frames per second (default: 3.0)")
    ap.add_argument("--width", type=int, default=1280, help="transfer width before TV 1080p scale (default: 1280)")
    ap.add_argument("--once", action="store_true", help="push a single screenshot and exit")
    args = ap.parse_args()

    signal.signal(signal.SIGINT, on_sig)
    signal.signal(signal.SIGTERM, on_sig)

    base_url = f"http://{args.host}:{args.port}"
    frame_url = f"{base_url}/api/mirror-frame"
    interval = 1.0 / max(0.2, args.fps)

    print(f"Mirroring Mac display {args.display} -> {base_url} (target {args.fps:.1f} fps, Ctrl+C to stop)...")
    with tempfile.TemporaryDirectory(prefix="mac_tv_mirror_") as td:
        raw_jpg = os.path.join(td, "cap.jpg")
        scaled_jpg = os.path.join(td, "scaled.jpg")
        frames = 0
        t0 = time.monotonic()

        while not STOP:
            step_t0 = time.monotonic()
            rc = subprocess.run(
                ["screencapture", "-x", "-C", "-D", str(args.display), "-t", "jpg", raw_jpg],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                check=False,
            ).returncode
            if rc != 0 or not os.path.exists(raw_jpg):
                print("screencapture failed (grant Screen Recording permission to Terminal if prompted).", file=sys.stderr)
                return 1

            subprocess.run(
                ["sips", "--resampleWidth", str(args.width), "-s", "formatOptions", "72",
                 raw_jpg, "--out", scaled_jpg],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                check=False,
            )
            src_path = scaled_jpg if os.path.exists(scaled_jpg) else raw_jpg
            with open(src_path, "rb") as f:
                payload = f.read()

            req = urllib.request.Request(frame_url, data=payload, method="POST")
            try:
                with urllib.request.urlopen(req, timeout=5) as resp:
                    resp.read()
                frames += 1
                elapsed = time.monotonic() - t0
                if frames == 1 or frames % 10 == 0:
                    print(f"  frame #{frames} ({len(payload)//1024} KB, avg {frames/max(0.1,elapsed):.2f} fps)")
            except Exception as exc:
                print(f"  send error: {exc}", file=sys.stderr)
                time.sleep(1.0)

            if args.once:
                break
            dt = time.monotonic() - step_t0
            if dt < interval:
                time.sleep(interval - dt)

    if not args.once:
        print("\nStopping mirror and returning TV to Wall Dashboard...")
        try:
            post_json(f"{base_url}/api/mode", {"mode": "dashboard"})
        except Exception:
            pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
