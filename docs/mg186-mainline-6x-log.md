# MG186 Mainline Linux 6.12 LTS Bring-Up Log (Vizio V505-G9 / MT5886)

*Chronological research & engineering journal for bringing up a modern, zero-flash **Mainline Linux 6.12 LTS** ARMv7 kernel on the Vizio V505-G9 (MediaTek MT5886 / MG186), launched via warm handoff from rooted stock without touching eMMC or the working 3.18 Alpine USB OS.*

---

## Safety & Architectural Invariants

- **Zero internal flash/eMMC writes:** `CONFIG_MMC` and `CONFIG_MTD` are strictly disabled (`# CONFIG_MMC is not set`). Internal MSDC0/MSDC1 nodes are omitted from the mainline DTB.
- **Zero-change compatibility with stock `owner_handoff.ko`:** Keep bound `zImage + DTB` strictly `< 4 MiB - 4096` (`4,190,208` bytes), preserve the `OWNDCFG1` runtime `log_phys` header, and keep the 45-second PDWNC hardware watchdog (`0xf0028100`) armed for automatic recovery back to stock.
- **Protected low RAM untouched:** Fixed `ZRELADDR = 0x01008000` + `CONFIG_ARM_PATCH_PHYS_VIRT=y` sets `PHYS_OFFSET = 0x01000000` automatically. System RAM starts at `0x01000000`, leaving `[0x00000000, 0x01000000)` completely untouched without `TEXT_OFFSET` relocation hacks or `arm_veneers.py`.

---

## Hardware Discovery Baseline (from `stock.dtb` & `board.repl`)

| Subsystem | Address / IRQ | Mainline 6.12 Strategy |
| :--- | :--- | :--- |
| **CPUs** | 4× ARM Cortex-A53 (AArch32) | `CONFIG_ARCH_MULTI_V7=y` + `CONFIG_SMP=y` (`mediatek,mt5886-smp` BIM power-on `0x408`/`0x40c`/`0x410` + `CPUECTLR.SMPEN` bit 6); **all 4 cores verified live (`online=0-3`, 192.00 BogoMIPS)** |
| **Interrupt Controller** | GICv2 Dist `0xf2011000`, CPU `0xf2012000`, GICH `0xf2014000`, GICV `0xf2016000` | Upstream `arm,gic-400` / `arm,cortex-a15-gic` (zero custom code) |
| **System Timer** | ARM Arch Generic Timer @ **24 MHz** (`0x16e3600`), Non-Secure Physical Timer **PPI 14 (GIC IRQ 30)** | Upstream `arm,armv8-timer` with **only `<1 14 0xf04>`** (PPI 13 / IRQ 29 belongs to TrustZone/Trusty and causes a level-triggered storm on CPU1–3 if enabled) |
| **RAM Banks** | Bank 0 `0x00000000–0x32f2ffff`, Bank 1 `0x40000000–0x46a01fff`, Bank 2 `0x66808000–0x6fffffff` | Clipped to `>= 0x01000000` (`1,038 MiB` usable); graphics pool `[0x471f5000, 0x4eec0000)` stays outside System RAM |
| **Display (1080p OSD)** | OSD regs `0xf0021000`, active ARGB8888 bitmap in `0x471f5000..0x4eec0000`, 8 KiB desc table | Upstream **`CONFIG_DRM_SIMPLEDRM=y`** via `/chosen/framebuffer@<phys>` injected by `bind_mainline.py` (`/dev/dri/card0` + `/dev/fb0` + DRM Panic) |
| **UART0 / Early Console** | `0xf000c000` (`DATA +0x00`, `STAT +0x04` bit 1 TX ready) | Minimal bounded-poll `earlycon=mg186,0xf000c000` (works in Renode + safe on TV) |
| **DRAM Boot Log** | 64 KiB `OLOG` ring buffer at `ownerlog=0x21600000` | `early_initcall` direct `__va()` / `memremap` + Cortex-A53 MVA clean-to-PoC (survives stock reboot 100% intact) |
| **Watchdog & Reboot** | PDWNC `0xf0028000` (`CTRL +0x100`, `COUNT +0x104`, **24.000 MHz** up-counter overflowing `0xffffffff`) | Built-in `mg186_earlycon.c`: disable -> write `0xffffffff - 24MHz * 45` (`0xbfa083ff`) -> re-enable; live `action=ping` and instant `action=reboot` (`0xffff0000`) |
| **USB 3.0 / 2.0 Host** | `xhci-mtk` `0xf00d4000` (IPPC `0xf00d8700`, GIC 235 = **SPI 203**), MUSB `0xf0059800` (GIC 115 = **SPI 83**) | `mediatek,mt5886-xhci` (`XHCI_MTK_HOST` quirk) enumerates internal `0e8d:7612` Wi-Fi with zero TRB errors |
| **Internal 5 GHz Wi-Fi** | MediaTek `MT7612U` (`0e8d:7612`) on xHCI `usb1/1-1` | Upstream open-source **`CONFIG_MT76x2U=y`** with warm-handoff Andes MCU reuse (`MT_MCU_CLOCK_CTL=0x1001`, `MT_MCU_COM_REG0=0x80000003`) — **verified live 5 GHz association + DHCP + SSH** |
| **3D GPU** | **ARM Mali-450 MP4** (`0xf0100000`, `GP_VERSION=0x0d070000`, 1 GP + 4 PPs + 8 KiB/128 KiB L2 + DLBU + Broadcast; GIC 254–263, 272 = SPIs 222–231, 240) | Upstream open-source **`CONFIG_DRM_LIMA=y`** (`arm,mali-450`) + warm-handoff MMU hard-reset (`0x06 -> +0x08`) — **verified live `/dev/dri/card1` + `/dev/dri/renderD128`** |
| **Backlight PWM** | `0xf0029100` (ch0) / `0xf0029110` (ch1): `((duty << 4) | 0x40000001)` (`0..1025`) | Mapped in `mg186_earlycon.c` (`/sys/module/mg186_earlycon/parameters/backlight`, read-only at boot) |
| **Future M5 Targets** | `star-eth` `0xf0032000` (SPI 80), MUSB side USB `0xf0059800` (SPI 83), OSD3 60 Hz VSync (SPI 177) | Mapped & ready for future native bring-up |

