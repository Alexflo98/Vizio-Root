#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""One-command repeatable warm-handoff runner for Vizio V505-G9 (MG186).

Automates the proven Nov 28 warm-handoff loop with zero per-boot compilation
and zero flash/eMMC writes:
  1. Preflight check on stock TV (pinned SSH host key, 3.18.25, CPUs 0-3, USB stick)
  2. Fresh held 64 KiB RAM log allocation + 32-hex nonce + cached/uncached baseline
  3. Live OSD metadata + 12 factory getter checks + 3-plane validation
  4. Zero-compile OWNDCFG1 zImage log-address bind + pure-Python zero-base FDT v17
  5. Upload to /tmp + SHA-256 readback + arm=0 dry-run verification
  6. (Only with --launch --confirm-launch) Watchdog-backed arm=1 launch,
     automatic recovery verification, and dual RAM + USB log collection.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import secrets
import struct
import subprocess
import sys
import time

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools/owner-trial"))
sys.path.insert(0, str(REPO_ROOT / "tools/owner-audio"))

import reserve_dtb as FDT  # noqa: E402
import assemble_mute as AM  # noqa: E402
import collect_tv_context as CTX  # noqa: E402

OWNDCFG_MAGIC = b"OWNDCFG1"
LOW_RAM_RESERVE_END = 0x01000000
RAM_LOG_SIZE = 0x00010000
OSD_TABLE_RESERVE_SIZE = 0x00002000
MAX_BOUND_IMAGE_BYTES = 4 * 1024 * 1024 - 4096
RAM_LOG_PROFILE = "mg186-stock-low-log-v1"

TRUSTY_BLACKLIST = (
    "trusty_driver_init,trusty_fiq_driver_init,tipc_init,"
    "trusty_irq_driver_init,trusty_virtio_driver_init"
)

USB_CMDLINE_KEYS = ("usbportusing", "usbpwrgpio", "usbocgpio", "usbhubrstgpio")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def ranges_overlap(a_start: int, a_size: int, b_start: int, b_size: int) -> bool:
    return a_start < b_start + b_size and b_start < a_start + a_size


def bind_zimage_log_phys(
    zimage: bytes,
    log_phys: int,
    *,
    expected_offset: int = None,
    expected_unpatched_sha256: str = None,
) -> tuple:
    """Patch the 4-byte log_phys slot inside OWNDCFG1 without recompiling."""
    if not (0x00800000 <= log_phys < 0x27000000) or (log_phys & 0xFFFF):
        raise ValueError(f"Invalid 64 KiB-aligned log_phys: {log_phys:#x}")
    if expected_unpatched_sha256 and sha256_bytes(zimage) != expected_unpatched_sha256:
        raise ValueError("Unpatched zImage SHA-256 mismatch against build manifest")
    pos = zimage.find(OWNDCFG_MAGIC)
    if pos < 0:
        raise ValueError("OWNDCFG1 config block not found in zImage")
    if zimage.find(OWNDCFG_MAGIC, pos + 1) >= 0:
        raise ValueError("Multiple OWNDCFG1 blocks found in zImage")
    if expected_offset is not None and pos != expected_offset:
        raise ValueError(f"OWNDCFG1 offset mismatch: found {pos:#x}, expected {expected_offset:#x}")
    if pos + 32 > len(zimage):
        raise ValueError("Truncated OWNDCFG1 block")
    existing_phys = struct.unpack_from("<I", zimage, pos + 8)[0]
    if existing_phys != 0:
        raise ValueError(
            f"Refusing to re-patch already-bound zImage (log_phys={existing_phys:#x})"
        )
    out = bytearray(zimage)
    struct.pack_into("<I", out, pos + 8, log_phys)
    return bytes(out), pos


def extract_live_usb_args(stock_cmdline: str) -> list:
    """Extract verified USB board GPIO arguments from stock /proc/cmdline."""
    found = {}
    for token in stock_cmdline.split():
        if "=" not in token:
            continue
        k, v = token.split("=", 1)
        if k in USB_CMDLINE_KEYS:
            if not re.fullmatch(r"[0-9,:-]+", v):
                raise ValueError(f"Unexpected characters in {k}={v}")
            found[k] = f"{k}={v}"
    missing = [k for k in USB_CMDLINE_KEYS if k not in found]
    if missing:
        raise ValueError(f"Stock cmdline missing USB GPIO args: {missing}")
    return [found[k] for k in USB_CMDLINE_KEYS]


