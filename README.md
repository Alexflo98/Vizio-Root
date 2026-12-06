# Vizio Root

A documented root-access and TV-local customization case study for an owner-operated **Vizio V505-G9 (MG186), firmware 2.600.596.0-10**. The ApplicationController analysis used SCPL 3.0.12-2507.0002 and platformorchestrator SHA-256 `b819566b77e09a2a752ac558994a80b2c60c4078b0d6bbbf1c65bdc9164ed5a5`.

**Research case study and work in progress, not a universal installer.** One physical TV was tested. Other models, package versions and firmware revisions are unverified. Root does not establish that modified bootloader, kernel or signed full-firmware images will be accepted.

## Chronological Milestones Achieved

1. **Stock Root Access & Custom TV-Local Home:** Owner-key-only root SSH (survives full reboots), native Loki Home dashboard with app tiles, clock, local tools, custom startup splash, on-TV shell, and a reversible firmware-update guard — streaming apps and casting retained, zero router redirects or always-on computer required.
2. **Zero-Flash Warm Handoff & Inherited 1080p Scanout:** Relocated zero-base Linux `3.18.25` owner kernel (`CONFIG_MMC` disabled — zero internal eMMC writes), 3-tier RAM staging (`Lowmem → HighMem contiguous → scatter-gather`) so handoff works at any TV uptime without rebooting, ARM branch veneers (`arm_veneers.py`), and inherited 1920×1080 ARGB8888 OSD framebuffers.
3. **Vizio-Remote Alpine Linux 3.20 ARMv7 USB Live OS:** Launched directly from the TV's `Owner Linux` tab (`owner-bootd` + `owner-bind`), mounting a writable 512 MiB Alpine ext4 rootfs off the side USB stick with native 5 GHz 802.11ac Wi-Fi (`MT7612U`), key-only `dropbear` SSH, overscan-safe 1080p console (`fbterm`), infinite SSH/`stay-awake` watchdog keep-alive, and 45 s unattended hardware-watchdog auto-recovery.

![Overscan-Safe 1080p Alpine Console](docs/images/alpine-fbterm-console.jpg)

4. **1080p ARGB8888 Wall Dashboard (`owner-dash`):** Zero-dependency C framebuffer dashboard with band-free Midnight-Aurora backdrop, NTP-synced vector clock, live CPU/RAM/USB telemetry, 5 GHz Wi-Fi & watchdog status, 60 s telemetry sparkline, LAN latency monitor, and custom weather/message ticker.

![1080p Alpine Wall Dashboard](docs/images/alpine-wall-dashboard.jpg)

5. **Multi-Mode Visual Engine, Phone/Computer Web Remote (`:8080`), Screen Mirroring, Native Vizio IR Remote & USB File Hub:** Instant zero-flicker mode switcher (`dashboard`, `night`, `matrix`, `starfield`, `aurora`, `photo`/live mirror, `terminal`), browser Web Remote with live `/dev/fb0` preview, photo slideshow, 1-command Mac screen mirroring (`mirror_mac_to_tv.py`), native PDWNC Vizio IR remote control (`owner-ird` at `0xf0028200`), 14 GB USB File Hub, and SHA-256 stock Home snapshot/restore (`snapshot_bedroom_home.py`).

| Dimmed Bedroom Night Clock | 1080p Matrix Digital Rain |
| :---: | :---: |
| ![Bedroom Night Clock](docs/images/alpine-night-clock.jpg) | ![Matrix Digital Rain](docs/images/alpine-matrix-rain.jpg) |

| 3D Hyperspace Starfield Warp | Ambient Midnight-Aurora Wall Art |
| :---: | :---: |
| ![3D Starfield Warp](docs/images/alpine-starfield.jpg) | ![Ambient Midnight Aurora](docs/images/alpine-ambient-aurora.jpg) |

6. **Yes, It Runs DOOM (`doomgeneric` + Freedoom on `/dev/fb0`):** Compiled natively on the TV (`tools/owner-interactive/doomgeneric_mg186.c`) and captured live from `/dev/fb0` at 1600×1000 centered inside the 1920×1080 overscan-safe frame (playable via USB keyboard):

![DOOM Running Live on Vizio V505-G9 /dev/fb0](docs/images/alpine-doom-live.jpg)