---

## Milestones

- [x] **M0 — Hardware & Memory Map Audit:** Verified GICv2, 24 MHz ARM Generic Timer, `simpledrm` graphics pool separation, xHCI MMIO/IRQ, and Cortex-A53 MVA cache-clean requirement.
- [x] **M1 — Mainline Linux 6.12.21 LTS Boot to PID 1 + `simpledrm` + `ownerlog` Verified in Renode (2026-12-05):**
  - Built in WSL2 Ubuntu (16-core cross-compile): `zImage-mainline-6.12` (`2,401,368` B) + `mg186-mainline.dtb` (`1,581` B) = **`2,402,949` bytes (2.29 MiB)** — **1.78 MiB below** `owner_handoff.ko`'s 4 MiB staging limit, with `CONFIG_MMC` strictly disabled.
  - Verified in disassembly: fixed `ZRELADDR = 0x01008000` (`mov r4, #0x1000000; orr r4, r4, #0x8000`), Cortex-A53 MVA clean+invalidate to PoC (`mg186_mva_clean_loop`), and `OWNDCFG1` runtime header at `zImage+0x318`.
  - **Key discoveries during Renode bring-up:**
    1. `CONFIG_ARCH_VIRT=y` cleanly enables upstream `ARM_GIC` + `ARM_ARCH_TIMER` + `ARM_PSCI` without extra board patches.
    2. Linux 6.12's `arm_arch_timer` programs 64-bit `CNTP_CVAL` (`MCRR p15, 2`) rather than 32-bit `CNTP_TVAL`; Renode 1.16.1's `ARM_GenericTimer` on AArch32 didn't fire automatically on `CNTP_CVAL`. Adding a clean 60-line `mt53xx_timer0` clockevent driver (`0xf0008000`, GIC SPI 75, 24 MHz — matching both real MG186 hardware and Renode's `Mg186Timer`) gave rock-solid timer interrupts everywhere (`mt53xx_timer0: registered @ 24000000 Hz (irq=17)`).
    3. Compiling static `init_m1` with soft-float `musl 1.2.5` (`-marm -mcpu=cortex-a15 -mfloat-abi=soft`, zero stdio printf / zero VFP) shrunk `/init` to **16 KiB** (`8.4 KiB` XZ) and runs identically on VFP-less Renode and Cortex-A53 silicon.
  - **Verified Renode boot results:**
    - Reached PID 1 in **0.541 s** (`RENODE_MAINLINE_6X_CHECK: PASS`).
    - Verified **`ownerlog=0x08000000`** DRAM ring buffer (`magic=0x474f4c4f`, `stage=60`, `used=7317`, `wraps=0`, full `Linux 6.12.21` + PID 1 output captured).
    - Verified **`simpledrm`** (`/dev/dri/card0` + `/dev/fb0` `1920x1080 bpp=32 stride=7680`) and pixel-accurate ARGB8888 rendering (`border=0xff38bdf8`, `bar0=0xff00e5ff`, `bar1=0xff22c55e`).
    - Added multi-plane (`1..3` active OSD planes) support in `bind_mainline.py` and `init_m1.c` for M2 physical TV trials.
