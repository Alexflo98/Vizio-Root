#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Deploy the MG186 Alpine ARMv7 USB Live OS + TV-side owner-bootd launcher +
revamped Bedroom Home Loki UI (custom 1080p aurora wallpaper, glass segmented
nav dock, clock card, double-halo focus glow, color-coded badges, and Owner
Linux tile) with full timestamped backup for instant rollback.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
import zlib

REPO_ROOT = Path(__file__).resolve().parents[2]
HOME_DIR = "/vendor/3rd_rw/owner-ssh/loki-native-20261027/home"
HOME_TEMPLATES_DIR = HOME_DIR + "/templates"
HOME_ASSETS_DIR = HOME_DIR + "/assets"
OWNER_LINUX_DIR = "/vendor/3rd_rw/owner-ssh/owner-linux"
USB_OS_DIR = "/tmp/mnt/usb/sda1/owner-os"


def generate_aurora_wallpaper_png(width: int = 1920, height: int = 1080) -> bytes:
    """Generate a crisp 1920x1080 midnight-aurora atmospheric PNG (pure stdlib).

    Uses 4x downsampled smooth radial gradients + subtle Bayer-like dithering
    to eliminate 8-bit banding on a 50-inch TV panel, with a frosted bottom
    footer rail baked cleanly into the backdrop.
    """
    # Compute smooth field at 480x270 (4x4 upscaled cleanly via bilinear interp)
    sw, sh = width // 4, height // 4
    grid_r = [[0.0] * (sw + 1) for _ in range(sh + 1)]
    grid_g = [[0.0] * (sw + 1) for _ in range(sh + 1)]
    grid_b = [[0.0] * (sw + 1) for _ in range(sh + 1)]

    for sy in range(sh + 1):
        ny = sy / sh
        for sx in range(sw + 1):
            nx = sx / sw
            # Base deep obsidian-navy vertical gradient
            r = 6.0 + 6.0 * (1.0 - ny)
            g = 11.0 + 10.0 * (1.0 - ny)
            b = 22.0 + 18.0 * (1.0 - ny)

            # Upper-left aurora emerald/teal glow
            d1 = ((nx - 0.14) / 0.52) ** 2 + ((ny - 0.08) / 0.48) ** 2
            w1 = math.exp(-d1 * 2.1)
            r += 14.0 * w1
            g += 68.0 * w1
            b += 66.0 * w1

            # Lower-right deep twilight indigo/violet glow
            d2 = ((nx - 0.86) / 0.55) ** 2 + ((ny - 0.90) / 0.55) ** 2
            w2 = math.exp(-d2 * 2.0)
            r += 34.0 * w2
            g += 22.0 * w2
            b += 78.0 * w2

            # Top-right subtle warm amber/cyan balance behind the clock
            d3 = ((nx - 0.88) / 0.34) ** 2 + ((ny - 0.10) / 0.30) ** 2
            w3 = math.exp(-d3 * 2.6)
            r += 24.0 * w3
            g += 34.0 * w3
            b += 54.0 * w3

            # Soft center vignette lift behind the app grid
            d4 = ((nx - 0.50) / 0.65) ** 2 + ((ny - 0.54) / 0.55) ** 2
            w4 = math.exp(-d4 * 1.8)
            r += 5.0 * w4
            g += 10.0 * w4
            b += 18.0 * w4

            grid_r[sy][sx] = r
            grid_g[sy][sx] = g
            grid_b[sy][sx] = b

    # 2x2 ordered dither matrix for band-free gradients
    bayer = ((0.0, 0.5), (0.75, 0.25))
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # PNG filter type 0 (None)
        sy = y >> 2
        fy = (y & 3) * 0.25
        fy1 = 1.0 - fy
        r0, r1 = grid_r[sy], grid_r[sy + 1]
        g0, g1 = grid_g[sy], grid_g[sy + 1]
        b0, b1 = grid_b[sy], grid_b[sy + 1]
        in_footer = (952 <= y <= 1020)
        is_footer_border = (y == 952 or y == 953)
        row_bayer = bayer[y & 1]
        row = bytearray(width * 3)
        pos = 0
        for sx in range(sw):
            ra = r0[sx] * fy1 + r1[sx] * fy
            rb = r0[sx + 1] * fy1 + r1[sx + 1] * fy
            ga = g0[sx] * fy1 + g1[sx] * fy
            gb = g0[sx + 1] * fy1 + g1[sx + 1] * fy
            ba = b0[sx] * fy1 + b1[sx] * fy
            bb = b0[sx + 1] * fy1 + b1[sx + 1] * fy
            for sub in range(4):
                fx = sub * 0.25
                fx1 = 1.0 - fx
                d = row_bayer[sub & 1]
                rv = ra * fx1 + rb * fx + d
                gv = ga * fx1 + gb * fx + d
                bv = ba * fx1 + bb * fx + d
                if in_footer:
                    if is_footer_border:
                        rv, gv, bv = rv * 0.55 + 22, gv * 0.55 + 48, bv * 0.55 + 62
                    else:
                        rv, gv, bv = rv * 0.62 + 4, gv * 0.62 + 8, bv * 0.62 + 15
                row[pos] = 255 if rv > 255 else (0 if rv < 0 else int(rv))
                row[pos + 1] = 255 if gv > 255 else (0 if gv < 0 else int(gv))
                row[pos + 2] = 255 if bv > 255 else (0 if bv < 0 else int(bv))
                pos += 3
        raw.extend(row)

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def render_clock_xml() -> str:
    return (
        '<Template>'
        '<Time.Now var="owner-now" />'
        '<Time.Format var="owner-clock" time="$owner-now" format="%I:%M %p" timezone="America/Los_Angeles" />'
        '<Time.Format var="owner-date" time="$owner-now" format="%A, %b %d" timezone="America/Los_Angeles" />'
        '<Column width="330" height="86">'
        '<Rectangle position="absolute" width="330" height="86" color="#243B5C" rx="20" ry="20" />'
        '<Rectangle position="absolute" width="326" height="82" margin-left="2" margin-top="2" color="#0F1C31" rx="18" ry="18" />'
        '<Column width="302" margin-left="14" margin-top="10" align-items="end">'
        '<Text text="$owner-clock" size="38" color="#F7FBFF" />'
        '<Text text="$owner-date" size="18" color="#94F0D5" margin-top="4" />'
        '</Column></Column></Template>'
    )