7. **Mainline Linux 6.12.21 LTS + Alpine 3.21 ARMv7 + Upstream Mesa 24.2.8 `lima` OpenGL ES 2.0 3D GPU Rendering (66.70 FPS GPU / 19.37 FPS Live 1080p NEON Scanout):** Zero-flash warm handoff (`CONFIG_MMC` & `CONFIG_MTD` strictly disabled, `ZRELADDR=0x01008000`, `1,038 MiB` usable RAM) verified end-to-end on physical Vizio V505-G9 silicon and Renode 1.16.1 CI — bringing up **all 4 ARM Cortex-A53 cores (`online=0-3`, 192 BogoMIPS, `# CONFIG_VDSO is not set` for globally monotonic `CNTPCT`)**, **ARM Mali-450 MP4 3D GPU** via upstream DRM **`lima`** + **Mesa 24.2.8 OpenGL ES 2.0** (`GL_VENDOR=Mesa`, `GL_RENDERER=Mali450`, **66.70 FPS** pure GPU at 960×540 / **16.63 FPS** native 1080p, plus linear GBM `GBM_BO_USE_LINEAR` + 4-core ARM NEON `vzipq_u32` live `/dev/fb0` scanout at **19.37 FPS** 2× 1080p and **10.92 FPS** native 1920×1080 — **4.17× faster** than `glReadPixels`, +1,318 `gp` & +660 `pp_bcast` hardware IRQs across 660 live frames), **side USB 2.0 MUSB host** (`0xf0051000`, GIC 115, 32-bit RMW + `+0x690` FIFO width + warm A-Host preservation) mounting a standalone **Alpine Linux 3.21.10 ARMv7** USB ext4 rootfs (`/mainline-612/rootfs.ext4`, leaving `3.18` `owner-os/` untouched), **built-in STAR 10/100 Ethernet** (`eth0`), **native Vizio NEC IR remote** (`/dev/input/event0`), **1080p `simpledrm`**, **xHCI 0.96 + open-source `mt76x2u` 5 GHz Wi-Fi** + Ed25519 SSH, hardware backlight PWM, persistent 64 KiB `OLOG` DRAM logs, and 24 MHz PDWNC 45 s watchdog `ping`/`reboot` recovery. See [docs/mg186-mainline-6x-log.md](docs/mg186-mainline-6x-log.md) and [tools/owner-mainline/README.md](tools/owner-mainline/README.md).

| Crystal Core + Tilted Torus (`19.37 FPS` Live 1080p) | Procedural 3D Exoplanet + Twin Rings (`16.52 FPS`) | 12-Cube Orbital Lattice (`15.10 FPS`) |
| :---: | :---: | :---: |
| ![Crystal Core + Tilted Torus](docs/images/mainline-612-mali450-3d.png) | ![Procedural 3D Exoplanet](docs/images/mainline-612-mali450-exoplanet.png) | ![12-Cube Orbital Lattice](docs/images/mainline-612-mali450-lattice.png) |

8. **Standalone On-TV Dual-Boot Launcher, Stay-Awake 5-Mode GPU Hub & Web Remote (`:8080`):** Zero-PC standalone C binder (`tools/owner-mainline/mainline_bind_tv.c` + `launch-mainline-612.sh`) integrated into the TV's `owner-bootd` Dual-Boot UI (launching Mainline 6.12 GPU OS or Legacy 3.18 Alpine OS with the Vizio remote while leaving internal eMMC isolated and `owner-os/` untouched). Boots into a stay-awake **5-mode Mali-450 GPU Hub** (`3D Crystal Core`, `Exoplanet`, `12-Cube Lattice`, `Hardware-Dimmed Night Clock`, `Live Telemetry HUD`) with **HTTP `Date:` clock sync** (verified live online HTTPS `apk add` over 5 GHz Wi-Fi), **Vizio IR remote** mode + hardware LED backlight PWM dimming (`VOL+`/`VOL-`), **Phone/Laptop Web Remote on `:8080`** (`tools/owner-mainline/mainline_webd.c`, live `<canvas>` TV screen capture + PWM slider), and **1-tap clean unmount + reboot** back to Stock Vizio OS.

The current Home runs entirely on the TV. **An always-on computer or custom router is not required.** A DHCP reservation on an ordinary router is useful for a stable `<TV_IP>` address, not a prerequisite.

## Documents

### Start here