def build_zerobase_dtb(
    base_dtb: bytes,
    *,
    memory_reg_bytes: bytes,
    log_phys: int,
    osd_table_phys: int,
    stock_cmdline: str,
    usb_trial: str,
    run_id: str,
    owner_ip: str = "",
) -> tuple:
    """Build a fresh zero-base per-boot DTB using pure-Python FDT v17."""
    if not (0x00800000 <= log_phys < 0x27000000) or (log_phys & 0xFFFF):
        raise ValueError(f"Invalid log_phys: {log_phys:#x}")
    if not (0x10000000 <= osd_table_phys <= 0x26FFE000) or (osd_table_phys & 0xF):
        raise ValueError(f"Invalid osd_table_phys: {osd_table_phys:#x}")
    if not re.fullmatch(r"[0-9a-f]{32}", usb_trial):
        raise ValueError("Invalid usb_trial (expected 32 lowercase hex chars)")
    if not re.fullmatch(r"[0-9a-f]{32}", run_id):
        raise ValueError("Invalid run_id (expected 32 lowercase hex chars)")

    osd_page = osd_table_phys & ~0xFFF
    if osd_table_phys - osd_page + 120 * 48 > OSD_TABLE_RESERVE_SIZE:
        raise ValueError("OSD region table exceeds 8 KiB page reservation")

    # Strict non-overlap checks between all three reserved regions.
    if ranges_overlap(0, LOW_RAM_RESERVE_END, log_phys, RAM_LOG_SIZE):
        raise ValueError("RAM log overlaps protected low RAM 0..0x01000000")
    if ranges_overlap(0, LOW_RAM_RESERVE_END, osd_page, OSD_TABLE_RESERVE_SIZE):
        raise ValueError("OSD table overlaps protected low RAM 0..0x01000000")
    if ranges_overlap(log_phys, RAM_LOG_SIZE, osd_page, OSD_TABLE_RESERVE_SIZE):
        raise ValueError("RAM log overlaps OSD descriptor table reservation")

    # Verify live memory map parses cleanly and covers both dynamic reservations.
    mem_ranges = AM.memory_ranges(memory_reg_bytes)
    if not AM.contains(mem_ranges, (log_phys, log_phys + RAM_LOG_SIZE)):
        raise ValueError("RAM log outside live /memory@0 ranges")
    if not AM.contains(mem_ranges, (osd_page, osd_page + OSD_TABLE_RESERVE_SIZE)):
        raise ValueError("OSD table outside live /memory@0 ranges")

    tree = FDT.parse(base_dtb)
    nodes = tree.nodes()
    if "/memory@0" not in nodes or "/chosen" not in nodes:
        raise ValueError("Base DTB missing /memory@0 or /chosen")

    nodes["/memory@0"].props["reg"] = memory_reg_bytes
    chosen = nodes["/chosen"].props
    chosen.pop("linux,initrd-start", None)
    chosen.pop("linux,initrd-end", None)
    chosen["owner,display-test"] = b""
    chosen["owner,osd-table"] = struct.pack(">I", osd_table_phys)

    usb_args = extract_live_usb_args(stock_cmdline)
    args = [
        "maxcpus=1",
        "vmalloc=384M",
        "rdinit=/init",
        "clk_ignore_unused",
        f"ownerlog=0x{log_phys:08x}",
        f"owner_trial={usb_trial}",
        f"owner_run={run_id}",
        f"initcall_blacklist={TRUSTY_BLACKLIST}",
        *usb_args,
    ]
    if owner_ip:
        if not re.fullmatch(r"[0-9.]+/[0-9]{1,2}", owner_ip):
            raise ValueError(f"Invalid owner_ip CIDR: {owner_ip}")
        args.append(f"owner_ip={owner_ip}")

    bootargs = " ".join(args)
    if len(bootargs.encode("ascii")) >= 1024:
        raise ValueError(f"bootargs too long ({len(bootargs)} >= 1024)")
    chosen["bootargs"] = bootargs.encode("ascii") + b"\x00"

    required_res = [
        (0, LOW_RAM_RESERVE_END),
        (log_phys, RAM_LOG_SIZE),
        (osd_page, OSD_TABLE_RESERVE_SIZE),
    ]
    existing = list(tree.reservations)
    for r in required_res:
        if r not in existing:
            existing.append(r)
    tree.reservations = existing

    encoded = tree.encode()
    # Round-trip sanity verification.
    check = FDT.parse(encoded)
    for r in required_res:
        assert r in check.reservations, f"Missing reservation {r} after encode"
    assert check.nodes()["/memory@0"].props["reg"] == memory_reg_bytes
    assert check.nodes()["/chosen"].props["owner,osd-table"] == struct.pack(">I", osd_table_phys)
    return encoded, bootargs, required_res


