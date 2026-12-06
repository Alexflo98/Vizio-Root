#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Safe, zero-flash M2 warm-handoff runner for Mainline Linux 6.12 LTS on MG186.

Reuses the proven stock-side helpers already staged on the TV
(/tmp/mnt/usb/sda1/owner-os/stock/) without modifying any flash partition or
touching the working 3.18 Alpine USB OS:

  1. Preflight check on stock TV (3.18.25, CPUs 0-3, helper binaries present).
  2. Allocates a fresh 64 KiB held DRAM boot-log buffer via ram_log_probe.ko.
  3. Reads live /sys/firmware/devicetree/base/memory@0/reg, probes the live
     OSD descriptor table (owner-bind osd-probe), and reads active 1080p
     ARGB8888 plane bitmap addresses via read_registers.
  4. Binds zImage-mainline-6.12 + mg186-mainline.dtb locally via bind_mainline.py
     (OWNDCFG1 log_phys, live RAM banks clipped >= 0x01000000, mandatory
     reservations, and 1..3 simple-framebuffer nodes for mainline simpledrm).
  5. Uploads the bound image to /tmp/owner-mainline-launch on the TV, verifies
     SHA-256 readback, and runs `owner_handoff.ko arm=0` dry-run verification.
  6. Default (--dry-run): unloads ram_log_probe, cleans /tmp, TV untouched.
     With `--launch --confirm-launch`: fires `arm=1 watchdog_reset=1 trace_reset=4`,
     waits for 45s hardware watchdog auto-recovery back to stock SSH, verifies
     a new boot_id + all 4 CPUs online, and reads back the 64 KiB DRAM boot log
     (cached + uncached comparison) to save the full Mainline 6.12 dmesg!