def render_nav_xml() -> str:
    return (
        '<Template>'
        '<Parameter var="label" type="text" />'
        '<Parameter var="bg" type="text" />'
        '<Parameter var="fg" type="text" />'
        '<Column width="224" height="52" margin-left="6" margin-right="4" margin-top="5">'
        '<Focusable />'
        '<Rectangle position="absolute" width="224" height="52" color="#263B58" rx="26" ry="26" />'
        '<IfFocused><Rectangle position="absolute" width="224" height="52" color="#94F0D5" rx="26" ry="26" /></IfFocused>'
        '<Rectangle position="absolute" margin-left="3" margin-top="3" width="218" height="46" color="$bg" rx="23" ry="23" />'
        '<Text text="$label" size="21" color="$fg" margin-left="24" margin-top="13" />'
        '<Event button="enter"><TemplateChildren /></Event>'
        '</Column></Template>'
    )


def render_app_xml() -> str:
    return (
        '<Template>'
        '<Parameter var="label" type="text" />'
        '<Parameter var="icon" type="text" />'
        '<Column width="272" height="218" margin-right="16">'
        '<Focusable />'
        '<Rectangle position="absolute" width="272" height="218" color="#213654" rx="22" ry="22" />'
        '<IfFocused><Rectangle position="absolute" width="272" height="218" color="#94F0D5" rx="22" ry="22" /></IfFocused>'
        '<Rectangle position="absolute" width="264" height="210" margin-left="4" margin-top="4" color="#0F1B2E" rx="18" ry="18" />'
        '<Image source="$icon" width="248" height="142" margin-left="12" margin-top="12" fit="cover" rx="13" ry="13" allow-downsample="true" />'
        '<Text text="$label" width="238" size="23" color="#ECF4FC" margin-left="16" margin-top="17" ellipsis="true" />'
        '<Event button="enter"><TemplateChildren /></Event>'
        '</Column></Template>'
    )