- **[MG186 Mainline Linux 6.12 LTS Bring-Up Log](docs/mg186-mainline-6x-log.md)** & **[tools/owner-mainline/README.md](tools/owner-mainline/README.md)** — chronological zero-flash Mainline 6.12.21 LTS bring-up journal (4-core Cortex-A53 SMP, ARM Mali-450 MP4 `lima`, 1080p `simpledrm`, open-source `mt76x2u` 5 GHz Wi-Fi + live SSH, Renode CI).
- **[MG186 Alpine ARMv7 USB Live OS & Bedroom Home Guide (In Order)](docs/mg186-alpine-usb-os-guide.md)** — chronological record of discoveries, hardware fixes, and exact step-by-step build, deploy, Wi-Fi/SSH, and rollback instructions.
- **[RESUME HERE — current status and next steps](docs/mg186-resume-here.md)** — concise summary of what is proven on hardware, what is closed/frozen, and the next concrete milestones.
- **[Owner-firmware tutorial](docs/owner-firmware-tutorial.md)** — the development sequence, reproducible offline checks, physical results, failures and remaining work.
- [Owner-kernel checkpoint log (detailed archive)](docs/owner-kernel-handoff.md)

### Working stock layer (root SSH & TV-local Home)

- [Verified root-access sequence](docs/verified-root-sequence.md)
- [TV-local Home and persistence](docs/tv-local-home.md)
- [Full firmware access: established facts and open questions](docs/full-firmware-access.md)
- [Offline NFSB header verifier](tools/verify_nfsb.py), using the public verification key in an owner-supplied matching kernel.

### Cold-boot persistence investigation (closed)

- [MG186 cold-boot forward plan](docs/mg186-cold-boot-plan.md)
- [Static gates B1 & B2 results (both closed)](docs/mg186-b1-b2-static-gates.md)
- [MG186 cold-boot handoff and recovery test results](docs/mg186-cold-boot-handoff.md)

### Proven warm-handoff milestones (Nov 28–30)

