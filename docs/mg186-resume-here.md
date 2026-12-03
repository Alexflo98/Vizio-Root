# RESUME HERE — Current Status & Next Steps (Vizio V505-G9 / MG186)

*Updated 2026-12-02. Phase 1 (Option A: repeatable warm boot, TV-remote Alpine
ARMv7 USB Live OS, scatter-gather RAM staging, and 5 GHz Wi-Fi + Dropbear SSH)
is verified on physical hardware.*

## 1. What is already proven on physical hardware

Nothing below writes to flash/eMMC. All warm-handoff runs recover automatically
to stock SSH via the 45-second hardware watchdog (~88–99 s) with all 4 CPUs online.

- **Persistent stock customization layer (daily-driver ready):** owner-key-only
  root SSH, TV-local native Home dashboard + custom splash + on-TV shell (no
  UniFi or always-on computer required), streaming and casting verified,
  reversible firmware-update guard. See [verified-root-sequence](verified-root-sequence.md)
  and [tv-local-home](tv-local-home.md).
- **Warm handoff to owner Linux 3.18 kernel + USB confirmation (Nov 28):**
  `CONFIG_USB_MTK53xx_HCD=y` and `CONFIG_USB_STORAGE=y` are **already built-in**
  (`tools/owner-handoff/kernel-build/owner-kernel-usb-builtin.config`). On real
  silicon, the relocated owner kernel reached PID 1, enumerated the USB
  mass-storage FAT volume, wrote `DONE.TXT` (`PID=1`, matching trial ID),
  captured a 54,378-byte RAM console log, and auto-recovered to stock. See
  [boot-log-progress](mg186-boot-log-progress.md).
- **Visible panel output (Nov 28):** inherited three 1920×1080 ARGB8888
  framebuffers (`owner_scanout.ko` + `simplefb.ko`), passed all 51 pixel checks,
  and displayed color bars + `OWNER KERNEL` on the physical TV panel (observed
  by the owner in trial 4, auto-recovered in 98.983 s). See
  [owner-display-progress](mg186-owner-display-progress.md).
- **Zero-base kernel layout (Nov 28):** `CONFIG_PHYS_OFFSET=0x0` with
  `TEXT_OFFSET=0x01008000` / `ZRELADDR=0x01008000` restores factory
  `PHYSICAL`/`VIRTUAL` address arithmetic while keeping kernel text above
  protected low RAM; passed all 51 pixel checks and auto-recovered in 98.743 s.
  See [zero-base-layout](mg186-zero-base-layout.md).
- **Factory interfaces, ARM branch veneers & USB log snapshots (Nov 28):**
  implemented 6 missing kernel interfaces + `arm_veneers.py` + live `/dev/kmsg`
  USB logging (`OWNER-<runid>.LOG`). Passed on hardware (USB ready at 3.295 s,
  3/3 framebuffers by 3.377 s, veneered probe PASS at 3.413 s, clean unmount at
  3.457 s, both 58 KB RAM log and 60 KB USB log recovered, stock SSH back in
  87.631 s). See [owner-module-progress](mg186-owner-module-progress.md).
- **One-command repeatable warm boot & live 1080p interactive console (Dec 1):**
  built reproducible CI bundle (`.github/workflows/build-owner-interactive.yml`,
  zero-base `zImage` 3.58 MiB with static musl 1.2.5 `init+fbterm` + compact
  BusyBox, `USB_HID=y`, 9 USB-Ethernet drivers, `OWNDCFG1` zero-compile
  per-boot log binding, and `owner_watchdog.ko`) + one-command Mac runner
  (`tools/owner-handoff/warm_boot.py`). Verified on physical TV (`<TV_IP>`):
  `12/12` factory getters matched, `arm=0` dry-run PASS, live `arm=1` launch
  displayed the **1080p `MG186 OWNER KERNEL` interactive console & BusyBox shell**
  on the physical panel (observed by owner), loaded `simplefb.ko`,
  `owner_scanout.ko`, and `owner_watchdog.ko` (`rc=0`), captured 26,102-byte
  USB log (`OWNER-e1bd1ef1a2f23aba3952b7fac5b498f8.LOG`) + `DONE.TXT`
  (`mode=interactive`), and auto-recovered stock SSH in `86.967 s` (`CPUs=0-3`,
  clean modules, zero flash writes).
- **TV-remote Alpine ARMv7 USB Live OS + revamped Bedroom Home (Dec 1):**
  added standalone TV-side zero-compile `owner-bind` + `owner-bootd`
  (`127.0.0.1:8872`, token-authenticated, responsive `vw`/`vh` webview UI),
  `launch-on-tv.sh`, 1..3 active-plane `owner_scanout.ko`, 512 MiB Alpine Linux
  3.20.3 ARMv7 `rootfs.ext4` (3.18-compatible ext4) staged on the side USB
  stick (`/tmp/mnt/usb/sda1/owner-os/`), and polished Bedroom Home Loki UI
  (`tools/owner-interactive/deploy_bedroom_home.py`, aurora 1080p wallpaper,
  4-tab dock with `Owner Linux` tab). Verified end-to-end on physical TV
  launched directly from the Vizio remote (`run=e10e541085a865b65121f32253ba817b`,
  `OWNER-e10e541085a865b65121f32253ba817b.LOG` 25.1 KiB): skipped inactive
  webview plane 2 (`READY 2 validated 1920x1080 ARGB8888 surface(s)`), mounted
  `/usb/owner-os/rootfs.ext4` (512 MiB) via `/dev/loop0` at `/mnt/root`,
  displayed **`MG186 ALPINE USB OS` (`mg186-alpine:~#`)** on the TV panel
  (observed by owner), wrote `DONE.TXT` (`mode=usb-live-os`), enumerated
  built-in `star` Ethernet + internal MediaTek `0e8d:7612` (`802.11ac WLAN`) on
  `usb 1-1`, and auto-recovered cleanly to stock Bedroom Home.
