# MG186 Mainline Linux 6.12 LTS (`tools/owner-mainline/`)

Zero-flash **Mainline Linux 6.12 LTS (ARMv7)** bring-up tooling for the **Vizio V505-G9 (MediaTek MT5886 / MG186)**, launched via warm handoff from rooted stock Linux `3.18.25` using the existing `owner_handoff.ko` loader.

## Safety Invariants

- **Zero internal eMMC/flash writes:** `CONFIG_MMC` and `CONFIG_MTD` are strictly disabled in all kernel configs (`mg186-mainline-m1.config`, `mg186-mainline-m3.config`) and enforced in CI; internal `MSDC0`/`MSDC1` nodes are omitted from `mg186-mainline.dts`.
- **Protected low RAM untouched:** Fixed `ZRELADDR = 0x01008000` with `CONFIG_ARM_PATCH_PHYS_VIRT=y` keeps `PHYS_OFFSET = 0x01000000`, leaving `[0x00000000, 0x01000000)` outside System RAM without relocation hacks or branch veneers.
- **Bounded `< 4 MiB` staging:** `bind_mainline.py` refuses images over `owner_handoff.ko`'s `4,190,208`-byte staging limit and refuses reusing an already-bound `OWNDCFG1` image.
- **Hardware watchdog always armed:** The 45-second PDWNC watchdog (`0xf0028100`) automatically returns the TV to stock Linux `3.18.25` unless explicitly refreshed via `/sys/module/mg186_earlycon/parameters/action`.

## Files

| File | Purpose |
| :--- | :--- |
| `mg186-mainline.dts` | Mainline Linux 6.12 Device Tree (4× Cortex-A53, GICv2, 24 MHz ARM Arch Timer Non-Secure PPI 14, BIM Timer 0, UART0, PDWNC WDT, xHCI 0.96, Side USB 2.0 MUSB, STAR Ethernet, PDWNC Vizio IR, Mali-450 MP4). |
| `mg186_earlycon.c` | Bounded UART0 `earlycon`, `early_initcall` 64 KiB DRAM `ownerlog` console (`OLOG`), 24 MHz PDWNC WDT/reboot handler (`ping`/`reboot`), `mt53xx_timer0` (Renode), hardware backlight PWM (`0xf0029100`/`0xf0029110`), native interrupt-driven Vizio NEC IR remote (`/dev/input/event0`, SPI 72), Mali-450 warm-handoff MMU hard-reset, and BIM 4-core SMP ops. |
| `patch_linux_612.py` | Idempotent Linux 6.12 patcher (`ZRELADDR`, Cortex-A53 MVA clean-to-PoC + `CPUECTLR.SMPEN`, `OWNDCFG1`, `mediatek,mt5886-xhci` `XHCI_MTK_HOST`, `mt76x2u` warm-handoff MCU reuse, MT5886 32-bit MUSB MMIO/`+0x690` FIFO/warm-host session preservation, `mediatek,mt5886-eth` STAR EMAC). |
| `mg186-mainline-m1.config` | Minimal M1/M2 bring-up config (`simpledrm`, DRM Panic, zero MMC/MTD). |
| `mg186-mainline-m3.config` | Full M3–M6 config (`CONFIG_SMP=y`, `# CONFIG_VDSO is not set` for cross-CPU `CNTPCT` monotonicity, `CONFIG_MT76x2U=y`, `CONFIG_DRM_LIMA=y`, `CONFIG_USB_MUSB_MEDIATEK=y` + `CONFIG_USB_STORAGE=y`, `CONFIG_NET_MEDIATEK_STAR_EMAC=y`, `CONFIG_SND_USB_AUDIO=y`, `CONFIG_WIREGUARD=y`, USB NICs, zero MMC/MTD). |
| `lima_gpu_test.c` | Self-contained `22 KiB` static ARMv7 `lima` UAPI verifier (zero Mesa/libdrm deps): runs Mali-450 GP + DLBU + 4-PP parallel clear & writeback (`0xFF38BDF8`) and verifies all `4096/4096` rendered pixels in DRAM. |
| `mali450_gles_demo.c`, `m612_hub_ui.h` | 5-mode **Mainline 6.12 GPU Hub** (`42 KiB` Alpine musl dynamic binary, linear GBM `GBM_BO_USE_LINEAR` + 4-core ARM NEON `vzipq_u32` scanout on `/dev/dri/renderD128` -> `/dev/fb0`: **66.70 FPS** GPU / **19.37 FPS** live 1080p 2× scanout / **10.92 FPS** native 1080p): 3 GLSL 3D scenes + **Mode 3 Hardware-Dimmed Night Clock** + **Mode 4 Live Telemetry HUD**, Vizio IR remote (`UP/DN`, `L/R`, `VOL+/-` PWM dimmer, `MUTE`, `OK`, `EXIT`), and live IPC (`/tmp/m612-cmd`, `/tmp/m612-state.json`). |
| `mainline_webd.c` | Zero-dependency `18 KiB` Alpine musl HTTP Web Remote daemon (`0.0.0.0:8080`): live telemetry cards, 5 mode buttons, hardware LED backlight PWM slider (`0xf0029100`), live TV frame `<canvas>` capture (`/api/snapshot.ppm`), and 1-tap clean unmount + reboot to Stock Vizio. |
| `mainline-612-supervisor.sh` | Stay-awake Alpine 3.21 GPU Hub supervisor: HTTP `Date:` wall-clock sync (unlocking HTTPS `apk add` & Night Clock), `mainline-webd` `:8080`, and `mali450_gles_demo --hub`. |
| `mainline_bind_tv.c`, `launch-mainline-612.sh` | Standalone TV-side zero-PC C binder (`42 KiB` static ARMv7) and warm-handoff launcher (`--dry-run`, `--prepare`, `--commit`, `--launch`) integrated into `owner-bootd`'s Dual-Boot UI while leaving Legacy 3.18 `owner-os/` untouched. |
| `build_alpine612_rootfs.sh` | Reproducible rootless builder for a standalone 512 MiB **Alpine Linux 3.21 ARMv7** ext4 USB rootfs with Mesa 24.2.8 (`lima_dri.so`), WireGuard, ALSA, `evtest`, `mali450_gles_demo`, `mainline-webd`, and `mainline-612-supervisor.sh` (zero credentials, zero blobs). |
| `init_m1.c` | Pure-integer soft-float `musl` static PID 1 (`19 KiB`): 1080p Midnight-Aurora `simpledrm` dashboard + live `dmesg`/USB/net/CPU/backlight telemetry. |
| `bind_mainline.py` | Pure-Python zero-compile FDT v17 + `OWNDCFG1` binder (`--mode renode\|tv`, multi-plane `--fb-phys`, `--enable-xhci`, `--enable-mali`, `--enable-musb`, `--enable-eth`, `--enable-ir`). |
| `warm_boot_mainline.py` | Safe SSH warm-handoff runner (live OSD probe, `arm=0` dry run required before `--launch --confirm-launch`, automatic stock recovery + `0x21600000` 64 KiB DRAM log capture). |
| `build_wsl.sh` | Reproducible local Linux/WSL2 cross-build script. |
| `renode-mainline-check.resc` | Automated Renode 1.16.1 boot check verifying Linux 6.12 reaches PID 1. |
| `test_bind_mainline.py`, `test_warm_boot_mainline.py` | Unit tests for the binder and launch helpers. |

See [docs/mg186-mainline-6x-log.md](../../docs/mg186-mainline-6x-log.md) for the complete chronological hardware discovery and bring-up journal.