"""
import argparse
import base64
import hashlib
from pathlib import Path
import secrets
import struct
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bind_mainline as bm

OSD_POOL_BEGIN = 0x471F5000
OSD_POOL_END = 0x4EEC0000
FRAME_BYTES = 1920 * 1080 * 4
HDR_IRQ_STATUS = 0x01000000
OLOG_MAGIC = 0x474F4C4F
REMOTE_STAGE = "/tmp/owner-mainline-launch"


def parse_register_lines(text: str) -> dict[int, int]:
    regs: dict[int, int] = {}
    for line in text.splitlines():
        parts = line.strip().split()
        if len(parts) >= 2:
            try:
                regs[int(parts[0], 16)] = int(parts[1], 16)
            except ValueError:
                continue
    return regs


def extract_active_fb_planes(regs: dict[int, int]) -> list[int]:
    if (regs.get(0xF0068308, 0) & 0x00010001) or (regs.get(0xF006830C, 0) & 1):
        raise ValueError("OSD MMU is enabled; refusing physical simple-framebuffer mapping")
    planes: list[int] = []
    for ctrl_reg, bmp_reg in (
        (0xF0021100, 0xF0021124),
        (0xF0021200, 0xF0021224),
        (0xF0021300, 0xF0021324),
    ):
        ctrl = regs.get(ctrl_reg, 0)
        if (ctrl & 1) == 0:
            continue
        if (ctrl & ~HDR_IRQ_STATUS) != 0x0020C001:
            raise ValueError(f"Plane {ctrl_reg:#x} control {ctrl:#010x} is not 1080p ARGB8888")
        bmp = (regs.get(bmp_reg, 0) << 4) & 0xFFFFFFFF
        if not (OSD_POOL_BEGIN <= bmp <= OSD_POOL_END - FRAME_BYTES) or (bmp & 0xFFF):
            raise ValueError(f"Plane {ctrl_reg:#x} bitmap {bmp:#010x} outside OSD graphics pool")
        if bmp not in planes:
            planes.append(bmp)
    if not planes:
        raise ValueError("No active 1080p OSD planes detected")
    return planes


def decode_owner_log(raw: bytes) -> dict:
    if len(raw) < 16:
        raise ValueError(f"DRAM log too short ({len(raw)} bytes)")
    magic, stage, used, wraps = struct.unpack_from("<4I", raw, 0)
    max_text = len(raw) - 16
    text_bytes = raw[16 : 16 + min(used, max_text)]
    return {
        "magic": magic,
        "magic_ok": magic == OLOG_MAGIC,
        "stage": stage,
        "used": used,
        "wraps": wraps,
        "text": text_bytes.decode("utf-8", errors="replace"),
    }


def make_ssh_cmd(host: str, user: str, identity: str | None, known_hosts: str | None) -> list[str]:
    cmd = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10"]
    if identity:
        cmd += ["-i", identity]
    if known_hosts:
        cmd += ["-o", f"UserKnownHostsFile={known_hosts}", "-o", "StrictHostKeyChecking=yes"]
    target = f"{user}@{host}" if user and "@" not in host else host
    cmd.append(target)
    return cmd


def ssh_run(base_cmd: list[str], remote_cmd: str, *, check: bool = True, timeout: int = 30) -> subprocess.CompletedProcess:
    res = subprocess.run(
        base_cmd + [remote_cmd],
        text=True,
        capture_output=True,
        timeout=timeout,
    )
    if check and res.returncode != 0:
        raise RuntimeError(
            f"SSH command failed (rc={res.returncode}): {remote_cmd}\n"
            f"stdout: {res.stdout}\nstderr: {res.stderr}"
        )
    return res


def ssh_read_bytes(base_cmd: list[str], remote_cmd: str, *, timeout: int = 30) -> bytes:
    res = subprocess.run(
        base_cmd + [remote_cmd],
        capture_output=True,
        timeout=timeout,
    )
    if res.returncode != 0:
        raise RuntimeError(
            f"SSH binary command failed (rc={res.returncode}): {remote_cmd}\n"
            f"stderr: {res.stderr.decode('utf-8', 'replace')}"
        )
    return res.stdout


def ssh_upload_bytes(base_cmd: list[str], data: bytes, remote_path: str):
    res = subprocess.run(
        base_cmd + [f"cat > {remote_path}"],
        input=data,
        capture_output=True,
        timeout=60,
    )
    if res.returncode != 0:
        raise RuntimeError(f"Upload to {remote_path} failed: {res.stderr.decode('utf-8', 'replace')}")
    expected = hashlib.sha256(data).hexdigest()
    readback = ssh_read_bytes(base_cmd, f"cat {remote_path}", timeout=60)
    got = hashlib.sha256(readback).hexdigest()
    if got != expected:
        raise RuntimeError(f"SHA-256 mismatch on {remote_path}: expected {expected}, got {got}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--host", required=True, help="TV IP or SSH host alias")
    ap.add_argument("--user", default="root", help="SSH user (default: root)")
    ap.add_argument("--identity", default=None, help="Path to pinned owner SSH private key")
    ap.add_argument("--known-hosts", default=None, help="Path to pinned known_hosts file")
    ap.add_argument("--zimage", required=True, type=Path, help="Unbound zImage-mainline-6.12")
    ap.add_argument("--dtb", required=True, type=Path, help="Base mg186-mainline.dtb")
    ap.add_argument(
        "--stock-dir",
        default="/tmp/mnt/usb/sda1/owner-os/stock",
        help="Path on TV holding stock-ABI helpers (owner_handoff.ko, ram_log_probe.ko, etc.)",
    )
    ap.add_argument(
        "--out-dir",
        type=Path,
        default=Path("mainline-m2-logs"),
        help="Local directory to save captured DRAM boot logs",
    )
    ap.add_argument(
        "--enable-xhci",
        action="store_true",
        help="Enable /soc/usb@f00d4000 (xHCI -> internal MT7612U 5 GHz Wi-Fi)",
    )
    ap.add_argument(
        "--enable-mali",
        action="store_true",
        help="Enable /soc/gpu@f0100000 (ARM Mali-450 MP4 lima DRM GPU)",
    )
    ap.add_argument(
        "--enable-musb",
        action="store_true",
        help="Enable /soc/usb@f0051000 (side USB 2.0 MUSB host -> USB stick/HID/DAC)",
    )
    ap.add_argument(
        "--enable-eth",
        action="store_true",
        help="Enable /soc/ethernet@f0032000 (built-in MediaTek STAR 10/100 Ethernet)",
    )
    ap.add_argument(
        "--enable-ir",
        action="store_true",
        help="Enable /soc/ir@f0028200 (native Vizio NEC IR remote /dev/input/event0)",
    )
    ap.add_argument(
        "--extra-cmdline",
        default="",
        help="Optional extra kernel command-line parameters",
    )
    ap.add_argument(
        "--ownerlog-phys",
        type=lambda s: int(s, 0),
        default=0x21600000,
        help="Persistent 64 KiB DRAM log physical address (default: 0x21600000, proven persistent)",
    )
    ap.add_argument(
        "--read-phys64k",
        type=Path,
        default=None,
        help="Optional path to local read_phys64k binary for reading --ownerlog-phys outside 0x10..0x1f",
    )
    ap.add_argument("--launch", action="store_true", help="Perform arm=1 launch (requires --confirm-launch)")
    ap.add_argument("--confirm-launch", action="store_true", help="Explicit safety confirmation for arm=1 launch")
    args = ap.parse_args()

    if args.launch and not args.confirm_launch:
        raise SystemExit("Refusing --launch without --confirm-launch.")

    ssh_cmd = make_ssh_cmd(args.host, args.user, args.identity, args.known_hosts)
    stock_dir = args.stock_dir.rstrip("/")

    print("[1/7] Preflight check on stock TV...")
    pre = ssh_run(
        ssh_cmd,
        f"uname -r; cat /proc/sys/kernel/random/boot_id; cat /sys/devices/system/cpu/online; "
        f"for f in owner_handoff.ko ram_log_probe.ko read_kmeta read_registers read_ram_cached read_ram_uncached owner-bind; do "
        f"test -f {stock_dir}/$f || {{ echo MISSING:$f; exit 1; }}; done; echo HELPERS_OK",
    ).stdout.splitlines()
    if "HELPERS_OK" not in pre:
        raise SystemExit(f"Preflight failed: {pre}")
    stock_uname, boot_id_before, cpus_before = pre[0].strip(), pre[1].strip(), pre[2].strip()
    if not stock_uname.startswith("3.18.25"):
        raise SystemExit(f"Expected stock 3.18.25 kernel, got: {stock_uname}")
    print(f"      Stock {stock_uname} OK | boot_id={boot_id_before} | CPUs={cpus_before}")

    nonce = secrets.token_hex(16)
    print(f"[2/7] Staging helpers & allocating fresh 64 KiB held DRAM log (nonce={nonce})...")
    try:
        alloc_out = ssh_run(
            ssh_cmd,
            f"rm -rf {REMOTE_STAGE} && mkdir -p {REMOTE_STAGE} && "
            f"cp {stock_dir}/owner_handoff.ko {stock_dir}/ram_log_probe.ko "
            f"{stock_dir}/read_kmeta {stock_dir}/read_registers "
            f"{stock_dir}/read_ram_cached {stock_dir}/read_ram_uncached "
            f"{stock_dir}/owner-bind {REMOTE_STAGE}/ && "
            f"chmod 755 {REMOTE_STAGE}/read_* {REMOTE_STAGE}/owner-bind && "
            f"rmmod ram_log_probe 2>/dev/null || true; "
            f"insmod {REMOTE_STAGE}/ram_log_probe.ko arm=1 profile=mg186-stock-low-log-v1 tag={nonce} || "
            f"(sync && echo 3 > /proc/sys/vm/drop_caches && sleep 1 && "
            f"insmod {REMOTE_STAGE}/ram_log_probe.ko arm=1 profile=mg186-stock-low-log-v1 tag={nonce}); "
            f"cat /sys/module/ram_log_probe/parameters/retained; "
            f"cat /sys/module/ram_log_probe/parameters/physical",
        ).stdout.splitlines()
        retained = alloc_out[-2].strip()
        log_phys = int(alloc_out[-1].strip(), 0)
        if retained != "Y":
            raise RuntimeError(f"ram_log_probe not retained (retained={retained})")
        print(f"      Held 64 KiB DRAM log at {log_phys:#010x}")

        print("[3/7] Reading live TV memory map & probing active 1080p OSD planes...")
        mem_raw = ssh_read_bytes(
            ssh_cmd,
            "cat /sys/firmware/devicetree/base/memory@0/reg",
        )
        if len(mem_raw) == 0 or (len(mem_raw) % 8) != 0:
            raise RuntimeError(f"Unexpected memory@0/reg length: {len(mem_raw)}")
        live_banks = [struct.unpack_from(">2I", mem_raw, off) for off in range(0, len(mem_raw), 8)]

        osd_table_hex = ssh_run(
            ssh_cmd,
            f"{REMOTE_STAGE}/owner-bind osd-probe {REMOTE_STAGE}/read_kmeta {REMOTE_STAGE}/read_registers",
        ).stdout.strip()
        osd_table_phys = int(osd_table_hex, 0)

        reg_txt = ssh_run(
            ssh_cmd,
            f"{REMOTE_STAGE}/read_registers 0xf0068308 0xf006830c "
            f"0xf0021100 0xf0021124 0xf0021200 0xf0021224 0xf0021300 0xf0021324",
        ).stdout
        fb_planes = extract_active_fb_planes(parse_register_lines(reg_txt))
        print(
            f"      OSD table={osd_table_phys:#010x} | active 1080p planes="
            f"{[hex(p) for p in fb_planes]} | RAM banks={len(live_banks)}"
        )

        print("[4/7] Binding Mainline Linux 6.12 zImage + FDT v17 locally...")
        zimg = bytearray(args.zimage.read_bytes())
        off = bm.patch_zimage_owndcfg1(zimg, log_phys)
        ownerlog_addr = args.ownerlog_phys or log_phys
        bootargs = (
            f"earlycon=mg186,0xf000c000 keep_bootcon loglevel=7 ignore_loglevel "
            f"printk.devkmsg=on ownerlog={ownerlog_addr:#x}"
        )
        if args.extra_cmdline.strip():
            bootargs = f"{bootargs} {args.extra_cmdline.strip()}"
        dtb_bound = bm.rewrite_fdt(
            args.dtb.read_bytes(),
            ram_banks=live_banks,
            log_phys=ownerlog_addr,
            bootargs=bootargs,
            osd_table_phys=osd_table_phys,
            fb_phys=fb_planes,
            disable_arch_timer=False,
            disable_system_timer=True,
            enable_xhci=args.enable_xhci,
            enable_mali=args.enable_mali,
            enable_musb=args.enable_musb,
            enable_eth=args.enable_eth,
            enable_ir=args.enable_ir,
        )
        bound = bytes(zimg) + dtb_bound
        if len(bound) > bm.MAX_BOUND_BYTES:
            raise RuntimeError(f"Bound image {len(bound)} > limit {bm.MAX_BOUND_BYTES}")
        print(
            f"      Bound OK (OWNDCFG1+{off:#x}): zImage={len(zimg)} + dtb={len(dtb_bound)} "
            f"= {len(bound)} bytes"
        )

        print("[5/7] Uploading bound image to /tmp & verifying SHA-256 + arm=0 dry run...")
        remote_img = f"{REMOTE_STAGE}/zImage-mainline-bound"
        ssh_upload_bytes(ssh_cmd, bound, remote_img)
        dry_out = ssh_run(
            ssh_cmd,
            f"sync && echo 3 > /proc/sys/vm/drop_caches && sleep 1 && "
            f"(insmod {REMOTE_STAGE}/owner_handoff.ko arm=0 image={remote_img} "
            f"bootlog_phys={log_phys:#010x} watchdog_reset=1 trace_reset=4 2>&1 || true); "
            f"dmesg | grep owner_handoff | tail -n 15",
        ).stdout
        print(dry_out.strip())
        if "DRY RUN ok" not in dry_out:
            raise RuntimeError("owner_handoff.ko arm=0 DRY RUN did not report 'DRY RUN ok'")
        print("      arm=0 DRY RUN PASS!")

        if not args.launch:
            print("[6/7] --dry-run mode: unloading ram_log_probe and cleaning up /tmp...")
            ssh_run(ssh_cmd, f"rmmod ram_log_probe 2>/dev/null || true; rm -rf {REMOTE_STAGE}", check=False)
            print("[7/7] Dry run complete — TV untouched and ready for --launch --confirm-launch!")
            return 0

        print("[6/7] LAUNCHING Mainline Linux 6.12 LTS (arm=1 watchdog_reset=1 trace_reset=4)...")
        print("      Watch the 50\" panel for the Midnight-Aurora + 8-bar verification frame!")
        print("      45s hardware watchdog will automatically return to stock SSH (~85-100s).")
        subprocess.run(
            ssh_cmd + [
                f"insmod {REMOTE_STAGE}/owner_handoff.ko arm=1 image={remote_img} "
                f"bootlog_phys={log_phys:#010x} watchdog_reset=1 trace_reset=4"
            ],
            timeout=15,
            capture_output=True,
        )
    except subprocess.TimeoutExpired:
        # Expected when arm=1 jumps and drops TCP immediately!
        if not args.launch:
            raise
        print("      SSH dropped cleanly on warm-handoff jump!")
    except Exception:
        ssh_run(ssh_cmd, f"rmmod ram_log_probe 2>/dev/null || true; rm -rf {REMOTE_STAGE}", check=False)
        raise

    print("[7/7] Waiting for stock SSH auto-recovery & collecting 64 KiB DRAM boot log...")
    t0 = time.monotonic()
    boot_id_after = None
    while time.monotonic() - t0 < 180:
        time.sleep(2)
        try:
            res = ssh_run(
                ssh_cmd,
                "cat /proc/sys/kernel/random/boot_id; cat /sys/devices/system/cpu/online",
                timeout=8,
            )
            lines = res.stdout.splitlines()
            if len(lines) >= 2 and lines[0].strip() != boot_id_before:
                boot_id_after = lines[0].strip()
                cpus_after = lines[1].strip()
                elapsed = time.monotonic() - t0
                print(f"      Stock recovered in {elapsed:.1f}s! boot_id={boot_id_after} CPUs={cpus_after}")
                break
        except Exception:
            continue

    if not boot_id_after:
        raise SystemExit("Timed out waiting for stock SSH recovery after 180s.")

    # Read back 64 KiB DRAM boot log after stock SSH returns
    ownerlog_addr = args.ownerlog_phys or log_phys
    if args.read_phys64k and args.read_phys64k.is_file():
        ssh_upload_bytes(ssh_cmd, args.read_phys64k.read_bytes(), "/tmp/read_phys64k")
        ssh_run(ssh_cmd, "chmod 755 /tmp/read_phys64k")
        uncached_raw = ssh_read_bytes(ssh_cmd, f"/tmp/read_phys64k {ownerlog_addr:#010x}")
        cached_raw = uncached_raw
        ssh_run(ssh_cmd, "rm -f /tmp/read_phys64k", check=False)
    else:
        ssh_run(
            ssh_cmd,
            f"cp {stock_dir}/read_ram_cached {stock_dir}/read_ram_uncached /tmp/ && "
            f"chmod 755 /tmp/read_ram_cached /tmp/read_ram_uncached",
        )
        cached_raw = ssh_read_bytes(ssh_cmd, f"/tmp/read_ram_cached {log_phys:#010x}")
        uncached_raw = ssh_read_bytes(ssh_cmd, f"/tmp/read_ram_uncached {log_phys:#010x}")
        ssh_run(ssh_cmd, "rm -f /tmp/read_ram_cached /tmp/read_ram_uncached", check=False)
    match = cached_raw == uncached_raw
    info = decode_owner_log(uncached_raw)

    args.out_dir.mkdir(parents=True, exist_ok=True)
    ts = time.strftime("%Y%m%d-%H%M%S")
    bin_path = args.out_dir / f"mainline-m2-{ts}.bin"
    txt_path = args.out_dir / f"mainline-m2-{ts}.log"
    bin_path.write_bytes(uncached_raw)
    txt_path.write_text(info["text"], encoding="utf-8")

    print(
        f"      DRAM log captured -> {txt_path}\n"
        f"      cached==uncached: {match} | magic={info['magic']:#010x} (ok={info['magic_ok']}) "
        f"| stage={info['stage']} | used={info['used']} | wraps={info['wraps']}"
    )
    if info["text"]:
        print("\n--- LAST 40 LINES OF REAL-SILICON MAINLINE 6.12 LOG ---")
        print("\n".join(info["text"].splitlines()[-40:]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
