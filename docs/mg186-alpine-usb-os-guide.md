# MG186 Owner Linux — Alpine ARMv7 USB Live OS, 1080p Wall Engine & Custom Home Guide

*Complete chronological engineering record and reproducible, PII-free tutorial for running a writable **Alpine Linux 3.20.3 ARMv7** OS off a side USB drive on a rooted **Vizio V505-G9 (MG186, firmware `2.600.596.0-10`)**, launched directly from the Vizio remote.*

---

## Safety Guarantees & Scope Boundaries

- **Zero internal flash/eMMC writes from the owner kernel:** `CONFIG_MMC`, `CONFIG_MMC_BLOCK`, and all MTK eMMC/MSDC drivers are disabled in the owner kernel config. Everything in Owner Linux lives strictly in RAM and on the side USB stick (`/usb/owner-os/`).
- **100% reversible:** Cold-boot persistence (`B1`/`B2` RSA/efuse gates) is intentionally out of scope. Every warm-handoff run arms the 45-second PDWNC hardware watchdog (`0xf0028000`). Unattended boots (no USB keyboard and no active SSH/`stay-awake` session) automatically reset back to stock Vizio Home.
- **No secrets or vendor binaries in git:** Stock Wi-Fi modules (`mtprealloc.ko`, `mt7662u_sta.ko`), firmware (`mt7662_*.bin`), `.dat` profiles, and `wpa.conf` are staged directly from the owner's own TV onto their USB stick at deploy time. SSH access is strictly public-key only (`dropbear -s -g`).

---

## Part 1 — Chronological Build & Completion Timeline (In Order)

### 1. Stock Root Layer & TV-Local Native Home
- Established owner-key-only root SSH on stock Linux `3.18.25`, reversible firmware-update guard, and a TV-local native Loki Home dashboard (`loki.service` running from `/vendor/3rd_rw/owner-ssh/loki-native-20261027/`). See [verified-root-sequence.md](verified-root-sequence.md) and [tv-local-home.md](tv-local-home.md).
- Audited cold-boot persistence gates (`B1` & `B2`) and closed cold-boot persistence in favor of zero-flash warm handoff from stock Linux. See [mg186-b1-b2-static-gates.md](mg186-b1-b2-static-gates.md).

### 2. Zero-Base Warm Handoff, Inherited 1080p Scanout & ARM Branch Veneers
- Built `tools/owner-handoff/owner_handoff.ko` (for stock `3.18.25` without `CONFIG_KEXEC`) to stage an owner `zImage`, park secondary CPUs, mask interrupts, arm the 45 s PDWNC watchdog, disable the MMU via `soft_restart` / `cpu_v7_reset`, and branch to the owner kernel.
- Relocated the owner kernel to **`CONFIG_PHYS_OFFSET=0x0`** with **`TEXT_OFFSET=0x01008000` / `ZRELADDR=0x01008000`**, preserving factory `PHYSICAL`/`VIRTUAL` address arithmetic while reserving low RAM (`0x0..0x01000000`).
- Inherited active 1920×1080 ARGB8888 OSD scanout planes read-only (`simplefb.ko` + `owner_scanout.ko`), proved USB mass-storage boot logging (`OWNER-<run>.LOG` + `DONE.TXT` matched against `MG186.ID`), and built `tools/owner-modules/arm_veneers.py` to add ARM external-call veneers to stock modules whose `BL` relocations would otherwise exceed ±32 MiB from `0xbf000000` to `_text=0xc1008000`.

### 3. Zero-Compile `OWNDCFG1` Binding & 1080p Interactive Console
- Replaced per-boot kernel recompiles with a position-independent PC-relative **`OWNDCFG1`** header inside `arch/arm/boot/compressed/head.S` (`zImage` offset `0xac0` = 2752), patched at boot time with the fresh `ram_log_probe.ko` 64 KiB physical address (`log_phys`).
- Built `tools/owner-interactive/`:
  - **`owner_watchdog.ko`**: owner-kernel PDWNC module (`/sys/module/owner_watchdog/parameters/action` accepts `ping` and `reboot`).
  - **`fbterm_core.c` + `fbterm.c` + `init.c`**: VT100 terminal renderer across all active 1920×1080 ARGB8888 OSD planes, USB HID QWERTY input (`F10` / `Ctrl+Alt+Del` → stock reboot), and safety-first watchdog policy (never feeds WDT on unattended boot).
  - **Size-limit fix:** static glibc initramfs exceeded the 4 MiB staging window (`4.36 MiB`); building **musl 1.2.5** for ARM in CI shrank the complete `zImage` (kernel + `init+fbterm` + BusyBox + modules) to **~3.59 MiB**.