def decode_ram_log(buf: bytes, expected_nonce: str = None) -> dict:
    """Decode the 64 KiB retained RAM log buffer after watchdog recovery."""
    if len(buf) != RAM_LOG_SIZE:
        raise ValueError(f"Expected {RAM_LOG_SIZE} bytes, got {len(buf)}")
    magic_raw = buf[:4]
    magic_u32, stage, used, wraps = struct.unpack_from("<4I", buf, 0)

    if magic_u32 == 0x474F4C4F:  # "OLOG"
        payload = buf[16:]
        text_bytes = payload[: min(used, len(payload))] if wraps == 0 else payload
        return {
            "kind": "OLOG",
            "stage": stage,
            "used": used,
            "wraps": wraps,
            "text": text_bytes.decode("utf-8", errors="replace"),
        }
    if magic_u32 == 0x314D4853:  # "SHM1"
        return {"kind": "SHM1", "stage": stage, "used": used, "wraps": wraps, "text": ""}
    if magic_u32 == 0x3152444C:  # "LDR1"
        return {"kind": "LDR1", "stage": stage, "used": used, "wraps": wraps, "text": ""}
    if magic_u32 == 0x314E5254:  # "TRN1"
        return {"kind": "TRN1", "stage": stage, "used": used, "wraps": wraps, "text": ""}
    if expected_nonce and buf == expected_nonce.encode("ascii") * (RAM_LOG_SIZE // 32):
        return {"kind": "UNCHANGED_NONCE", "stage": 0, "used": 0, "wraps": 0, "text": ""}
    return {
        "kind": "UNKNOWN",
        "magic_hex": magic_raw.hex(),
        "stage": stage,
        "used": used,
        "wraps": wraps,
        "text": "",
    }


class SshTvTransport:
    """Strict pinned-key SSH transport to the TV (no user ssh_config)."""

    kind = "captured"

    def __init__(self, *, host: str, port: int, user: str, identity: Path,
                 known_hosts: Path, host_key_alias: str = None):
        self.host = host
        self.port = port
        self.user = user
        self.identity = Path(identity)
        self.known_hosts = Path(known_hosts)
        self.host_key_alias = host_key_alias

    def _base_ssh(self, timeout: int = 10) -> list:
        cmd = [
            "ssh",
            "-F", "/dev/null",
            "-i", str(self.identity),
            "-o", f"UserKnownHostsFile={self.known_hosts}",
            "-o", "StrictHostKeyChecking=yes",
            "-o", "IdentitiesOnly=yes",
            "-o", "BatchMode=yes",
            "-o", "LogLevel=ERROR",
            "-o", f"ConnectTimeout={timeout}",
            "-p", str(self.port),
        ]
        if self.host_key_alias:
            cmd += ["-o", f"HostKeyAlias={self.host_key_alias}"]
        cmd.append(f"{self.user}@{self.host}")
        return cmd

    def run(self, argv: list, *, max_bytes: int = 1048576, timeout: float = 15.0) -> bytes:
        """Compatible with collect_tv_context.collect().

        Stock TV lacks a sha256sum binary, so ['sha256sum', path] is verified
        by reading the exact remote file bytes back and hashing locally.
        """
        if len(argv) == 2 and argv[0] == "sha256sum":
            remote_path = argv[1]
            raw = self.run_shell(
                f"cat {self._sh_quote(remote_path)}",
                max_bytes=8 * 1024 * 1024,
                timeout=timeout,
            )
            return f"{sha256_bytes(raw)}  {remote_path}\n".encode("ascii")
        quoted = " ".join(self._sh_quote(a) for a in argv)
        return self.run_shell(quoted, max_bytes=max_bytes, timeout=timeout)

    def run_shell(self, script: str, *, max_bytes: int = 1048576, timeout: float = 20.0,
                  check: bool = True) -> bytes:
        res = subprocess.run(
            self._base_ssh(timeout=min(10, max(2, int(timeout)))) + [script],
            capture_output=True,
            timeout=timeout,
        )
        if check and res.returncode != 0:
            err = res.stderr.decode("utf-8", errors="replace").strip()
            raise RuntimeError(f"SSH command failed (rc={res.returncode}): {err}")
        if len(res.stdout) > max_bytes:
            raise RuntimeError(f"SSH output exceeded cap ({len(res.stdout)} > {max_bytes})")
        return res.stdout

    def upload_and_verify(self, local_path: Path, remote_path: str, mode: str = "0644") -> str:
        data = local_path.read_bytes()
        expected = sha256_bytes(data)
        cmd = self._base_ssh(timeout=10) + [
            f"cat > {self._sh_quote(remote_path)} && chmod {mode} {self._sh_quote(remote_path)}"
        ]
        res = subprocess.run(cmd, input=data, capture_output=True, timeout=60)
        if res.returncode != 0:
            raise RuntimeError(
                f"Upload failed for {remote_path}: {res.stderr.decode('utf-8', errors='replace')}"
            )
        readback = self.run_shell(
            f"cat {self._sh_quote(remote_path)}",
            max_bytes=max(len(data) + 64, 8 * 1024 * 1024),
            timeout=60,
        )
        actual = sha256_bytes(readback)
        if actual != expected:
            raise RuntimeError(
                f"Remote readback SHA-256 mismatch on {remote_path}: got {actual}, expected {expected}"
            )
        return expected

    @staticmethod
    def _sh_quote(s: str) -> str:
        return "'" + s.replace("'", "'\"'\"'") + "'"


def parse_dma_order10_free(buddyinfo: str) -> int:
    """Return number of free 4 MiB (order-10) blocks in zone DMA."""
    for line in buddyinfo.splitlines():
        if "zone" in line and "DMA" in line:
            parts = line.split()
            idx = parts.index("DMA")
            counts = [int(x) for x in parts[idx + 1:]]
            return counts[10] if len(counts) > 10 else 0
    return 0


def parse_ram_probe_sysfs(raw: str) -> dict:
    vals = {}
    for line in raw.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            vals[k.strip()] = v.strip()
    if vals.get("retained") != "Y":
        raise RuntimeError(f"ram_log_probe not retained: {vals}")
    phys = int(vals["physical"], 0)
    length = int(vals["length"], 0)
    if length != RAM_LOG_SIZE or (phys & 0xFFFF):
        raise RuntimeError(f"Unexpected ram_log_probe geometry: {vals}")
    return {"physical": phys, "length": length, "attempts": int(vals.get("attempts", "0"), 0)}


def orchestrate_run(args, transport) -> dict:
    """Execute the full repeatable warm-handoff run (dry-run or guarded launch)."""
    bundle = Path(args.artifacts).resolve()
    manifest_path = bundle / "build-manifest.json"
    if not manifest_path.is_file():
        raise FileNotFoundError(f"Missing {manifest_path}")
    build_manifest = json.loads(manifest_path.read_text())
    if build_manifest.get("schema") != "mg186-owner-interactive-bundle-v1":
        raise ValueError(f"Unsupported bundle schema: {build_manifest.get('schema')}")

    # Verify local bundle hashes before touching the TV.
    files = {}
    for rel, meta in build_manifest["files"].items():
        p = bundle / rel
        if not p.is_file():
            raise FileNotFoundError(f"Missing bundle file: {p}")
        digest = sha256_bytes(p.read_bytes())
        if digest != meta["sha256"]:
            raise ValueError(f"Bundle hash mismatch for {rel}: {digest} != {meta['sha256']}")
        files[rel] = p

    base_dtb_path = Path(args.base_dtb).resolve()
    base_dtb = base_dtb_path.read_bytes()
    factory = CTX.FactoryLayout(Path(args.dtv_driver).resolve().read_bytes())

    run_id = secrets.token_hex(16)
    nonce = secrets.token_hex(16)
    ts = time.strftime("%Y%m%d-%H%M%S")
    out_dir = Path(args.output_dir).resolve() / f"{ts}-{run_id[:12]}"
    out_dir.mkdir(parents=True, exist_ok=False)
    remote_dir = f"/tmp/owner-run-{run_id[:12]}"

    # 1. Preflight check on stock TV
    print(f"[1/6] Preflight check on TV ({args.host})...")
    pre_raw = transport.run_shell(
        "echo UNAME=$(uname -r); "
        "echo BOOT_ID=$(cat /proc/sys/kernel/random/boot_id); "
        "echo CPUS=$(cat /sys/devices/system/cpu/online); "
        "echo MODS=$(lsmod | awk 'NR>1{print $1}' | tr '\\n' ','); "
        f"echo TRIAL=$(cat {args.usb_mount}/MG186.ID); "
        "echo CMDLINE=$(cat /proc/cmdline); "
        "echo BUDDY_DMA=$(grep 'zone.*DMA' /proc/buddyinfo)"
    ).decode("utf-8")
    pre = {}
    for line in pre_raw.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            pre[k] = v.strip()
    if pre.get("UNAME") != "3.18.25":
        raise RuntimeError(f"Unexpected stock kernel: {pre.get('UNAME')}")
    if pre.get("CPUS") != "0-3":
        raise RuntimeError(f"Expected all 4 CPUs online (0-3), got {pre.get('CPUS')}")
    loaded_mods = [m for m in pre.get("MODS", "").split(",") if m]
    for stale in ("ram_log_probe", "owner_handoff"):
        if stale in loaded_mods:
            raise RuntimeError(f"Stale module still loaded on TV: {stale}")
    boot_id = pre["BOOT_ID"]
    usb_trial = pre["TRIAL"]
    stock_cmdline = pre["CMDLINE"]
    dma_ord10 = parse_dma_order10_free(pre.get("BUDDY_DMA", ""))
    print(f"      Stock 3.18.25 OK | boot_id={boot_id} | usb_trial={usb_trial} | DMA order-10 free={dma_ord10}")
    if dma_ord10 == 0:
        print("      NOTE: DMA order-10 free is 0 (fragmented after long uptime); will try drop_caches before alloc.")

    # 2..5. Allocate, capture, bind, stage, and dry-run (always clean up on pre-launch error)
    launched = False
    try:
        print(f"[2/6] Allocating fresh held 64 KiB RAM log (nonce={nonce[:12]}...)...")
        transport.run_shell(f"mkdir -p {remote_dir}")
        r_probe = f"{remote_dir}/ram_log_probe.ko"
        r_handoff = f"{remote_dir}/owner_handoff.ko"
        r_ram_c = f"{remote_dir}/read_ram_cached"
        r_ram_u = f"{remote_dir}/read_ram_uncached"
        r_kmeta = f"{remote_dir}/read_kmeta"
        r_regs = f"{remote_dir}/read_registers"

        transport.upload_and_verify(files["stock/ram_log_probe.ko"], r_probe, "0644")
        transport.upload_and_verify(files["stock/read_ram_cached"], r_ram_c, "0755")
        transport.upload_and_verify(files["stock/read_ram_uncached"], r_ram_u, "0755")
        sha_kmeta = transport.upload_and_verify(files["stock/read_kmeta"], r_kmeta, "0755")
        sha_regs = transport.upload_and_verify(files["stock/read_registers"], r_regs, "0755")

        insmod_cmd = (
            f"insmod {r_probe} arm=1 profile={RAM_LOG_PROFILE} tag={nonce} || "
            f"(sync; echo 3 > /proc/sys/vm/drop_caches; insmod {r_probe} arm=1 profile={RAM_LOG_PROFILE} tag={nonce})"
        )
        transport.run_shell(insmod_cmd)
        sysfs_raw = transport.run_shell(
            "for f in physical length retained attempts; do "
            "echo $f=$(cat /sys/module/ram_log_probe/parameters/$f); done"
        ).decode("ascii")
        alloc = parse_ram_probe_sysfs(sysfs_raw)
        log_phys = alloc["physical"]

        # Verify cached & uncached baseline match all 2048 nonce chunks.
        base_c = transport.run([r_ram_c, hex(log_phys)], max_bytes=RAM_LOG_SIZE)
        base_u = transport.run([r_ram_u, hex(log_phys)], max_bytes=RAM_LOG_SIZE)
        expected_pat = nonce.encode("ascii") * (RAM_LOG_SIZE // 32)
        if base_c != expected_pat or base_u != expected_pat:
            raise RuntimeError("Baseline RAM log readback did not match fresh nonce")
        print(f"      Held RAM log OK at {log_phys:#010x} (64 KiB cached+uncached verified)")

        # 3. Live OSD metadata + 12 factory getter checks via collect_tv_context
        print("[3/6] Capturing live OSD descriptors & verifying 12 factory getters...")
        ctx_dir = out_dir / "tv-context"
        ctx_report = CTX.collect(
            transport,
            ctx_dir,
            factory=factory,
            expected_boot_id=boot_id,
            expected_usb_trial=usb_trial,
            metadata_reader={"path": r_kmeta, "digest": sha_kmeta},
            register_reader={"path": r_regs, "digest": sha_regs},
            usb_mount=args.usb_mount,
            usb_device=args.usb_device,
        )
        osd_table_phys = int(ctx_report["table_physical"])
        memory_reg_bytes = (ctx_dir / "memory_reg.bin").read_bytes()
        print(f"      OSD table OK at {osd_table_phys:#010x} | 12/12 getters matched")

        # 4. Zero-compile per-boot binding (OWNDCFG1 + pure-Python zero-base FDT v17)
        print("[4/6] Binding zImage (OWNDCFG1) + zero-base DTB (pure Python)...")
        zimg_raw = files["owner/zImage-owner-interactive"].read_bytes()
        zimg_bound, cfg_off = bind_zimage_log_phys(
            zimg_raw,
            log_phys,
            expected_offset=build_manifest["owndcfg1_offset"],
            expected_unpatched_sha256=build_manifest["files"]["owner/zImage-owner-interactive"]["sha256"],
        )
        dtb_bound, bootargs, reservations = build_zerobase_dtb(
            base_dtb,
            memory_reg_bytes=memory_reg_bytes,
            log_phys=log_phys,
            osd_table_phys=osd_table_phys,
            stock_cmdline=stock_cmdline,
            usb_trial=usb_trial,
            run_id=run_id,
            owner_ip=args.owner_ip,
        )
        combined = zimg_bound + dtb_bound
        if len(combined) > MAX_BOUND_IMAGE_BYTES:
            raise RuntimeError(f"Bound image too large ({len(combined)} > {MAX_BOUND_IMAGE_BYTES})")
        bound_path = out_dir / "zImage-bound"
        bound_path.write_bytes(combined)
        bound_sha = sha256_bytes(combined)
        print(f"      Bound image: {len(combined)} bytes | sha256={bound_sha[:16]}... | OWNDCFG1@{cfg_off:#x}")

        # 5. Stage on TV + SHA-256 readback + arm=0 dry run
        print("[5/6] Staging on TV & running arm=0 dry run...")
        r_zimg = f"{remote_dir}/zImage-bound"
        transport.upload_and_verify(files["stock/owner_handoff.ko"], r_handoff, "0644")
        transport.upload_and_verify(bound_path, r_zimg, "0644")

        # Reclaim & compact fragmented page cache so order-10 (4 MiB) succeeds even after days of uptime.
        transport.run_shell(
            "sync; echo 3 > /proc/sys/vm/drop_caches; "
            "[ -w /proc/sys/vm/compact_memory ] && echo 1 > /proc/sys/vm/compact_memory || true"
        )

        dry_out = transport.run_shell(
            f"insmod {r_handoff} arm=0 image={r_zimg} bootlog_phys={log_phys:#x} "
            f"watchdog_reset=1 trace_reset=4 2>&1 || true; "
            "dmesg | grep owner_handoff | tail -n 10"
        ).decode("utf-8", errors="replace")
        if "DRY RUN ok" not in dry_out:
            raise RuntimeError(f"arm=0 dry run did not report DRY RUN ok:\n{dry_out}")
        print("      arm=0 DRY RUN PASS (symbols resolved, 4 MiB alloc succeeded, zImage valid)")
    except Exception:
        if not launched:
            try:
                transport.run_shell(
                    f"rmmod ram_log_probe 2>/dev/null || true; rm -rf {remote_dir}",
                    check=False,
                )
            except Exception:
                pass
        raise

    manifest = {
        "schema": "mg186-warm-boot-run-v1",
        "run_id": run_id,
        "nonce": nonce,
        "pre_boot_id": boot_id,
        "usb_trial": usb_trial,
        "log_phys": hex(log_phys),
        "osd_table_phys": hex(osd_table_phys),
        "owndcfg1_offset": cfg_off,
        "bound_image_bytes": len(combined),
        "bound_image_sha256": bound_sha,
        "bootargs": bootargs,
        "reservations": [[hex(a), hex(n)] for a, n in reservations],
        "mode": "launch" if args.launch else "dry-run",
    }

    if not args.launch:
        transport.run_shell(f"rmmod ram_log_probe && rm -rf {remote_dir}")
        manifest["dry_run_pass"] = True
        (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"[6/6] Dry run complete; ram_log_probe unloaded & cleaned. Saved: {out_dir}")
        return manifest

    if not args.confirm_launch:
        transport.run_shell(f"rmmod ram_log_probe && rm -rf {remote_dir}")
        raise RuntimeError("--launch also requires --confirm-launch as an explicit safety gate")

    # 6. Watchdog-backed arm=1 launch + recovery + dual RAM/USB log capture
    print("[6/6] Launching owner kernel (arm=1 watchdog_reset=1 trace_reset=4)...")
    t_launch = time.monotonic()
    try:
        transport.run_shell(
            f"insmod {r_handoff} arm=1 image={r_zimg} bootlog_phys={log_phys:#x} "
            f"watchdog_reset=1 trace_reset=4",
            timeout=15.0,
            check=False,
        )
    except subprocess.TimeoutExpired:
        pass  # Expected: stock kernel hands off and drops Wi-Fi/SSH immediately.

    print("      Handoff committed; waiting for stock TV SSH recovery...")
    deadline = time.monotonic() + args.recovery_timeout
    recovered_boot_id = None
    time.sleep(10)
    while time.monotonic() < deadline:
        try:
            chk = transport.run_shell(
                "echo BOOT_ID=$(cat /proc/sys/kernel/random/boot_id); "
                "echo CPUS=$(cat /sys/devices/system/cpu/online); "
                "echo MODS=$(lsmod | awk 'NR>1{print $1}' | tr '\\n' ',')",
                timeout=6.0,
            ).decode("utf-8")
            rec = dict(line.split("=", 1) for line in chk.splitlines() if "=" in line)
            if rec.get("BOOT_ID") and rec["BOOT_ID"].strip() != boot_id:
                recovered_boot_id = rec["BOOT_ID"].strip()
                rec_cpus = rec.get("CPUS", "").strip()
                rec_mods = [m for m in rec.get("MODS", "").split(",") if m]
                break
        except Exception:
            pass
        time.sleep(2)

    if not recovered_boot_id:
        raise RuntimeError(f"TV did not recover within {args.recovery_timeout}s!")
    elapsed_s = round(time.monotonic() - t_launch, 3)
    print(f"      Stock SSH recovered in {elapsed_s}s | new boot_id={recovered_boot_id} | CPUs={rec_cpus}")

    # Immediately read back cached + uncached 64 KiB RAM log before stock reuses it.
    rec_dir = f"/tmp/owner-rec-{run_id[:12]}"
    transport.run_shell(f"mkdir -p {rec_dir}")
    rr_c = f"{rec_dir}/read_ram_cached"
    rr_u = f"{rec_dir}/read_ram_uncached"
    transport.upload_and_verify(files["stock/read_ram_cached"], rr_c, "0755")
    transport.upload_and_verify(files["stock/read_ram_uncached"], rr_u, "0755")
    ram_c = transport.run([rr_c, hex(log_phys)], max_bytes=RAM_LOG_SIZE)
    ram_u = transport.run([rr_u, hex(log_phys)], max_bytes=RAM_LOG_SIZE)
    (out_dir / "ram-cached.bin").write_bytes(ram_c)
    (out_dir / "ram-uncached.bin").write_bytes(ram_u)
    decoded = decode_ram_log(ram_c, expected_nonce=nonce)
    (out_dir / "ram-boot.log").write_text(decoded["text"])

    # Pull USB OWNER-<run_id>.LOG and DONE.TXT if present.
    usb_log_path = f"{args.usb_mount}/OWNER-{run_id}.LOG"
    usb_log = transport.run_shell(f"cat {usb_log_path} 2>/dev/null || true", max_bytes=2 * 1024 * 1024)
    done_txt = transport.run_shell(f"cat {args.usb_mount}/DONE.TXT 2>/dev/null || true", max_bytes=4096)
    if usb_log:
        (out_dir / f"OWNER-{run_id}.LOG").write_bytes(usb_log)
    if done_txt:
        (out_dir / "DONE.TXT").write_bytes(done_txt)
    transport.run_shell(f"rm -rf {rec_dir}")

    manifest["recovery"] = {
        "elapsed_seconds": elapsed_s,
        "recovered_boot_id": recovered_boot_id,
        "cpus_online": rec_cpus,
        "clean_modules": not any(m in rec_mods for m in ("ram_log_probe", "owner_handoff")),
        "ram_cached_uncached_match": (ram_c == ram_u),
        "ram_log_kind": decoded["kind"],
        "ram_log_stage": decoded["stage"],
        "ram_log_bytes": decoded["used"],
        "ram_log_wraps": decoded["wraps"],
        "usb_log_bytes": len(usb_log),
        "done_txt": done_txt.decode("utf-8", errors="replace"),
    }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(
        f"      RAM log: {decoded['kind']} stage={decoded['stage']} bytes={decoded['used']} "
        f"cached==uncached:{ram_c == ram_u} | USB log: {len(usb_log)} bytes"
    )
    print(f"      Complete run bundle saved to: {out_dir}")
    return manifest


def parse_args(argv=None):
    p = argparse.ArgumentParser(description="MG186 one-command warm-handoff runner")
    p.add_argument("--host", required=True, help="TV IP address (e.g. <TV_IP>)")
    p.add_argument("--port", type=int, default=22)
    p.add_argument("--user", default="root")
    p.add_argument("--identity", required=True, help="Owner SSH private key path")
    p.add_argument("--known-hosts", required=True, help="Pinned known_hosts path")
    p.add_argument("--host-key-alias", default=None, help="HostKeyAlias if TV IP changed")
    p.add_argument("--artifacts", required=True, help="Downloaded owner-interactive-bundle directory")
    p.add_argument("--dtv-driver", required=True, help="Local archived stock dtv_driver.ko")
    p.add_argument(
        "--base-dtb",
        default=str(REPO_ROOT / "tools/owner-handoff/kernel-build/stock.dtb"),
        help="Base stock DTB template",
    )
    p.add_argument("--usb-mount", default="/tmp/mnt/usb/sda1")
    p.add_argument("--usb-device", default="/dev/sda1")
    p.add_argument("--owner-ip", default="", help="Optional static IP/CIDR for usb0/eth0 (e.g. <OWNER_IP>/24)")
    p.add_argument("--output-dir", default=str(REPO_ROOT / "private/runs"))
    p.add_argument("--launch", action="store_true", help="Perform arm=1 launch (default is safe dry-run)")
    p.add_argument("--confirm-launch", action="store_true", help="Explicit confirmation required with --launch")
    p.add_argument("--recovery-timeout", type=int, default=240, help="Seconds to wait for stock recovery")
    return p.parse_args(argv)


def main(argv=None):
    args = parse_args(argv)
    transport = SshTvTransport(
        host=args.host,
        port=args.port,
        user=args.user,
        identity=Path(args.identity),
        known_hosts=Path(args.known_hosts),
        host_key_alias=args.host_key_alias,
    )
    orchestrate_run(args, transport)


if __name__ == "__main__":
    main()