def render_tool_xml() -> str:
    return (
        '<Template>'
        '<Parameter var="label" type="text" />'
        '<Parameter var="detail" type="text" />'
        '<Parameter var="icon" type="text" />'
        '<Parameter var="mark" type="text" />'
        '<Parameter var="accent" type="text" />'
        '<Column width="560" height="192" margin-right="16">'
        '<Focusable />'
        '<Rectangle position="absolute" width="560" height="192" color="#213654" rx="24" ry="24" />'
        '<IfFocused><Rectangle position="absolute" width="560" height="192" color="#94F0D5" rx="24" ry="24" /></IfFocused>'
        '<Rectangle position="absolute" width="552" height="184" margin-left="4" margin-top="4" color="#0F1B2E" rx="20" ry="20" />'
        '<Rectangle position="absolute" width="96" height="5" margin-left="28" margin-top="14" color="$accent" rx="3" ry="3" />'
        '<Row margin-left="28" margin-top="28" height="46">'
        '<If subject="$icon"><Image source="$icon" width="46" height="46" fit="contain" /></If>'
        '<If subject="$mark"><Text text="$mark" size="38" color="$accent" /></If>'
        '</Row>'
        '<Text text="$label" size="29" color="#F5FAFF" margin-left="28" margin-top="14" />'
        '<Text text="$detail" size="19" color="#9CB4CC" margin-left="28" margin-top="8" />'
        '<Event button="enter"><TemplateChildren /></Event>'
        '</Column></Template>'
    )


def render_owner_linux_launcher_xml(token: str) -> str:
    return (
        f'<Template><LaunchApp url="http://127.0.0.1:8872/#{token}" '
        'id="3001" ns="4" source="IR_REMOTE" /></Template>'
    )


def header_xml(badge: str, headline: str) -> str:
    return (
        '<Row width="1744" height="88" justify-content="space-between" align-items="center">'
        '<Column>'
        '<Row height="30" align-items="center">'
        '<Rectangle position="absolute" width="152" height="28" color="#123438" rx="14" ry="14" />'
        '<Rectangle position="absolute" width="8" height="8" margin-left="14" margin-top="10" color="#4ADE80" rx="4" ry="4" />'
        f'<Text text="{badge}" size="15" color="#94F0D5" margin-left="30" margin-top="5" />'
        '</Row>'
        f'<Text text="{headline}" size="40" color="#F5FAFF" margin-top="8" />'
        '</Column><Owner3Clock /></Row>'
    )


def nav_bar_xml(active: str, tagline: str) -> str:
    tabs = [
        ("Streaming", "OwnerHome"),
        ("More Apps", "Owner3More"),
        ("Tools &amp; HDMI", "Owner3Tools"),
        ("Owner Linux", "Owner3Linux"),
    ]
    # Keep <Focusable direction="row" /> directly on the outer <Row> so Loki's
    # parent <Column><Focusable direction="column" /> traverses cleanly!
    parts = [
        '<Row margin-top="18" height="62">',
        '<Focusable direction="row" />',
        '<Rectangle position="absolute" width="944" height="62" color="#1D304A" rx="31" ry="31" />',
        '<Rectangle position="absolute" width="940" height="58" margin-left="2" margin-top="2" color="#0C1524" rx="29" ry="29" />',
    ]
    for label, tpl in tabs:
        if tpl == active:
            bg, fg = "#94F0D5", "#09211E"
        elif tpl == "Owner3Linux":
            bg, fg = "#133234", "#94F0D5"
        else:
            bg, fg = "#152338", "#B9CBE0"
        parts.append(
            f'<Owner3Nav label="{label}" bg="{bg}" fg="{fg}">'
            f'<SetScene layer="root" template="{tpl}" /></Owner3Nav>'
        )
    parts.append(f'<Text text="{tagline}" size="20" color="#9EB5CC" margin-left="34" margin-top="18" />')
    parts.append('</Row>')
    return "".join(parts)


def rebuild_streaming_page(existing_xml: str, active: str, badge: str, headline: str, tagline: str) -> str:
    """Rebuild OwnerHome.xml or Owner3More.xml around the exact preserved
    streaming app grid so zero app tiles or launch URLs are ever altered."""
    m = re.search(r'(<Column[^>]*global-tag="owner3-grid"[\s\S]*?</Row>\s*</Column>)', existing_xml)
    if not m:
        raise ValueError(f"Could not locate owner3-grid block in {active}")
    grid_block = m.group(1)
    grid_block = re.sub(r'margin-top="\d+" global-tag="owner3-grid"', 'margin-top="22" global-tag="owner3-grid"', grid_block)
    return (
        '<Template><Column width="1920" height="1080">'
        '<Image source="owner3-bg.png" width="1920" height="1080" position="absolute" />'
        '<Column margin-left="88" margin-top="34" width="1744">'
        + header_xml(badge, headline)
        + '<Column><Focusable direction="column" />'
        + nav_bar_xml(active, tagline)
        + grid_block
        + '</Column>'
        '<Text position="absolute" margin-top="974" text="ARROWS  Navigate       OK  Launch       HOME  Bedroom Home" size="20" color="#A3BAD1" />'
        '<OnWidgetCreate><StealFocus target-tag="owner3-grid" /></OnWidgetCreate>'
        '</Column></Column></Template>'
    )