### 4. Writable 512 MiB Alpine ARMv7 USB Live OS & Vizio-Remote Launcher
- Enabled `BLK_DEV_LOOP`, `EXT4_FS`, `SQUASHFS`, `USB_HID`, `INPUT_JOYDEV`, and 9 USB-Ethernet drivers in the owner kernel while keeping all MMC/eMMC drivers disabled.
- Built a **512 MiB Alpine Linux 3.20.3 ARMv7** `rootfs.ext4` in CI formatted for Linux 3.18 compatibility:
  ```bash
  mkfs.ext4 -F -L OWNER_OS -O ^metadata_csum,^metadata_csum_seed,^orphan_file,^64bit -d alpine-root rootfs.ext4
  ```
- Updated `init.c` + `fbterm.c` to loop-mount `/usb/owner-os/rootfs.ext4` at `/mnt/root`, bind-mount `/dev`, `/dev/pts`, `/proc`, `/sys`, `/tmp`, `/usb`, and `chroot` the interactive PTY shell straight into Alpine (`mg186-alpine:~#`).
- Built standalone TV-side tools (`owner_bind.c`, `owner_bootd.c` on `127.0.0.1:8872`, `launch-on-tv.sh`, and `deploy_bedroom_home.py` with 1080p band-free aurora wallpaper, glass clock card, and 4-tab dock with `Owner Linux` tab).
- Resolved live hardware issues: 1..3 active OSD plane support in fullscreen webview (`owner_scanout.c`), unescaped JS `\n` + `SIGCHLD` + socket timeouts (`owner_bootd.c`), flattened Loki `<Focusable>` row hierarchy (`deploy_bedroom_home.py`), and zero-initialized `struct resource` (`owner_scanout.c`).

### 5. Native 5 GHz 802.11ac Wi-Fi (`MT7612U`) & Key-Only Dropbear SSH
- Audited stock `mtprealloc.ko` (7 undef) + `mt7662u_sta.ko` (163 undef) against the zero-base owner kernel `System.map`: **170 / 170 symbols matched** with identical vermagic (`3.18.25 SMP preempt mod_unload ARMv7 `).
- Transformed both on-device via `arm_veneers.py --strip-module-signature` (8 + 154 veneers, zero vendor blobs in git).
- Installed `dropbear`, `wpa_supplicant`, `iw`, `iproute2`, `curl`, `nano`, and `htop` into `rootfs.ext4`, unlocked `root:*:` for key-only Dropbear auth (`dropbear -s -g`), pre-generated persistent Ed25519 + RSA host keys so boot never blocks on early entropy, and wired automatic **SSH watchdog keep-alive** (`/usr/local/bin/owner-net-up.sh`, `stay-awake`, `reboot-stock`, and `fbterm.c`).

### 6. HighMem Zero-Reboot Staging, Overscan-Safe Console & Infinite Watchdog Keep-Alive
- **3-Tier RAM Staging (`owner_handoff.c`):** Added **`contiguous-high`** (`alloc_pages(GFP_KERNEL | __GFP_HIGHMEM, 10)` preferring Bank 0 `< 0x32f00000` + 1 lowmem order-0 page for the proven 14-word `build_shim()`) between `contiguous-low` and `scatter-gather`, because HighMem retains 12–17 free 4 MiB contiguous blocks even after 21+ hours of TV uptime when `DMA order-10 == 0`.
- **Watchdog `/sys` RW fix:** Remounted `/sys` read-write after `usb_bootlog` so every `owner_watchdog` keep-alive ping succeeds cleanly (verified past 24+ minutes uptime with `pings=520+` and zero watchdog resets).
- **Overscan-Safe `fbterm` + `/tmp/owner-fb-pause`:** Added 44 px top / 52 px bottom / 80 px side safe-area margins (`110×29` grid) so the entire top status bar sits cleanly inside the TV's visible frame, plus `/tmp/owner-fb-pause` so fullscreen `/dev/fb0` apps own scanout flicker-free and restore the terminal cleanly on exit.

