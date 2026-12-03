#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
owner_webd.py — Phone & Mac Web Remote, Live 1080p Screen/Photo Mirror,
LAN Uptime Monitor, and 14 GB USB File Hub for Vizio V505-G9 (MG186) Alpine OS.

Serves on http://0.0.0.0:8080 (zero external web frameworks; Python 3 + Pillow).
"""
from __future__ import annotations

import io
import json
import mimetypes
import os
import re
import shutil
import socket
import subprocess
import threading
import time
import urllib.parse
import urllib.request
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from PIL import Image

FB_W = 1920
FB_H = 1080
FB_BYTES = FB_W * FB_H * 4

MODE_FILE = Path("/tmp/owner-screen-mode")
MIRROR_RAW = Path("/tmp/owner-mirror.raw")
WEATHER_FILE = Path("/tmp/owner-dash-weather.txt")
LAN_FILE = Path("/tmp/owner-lan-status.txt")
IR_LAST_FILE = Path("/tmp/owner-ir-last.json")
KEEPALIVE_FLAG = Path("/tmp/owner-keepalive")
NET_IP_FILE = Path("/tmp/owner-net-ip")
NET_SSID_FILE = Path("/tmp/owner-net-ssid")

PHOTOS_DIR = Path("/usb/owner-os/photos")
SHARED_DIR = Path("/usb/shared")
LAN_HOSTS_FILE = Path("/usb/owner-os/lan-hosts.txt")

VALID_MODES = ("dashboard", "night", "matrix", "starfield", "aurora", "photo", "terminal")

STATE_LOCK = threading.Lock()
SLIDESHOW_CFG = {"enabled": False, "interval": 15, "index": 0, "current": ""}
LAN_RESULTS: list[dict] = []


def read_text(path: Path, default: str = "") -> str:
    try:
        return path.read_text(encoding="utf-8", errors="ignore").strip() or default
    except OSError:
        return default


def set_mode(mode: str) -> str:
    if mode not in VALID_MODES:
        raise ValueError(f"invalid mode: {mode}")
    MODE_FILE.write_text(mode + "\n", encoding="utf-8")
    return mode


def safe_filename(name: str) -> str:
    base = os.path.basename(name.strip().replace("\\", "/"))
    base = re.sub(r"[^A-Za-z0-9._ -]", "_", base).strip(" .")
    if not base or base in (".", ".."):
        raise ValueError("invalid filename")
    return base[:120]


def image_bytes_to_fb_raw(data: bytes) -> bytes:
    """Decode any JPEG/PNG/WebP/BMP into a letterboxed 1920x1080 BGRA buffer."""
    with Image.open(io.BytesIO(data)) as im:
        im = im.convert("RGB")
        sw, sh = im.size
        scale = min(FB_W / float(sw), FB_H / float(sh))
        nw = max(1, min(FB_W, int(round(sw * scale))))
        nh = max(1, min(FB_H, int(round(sh * scale))))
        resized = im.resize((nw, nh), Image.Resampling.BILINEAR)
        canvas = Image.new("RGB", (FB_W, FB_H), (6, 10, 18))
        ox = (FB_W - nw) // 2
        oy = (FB_H - nh) // 2
        canvas.paste(resized, (ox, oy))
        r, g, b = canvas.split()
        a = Image.new("L", (FB_W, FB_H), 255)
        bgra = Image.merge("RGBA", (b, g, r, a))
        return bgra.tobytes()


def push_mirror_image(data: bytes, switch_mode: bool = True) -> None:
    raw = image_bytes_to_fb_raw(data)
    tmp = MIRROR_RAW.with_suffix(".tmp")
    tmp.write_bytes(raw)
    os.replace(tmp, MIRROR_RAW)
    if switch_mode:
        set_mode("photo")


def capture_fb_jpeg(width: int = 960, height: int = 540, quality: int = 75) -> bytes:
    raw = Path("/dev/fb0").read_bytes()
    if len(raw) < FB_BYTES:
        raise RuntimeError("short /dev/fb0 read")
    img = Image.frombuffer("RGBA", (FB_W, FB_H), raw[:FB_BYTES], "raw", "BGRA", 0, 1).convert("RGB")
    img = img.resize((width, height), Image.Resampling.BILINEAR)
    buf = io.BytesIO()
    img.save(buf, format="JPEG", quality=quality, optimize=True)
    return buf.getvalue()


def list_photos() -> list[dict]:
    PHOTOS_DIR.mkdir(parents=True, exist_ok=True)
    out = []
    for p in sorted(PHOTOS_DIR.iterdir()):
        if p.is_file() and p.suffix.lower() in (".jpg", ".jpeg", ".png", ".webp", ".bmp"):
            st = p.stat()
            out.append({"name": p.name, "bytes": st.st_size, "mtime": int(st.st_mtime)})
    return out


def list_shared_files() -> list[dict]:
    SHARED_DIR.mkdir(parents=True, exist_ok=True)
    out = []
    for p in sorted(SHARED_DIR.iterdir()):
        if p.is_file():
            st = p.stat()
            out.append({"name": p.name, "bytes": st.st_size, "mtime": int(st.st_mtime)})
    return out


def ping_host(host: str) -> tuple[bool, float | None]:
    try:
        proc = subprocess.run(
            ["ping", "-c", "1", "-W", "2", host],
            capture_output=True,
            text=True,
            timeout=4,
            check=False,
        )
        if proc.returncode != 0:
            return False, None
        m = re.search(r"time[=<]([0-9.]+)\s*ms", proc.stdout)
        return True, float(m.group(1)) if m else 0.0
    except Exception:
        return False, None


def default_gateway() -> str:
    try:
        out = subprocess.check_output(["ip", "route", "show", "default"], text=True, timeout=2)
        m = re.search(r"via\s+([0-9.]+)", out)
        if m:
            return m.group(1)
    except Exception:
        pass
    return ""


def lan_monitor_loop() -> None:
    global LAN_RESULTS
    while True:
        gw = default_gateway()
        targets: list[tuple[str, str]] = []
        if gw:
            targets.append(("GW", gw))
        targets.append(("NET", "1.1.1.1"))
        if LAN_HOSTS_FILE.is_file():
            for line in LAN_HOSTS_FILE.read_text(encoding="utf-8", errors="ignore").splitlines():
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                parts = line.split(None, 1)
                if len(parts) == 2:
                    targets.append((parts[0][:8], parts[1].strip()))
                else:
                    targets.append((parts[0][:8], parts[0]))
        results = []
        summary_parts = []
        for label, host in targets[:6]:
            ok, ms = ping_host(host)
            results.append({"label": label, "host": host, "ok": ok, "ms": ms})
            if ok and ms is not None:
                summary_parts.append(f"{label}:{ms:.0f}ms")
            else:
                summary_parts.append(f"{label}:DOWN")
        with STATE_LOCK:
            LAN_RESULTS = results
        try:
            LAN_FILE.write_text("LAN  " + "  |  ".join(summary_parts) + "\n", encoding="utf-8")
        except OSError:
            pass
        time.sleep(20)


def slideshow_loop() -> None:
    last_step = 0.0
    while True:
        time.sleep(1)
        with STATE_LOCK:
            enabled = SLIDESHOW_CFG["enabled"]
            interval = max(3, int(SLIDESHOW_CFG["interval"]))
            idx = int(SLIDESHOW_CFG["index"])
        if not enabled:
            continue
        if read_text(MODE_FILE, "dashboard") != "photo":
            continue
        now = time.monotonic()
        if now - last_step < interval:
            continue
        photos = list_photos()
        if not photos:
            continue
        entry = photos[idx % len(photos)]
        try:
            data = (PHOTOS_DIR / entry["name"]).read_bytes()
            push_mirror_image(data, switch_mode=False)
            with STATE_LOCK:
                SLIDESHOW_CFG["index"] = (idx + 1) % len(photos)
                SLIDESHOW_CFG["current"] = entry["name"]
            last_step = now
        except Exception:
            time.sleep(2)


def get_system_status() -> dict:
    uptime_s = 0.0
    try:
        uptime_s = float(Path("/proc/uptime").read_text().split()[0])
    except Exception:
        pass
    mem_total = mem_avail = 0
    try:
        for line in Path("/proc/meminfo").read_text().splitlines():
            if line.startswith("MemTotal:"):
                mem_total = int(line.split()[1]) // 1024
            elif line.startswith("MemAvailable:"):
                mem_avail = int(line.split()[1]) // 1024
    except Exception:
        pass
    root_du = shutil.disk_usage("/")
    usb_du = shutil.disk_usage("/usb") if Path("/usb").exists() else root_du

    ssh_count = 0
    try:
        for line in Path("/proc/net/tcp").read_text().splitlines()[1:]:
            parts = line.split()
            if len(parts) >= 4 and parts[1].endswith(":0016") and parts[3] == "01":
                ssh_count += 1
    except Exception:
        pass

    ir_last = {}
    try:
        if IR_LAST_FILE.is_file():
            ir_last = json.loads(IR_LAST_FILE.read_text(encoding="utf-8"))
    except Exception:
        pass

    with STATE_LOCK:
        lan_copy = list(LAN_RESULTS)
        slide_copy = dict(SLIDESHOW_CFG)

    return {
        "mode": read_text(MODE_FILE, "dashboard"),
        "uptime_s": int(uptime_s),
        "ram_used_mb": max(0, mem_total - mem_avail),
        "ram_total_mb": mem_total,
        "rootfs_free_mb": root_du.free // (1024 * 1024),
        "usb_free_gb": round(usb_du.free / (1024 ** 3), 2),
        "ip": read_text(NET_IP_FILE, "offline"),
        "ssid": read_text(NET_SSID_FILE, "5 GHz WLAN"),
        "ssh_sessions": ssh_count,
        "wdt_pings": int(read_text(Path("/sys/module/owner_watchdog/parameters/pings"), "0") or 0),
        "keepalive": KEEPALIVE_FLAG.exists(),
        "weather": read_text(WEATHER_FILE, ""),
        "lan": lan_copy,
        "ir_last": ir_last,
        "slideshow": slide_copy,
        "photos": list_photos(),
        "files": list_shared_files(),
    }


INDEX_HTML = r"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>Vizio V505-G9 Alpine Remote</title>
<style>
  :root {
    --bg: #070d19; --card: rgba(15,26,44,.86); --border: rgba(56,189,248,.28);
    --cyan: #38bdf8; --green: #34d399; --violet: #a78bfa; --amber: #fbbf24;
    --red: #f87171; --text: #f1f5f9; --muted: #94a3b8;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0; font-family: -apple-system, BlinkMacSystemFont, "SF Pro Text", system-ui, sans-serif;
    background: radial-gradient(1200px 600px at 15% 0%, #0f2c47 0%, var(--bg) 60%);
    color: var(--text); min-height: 100vh; padding: 14px;
  }
  .wrap { max-width: 980px; margin: 0 auto; display: grid; gap: 14px; }
  .card {
    background: var(--card); border: 1px solid var(--border); border-radius: 18px;
    padding: 16px; backdrop-filter: blur(12px); box-shadow: 0 12px 30px rgba(0,0,0,.35);
  }
  h1 { margin: 0; font-size: 1.25rem; display: flex; align-items: center; justify-content: space-between; gap: 8px; flex-wrap: wrap; }
  h2 { margin: 0 0 12px; font-size: .95rem; letter-spacing: .06em; text-transform: uppercase; color: var(--cyan); }
  .pill { font-size: .78rem; padding: 4px 10px; border-radius: 999px; background: rgba(52,211,153,.15); color: var(--green); border: 1px solid rgba(52,211,153,.35); }
  .preview-wrap { position: relative; border-radius: 14px; overflow: hidden; background: #02060e; border: 1px solid rgba(255,255,255,.1); aspect-ratio: 16/9; }
  .preview-wrap img { width: 100%; height: 100%; object-fit: contain; display: block; }
  .grid-modes { display: grid; grid-template-columns: repeat(auto-fit, minmax(125px, 1fr)); gap: 9px; }
  button, .btn {
    appearance: none; border: 1px solid rgba(148,163,184,.25); background: rgba(30,41,59,.75);
    color: var(--text); border-radius: 12px; padding: 11px 12px; font-weight: 600; font-size: .9rem;
    cursor: pointer; transition: transform .08s, border-color .15s, background .15s;
  }
  button:active { transform: scale(.97); }
  button.active { background: rgba(56,189,248,.22); border-color: var(--cyan); color: #fff; box-shadow: 0 0 18px rgba(56,189,248,.25); }
  button.primary { background: linear-gradient(135deg, #0284c7, #2563eb); border-color: rgba(56,189,248,.5); }
  button.green { background: rgba(16,185,129,.22); border-color: var(--green); color: #a7f3d0; }
  button.danger { background: rgba(239,68,68,.18); border-color: rgba(248,113,113,.5); color: #fecaca; }
  .row { display: flex; gap: 8px; flex-wrap: wrap; align-items: center; }
  input[type=text], input[type=file] {
    flex: 1; min-width: 160px; background: rgba(7,13,25,.85); color: var(--text);
    border: 1px solid rgba(148,163,184,.3); border-radius: 10px; padding: 10px 12px; font-size: .92rem;
  }
  .stats { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 10px; }
  .stat { background: rgba(7,13,25,.65); border-radius: 12px; padding: 10px 12px; border: 1px solid rgba(255,255,255,.07); }
  .stat .k { font-size: .74rem; color: var(--muted); text-transform: uppercase; }
  .stat .v { font-size: 1.05rem; font-weight: 700; margin-top: 3px; }
  .list { display: grid; gap: 6px; max-height: 220px; overflow-y: auto; }
  .item { display: flex; align-items: center; justify-content: space-between; gap: 8px; background: rgba(7,13,25,.6); padding: 8px 10px; border-radius: 10px; font-size: .88rem; }
  .muted { color: var(--muted); font-size: .84rem; }
  #toast { position: fixed; bottom: 18px; left: 50%; transform: translateX(-50%); background: #0ea5e9; color: #02101c; font-weight: 700; padding: 10px 18px; border-radius: 999px; display: none; z-index: 99; box-shadow: 0 8px 24px rgba(0,0,0,.4); }
</style>
</head>
<body>
<div class="wrap">
  <div class="card">
    <h1>
      <span>Vizio V505-G9 Alpine Remote</span>
      <span class="pill" id="wdtPill">Connecting...</span>
    </h1>
    <div class="muted" id="subline" style="margin-top:6px">Zero-Flash ARMv7 Linux OS</div>
  </div>

  <div class="card">
    <div class="row" style="justify-content:space-between;margin-bottom:10px">
      <h2 style="margin:0">Live 50" TV Screen Preview</h2>
      <div class="row">
        <button onclick="refreshPreview()">Refresh</button>
        <button id="autoBtn" onclick="toggleAuto()">Auto: ON</button>
      </div>
    </div>
    <div class="preview-wrap"><img id="tvImg" src="/api/screenshot.jpg" alt="Live TV /dev/fb0"></div>
  </div>

  <div class="card">
    <h2>Display Modes (Instant Zero-Flicker Switch)</h2>
    <div class="grid-modes" id="modeGrid">
      <button data-mode="dashboard" onclick="setMode('dashboard')">Wall Dashboard</button>
      <button data-mode="night" onclick="setMode('night')">Night Clock</button>
      <button data-mode="matrix" onclick="setMode('matrix')">Matrix Rain</button>
      <button data-mode="starfield" onclick="setMode('starfield')">3D Starfield</button>
      <button data-mode="aurora" onclick="setMode('aurora')">Ambient Aurora</button>
      <button data-mode="photo" onclick="setMode('photo')">Photo / Mirror</button>
      <button data-mode="terminal" onclick="setMode('terminal')">1080p Terminal</button>
    </div>
  </div>

  <div class="card">
    <h2>Phone &amp; Mac Photo Push / Screen Mirroring</h2>
    <div class="row" style="margin-bottom:10px">
      <input type="file" id="photoInput" accept="image/*">
      <button class="primary" onclick="pushPhoto(false)">Show on TV</button>
      <button class="green" onclick="pushPhoto(true)">Show + Save to Slideshow</button>
    </div>
    <div class="row" style="margin-bottom:10px">
      <button id="slideBtn" onclick="toggleSlideshow()">Slideshow: OFF</button>
      <button id="mirrorBtn" class="primary" onclick="toggleBrowserMirror()">Mirror Browser Screen</button>
      <span class="muted" id="mirrorHint">Tip: For ultra-smooth Mac mirroring over HTTP, run <code>mirror_mac_to_tv.py</code>.</span>
    </div>
    <div class="list" id="photoList"></div>
  </div>

  <div class="card">
    <h2>Banner, Live Weather &amp; LAN Monitor</h2>
    <div class="row" style="margin-bottom:10px">
      <input type="text" id="bannerInput" placeholder="Push custom note/message to TV dashboard...">
      <button class="primary" onclick="pushBanner()">Push Banner</button>
    </div>
    <div class="row" style="margin-bottom:12px">
      <input type="text" id="cityInput" placeholder="City for live weather (leave blank for auto)...">
      <button onclick="refreshWeather()">Update Weather</button>
    </div>
    <div class="stats" id="statsGrid"></div>
    <div class="muted" id="irBox" style="margin-top:10px">IR Remote: waiting for keypress...</div>
  </div>

  <div class="card">
    <h2>14 GB USB File Hub (/usb/shared)</h2>
    <div class="row" style="margin-bottom:10px">
      <input type="file" id="fileInput">
      <button class="primary" onclick="uploadShared()">Upload to TV USB</button>
    </div>
    <div class="list" id="fileList"></div>
  </div>

  <div class="card">
    <h2>Power &amp; Watchdog Control</h2>
    <div class="row">
      <button id="kaBtn" class="green" onclick="toggleKeepalive()">Keep-Alive: ON</button>
      <button class="danger" onclick="rebootStock()">Return to Vizio Home (reboot-stock)</button>
    </div>
  </div>
</div>
<div id="toast"></div>
<script>
let autoPreview = true, slideshowOn = false, keepaliveOn = true;
let mirrorStream = null, mirrorTimer = null;

function toast(msg) {
  const el = document.getElementById('toast');
  el.textContent = msg; el.style.display = 'block';
  clearTimeout(el._t); el._t = setTimeout(() => el.style.display = 'none', 2400);
}
async function api(path, body) {
  const r = await fetch(path, body !== undefined ? {
    method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify(body)
  } : {});
  return r.json();
}
function refreshPreview() {
  document.getElementById('tvImg').src = '/api/screenshot.jpg?t=' + Date.now();
}
function toggleAuto() {
  autoPreview = !autoPreview;
  document.getElementById('autoBtn').textContent = 'Auto: ' + (autoPreview ? 'ON' : 'OFF');
}
async function setMode(m) {
  await api('/api/mode', {mode: m});
  toast('Mode -> ' + m);
  await loadStatus();
  setTimeout(refreshPreview, 250);
}
async function pushPhoto(save) {
  const f = document.getElementById('photoInput').files[0];
  if (!f) return toast('Pick an image first!');
  const q = save ? ('?save=' + encodeURIComponent(f.name)) : '';
  const r = await fetch('/api/mirror-frame' + q, { method: 'POST', body: f });
  if (r.ok) { toast('Pushed to 50" TV!'); loadStatus(); setTimeout(refreshPreview, 250); }
  else toast('Upload failed');
}
async function showSavedPhoto(name) {
  await api('/api/photo/show', {name});
  toast('Showing ' + name);
  setTimeout(refreshPreview, 250);
}
async function toggleSlideshow() {
  slideshowOn = !slideshowOn;
  await api('/api/photo/slideshow', {enabled: slideshowOn, interval: 15});
  toast('Slideshow ' + (slideshowOn ? 'ON' : 'OFF'));
  loadStatus();
}
async function toggleBrowserMirror() {
  const btn = document.getElementById('mirrorBtn');
  if (mirrorStream) {
    clearInterval(mirrorTimer); mirrorStream.getTracks().forEach(t => t.stop());
    mirrorStream = null; btn.textContent = 'Mirror Browser Screen'; toast('Mirroring stopped');
    return;
  }
  if (!navigator.mediaDevices || !navigator.mediaDevices.getDisplayMedia) {
    toast('Browser needs HTTPS for screen capture — use mirror_mac_to_tv.py on Mac!');
    return;
  }
  try {
    mirrorStream = await navigator.mediaDevices.getDisplayMedia({video: {frameRate: 5}});
    const vid = document.createElement('video'); vid.srcObject = mirrorStream; await vid.play();
    const c = document.createElement('canvas'); c.width = 1280; c.height = 720;
    const ctx = c.getContext('2d');
    btn.textContent = 'Stop Mirroring';
    let busy = false;
    mirrorTimer = setInterval(async () => {
      if (busy || !mirrorStream) return;
      busy = true;
      ctx.drawImage(vid, 0, 0, c.width, c.height);
      c.toBlob(async b => {
        try { if (b) await fetch('/api/mirror-frame', {method:'POST', body: b}); } finally { busy = false; }
      }, 'image/jpeg', 0.72);
    }, 350);
    toast('Live mirroring started!');
  } catch (e) { toast('Capture cancelled'); }
}
async function pushBanner() {
  const text = document.getElementById('bannerInput').value.trim();
  if (!text) return;
  await api('/api/banner', {text});
  toast('Banner updated!');
  setTimeout(refreshPreview, 400);
}
async function refreshWeather() {
  const city = document.getElementById('cityInput').value.trim();
  const res = await api('/api/weather', {city});
  toast(res.weather || 'Weather updated');
  setTimeout(refreshPreview, 400);
}
async function uploadShared() {
  const f = document.getElementById('fileInput').files[0];
  if (!f) return toast('Pick a file first!');
  const r = await fetch('/api/files/upload?name=' + encodeURIComponent(f.name), {method:'POST', body: f});
  if (r.ok) { toast('Uploaded ' + f.name); loadStatus(); } else toast('Upload failed');
}
async function deleteShared(name) {
  await api('/api/files/delete', {name});
  toast('Deleted ' + name);
  loadStatus();
}
async function toggleKeepalive() {
  keepaliveOn = !keepaliveOn;
  await api('/api/keepalive', {on: keepaliveOn});
  toast('Keep-Alive ' + (keepaliveOn ? 'ON' : 'OFF'));
  loadStatus();
}
async function rebootStock() {
  if (!confirm('Flush USB and reboot cleanly back to Vizio Bedroom Home?')) return;
  await api('/api/reboot-stock', {confirm: 'STOCK'});
  toast('Rebooting back to Vizio Home...');
}
async function loadStatus() {
  try {
    const s = await api('/api/status');
    document.getElementById('wdtPill').textContent = (s.keepalive ? 'WDT HOLD' : 'AUTO 45s') + ' • pings=' + s.wdt_pings;
    document.getElementById('subline').textContent = `${s.ssid} • ${s.ip} • SSH:${s.ssh_sessions} • Up ${Math.floor(s.uptime_s/60)}m ${s.uptime_s%60}s`;
    document.querySelectorAll('#modeGrid button').forEach(b => b.classList.toggle('active', b.dataset.mode === s.mode));
    slideshowOn = !!(s.slideshow && s.slideshow.enabled);
    keepaliveOn = !!s.keepalive;
    document.getElementById('slideBtn').textContent = 'Slideshow: ' + (slideshowOn ? 'ON' : 'OFF');
    document.getElementById('kaBtn').textContent = 'Keep-Alive: ' + (keepaliveOn ? 'ON' : 'OFF');

    const lanHtml = (s.lan || []).map(x => `<div class="stat"><div class="k">LAN ${x.label} (${x.host})</div><div class="v" style="color:${x.ok?'var(--green)':'var(--red)'}">${x.ok ? (x.ms.toFixed(1)+' ms') : 'DOWN'}</div></div>`).join('');
    document.getElementById('statsGrid').innerHTML = `
      <div class="stat"><div class="k">Memory</div><div class="v">${s.ram_used_mb} / ${s.ram_total_mb} MiB</div></div>
      <div class="stat"><div class="k">USB Rootfs Free</div><div class="v">${s.rootfs_free_mb} MiB</div></div>
      <div class="stat"><div class="k">USB Stick Free</div><div class="v">${s.usb_free_gb} GB</div></div>
      ${lanHtml}`;
    if (s.ir_last && s.ir_last.raw) {
      document.getElementById('irBox').textContent = `Last Vizio IR Remote: ${s.ir_last.name} (cmd=0x${s.ir_last.cmd}, raw=${s.ir_last.raw}) -> ${s.ir_last.action}`;
    }
    document.getElementById('photoList').innerHTML = (s.photos || []).map(p =>
      `<div class="item"><span>${p.name} (${(p.bytes/1024).toFixed(0)} KB)</span><button onclick="showSavedPhoto('${p.name.replace(/'/g,"\\'")}')">Show</button></div>`
    ).join('') || '<div class="muted">No saved slideshow photos yet — upload one above!</div>';
    document.getElementById('fileList').innerHTML = (s.files || []).map(f =>
      `<div class="item"><span>${f.name} (${(f.bytes/1024).toFixed(1)} KB)</span><div class="row"><a class="btn" style="text-decoration:none;padding:6px 10px" href="/api/files/download?name=${encodeURIComponent(f.name)}">Download</a><button class="danger" style="padding:6px 10px" onclick="deleteShared('${f.name.replace(/'/g,"\\'")}')">Del</button></div></div>`
    ).join('') || '<div class="muted">Drop files here to store on the TV\'s 14 GB USB stick.</div>';
  } catch (e) {}
}
loadStatus();
setInterval(loadStatus, 4000);
setInterval(() => { if (autoPreview && !mirrorStream) refreshPreview(); }, 3500);
</script>
</body>
</html>
"""


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args) -> None:
        return

    def _send(self, code: int, body: bytes, ctype: str = "application/json") -> None:
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _json(self, obj: dict, code: int = 200) -> None:
        self._send(code, json.dumps(obj).encode("utf-8"), "application/json")

    def _read_body(self, limit: int = 64 * 1024 * 1024) -> bytes:
        n = int(self.headers.get("Content-Length", "0") or 0)
        if n < 0 or n > limit:
            raise ValueError("body too large")
        return self.rfile.read(n) if n else b""

    def do_GET(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        try:
            if path == "/" or path == "/index.html":
                self._send(200, INDEX_HTML.encode("utf-8"), "text/html; charset=utf-8")
            elif path == "/api/status":
                self._json(get_system_status())
            elif path == "/api/screenshot.jpg":
                jpg = capture_fb_jpeg()
                self._send(200, jpg, "image/jpeg")
            elif path == "/api/files":
                self._json({"files": list_shared_files()})
            elif path == "/api/files/download":
                name = safe_filename((qs.get("name") or [""])[0])
                fp = SHARED_DIR / name
                if not fp.is_file():
                    self._json({"error": "not found"}, 404)
                    return
                data = fp.read_bytes()
                ct = mimetypes.guess_type(name)[0] or "application/octet-stream"
                self.send_response(200)
                self.send_header("Content-Type", ct)
                self.send_header("Content-Disposition", f'attachment; filename="{name}"')
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            else:
                self._json({"error": "not found"}, 404)
        except Exception as exc:
            self._json({"error": str(exc)}, 500)

    def do_POST(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        try:
            if path == "/api/mode":
                data = json.loads(self._read_body(4096) or b"{}")
                m = set_mode(str(data.get("mode", "dashboard")))
                self._json({"ok": True, "mode": m})
            elif path == "/api/banner":
                data = json.loads(self._read_body(4096) or b"{}")
                txt = re.sub(r"[^ -~]", "", str(data.get("text", ""))).strip()[:96]
                if txt:
                    WEATHER_FILE.write_text(txt + "\n", encoding="utf-8")
                self._json({"ok": True, "text": txt})
            elif path == "/api/weather":
                data = json.loads(self._read_body(4096) or b"{}")
                city = urllib.parse.quote(str(data.get("city", "")).strip()[:48])
                url = f"https://wttr.in/{city}?format=%l:+%C+%t+(feels+%f)"
                req = urllib.request.Request(url, headers={"User-Agent": "curl/8.0"})
                with urllib.request.urlopen(req, timeout=6) as resp:
                    w = re.sub(r"[^ -~]", "", resp.read().decode("utf-8", "ignore")).strip()[:96]
                if w:
                    WEATHER_FILE.write_text(w + "\n", encoding="utf-8")
                self._json({"ok": True, "weather": w})
            elif path == "/api/mirror-frame":
                body = self._read_body(32 * 1024 * 1024)
                if not body:
                    self._json({"error": "empty body"}, 400)
                    return
                save_name = (qs.get("save") or [""])[0]
                if save_name:
                    PHOTOS_DIR.mkdir(parents=True, exist_ok=True)
                    clean = safe_filename(save_name)
                    if not os.path.splitext(clean)[1]:
                        clean += ".jpg"
                    (PHOTOS_DIR / clean).write_bytes(body)
                push_mirror_image(body, switch_mode=True)
                self._json({"ok": True, "bytes": len(body)})
            elif path == "/api/photo/show":
                data = json.loads(self._read_body(4096) or b"{}")
                name = safe_filename(str(data.get("name", "")))
                fp = PHOTOS_DIR / name
                if not fp.is_file():
                    self._json({"error": "photo not found"}, 404)
                    return
                push_mirror_image(fp.read_bytes(), switch_mode=True)
                self._json({"ok": True, "name": name})
            elif path == "/api/photo/slideshow":
                data = json.loads(self._read_body(4096) or b"{}")
                with STATE_LOCK:
                    SLIDESHOW_CFG["enabled"] = bool(data.get("enabled", False))
                    if "interval" in data:
                        SLIDESHOW_CFG["interval"] = max(3, min(3600, int(data["interval"])))
                if SLIDESHOW_CFG["enabled"]:
                    set_mode("photo")
                self._json({"ok": True, "slideshow": SLIDESHOW_CFG})
            elif path == "/api/files/upload":
                name = safe_filename((qs.get("name") or ["upload.bin"])[0])
                body = self._read_body(64 * 1024 * 1024)
                SHARED_DIR.mkdir(parents=True, exist_ok=True)
                (SHARED_DIR / name).write_bytes(body)
                self._json({"ok": True, "name": name, "bytes": len(body)})
            elif path == "/api/files/delete":
                data = json.loads(self._read_body(4096) or b"{}")
                name = safe_filename(str(data.get("name", "")))
                fp = SHARED_DIR / name
                if fp.is_file():
                    fp.unlink()
                self._json({"ok": True})
            elif path == "/api/keepalive":
                data = json.loads(self._read_body(4096) or b"{}")
                cmd = "on" if data.get("on", True) else "off"
                subprocess.run(["/usr/local/bin/stay-awake", cmd], check=False, timeout=5)
                self._json({"ok": True, "keepalive": KEEPALIVE_FLAG.exists()})
            elif path == "/api/reboot-stock":
                data = json.loads(self._read_body(4096) or b"{}")
                if data.get("confirm") != "STOCK":
                    self._json({"error": "confirmation required"}, 400)
                    return
                self._json({"ok": True, "action": "rebooting"})
                threading.Thread(
                    target=lambda: (time.sleep(0.5), subprocess.run(["/usr/local/bin/reboot-stock"], check=False)),
                    daemon=True,
                ).start()
            else:
                self._json({"error": "not found"}, 404)
        except Exception as exc:
            self._json({"error": str(exc)}, 500)


def main() -> None:
    PHOTOS_DIR.mkdir(parents=True, exist_ok=True)
    SHARED_DIR.mkdir(parents=True, exist_ok=True)
    threading.Thread(target=lan_monitor_loop, daemon=True).start()
    threading.Thread(target=slideshow_loop, daemon=True).start()
    port = int(os.environ.get("OWNER_WEBD_PORT", "8080"))
    server = ThreadingHTTPServer(("0.0.0.0", port), Handler)
    server.daemon_threads = True
    print(f"owner-webd listening on http://0.0.0.0:{port}", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