def render_tools_xml(tools_token: str) -> str:
    base = f"http://127.0.0.1:8870?page={{page}}#{tools_token}"
    return (
        '<Template><Column width="1920" height="1080">'
        '<Image source="owner3-bg.png" width="1920" height="1080" position="absolute" />'
        '<Column margin-left="88" margin-top="34" width="1744">'
        + header_xml("BEDROOM TV", "Tools, Linux &amp; Inputs")
        + '<Column><Focusable direction="column" />'
        + nav_bar_xml("Owner3Tools", "Local TV utilities, USB Linux &amp; HDMI")
        + '<Column margin-top="22" global-tag="owner3-grid">'
        '<Focusable direction="column" default="true" />'
        '<Row><Focusable direction="row" default="true" />'
        '<Owner3Tool label="Owner Linux" detail="Boot Alpine ARMv7 USB OS • Zero flash writes" icon="" mark="LINUX" accent="#94F0D5"><OwnerLinux /></Owner3Tool>'
        f'<Owner3Tool label="System Status" detail="Memory, storage &amp; service health" icon="" mark="SYS" accent="#F5C17D"><LaunchApp url="{base.format(page="status")}" id="3001" ns="4" /></Owner3Tool>'
        f'<Owner3Tool label="Network" detail="Wi-Fi and local connection status" icon="" mark="NET" accent="#60A5FA"><LaunchApp url="{base.format(page="network")}" id="3001" ns="4" /></Owner3Tool>'
        '</Row>'
        '<Row margin-top="18"><Focusable direction="row" />'
        '<Owner3Tool label="Shell" detail="Terminal &amp; SSH connection details" icon="owner3-shell.png" mark="" accent="#94F0D5"><Owner3Shell /></Owner3Tool>'
        '<Owner3Tool label="Doom" detail="A little chaos. Low resource limits." icon="" mark="DOOM" accent="#F87171"><OwnerDoom /></Owner3Tool>'
        f'<Owner3Tool label="Recent Logs" detail="Home and owner-service activity" icon="" mark="LOG" accent="#F5C17D"><LaunchApp url="{base.format(page="logs")}" id="3001" ns="4" /></Owner3Tool>'
        '</Row>'
        '<Row margin-top="18"><Focusable direction="row" />'
        '<Owner3Tool label="HDMI 1" detail="Connected device" icon="owner3-hdmi.png" mark="" accent="#60A5FA"><LaunchApp url="hdmi1" /></Owner3Tool>'
        '<Owner3Tool label="HDMI 2" detail="Connected device" icon="owner3-hdmi.png" mark="" accent="#60A5FA"><LaunchApp url="hdmi2" /></Owner3Tool>'
        '<Owner3Tool label="HDMI 3" detail="Connected device" icon="owner3-hdmi.png" mark="" accent="#60A5FA"><LaunchApp url="hdmi3" /></Owner3Tool>'
        '</Row>'
        '</Column></Column>'
        '<Text position="absolute" margin-top="974" text="ARROWS  Navigate       OK  Launch       HOME  Bedroom Home" size="20" color="#A3BAD1" />'
        '<OnWidgetCreate><StealFocus target-tag="owner3-grid" /></OnWidgetCreate>'
        '</Column></Column></Template>'
    )