![Overscan-Safe 1080p Alpine Console](images/alpine-fbterm-console.jpg)

### 7. 1080p ARGB8888 Alpine Wall Dashboard (`owner-dash`)
- Built a zero-dependency pure-C 1080p framebuffer engine (`tools/owner-interactive/owner_dash.c`) compiled natively on the TV over Wi-Fi (`apk add gcc musl-dev linux-headers`):
  - Smooth ordered-dithered Midnight-Aurora backdrop (band-free on 8-bit TV panels)
  - NTP-synced rounded-segment vector digital clock + full date
  - Frosted glass cards: CPU / RAM / USB rootfs telemetry, 5 GHz Wi-Fi & watchdog status, live 60 s CPU + network waveform sparkline, live LAN latency monitor, and weather/custom message ticker

![1080p Alpine Wall Dashboard](images/alpine-wall-dashboard.jpg)

### 8. Multi-Mode Visual Engine, Phone/Computer Web Remote, Screen Mirroring, Vizio IR Remote & USB File Hub
- Expanded `owner-dash` into a **7-mode zero-flicker engine** controlled live via `/tmp/owner-screen-mode`: `dashboard`, dimmed OLED-style `night` clock, 1080p `matrix` digital rain, 3D `starfield` warp, ambient `aurora`, `photo`/live screen mirror (`/tmp/owner-mirror.raw`), and `terminal`.
- Built **`owner-webd`** (`tools/owner-interactive/owner_webd.py` on `http://<TV_IP>:8080`, Python 3 + Pillow): mobile-first dark-glass Web Remote with live `/dev/fb0` TV screen preview, one-tap mode switching, photo push & USB slideshow (`/usb/owner-os/photos/`), background LAN ping monitor, custom banner/weather controls, 14 GB USB File Hub (`/usb/shared/`), watchdog toggle, and confirmed `reboot-stock`.
- Built **`mirror_mac_to_tv.py`** for 1-command live screen mirroring from the owner's Mac to the 50" TV over Wi-Fi.
- Built **`owner-ird`** (`tools/owner-interactive/owner_ird.py`): polls the hardware PDWNC IRRX block (`0xf0028200` via `/dev/mem`, already initialized to Vizio NEC `addr=0x04`) so the physical Vizio remote cycles modes (D-pad / CH), jumps to Dashboard (OK / INFO), toggles Night Clock (BACK), and triggers `reboot-stock` (double-press POWER / HOME within 3 s).

| Bedroom Night Clock (`night`) | 1080p Matrix Digital Rain (`matrix`) |
| :---: | :---: |
| ![Bedroom Night Clock](images/alpine-night-clock.jpg) | ![Matrix Digital Rain](images/alpine-matrix-rain.jpg) |

| 3D Starfield Warp (`starfield`) | Ambient Midnight-Aurora (`aurora`) |
| :---: | :---: |
| ![3D Starfield Warp](images/alpine-starfield.jpg) | ![Ambient Midnight-Aurora](images/alpine-ambient-aurora.jpg) |

### 9. Yes, It Runs DOOM (`doomgeneric_mg186.c` on `/dev/fb0`)
- Built a native 1080p ARGB8888 `/dev/fb0..2` + USB HID keyboard platform backend (`tools/owner-interactive/doomgeneric_mg186.c`) scaling DOOM's `640×400` frame to `1600×1000` centered inside `1920×1080` (overscan-safe), compiled natively on the TV against upstream `doomgeneric` + open-source **Freedoom: Phase 1** (`freedoom1.wad`), and verified live on the physical panel:

![DOOM Running Live on Vizio V505-G9 /dev/fb0](images/alpine-doom-live.jpg)

### 10. Stock Custom Home Snapshot & Restore Tool (Phase 2)
- Built `tools/owner-interactive/snapshot_bedroom_home.py` to archive and SHA-256-verify the stock custom Home layer (Loki templates, aurora wallpaper, `owner-bootd`, `owner-linux` configs, systemd unit) with dry-run + `--apply` restore.

