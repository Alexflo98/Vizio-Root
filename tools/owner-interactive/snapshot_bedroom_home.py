#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
snapshot_bedroom_home.py — Phase 2 (Option B) reproducible snapshot & restore tool
for the Vizio V505-G9 (MG186) stock daily-driver Bedroom Home customization layer.

Captures (with SHA-256 manifest, zero secrets):
  - Native Loki Home templates (/vendor/3rd_rw/owner-ssh/loki-native-20261027/home/templates/)
  - Custom aurora wallpaper & assets (/vendor/3rd_rw/owner-ssh/loki-native-20261027/home/assets/)
  - owner-bootd & owner-linux launcher scripts (/vendor/3rd_rw/owner-ssh/owner-linux/)
  - systemd drop-ins / services (owner-bootd.service, loki-native)
  - Reversible firmware-update guard state

Usage:
  python3 tools/owner-interactive/snapshot_bedroom_home.py --snapshot
  python3 tools/owner-interactive/snapshot_bedroom_home.py --restore private/backups/bedroom-home-YYYYMMDD-HHMMSS.tar.gz
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
import tarfile
import time
from pathlib import Path

REMOTE_PATHS = [
    "/vendor/3rd_rw/owner-ssh/loki-native-20261027/home/templates",
    "/vendor/3rd_rw/owner-ssh/loki-native-20261027/home/assets",
    "/vendor/3rd_rw/owner-ssh/loki-native-20261027/COMMITTED",
    "/vendor/3rd_rw/owner-ssh/owner-linux",
    "/vendor/3rd_rw/owner-ssh/console/start.sh",
    "/etc/systemd/system/owner-bootd.service",
]


def ssh_cmd(host_alias: str, remote_cmd: str, capture: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(
        ["ssh", "-o", "ConnectTimeout=5", host_alias, remote_cmd],
        capture_output=capture,
        check=False,
    )


def ensure_stock_tv(host_alias: str) -> None:
    res = ssh_cmd(host_alias, "test -d /vendor/3rd_rw/owner-ssh/loki-native-20261027 && echo STOCK_OK")
    if res.returncode != 0 or b"STOCK_OK" not in res.stdout:
        raise RuntimeError(
            f"Target '{host_alias}' is not currently running stock Vizio firmware "
            "(reboot-stock first if the TV is in Alpine Owner Linux)."
        )


def do_snapshot(host_alias: str, out_dir: Path) -> Path:
    ensure_stock_tv(host_alias)
    out_dir.mkdir(parents=True, exist_ok=True)
    ts = time.strftime("%Y%m%d-%H%M%S")
    archive = out_dir / f"bedroom-home-{ts}.tar.gz"
    manifest_path = out_dir / f"bedroom-home-{ts}.manifest.json"

    existing_check = " ".join(f'"{p}"' for p in REMOTE_PATHS)
    remote = (
        f'PATHS=""; for p in {existing_check}; do [ -e "$p" ] && PATHS="$PATHS $p"; done; '
        'tar -czf - $PATHS 2>/dev/null'
    )
    proc = subprocess.run(
        ["ssh", "-o", "ConnectTimeout=5", host_alias, remote],
        capture_output=True,
        check=False,
    )
    if proc.returncode != 0 or not proc.stdout:
        raise RuntimeError(f"Remote tar failed (rc={proc.returncode}): {proc.stderr.decode('utf-8', 'ignore')}")

    archive.write_bytes(proc.stdout)
    entries = {}
    with tarfile.open(archive, "r:gz") as tf:
        for m in tf.getmembers():
            if m.isfile():
                f = tf.extractfile(m)
                data = f.read() if f else b""
                entries[m.name] = {
                    "bytes": len(data),
                    "sha256": hashlib.sha256(data).hexdigest(),
                }

    manifest = {
        "schema": "mg186-bedroom-home-snapshot-v1",
        "created_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "host": host_alias,
        "archive_sha256": hashlib.sha256(proc.stdout).hexdigest(),
        "file_count": len(entries),
        "files": entries,
    }
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Snapshot saved: {archive} ({len(proc.stdout)//1024} KiB, {len(entries)} files)")
    print(f"Manifest saved: {manifest_path}")
    return archive


def do_restore(host_alias: str, archive: Path, apply: bool) -> None:
    if not archive.is_file():
        raise FileNotFoundError(f"Snapshot not found: {archive}")
    ensure_stock_tv(host_alias)

    with tarfile.open(archive, "r:gz") as tf:
        names = [m.name for m in tf.getmembers() if m.isfile()]
    print(f"Verified archive {archive.name}: {len(names)} files.")
    if not apply:
        print("Dry-run mode (pass --apply to restore files and restart loki.service + owner-bootd.service).")
        for n in names[:25]:
            print(f"  /{n.lstrip('/')}")
        if len(names) > 25:
            print(f"  ... ({len(names) - 25} more)")
        return

    data = archive.read_bytes()
    proc = subprocess.run(
        [
            "ssh", "-o", "ConnectTimeout=5", host_alias,
            "tar -xzf - -C / && rm -f /vendor/3rd_rw/owner-ssh/loki-native-20261027/DISABLED "
            "&& systemctl daemon-reload "
            "&& systemctl restart owner-bootd.service 2>/dev/null || true "
            "&& systemctl restart loki.service && echo RESTORE_OK",
        ],
        input=data,
        capture_output=True,
        check=False,
    )
    if proc.returncode != 0 or b"RESTORE_OK" not in proc.stdout:
        raise RuntimeError(f"Restore failed: {proc.stderr.decode('utf-8', 'ignore')}")
    print("Bedroom Home snapshot restored and services restarted cleanly!")


def main() -> int:
    ap = argparse.ArgumentParser(description="Snapshot & restore Vizio V505-G9 stock Bedroom Home")
    ap.add_argument("--host", default="tv", help="SSH host alias for stock TV (default: tv)")
    ap.add_argument("--out-dir", default="private/backups", help="Local snapshot directory")
    ap.add_argument("--snapshot", action="store_true", help="Create a verified snapshot tarball")
    ap.add_argument("--restore", metavar="TARBALL", help="Restore a previously saved snapshot")
    ap.add_argument("--apply", action="store_true", help="Actually write files on --restore (default is dry-run)")
    args = ap.parse_args()

    if args.snapshot:
        do_snapshot(args.host, Path(args.out_dir))
        return 0
    if args.restore:
        do_restore(args.host, Path(args.restore), args.apply)
        return 0
    ap.print_help()
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