def render_linux_tab_xml(tools_token: str) -> str:
    base = f"http://127.0.0.1:8870?page={{page}}#{tools_token}"
    return (
        '<Template><Column width="1920" height="1080">'
        '<Image source="owner3-bg.png" width="1920" height="1080" position="absolute" />'
        '<Column margin-left="88" margin-top="34" width="1744">'
        + header_xml("OWNER LINUX", "Alpine ARMv7 USB Live OS")
        + '<Column><Focusable direction="column" />'
        + nav_bar_xml("Owner3Linux", "Runs from side USB stick • Zero eMMC writes")
        + '<Column margin-top="24" global-tag="owner3-grid">'
        '<Focusable direction="column" default="true" />'
        '<Row><Focusable direction="row" default="true" />'
        '<Owner3Tool label="Launch Owner Linux" detail="Open 720p USB Live OS launcher &amp; dry-run check" icon="" mark="BOOT" accent="#94F0D5"><OwnerLinux /></Owner3Tool>'
        '<Owner3Tool label="Stock Shell &amp; SSH" detail="On-TV terminal &amp; SSH connection info" icon="owner3-shell.png" mark="" accent="#94F0D5"><Owner3Shell /></Owner3Tool>'
        f'<Owner3Tool label="System Status" detail="Check RAM, USB stick &amp; service health" icon="" mark="SYS" accent="#F5C17D"><LaunchApp url="{base.format(page="status")}" id="3001" ns="4" /></Owner3Tool>'
        '</Row>'
        '<Row margin-top="18"><Focusable direction="row" />'
        '<Owner3Tool label="Doom" detail="Play local DOOM on stock TV" icon="" mark="DOOM" accent="#F87171"><OwnerDoom /></Owner3Tool>'
        f'<Owner3Tool label="Network Status" detail="Wi-Fi IP address &amp; link state" icon="" mark="NET" accent="#60A5FA"><LaunchApp url="{base.format(page="network")}" id="3001" ns="4" /></Owner3Tool>'
        '<Owner3Tool label="Vizio Stock Home" detail="Switch to original Vizio SmartCast UI" icon="owner3-legacy.png" mark="" accent="#F5C17D"><SetScene layer="root" template="StockHomeLauncher" /></Owner3Tool>'
        '</Row>'
        '<Row margin-top="30" width="1712" height="126">'
        '<Rectangle position="absolute" width="1712" height="126" color="#213856" rx="22" ry="22" />'
        '<Rectangle position="absolute" width="1706" height="120" margin-left="3" margin-top="3" color="#0D192B" rx="19" ry="19" />'
        '<Rectangle position="absolute" width="6" height="72" margin-left="24" margin-top="27" color="#94F0D5" rx="3" ry="3" />'
        '<Column margin-left="50" margin-top="22">'
        '<Text text="LIVE USB ARCHITECTURE  •  100% REVERSIBLE" size="18" color="#94F0D5" />'
        '<Text text="Everything runs from RAM + the side USB drive (/usb/owner-os/rootfs.ext4). Internal TV flash stays off." size="22" color="#E4EFFA" margin-top="10" />'
        '<Text text="Unattended boots auto-recover in 45s. With a USB keyboard, press F10 or type reboot-stock anytime." size="19" color="#9AB2C9" margin-top="6" />'
        '</Column></Row>'
        '</Column></Column>'
        '<Text position="absolute" margin-top="974" text="ARROWS  Navigate       OK  Launch       HOME  Bedroom Home" size="20" color="#A3BAD1" />'
        '<OnWidgetCreate><StealFocus target-tag="owner3-grid" /></OnWidgetCreate>'
        '</Column></Column></Template>'
    )


def validate_xml(name: str, text: str):
    try:
        ET.fromstring(text)
    except ET.ParseError as exc:
        raise ValueError(f"Invalid XML in {name}: {exc}") from exc


def ssh_cmd(args, remote_cmd: str, *, input_bytes: bytes = None, timeout: int = 120) -> bytes:
    cmd = [
        "ssh", "-F", "/dev/null",
        "-i", args.identity,
        "-o", f"UserKnownHostsFile={args.known_hosts}",
        "-o", "StrictHostKeyChecking=yes",
        "-o", "IdentitiesOnly=yes",
        "-o", "BatchMode=yes",
        "-o", "LogLevel=ERROR",
        "-o", "ConnectTimeout=10",
    ]
    if args.host_key_alias:
        cmd += ["-o", f"HostKeyAlias={args.host_key_alias}"]
    cmd += [f"root@{args.host}", remote_cmd]
    res = subprocess.run(cmd, input=input_bytes, capture_output=True, timeout=timeout)
    if res.returncode != 0:
        raise RuntimeError(
            f"SSH failed (rc={res.returncode}): {res.stderr.decode('utf-8', errors='replace').strip()}"
        )
    return res.stdout


def upload_bytes(args, data: bytes, remote_path: str, mode: str = "0644"):
    ssh_cmd(args, f"cat > '{remote_path}' && chmod {mode} '{remote_path}'", input_bytes=data, timeout=180)