---

## Part 2 — Reproducible Public Tutorial (In Order, Zero Personal Info)

### Prerequisites
- A rooted MG186 TV (stock `3.18.25`) reachable over SSH on the owner's LAN (`<TV_IP>`) with a pinned owner SSH key (e.g. `~/.ssh/owner_tv`) and `known_hosts` (`~/.ssh/owner_tv_known_hosts`).
- A FAT32 USB stick plugged into the TV's side USB port containing a 32-hex-character `MG186.ID` file (plus newline) in its root directory (mounted at `/tmp/mnt/usb/sda1` on stock TV).
- An owner's computer (macOS or Linux) with `ssh`, `python3`, and GitHub CLI (`gh`) or a downloaded CI artifact bundle.

### Step 1 — Run Offline Verification Locally
```bash
cc -std=c11 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
  tools/owner-interactive/fbterm_core.c tools/owner-interactive/test_fbterm.c -o /tmp/test_fbterm && /tmp/test_fbterm
cc -std=c11 -Wall -Wextra -Werror -O1 tools/owner-interactive/owner_bootd.c -o /tmp/test_bootd
cc -std=c11 -Wall -Wextra -Werror -O2 tools/owner-interactive/owner_dash.c -lm -o /tmp/test_dash
python3 tools/owner-interactive/test_owner_bind.py
python3 tools/owner-handoff/test_warm_boot.py
python3 tools/owner-interactive/deploy_bedroom_home.py --self-test
```

### Step 2 — Build & Download the CI Bundle
Trigger or download the latest green artifact from `.github/workflows/build-owner-interactive.yml`:
```bash
gh workflow run build-owner-interactive.yml --ref main
# Wait for completion, then download:
mkdir -p private/artifacts/owner-interactive
gh run download <RUN_ID> -n owner-interactive-bundle -D private/artifacts/owner-interactive
```
This produces the verified zero-base `zImage-owner-interactive`, 512 MiB Alpine ARMv7 `rootfs.ext4.gz`, 3-tier `owner_handoff.ko`, `ram_log_probe.ko`, `owner-bind`, `owner-bootd`, `launch-on-tv.sh`, and stock memory/register readers.

### Step 3 — Deploy USB Live OS, Wi-Fi/SSH & Custom Home Launcher to the TV
```bash
python3 tools/owner-interactive/deploy_bedroom_home.py \
  --host <TV_IP> \
  --identity ~/.ssh/owner_tv \
  --known-hosts ~/.ssh/owner_tv_known_hosts \
  --artifacts private/artifacts/owner-interactive
```
What this does (safely & reversibly):
1. Stages `zImage-owner-interactive`, `stock.dtb`, stock-ABI modules/tools, and unpacks the 512 MiB Alpine `rootfs.ext4` onto `/tmp/mnt/usb/sda1/owner-os/` (zero bytes of OS images on TV flash).
2. Copies the owner's SSH public key (`ssh-keygen -y -f ~/.ssh/owner_tv`) to `/tmp/mnt/usb/sda1/owner-os/authorized_keys` (`0600`).
3. Pulls `mtprealloc.ko` and `mt7662u_sta.ko` from the owner's TV into a temporary directory, adds ARM branch veneers with `arm_veneers.py --strip-module-signature`, uploads them to `/tmp/mnt/usb/sda1/owner-os/wifi/`, and copies `/vendor/linux_rootfs/lib/firmware/mt7662_*.bin`, `RT2870STA/*.dat`, and `/vendor/3rd_rw/wpa_supplicant/wpa.conf` directly on-TV (zero Wi-Fi credentials leave the TV).
4. Installs `owner-bootd` (`127.0.0.1:8872`, token-authenticated) + `launch-on-tv.sh` into `/vendor/3rd_rw/owner-ssh/owner-linux/` and hooks it into boot startup.
5. Backs up existing custom Home templates & wallpaper to `/vendor/3rd_rw/owner-ssh/loki-native-20261027/backups/home-<timestamp>/`, installs the revamped aurora UI + `Owner Linux` tab, and reloads `loki.service`.