- [x] **M2 — First Real-Silicon Mainline Linux 6.12.21 LTS Warm Boot + 1080p `simpledrm` Dashboard (2026-12-05):**
  - Authored `tools/owner-mainline/warm_boot_mainline.py` + `test_warm_boot_mainline.py` (ALL PASS).
  - Live `arm=0` dry-run + live `--launch --confirm-launch` (`2,403,291` bytes, minimal M1/M2 config) **PASSED on physical Vizio V505-G9**:
    - Owner visually confirmed the full 1080p Midnight-Aurora + cyan border + 8-bar `simpledrm` dashboard on the 50" screen!
    - 45-second PDWNC hardware watchdog auto-recovered cleanly back to stock Linux `3.18.25` SSH in **73.9 s** (`CPUs=0-3`).
- [x] **M3 — Real-Silicon xHCI 0.96 + Open-Source `mt76x2u` 5 GHz Wi-Fi + Live Key-Only SSH + Persistent 64 KiB DRAM `dmesg` (2026-12-05):**
  - Built `tools/owner-mainline/mg186-mainline-m3.config` (`CONFIG_MT76x2U=y`, `CONFIG_SND_USB_AUDIO=y`, `CONFIG_DRM_LIMA=y`, `CONFIG_WIREGUARD=y`, `CONFIG_USB_RTL8152/AX88179/CDCETHER=y`, `CONFIG_MMC` strictly disabled).
  - **Trial 3 (on-screen visual `dmesg` confirmation):** Verified `Linux 6.12.21`, `arch_timer` 24 MHz phys, `simpledrm` `/dev/dri/card0` + `/dev/fb0` + `drm panic`, `mt76x2u` registered, and `xhci-hcd f00d4000.usb` detecting `usb 1-1` (`MT7612U`) — failing only with `TRB error for slot 1 ep 0` due to MediaTek xHCI 0.96 (`hci_version=0x96`) requiring `XHCI_MTK_HOST`.
  - **Trial 4 — Persistent 64 KiB `OLOG` DRAM Log + Zero-Error xHCI 0.96:**
    - Added `mediatek,mt5886-xhci` (`XHCI_MTK_HOST | XHCI_SPURIOUS_SUCCESS | XHCI_HW_LPM_DISABLE | XHCI_BROKEN_STREAMS`) to `drivers/usb/host/xhci-plat.c` and moved `--ownerlog-phys` to **`0x21600000`** (Bank 0 HighMem on stock, linear lowmem `__va()` on 6.12).
    - Full 10,795-byte real-silicon `dmesg` survived stock reboot 100% intact (`magic=0x474f4c4f`, `stage=60`, `wraps=0`), and xHCI 0.96 enumerated `usb 1-1` (`MT7612U`) with zero TRB errors, failing only on `firmware upload failed: -110`.
    - **Root cause found via stock `mt7662u_sta.ko` disassembly (`andes_usb_load_rom_patch` / `andes_usb_loadfw`):** Because internal USB port 2 (`ssub1`) has no VBUS GPIO (`usbpwrgpio=-1:-1`), `MT7612U` stays powered across warm handoff with its E3 ROM patch (`MT_MCU_CLOCK_CTL` bit 0 = 1) and Andes MCU firmware (`MT_MCU_COM_REG0` bit 0 = 1) already running under code-protect.
    - Added `patch_mt76x2u_warm_mcu()` to `patch_linux_612.py`.
  - **Trial 5 — Open-Source `mt76x2u` `wlan0` Registered Live on Silicon:**
    - `mt76x2u 1-1:1.0: ASIC revision: 76120044`, `MCU warm-state probe: clock_ctl=0x00001001 com_reg0=0x80000003`, `ROM patch & MCU firmware already running; reusing warm MCU`, `ieee80211 phy0: Selected rate control algorithm 'minstrel_ht'`, `[init-6x] /sys/class/net: sit0 lo wlan0`.
  - **Trials 14–16 — PDWNC 24 MHz Watchdog Root Cause & First Live Interactive Mainline 6.12.21 SSH over 5 GHz Wi-Fi:**
    - A 2-second kernel heartbeat (`mg186_hb`) proved that PDWNC WDT0 (`0xf0028104`) is a **24.000 MHz up-counter overflowing at `0xffffffff`** that ignores writes while `PDWNC_WDT_CTRL` (`+0x100`) is enabled — leaving stock `mtk_mod`'s ~5.6 s counter active across warm handoff and resetting earlier builds around `t = 3.3–4.5 s`.
    - Fixed `mg186_pdwnc_init()`, `action=ping`, and `action=reboot` in `mg186_earlycon.c` to briefly clear `+0x100`, write `0xffffffff - 24MHz * 45` (`0xbfa083ff`) or `0xffff0000` (immediate reset), and immediately re-enable `+0x100 = 1`.
    - Built a self-contained static hard-float `musl 1.2.5` networking userland (`busybox`, key-only `dropbear`, `wpa_supplicant` with `libnl-tiny` + internal TLS/crypto — kept strictly outside the repo) totaling `4,055,832` B bound (`< 4,190,208` B limit).
    - **Trial 16 LIVE SSH PASS:** Open-source `mt76x2u` associated to 5 GHz WPA2 Wi-Fi in `13.86 s`, obtained a DHCP lease at `14.08 s`, accepted Ed25519 key-only SSH at `15.51 s`, verified `uname -a` (`Linux mg186-mainline 6.12.21`), `1,038 MiB` RAM (`1,014 MiB` free), live `action=ping` (`pings=1`, reloading WDT0 `0xd462cd6b -> 0xc1656ab9`), and instant clean `action=reboot` back to stock Linux `3.18.25`!