def deploy(args):
    if args.home_only:
        token_raw = ssh_cmd(args, f"cat {OWNER_LINUX_DIR}/token").decode("ascii").strip()
        deploy_home_templates(args, token_raw)
        return
    bundle = Path(args.artifacts).resolve()
    manifest = json.loads((bundle / "build-manifest.json").read_text())
    if manifest.get("schema") != "mg186-owner-interactive-bundle-v1":
        raise ValueError("Unsupported artifact bundle schema")

    # 1. Stage USB Live OS onto side USB drive (/tmp/mnt/usb/sda1/owner-os/)
    print(f"[1/4] Staging Owner Linux onto {USB_OS_DIR} (0 bytes on TV flash)...")
    ssh_cmd(args, f"mkdir -p {USB_OS_DIR}/stock")
    stock_files = [
        ("stock/owner_handoff.ko", "0644"),
        ("stock/ram_log_probe.ko", "0644"),
        ("stock/read_ram_cached", "0755"),
        ("stock/read_ram_uncached", "0755"),
        ("stock/read_kmeta", "0755"),
        ("stock/read_registers", "0755"),
        ("stock/owner-bind", "0755"),
    ]
    for rel, mode in stock_files:
        upload_bytes(args, (bundle / rel).read_bytes(), f"{USB_OS_DIR}/{rel}", mode)
    upload_bytes(
        args,
        (bundle / "owner/zImage-owner-interactive").read_bytes(),
        f"{USB_OS_DIR}/zImage-owner-interactive",
        "0644",
    )
    upload_bytes(
        args,
        (REPO_ROOT / "tools/owner-handoff/kernel-build/stock.dtb").read_bytes(),
        f"{USB_OS_DIR}/stock.dtb",
        "0644",
    )

    if not args.skip_rootfs:
        print("      Streaming & unpacking 512 MiB Alpine ARMv7 rootfs.ext4 onto USB stick...")
        gz_bytes = (bundle / "owner/rootfs.ext4.gz").read_bytes()
        ssh_cmd(
            args,
            f"gzip -dc > '{USB_OS_DIR}/rootfs.ext4.new' && mv '{USB_OS_DIR}/rootfs.ext4.new' '{USB_OS_DIR}/rootfs.ext4' && sync",
            input_bytes=gz_bytes,
            timeout=240,
        )
        print("      USB Alpine rootfs.ext4 ready!")

    # 1b. Stage key-only SSH authorized_keys + on-TV veneered MT7612U Wi-Fi modules & firmware
    print("      Staging owner SSH public key & veneered MT7612U 802.11ac Wi-Fi onto USB...")
    pub_key = subprocess.check_output(["ssh-keygen", "-y", "-f", args.identity])
    upload_bytes(args, pub_key, f"{USB_OS_DIR}/authorized_keys", "0600")
    ssh_cmd(
        args,
        f"mkdir -p {USB_OS_DIR}/wifi/firmware {USB_OS_DIR}/wifi/RT2870STA && "
        f"cp -f /vendor/linux_rootfs/lib/firmware/mt7662_*.bin {USB_OS_DIR}/wifi/firmware/ && "
        f"cp -f /vendor/linux_rootfs/etc/Wireless/RT2870STA/*.dat {USB_OS_DIR}/wifi/RT2870STA/ && "
        f"if [ -f /vendor/3rd_rw/wpa_supplicant/wpa.conf ] && ! grep -q 'network=' {USB_OS_DIR}/wifi/wpa.conf 2>/dev/null; then "
        f"  cp -f /vendor/3rd_rw/wpa_supplicant/wpa.conf {USB_OS_DIR}/wifi/wpa.conf && "
        f"  chmod 600 {USB_OS_DIR}/wifi/wpa.conf; "
        f"fi",
    )
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        for mod in ("mtprealloc.ko", "mt7662u_sta.ko"):
            raw = ssh_cmd(args, f"cat /vendor/linux_rootfs/basic/wifi_ko/{mod}")
            in_p = td_p / mod
            out_p = td_p / f"{mod}.veneer"
            in_p.write_bytes(raw)
            sha = hashlib.sha256(raw).hexdigest()
            subprocess.run(
                [
                    "python3",
                    str(REPO_ROOT / "tools/owner-modules/arm_veneers.py"),
                    "--strip-module-signature",
                    "--expect-sha256",
                    sha,
                    str(in_p),
                    str(out_p),
                ],
                check=True,
                stdout=subprocess.DEVNULL,
            )
            upload_bytes(args, out_p.read_bytes(), f"{USB_OS_DIR}/wifi/{mod}", "0644")
    ssh_cmd(args, "sync")
    print("      Wi-Fi (mt7662u_sta veneered + on-TV wpa.conf) & SSH authorized_keys ready!")

    # 2. Install tiny TV-side owner-bootd service (127.0.0.1:8872)
    print("[2/4] Updating owner-bootd launcher daemon on 127.0.0.1:8872...")
    ssh_cmd(args, f"mkdir -p {OWNER_LINUX_DIR}")
    token_raw = ssh_cmd(
        args,
        f"if [ ! -f {OWNER_LINUX_DIR}/token ]; then "
        f"dd if=/dev/urandom bs=32 count=1 2>/dev/null | hexdump -v -e '1/1 \"%02x\"' > {OWNER_LINUX_DIR}/token; "
        f"chmod 600 {OWNER_LINUX_DIR}/token; fi; cat {OWNER_LINUX_DIR}/token",
    ).decode("ascii").strip()
    if not re.fullmatch(r"[0-9a-f]{64}", token_raw):
        raise RuntimeError("Invalid generated owner-bootd token")

    upload_bytes(args, (bundle / "stock/owner-bootd").read_bytes(), f"{OWNER_LINUX_DIR}/owner-bootd.new", "0700")
    upload_bytes(args, (bundle / "stock/launch-on-tv.sh").read_bytes(), f"{OWNER_LINUX_DIR}/launch-on-tv.sh", "0700")

    unit = (
        "[Unit]\n"
        "Description=MG186 Owner Linux USB Live OS local launcher (127.0.0.1:8872)\n"
        "After=basic.target\n\n"
        "[Service]\n"
        "Type=simple\n"
        f"ExecStart={OWNER_LINUX_DIR}/owner-bootd --token-file {OWNER_LINUX_DIR}/token --script {OWNER_LINUX_DIR}/launch-on-tv.sh\n"
        "Restart=on-failure\n"
        "RestartSec=2\n"
        "UMask=0077\n"
        "Nice=10\n"
        "MemoryLimit=32M\n"
    ).encode("ascii")
    start_sh = (
        "#!/bin/sh\n"
        "set -eu\n"
        f"B={OWNER_LINUX_DIR}\n"
        'test ! -f "$B/DISABLED" || exit 0\n'
        'test -x "$B/owner-bootd" || exit 0\n'
        'cp "$B/owner-bootd.service" /run/systemd/system/owner-bootd.service\n'
        "systemctl daemon-reload\n"
        "systemctl --no-block start owner-bootd.service\n"
    ).encode("ascii")
    upload_bytes(args, unit, f"{OWNER_LINUX_DIR}/owner-bootd.service", "0644")
    upload_bytes(args, start_sh, f"{OWNER_LINUX_DIR}/start.sh", "0700")
    ssh_cmd(
        args,
        f"systemctl stop owner-bootd.service 2>/dev/null || true; "
        f"mv {OWNER_LINUX_DIR}/owner-bootd.new {OWNER_LINUX_DIR}/owner-bootd; "
        f"cp {OWNER_LINUX_DIR}/owner-bootd.service /run/systemd/system/owner-bootd.service; "
        f"systemctl daemon-reload; "
        f"systemctl restart owner-bootd.service; sleep 1; systemctl is-active owner-bootd.service; "
        f"if ! grep -q 'owner-linux/start.sh' /vendor/3rd_rw/owner-ssh/console/start.sh; then "
        f"  cp /vendor/3rd_rw/owner-ssh/console/start.sh /vendor/3rd_rw/owner-ssh/console/start.sh.before-owner-linux; "
        f"  printf '\\n# Optional Owner Linux USB Live OS local launcher; never blocks SSH or Home.\\n"
        f"if test -x {OWNER_LINUX_DIR}/start.sh; then\\n {OWNER_LINUX_DIR}/start.sh || true\\nfi\\n' "
        f"  >> /vendor/3rd_rw/owner-ssh/console/start.sh; "
        f"fi",
    )
    print("      owner-bootd.service ACTIVE on 127.0.0.1:8872!")
    deploy_home_templates(args, token_raw)