*(Use `--home-only` to iterate on Home XML/wallpaper in ~5 seconds, or `--skip-rootfs` to update kernel/tools without re-streaming `rootfs.ext4`.)*

### Step 4 — Launch Alpine ARMv7 Owner Linux
- **From the Vizio remote:** Press **HOME** → **Owner Linux** → **Launch Owner Linux** → **Confirm & Launch** (or run **Safe Dry-Run Check** first).
- **From the owner's computer (optional, captures 64 KiB RAM dump + USB log):**
  ```bash
  python3 tools/owner-handoff/warm_boot.py \
    --host <TV_IP> \
    --identity ~/.ssh/owner_tv \
    --known-hosts ~/.ssh/owner_tv_known_hosts \
    --artifacts private/artifacts/owner-interactive \
    --dtv-driver private/dtv_driver.ko \
    --launch --confirm-launch
  ```

### Step 5 — Connect Over Key-Only SSH (No Keyboard Required!)
Once the TV displays **`MG186 ALPINE USB OS`** and `[net] Ready! SSH: ssh root@<TV_IP>` (~10 seconds after launch), connect from the owner's computer:
```bash
ssh -i ~/.ssh/owner_tv -o StrictHostKeyChecking=accept-new root@<TV_IP>
```
Useful built-in commands inside Alpine:
- `owner-info` — kernel, RAM, 512 MiB USB rootfs, display, Wi-Fi/Ethernet IP, and SSH status
- `apk add <pkg>` — install any Alpine 3.20 ARMv7 package persistently onto `/usb/owner-os/rootfs.ext4`
- `stay-awake on|off|status` — keep the TV in Alpine even after disconnecting SSH
- `screen-mode <dashboard|night|matrix|starfield|aurora|photo|terminal>` — switch 1080p `/dev/fb0` visual modes live
- `reboot-stock` — flush filesystems and immediately return to stock Vizio Home (or press **`F10`** / `Ctrl+Alt+Del` on a USB keyboard)

### Step 6 — Install & Run the 1080p Visual Engine, Web Remote, Screen Mirroring & IR Daemon
Inside Alpine (over SSH), install the lightweight build/runtime packages once (persisted on your USB `rootfs.ext4`):
```bash
apk add --no-cache gcc musl-dev linux-headers python3 py3-pillow
```
Copy `tools/owner-interactive/owner_dash.c`, `font8x16.h`, `owner_webd.py`, and `owner_ird.py` onto the TV, compile `owner_dash.c` natively:
```bash
gcc -std=c11 -O2 -Wall -Wextra -Werror owner_dash.c -lm -o /usr/local/bin/owner-dash
```
Then launch all three services (`owner-dash`, `owner-webd`, `owner-ird`) and open **`http://<TV_IP>:8080`** from any phone or computer on your LAN!

To stream live screen mirroring from the owner's Mac to the 50" TV:
```bash
python3 tools/owner-interactive/mirror_mac_to_tv.py --host <TV_IP>
```

### Step 7 — Snapshot, Restore & Instant Rollback of Stock Custom Home
When running stock firmware, snapshot or restore the custom stock Home layer cleanly with SHA-256 verification:
```bash
python3 tools/owner-interactive/snapshot_bedroom_home.py --host <TV_IP> --snapshot
python3 tools/owner-interactive/snapshot_bedroom_home.py --host <TV_IP> --restore private/backups/bedroom-home-<TIMESTAMP>.tar.gz --apply
```
Or manually restore a timestamped backup directly on the TV:
```bash
ssh -i ~/.ssh/owner_tv root@<TV_IP> '
  B=/vendor/3rd_rw/owner-ssh/loki-native-20261027
  cp -a "$B"/backups/home-<TIMESTAMP>/Owner*.xml "$B/home/templates/"
  cp -a "$B"/backups/home-<TIMESTAMP>/owner3-bg.png "$B/home/assets/"
  systemctl restart loki.service
'
```
To remove `owner-bootd` completely, stop `owner-bootd.service`, remove `/vendor/3rd_rw/owner-ssh/owner-linux/`, and restore `/vendor/3rd_rw/owner-ssh/console/start.sh.before-owner-linux`.