- **Native 5 GHz 802.11ac Wi-Fi + key-only Dropbear SSH inside Alpine USB OS (Dec 1):**
  audited stock `mtprealloc.ko` (7 undef) + `mt7662u_sta.ko` (163 undef) against
  the zero-base owner kernel `System.map` (`170/170` symbols matched, matching
  vermagic), veneered both on-device via `arm_veneers.py --strip-module-signature`
  (8 + 154 veneers, zero vendor blobs in git), installed `dropbear`,
  `wpa_supplicant`, `iw`, `iproute2`, `curl`, `nano`, and `htop` into the 512 MiB
  Alpine 3.20 ARMv7 `rootfs.ext4`, and verified live on hardware
  (`run=b8cfb9f3b9925dc85ef3db0e6c7ce355`): `mtprealloc.ko` + `mt7662u_sta.ko`
  loaded `rc=0`, associated over **5 GHz 802.11ac (`freq=5300`, `ieee80211ac=1`)**,
  obtained a LAN IP via DHCP, accepted key-only **`dropbear` SSH** from the owner's computer,
  returned `owner-info` (`Alpine Linux v3.20`, `991 MB` free RAM, `432.8 MB`
  writable rootfs free, `14.1 GB` USB free, `apk-tools 2.14.4`), and pinged
  `1.1.1.1` in `15.177 ms` (0% loss). See full chronological guide in
  [mg186-alpine-usb-os-guide.md](mg186-alpine-usb-os-guide.md).
- **Read-only/bounded diagnostics (Nov 29–30):** bounded clock-status RAM trial
  passed with auto-recovery; reversible MUSB and xHCI binding/release
  diagnostics passed cleanly on stock. See
  [attended-checks-2026-11-30](mg186-attended-checks-2026-11-30.md).

## 2. Closed or frozen tracks (do not reopen without an explicit decision)

- **Closed — Cold-boot persistence (`B1` & `B2`):** `B1` enforcement bit 20 at
  `0xf0008664` is efuse-latched; `B2` `nfsb_verify` enforces full-width exact
  integer equality (`sig^3 mod N == SHA256`, no PKCS#1 padding scan; ~2^171 to
  forge). See [b1-b2-static-gates](mg186-b1-b2-static-gates.md). **Do not reopen.**
  Any owner-built kernel on this TV is a warm-booted RAM guest launched from
  rooted stock.
- **Frozen / paused — APROC/PCM audio & deep DMA-quiescence scaffolding:** no
  launch-ready owner-audio image exists (`owner_aproc_boot_run` and
  `owner_pcm_flow_push` have zero production callers; see
  [mg186-audio-test-critical-path](mg186-audio-test-critical-path.md)). The
  paused retained-PCM-copy draft from commit `3b81a34` is left untouched and
  unvalidated — **do not resume it** unless the owner explicitly decides to
  revive audio.

## 3. Next steps when at home with the TV & Mac build machine

**Owner decision (2026-12-01):** Maintain **both** tracks together — keep the
working stock TV-local Home (Option B) as the stable daily-driver base, and
build the on-demand RAM-only owner kernel (Option A) on top of it (zero flash
writes, clean reboot back to stock). **Do Option A first, then move back to
Option B.**

### Phase 1 — Option A (owner-kernel repeatable warm boot + interactivity) — **DONE (Dec 2)**

- **Completed and live-verified on hardware:** one-command runner
  (`tools/owner-handoff/warm_boot.py`), standalone TV-side launcher
  (`owner-bind`, `owner-bootd`, `launch-on-tv.sh`), 3-tier RAM staging
  (`owner_handoff.c`: DMA Lowmem → HighMem contiguous 4 MiB → scatter-gather),
  overscan-safe 1080p interactive `fbterm` (`110×29`, `/tmp/owner-fb-pause` hook)
  + `owner_watchdog.ko`, 512 MiB writable Alpine 3.20 ARMv7 USB Live OS,
  native 5 GHz 802.11ac Wi-Fi (`MT7612U`) + key-only Dropbear SSH (`ssh tv-alpine`),
  infinite SSH/`stay-awake` watchdog keep-alive (verified >3 min uptime with
  `pings=52+`, `/sys` mounted `rw`), and native C 1080p ARGB8888 Alpine Wall
  Dashboard (`tools/owner-interactive/owner_dash.c`, compiled natively on the TV
  and verified live on `/dev/fb0..1`). See
  [mg186-alpine-usb-os-guide.md](mg186-alpine-usb-os-guide.md).

### Phase 2 — Option B (daily-driver stock TV-local Home packaging) — **NEXT**

1. **Snapshot and package the working stock TV-local Home layer:** consolidate
   `deploy_bedroom_home.py` backup/rollback into a clean, tested snapshot and
   restore path (covering the native Loki dashboard, aurora wallpaper, custom
   splash, `owner-bootd`, and firmware-update guard; see
   [tv-local-home](tv-local-home.md#packaging-work-still-needed)). Keep heavy
   kernel builds and OS images on the Mac/USB stick, not on TV flash.

## 4. Safety rules (always enforce)

- **Zero flash/eMMC writes** during warm-handoff work; watchdog + power-cycle
  remain the recovery path.
- **Never reuse an expired per-boot bound image** — always allocate a fresh held
  RAM log buffer, nonce, and live OSD descriptor reservation for each boot.
- **Never rebuild the stock-kernel handoff loader against the relocated owner
  kernel config** — the loader's address translation must match the running
  zero-base stock kernel.
- **Keep everything offline/local** and give the owner an explicit heads-up
  before running any live command that reboots or launches on the TV.