def deploy_home_templates(args, token_raw: str):
    # 3. Backup existing Bedroom Home templates & wallpaper, generate revamped UI
    print("[3/4] Generating 1080p aurora wallpaper & revamped Bedroom Home templates...")
    ts = time.strftime("%Y%m%d-%H%M%S")
    backup_dir = f"/vendor/3rd_rw/owner-ssh/loki-native-20261027/backups/home-{ts}"
    ssh_cmd(
        args,
        f"mkdir -p '{backup_dir}' && cp -a '{HOME_TEMPLATES_DIR}'/Owner*.xml '{HOME_ASSETS_DIR}/owner3-bg.png' '{backup_dir}/'",
    )

    orig_home = ssh_cmd(args, f"cat '{HOME_TEMPLATES_DIR}/OwnerHome.xml'").decode("utf-8")
    orig_more = ssh_cmd(args, f"cat '{HOME_TEMPLATES_DIR}/Owner3More.xml'").decode("utf-8")
    orig_tools = ssh_cmd(args, f"cat '{HOME_TEMPLATES_DIR}/Owner3Tools.xml'").decode("utf-8")

    m = re.search(r"http://127\.0\.0\.1:8870\?page=status#([0-9a-f]+)", orig_tools)
    if not m:
        raise RuntimeError("Could not extract existing owner-tools token")
    tools_token = m.group(1)

    wallpaper_png = generate_aurora_wallpaper_png()
    print(f"      Generated 1920x1080 aurora wallpaper PNG ({len(wallpaper_png)} bytes)")

    templates = {
        "Owner3Clock.xml": render_clock_xml(),
        "Owner3Nav.xml": render_nav_xml(),
        "Owner3App.xml": render_app_xml(),
        "Owner3Tool.xml": render_tool_xml(),
        "OwnerLinux.xml": render_owner_linux_launcher_xml(token_raw),
        "OwnerHome.xml": rebuild_streaming_page(orig_home, "OwnerHome", "BEDROOM TV", "What are we watching?", "Your everyday favorites"),
        "Owner3More.xml": rebuild_streaming_page(orig_more, "Owner3More", "BEDROOM TV", "More ways to watch", "Live TV, movies &amp; music"),
        "Owner3Tools.xml": render_tools_xml(tools_token),
        "Owner3Linux.xml": render_linux_tab_xml(tools_token),
    }
    for name, content in templates.items():
        validate_xml(name, content)
    print(f"      Validated all {len(templates)} revamped XML templates (backup: {backup_dir})")

    # 4. Upload wallpaper + templates & reload Loki
    print("[4/4] Installing revamped Bedroom Home & reloading Loki...")
    upload_bytes(args, wallpaper_png, f"{HOME_ASSETS_DIR}/owner3-bg.png", "0600")
    for name, content in templates.items():
        upload_bytes(args, content.encode("utf-8"), f"{HOME_TEMPLATES_DIR}/{name}", "0600")
    ssh_cmd(args, "systemctl restart loki.service && sleep 3 && systemctl is-active loki.service")
    print("DONE! Revamped Bedroom Home + 720p Owner Linux launcher live!")