- [Boot logging, PID 1 and USB `DONE.TXT` confirmation](docs/mg186-boot-log-progress.md)
- [Verified owner display (`OWNER KERNEL` on physical panel)](docs/mg186-owner-display-progress.md)
- [Zero-base kernel layout with relocated text](docs/mg186-zero-base-layout.md)
- [Owner-kernel module interfaces, branch veneers and USB logging](docs/mg186-owner-module-progress.md)
- [Factory driver compatibility with the owner-built MG186 kernel](docs/mg186-factory-driver-compatibility.md)
- [First `arm=1` hardware test (historical Nov 22 baseline)](docs/mg186-arm1-hardware-test-result.md)
- [Attended xHCI binding pass and read-only audio baseline (Nov 30)](docs/mg186-attended-checks-2026-11-30.md)
- [Physical owner-kernel clock-status trial](docs/mg186-owner-audio-progress.md#november-29-continuation-physical-clock-status-ram-trial-passed) and [bounded clock diagnostic](docs/mg186-owner-audio-progress.md#november-29-continuation-physical-bounded-clock-diagnostic-completed)

### Frozen / paused offline R&D (audio, USB/xHCI, Star Ethernet)

The tracks below are preserved as reviewed offline research and diagnostics, not the active critical path (see [mg186-resume-here.md](docs/mg186-resume-here.md)).

- **Audio / APROC (paused):**
  - [What still blocks an audible owner-code test](docs/mg186-audio-test-critical-path.md)
  - [Audio driver preparation and verification](docs/mg186-owner-audio-progress.md)
  - [Actual mixer reset extent and first PCM bank](docs/mg186-mixer-reset-and-first-bank.md)
  - [Separate fixed memory support for inherited audio](docs/mg186-retained-audio-memory.md)
  - [Offline DSP RAM reservation builder](tools/owner-audio/README.md#fresh-boot-reservation-and-no-map-failure-handling), [ordered DSP-image transfer](tools/owner-audio/README.md#ordered-io-preparation), [bounded audio clock observation](tools/owner-audio/README.md#bounded-audio-clock-observation), [clock reset diagnostic](tools/owner-audio/README.md#clock-reset-diagnostic-and-linux-adapter), [bounded APLL1 startup](tools/owner-audio/README.md#bounded-apll1-startup), [default APLL2/shared routing](tools/owner-audio/README.md#default-apll2-and-shared-routing), and [one-shot Linux mute diagnostic](tools/owner-audio/README.md#one-shot-linux-mute-diagnostic)
  - [Prepared owner audio-image transfer and legacy DSP control](docs/mg186-initial-audio-staging.md)
  - [Offline mute-package assembly](docs/mg186-mute-package-workflow.md), [RAM logger collection](tools/owner-trial/README.md#collect-an-existing-ram-logger-allocation), [display/memory/USB context collection](tools/owner-trial/README.md#collect-display-memory-and-usb-context), [joined capture lifetime](docs/mg186-mute-capture-lifetime.md), [sealed memory readers](docs/mg186-sealed-readers.md), and [mute-result verification](docs/mg186-mute-result-verification.md)
  - [Current logger preparation](docs/mg186-ram-log-allocation.md), [terminal audio evidence](docs/evidence/mg186-terminal-resident-2026-11-29.json), [terminal resident](docs/mg186-terminal-resident.md), [owner host reader and bounded lane requests](docs/mg186-owner-read-host-and-stop.md), [owner read callback and lane-stop race](docs/mg186-owner-read-protocol.md), [APROC stop/read/IRQ protocol](docs/mg186-aproc-stop-protocol.md), and [earlier quiescence findings](docs/mg186-audio-quiescence.md)
- **USB / xHCI & generated loader (offline/diagnostic):**
  - [Checked terminal entry for the generated loader](docs/mg186-terminal-entry.md), [one deadline across USB handoff operations](docs/mg186-usb-terminal-sequence.md), and [stock counter adapter for terminal deadlines](docs/mg186-terminal-clock.md)
  - [Handoff DMA requirements and bounded USB abort components](docs/mg186-handoff-dma-and-qmu.md) and [controller ownership, timer races and stock watchdog writers](docs/mg186-usb-controller-ownership.md)
  - [USB resource lifetime preparation](docs/mg186-usb-binding.md), [retained-module compatibility checker](docs/mg186-usb-module-profile.md), [live read-only USB profile diagnostic PASS](docs/mg186-usb-profile-diagnostic.md), and [live PM-held USB binding diagnostic PASS for slot 1](docs/mg186-usb-linux-binding.md)
  - [Preparing the separate built-in xHCI controller](docs/mg186-xhci-binding.md), [packaged reversible xHCI diagnostic](tools/owner-handoff/XHCI-BINDING-DIAGNOSTIC.md), and [bounded xHCI halt core](docs/mg186-xhci-halt.md)
- **Star Ethernet (offline/diagnostic):**
  - [Offline Star Ethernet binding and worker adapter](docs/mg186-star-linux-binding.md), [packaged reversible Star metadata diagnostic](tools/owner-handoff/STAR-BINDING-DIAGNOSTIC.md), [retained Star mapping checks and CPU-offline ordering](docs/mg186-star-mapping.md), [separate Ethernet clock/power resources](docs/mg186-star-control-resources.md), and [CPU-notifier policy](docs/mg186-cpu-offline-policy.md)
  - [Bounded external Ethernet prerequisite observer](docs/mg186-star-external-observer.md), [native external observer backend](docs/mg186-star-external-io.md), and [bounded Ethernet stop requests](docs/mg186-star-stop-request.md)

## Reproducibility boundary

The original first root login used a locally verified vendor factory credential. This draft deliberately contains no credentials, owner SSH keys or prebuilt owner SSH package. A credential-free first-access procedure has **not** been tested on a stock TV. The existing package-writing interface and optional-package loader are a candidate for that investigation; successful separate components do not yet establish the complete bootstrap sequence.

Consequently this is an evidence-based walkthrough of the successful method, not yet a complete public one-command root kit. Do not claim it is the only possible method.

## Repository contents

The repository includes owner-kernel source, patches, documentation and offline verification tools. Proprietary firmware images, vendor executables, extracted proprietary source, device-specific secrets, DRM material, raw dumps and complete research folders are not included in this checkpoint. A built owner SSH package contains private host-key material and must not be shared between TVs.

The proprietary firmware source was not obtained. Extracted executables and Ghidra pseudocode are different from original source code. No firmware flashing or recovery procedure is asserted to be safe merely because it appears in a binary.

The warm-handoff replacement-kernel project has reached PID 1, USB confirmation
and logging, visible `OWNER KERNEL` panel graphics, zero-base layout with
veneered module interfaces, and a bounded physical clock diagnostic — all with
automatic watchdog recovery and zero flash writes. Cold-boot persistence
(`B1`/`B2`) is closed, and the APROC/PCM audio track is currently paused. See
[docs/mg186-resume-here.md](docs/mg186-resume-here.md) for current status and
next steps, and the tutorial/handoff archive for the scope of each result. Every
subsequent checkpoint should keep `mg186-resume-here.md`, the tutorial, and the
evidence summary in sync before publication.