- [x] **M4 — ARM Mali-450 MP4 GPU (`lima`), 4-Core Cortex-A53 SMP (`0-3`), Hardware Backlight PWM & Full Grand-Slam Live Verification (2026-12-05):**
  - **ARM Mali-450 MP4 3D GPU (`lima` -> `/dev/dri/card1` + `/dev/dri/renderD128`):**
    - Mapped all 11 verified GIC SPIs (`222–231, 240`) and `0xf0100000..0xf0118000` in `mg186-mainline.dts`.
    - Live stock MMIO audit revealed `0xf010006c = 0x0d070000` (ARM Mali-450 r0p0 alive), `0xf0103000 = 0x11502000`, and `0xf0103004 = 0x80000019` (`PAGING_ENABLED` left active by stock `mali.ko`, which locks `DTE_ADDR` read-only and caused `lima`'s initial `0xCAFEBABE` DTE write test to fail with `-EIO`).
    - Added warm-handoff MMU hard-reset (`LIMA_MMU_COMMAND_HARD_RESET = 0x06` -> `+0x08` on `gpmmu` `0x03000` and `ppmmu0..3` `0x04000..0x07000`) to `mg186_mali_clk_init()` in `mg186_earlycon.c`.
    - **Trial 12 LIVE MALI-450 PASS:** `mg186_mali: gp_ver=0x0d070000 gpmmu dte 0x11502000->0x00000000 stat 0x80000019->0x80000018`, `lima f0100000.gpu: gp + pp0..pp3 (mali450) + l2_cache0 8K + l2_cache1 128K`, `[drm] Initialized lima 1.1.0 for f0100000.gpu on minor 1` -> **`/dev/dri/card1` + `/dev/dri/renderD128`!**
  - **All 4 ARM Cortex-A53 Cores (Full SMP `0-3`):**
    - Decoded stock `mt53xx_cpu_boot` (`0xc04027b8`) -> `0xc0020650` (BIM per-core power registers `0x408`/`0x40c`/`0x410`, `0x00000c3f -> 0x000003c2`), secondary wake registers (`0xf0008188` = entry phys, `0xf0008068` = `0xffffb007`), and stock `__v7_ca53mp_setup` (`0xc001d664`: `mrrc/mcrr p15, 1` setting `CPUECTLR.SMPEN` bit 6 -> added via `patch_ca53_smpen()` in `patch_linux_612.py`).
    - Moved `mg186_owner_bootlog_init` to `early_initcall` (capturing `smp_init()` logs at `0.10 s`) and disabled Renode-only `mt53xx_timer0` in TV mode (`disable_system_timer=True`).
    - **Trial 18 root cause of CPU1 hang:** Instrumented `gic_handle_irq()` and caught an infinite level-triggered **`irqnr=29` (PPI 13)** storm on CPU1 the instant `local_irq_enable()` ran (`ispend0=0x20000001`). PPI 13 / GIC IRQ 29 belongs to TrustZone/Trusty and is left pending on secondary cores after TrustZone warm startup!
    - Fixed cleanly in `mg186-mainline.dts` by exposing only the Non-Secure Physical Timer (`interrupts = <1 14 0xf04>;` / GIC IRQ 30).
    - **Trials 19 & 20 FULL GRAND-SLAM LIVE VERIFICATION:**
      - All 4 Cortex-A53 cores came online in **23 ms** (`0.108 s -> 0.131 s`, `ectlr=0x00000040` on all cores): `smp: Brought up 1 node, 4 CPUs` / `SMP: Total of 4 processors activated (192.00 BogoMIPS).`
      - Connected live via Ed25519 SSH over open-source `mt76x2u` 5 GHz Wi-Fi and confirmed simultaneously:
        - `Linux mg186-mainline 6.12.21 #28 SMP PREEMPT armv7l GNU/Linux`, **`online=0-3`**, **`nproc=4`**
        - **`arch_timer` (GIC IRQ 30) + SMP IPIs (`IPI0`, `IPI2`, `IPI3`) firing cleanly across `CPU0`, `CPU1`, `CPU2`, `CPU3`**
        - **`/dev/fb0` + `/dev/dri/card0`** (`simpledrm` 1080p) + **`/dev/dri/card1` + `/dev/dri/renderD128`** (ARM Mali-450 MP4 `lima`)
        - **`wlan0`** live IPv4 DHCP + default route (`5,490` xHCI IRQs, zero errors), `1,038 MiB` RAM (`1,011 MiB` free), backlight PWM sysfs ready (`0xf0029100`), `action=ping` (`pings=1`), and clean `action=reboot` auto-recovery back to stock Linux `3.18.25` (`CPUs=0-3`)!
  - **Hardware Backlight PWM:** Decoded `DRVCUST_SetBLPwmDuty_C` (`0xbfb07798`): `0xf0029100` (ch0) / `0xf0029110` (ch1), `((duty << 4) | 0x40000001)` (`0..1025`); exposed via `/sys/module/mg186_earlycon/parameters/backlight` (read-only at boot, confirmed live `ch0=0xffe08000`).
- [ ] **M5 — Future Native Peripherals (Optional Next Track):**
  - Built-in `star` Ethernet (`0xf0032000`, SPI 80), MUSB side USB host (`0xf0059800`, SPI 83) for external ext4 rootfs / USB keyboard, and 60 Hz OSD3 VSync (`SPI 177`).