def self_test():
    """Offline XML + 1080p wallpaper PNG self-test (no TV required)."""
    fake_token = "a" * 64
    sample_home = (
        '<Template><Column><Column margin-top="28" global-tag="owner3-grid">'
        '<Row><Owner3App label="Netflix" icon="x.webp"><LaunchApp url="" id="1" ns="3" /></Owner3App></Row>'
        '</Column></Column></Template>'
    )
    for name, xml in [
        ("Owner3Clock.xml", render_clock_xml()),
        ("Owner3Nav.xml", render_nav_xml()),
        ("Owner3App.xml", render_app_xml()),
        ("Owner3Tool.xml", render_tool_xml()),
        ("OwnerLinux.xml", render_owner_linux_launcher_xml(fake_token)),
        ("OwnerHome.xml", rebuild_streaming_page(sample_home, "OwnerHome", "BEDROOM TV", "Watch", "Favorites")),
        ("Owner3Tools.xml", render_tools_xml(fake_token)),
        ("Owner3Linux.xml", render_linux_tab_xml(fake_token)),
    ]:
        validate_xml(name, xml)
    png = generate_aurora_wallpaper_png()
    assert png.startswith(b"\x89PNG\r\n\x1a\n") and len(png) > 10000
    print(f"deploy_bedroom_home: all 8 XML templates + 1080p aurora PNG ({len(png)} bytes) PASS")


def main():
    p = argparse.ArgumentParser(description="Deploy USB Live OS + revamped Bedroom Home")
    p.add_argument("--self-test", action="store_true", help="Validate XML & wallpaper offline")
    p.add_argument("--host", default="", help="TV IP address (required unless --self-test)")
    p.add_argument("--host-key-alias", default="", help="Optional SSH HostKeyAlias")
    p.add_argument("--identity", default=str(Path.home() / ".ssh/owner_tv"))
    p.add_argument("--known-hosts", default=str(Path.home() / ".ssh/owner_tv_known_hosts"))
    p.add_argument("--artifacts", default=str(REPO_ROOT / "private/artifacts/owner-interactive"))
    p.add_argument("--skip-rootfs", action="store_true")
    p.add_argument("--home-only", action="store_true", help="Only update Bedroom Home wallpaper/XML and reload Loki")
    args = p.parse_args()
    if args.self_test:
        self_test()
        return
    if not args.host:
        p.error("--host <TV_IP> is required unless --self-test is passed")
    deploy(args)


if __name__ == "__main__":
    main()
