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
| **USB 3.0 / 2.0 Host** | `xhci-mtk` `0xf00d4000` (IPPC `0xf00d8700`, GIC 235 = **SPI 203**), MUSB `0xf0051000` (GIC 115 = **SPI 83**) | `mediatek,mt5886-xhci` (`XHCI_MTK_HOST` quirk) for internal Wi-Fi + upstream `drivers/usb/musb/mediatek.c` (PIO mode, 32-bit RMW MMIO, `+0x690` FIFO width, warm A-Host preservation) — **verified live 480 Mbps High-Speed side USB enumeration & read-only `/dev/sda1` mount** |
| **Internal 5 GHz Wi-Fi** | MediaTek `MT7612U` (`0e8d:7612`) on xHCI `usb1/1-1` | Upstream open-source **`CONFIG_MT76x2U=y`** with warm-handoff Andes MCU reuse (`MT_MCU_CLOCK_CTL=0x1001`, `MT_MCU_COM_REG0=0x80000003`) — **verified live 5 GHz association + DHCP + SSH** |
| **Built-In Ethernet** | MediaTek STAR 10/100 EMAC `0xf0032000` (GIC 112 = **SPI 80**, internal Vitesse PHY `reg = <0>`) | Upstream **`CONFIG_NET_MEDIATEK_STAR_EMAC=y`** (`mediatek,mt5886-eth`) preserving factory MAC from `MY_MAC_H` (`+0x14`) / `MY_MAC_L` (`+0x18`) — **verified live `eth0` registration** |
| **3D GPU** | **ARM Mali-450 MP4** (`0xf0100000`, `GP_VERSION=0x0d070000`, 1 GP + 4 PPs + 8 KiB/128 KiB L2 + DLBU + Broadcast; GIC 254–263, 272 = SPIs 222–231, 240) | Upstream open-source **`CONFIG_DRM_LIMA=y`** (`arm,mali-450`) + warm-handoff MMU hard-reset (`0x06 -> +0x08`) — **verified live GP + DLBU + 4-PP hardware render (`4096/4096` pixels, `gp` + `pp_bcast` IRQs)** |
| **Native IR Remote** | PDWNC IRRX `0xf0028200` / `INTSTA` `0xf0028040` bit 13 (GIC 104 = **SPI 72**) | Interrupt-driven Linux `input_dev` in `mg186_earlycon.c` (`mediatek,mt5886-ir`, 15 verified Vizio NEC keycodes) — **verified live `/dev/input/event0` (`Vizio MG186 IR Remote`)** |
| **Backlight PWM** | `0xf0029100` (ch0) / `0xf0029110` (ch1): `((duty << 4) | 0x40000001)` (`0..1025`) | Mapped in `mg186_earlycon.c` (`/sys/module/mg186_earlycon/parameters/backlight`, read-only at boot) |
| **Future Targets** | 60 Hz OSD3 VSync (SPI 177), live external USB ext4/Alpine rootfs pivot under Mainline 6.12 | Side USB mass storage + GPU + Wi-Fi + IR + SMP already proven live |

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
- [x] **M5 — Real Hardware Mali-450 3D GPU Execution, Side USB 2.0 MUSB Host (`/dev/sda1`), Built-In STAR Ethernet (`eth0`) & Native Vizio IR Remote (`/dev/input/event0`) (2026-12-05):**
  - **ARM Mali-450 MP4 Real Hardware 3D GPU Render Proof (`tools/owner-mainline/lima_gpu_test.c`):**
    - Authored a zero-dependency `22 KiB` static ARMv7 `lima` UAPI verifier (`<drm/lima_drm.h>`, zero Mesa/libdrm deps) exercising the full Mali-450 MP4 hardware pipeline: **Geometry Processor (`LIMA_PIPE_GP`)** initializing 16 hardware PLB tile lists (`4×4` tiles) followed by **DLBU (`use_dlbu = 1`) + all 4 Pixel Processors (`pp0..pp3`)** clearing and writing back a `64×64` ARGB8888 surface (`0xFF38BDF8`, `wb[6] = 0x04` R/B channel swap) over CPU-seeded `0xDEADBEEF` memory.
    - Verified live on real silicon: **`LIMA_MALI450_HW_RENDER_CHECK: PASS` (`4096/4096 pixels match 0xff38bdf8`, `px[0]=0xff38bdf8 px[4095]=0xff38bdf8`)** with real hardware interrupts on both **`gp` (GIC 258)** and **`pp_bcast` (GIC 257)** and zero MMU/PP errors!
  - **Side USB 2.0 Host (`MUSB` at `0xf0051000`, GIC 115 / SPI 83) + Mass Storage (`/dev/sda1`):**
    - Live MMIO audit + stock `mtk-hcd.ko` disassembly (`MUC_Irq`, `MGC_LoadFifo`, `MGC_UnloadFifo`, `MGC_IsDevAttached`) uncovered **three critical MT5886 MUSB hardware requirements** for upstream `drivers/usb/musb/mediatek.c` (added via `patch_musb_mt5886()` in `patch_linux_612.py`):
      1. **32-bit-only MMIO write bus:** MT5886 MUSB requires 32-bit aligned `writel()` RMW for `writeb`/`writew`/`clearb`/`clearw` (masking adjacent W1C interrupt status bytes in `+0x00`/`+0x04`/`+0x08` on base registers).
      2. **PIO FIFO access width register (`+0x0690`):** Non-4-byte FIFO transfers must select access width (`2` = 32-bit, `1` = 16-bit, `0` = 8-bit) around 32-bit `readl`/`writel` FIFO accesses (`mtk_musb_read_fifo` / `mtk_musb_write_fifo`).
      3. **Warm A-Host session preservation & attach synthesis:** External GPIO 213 holds 5 V VBUS high across warm handoff (`MUSB_DEVCTL = 0x5d`), so dropping `SESSION` to `0` causes the Mentor OTG FSM to enter B-Device mode (`0x99`); preserving `SESSION` while already in A-Host mode (`HM|SESSION`) and synthesizing `MUSB_INTR_CONNECT` in `mtk_musb_set_mode()` when `DEVCTL & (FSDEV|LSDEV)` matches stock `MGC_IsDevAttached()`.
    - Enabled `CONFIG_SCSI=y`, `CONFIG_BLK_DEV_SD=y`, `CONFIG_USB_STORAGE=y`, `CONFIG_USB_MUSB_HDRC=y`, `CONFIG_USB_MUSB_HOST=y`, `CONFIG_USB_MUSB_MEDIATEK=y`, `CONFIG_MUSB_PIO_ONLY=y` (keeping `CONFIG_MMC` and `CONFIG_MTD` strictly disabled; total bound `zImage+DTB = 4,087,261` B, `103 KiB` under the `4,190,208` B limit).
    - **M5 Trial 6 LIVE GRAND-SLAM PASS:** Side USB 2.0 MUSB fired **101 real GIC-0 115 IRQs**, enumerated the physical 16 GB USB stick at **480 Mbps High-Speed** (`usb 3-1: abcd:1234 General UDisk`), attached `/dev/sda` (`30,720,000` 512-byte blocks = 14.6 GiB) + `/dev/sda1`, and cleanly completed a strictly read-only `mount -o ro /dev/sda1` listing (`owner-os`, `shared`, `vizio-check`)!
  - **Built-In MediaTek STAR 10/100 Ethernet (`eth0` at `0xf0032000`, GIC 112 / SPI 80):**
    - Verified live MMIO match (`PHY_CTRL0`, `MAC_CFG`, `MY_MAC_H +0x14`, `MY_MAC_L +0x18`) with upstream `drivers/net/ethernet/mediatek/mtk_star_emac.c`.
    - Added `mediatek,mt5886-eth` (`set_interface_mode = NULL`, optional `pericfg`, preserving the pre-programmed factory MAC from `MY_MAC_H`/`MY_MAC_L`) via `patch_mtk_star_mt5886()`.
    - Verified live `eth0` registration with factory hardware MAC alongside `wlan0`.
  - **Native Vizio NEC IR Remote (`/dev/input/event0` at `0xf0028200`, GIC 104 / SPI 72):**
    - Added interrupt-driven `mg186_ir` Linux `input_dev` in `mg186_earlycon.c` (mapping PDWNC IRRX `0xf0028200` + `INTSTA`/`INTEN`/`INTCLR` bit 13 and all 15 verified Vizio NEC `addr=0x04` keycodes).
    - Verified live `/dev/input/event0` (`N: Name="Vizio MG186 IR Remote"`, `H: Handlers=kbd event0`, GIC-0 104 `mg186-ir`, zero spurious IRQs).
  - **Unified Regression & CI Pass:** All M1–M5 features simultaneously passed on physical silicon (Trial 6), Renode 1.16.1 CI (`RENODE_MAINLINE_6X_CHECK: PASS`), zero-warning `dtc`, idempotent `patch_linux_612.py`, and Python unit tests (`test_bind_mainline.py` + `test_warm_boot_mainline.py` ALL PASS), with `CONFIG_MMC` and `CONFIG_MTD` strictly disabled throughout.
- [x] **M6 — Full Alpine Linux 3.21 ARMv7 USB OS + Upstream Mesa 24.2.8 `lima` OpenGL ES 2.0 Hardware 3D GPU Rendering on the 50" Panel (2026-12-05):**
  - **Standalone Alpine 3.21.10 ARMv7 Rootfs (`tools/owner-mainline/build_alpine612_rootfs.sh`):**
    - Built a completely separate, rootless 256 MiB ext4 image (`/mainline-612/rootfs.ext4` on the FAT32 side USB stick, leaving the existing `3.18` `owner-os/` tree untouched) with **Alpine Linux 3.21.10**, **Mesa 24.2.8** (`mesa-dri-gallium` `lima_dri.so`, `mesa-egl`, `mesa-gles`, `mesa-gbm`, `libdrm`), `wireguard-tools`, `alsa-utils`, `evtest`, `dropbear`, `htop`, and `curl`.
    - Verified live loop-mount over side USB 2.0 MUSB (`/dev/sda1` -> `/mnt/usb/mainline-612/rootfs.ext4` -> `/mnt/alpine`), `apk-tools 2.14.13`, `wireguard-tools v1.0.20210914`, and clean `umount` + reboot back to stock.
  - **Real Hardware-Accelerated OpenGL ES 2.0 3D Demo (`tools/owner-mainline/mali450_gles_demo.c`):**
    - Zero-X11/Wayland headless **GBM + EGL 1.4 + OpenGL ES 2.0** renderer (`21 KiB` pure Alpine musl dynamic binary) opening `/dev/dri/renderD128` (`GL_VENDOR=Mesa`, `GL_RENDERER=Mali450`, `GL_VERSION=OpenGL ES 2.0 Mesa 24.2.8`, `GLSL=OpenGL ES GLSL ES 1.0.16`) with live Vizio IR remote control (`/dev/input/event0`) and live 1080p `/dev/fb0` scanout.
    - Compiles and executes real GLSL ES 1.00 vertex & fragment shaders on the Mali-450 GP + 4× PP cores (animated Midnight-Aurora plasma backdrop + 1,332-triangle lit rotating 3D crystal cube + hardware Z-buffered orbiting torus ring with Blinn-Phong + Fresnel rim lighting).
  - **Cross-CPU `CNTVOFF` Monotonic Clock Fix (`# CONFIG_VDSO is not set`):**
    - M6 Trial 1 caught a cross-CPU `clock_gettime()` skew caused by ARMv7 `vDSO` reading `CNTVCT` (`CNTPCT - CNTVOFF`) where TrustZone leaves stale per-CPU `CNTVOFF` on secondary cores `CPU1–3` across warm handoff.
    - Disabling `CONFIG_VDSO` in `mg186-mainline-m3.config` routes userland `clock_gettime()` through the kernel's globally synchronized `CNTPCT` physical counter (`arch_timer`), fixing clock monotonicity across all 4 cores (`00:00:33`..`00:00:50` matching kernel `printk` to the exact second!).
  - **M6 Trial 2 Verified Real-Silicon Mali-450 MP4 Mesa 24.2.8 Benchmarks (450 Hardware 3D Frames, Zero Errors):**
    - **Pure Mali-450 MP4 GPU (`960×540 --no-fb`, 240 frames):** **`66.70 FPS`** (`14.99 ms/frame`, `nonblack=518400/518400`)!
    - **Pure Mali-450 MP4 Native Full-HD (`1920×1080 --no-fb`, 90 frames):** **`16.63 FPS`** (`60.14 ms/frame`, `nonblack=2073600/2073600`)!
    - **Live 1080p TV Panel Scanout (`960×540 -> 1920×1080` 2× `/dev/fb0`, 120 frames):** **`8.09 FPS`** (`123.61 ms/frame`, including synchronous `glReadPixels` untile + CPU blit)!
    - **Live Hardware Interrupt Proof:** `GIC-0 258 gp`: `1 -> 900` (**+899** GP IRQs), `GIC-0 257 pp_bcast`: `1 -> 451` (**+450** 4-PP Broadcast IRQs), `GIC-0 115 musb`: **143,651** side USB IRQs, `GIC-0 235 xhci`: **7,621** 5 GHz Wi-Fi IRQs, all 4 CPUs balanced (`2557 / 2590 / 2699 / 2205`).
    - Captured live GPU-rendered frame directly from Mali-450 DRAM over 5 GHz Wi-Fi: ![Mesa 24.2.8 lima OpenGL ES 2.0 3D Render on Vizio V505-G9 Mali-450 MP4](images/mainline-612-mali450-3d.png)
- [x] **M7 — Linear GBM (`GBM_BO_USE_LINEAR`) + 4-Core ARM NEON (`vzipq_u32`) Direct Scanout (4.17× Native 1080p Speedup) & Multi-Scene 3D Shader Gallery (2026-12-05):**
  - **Eliminated `glReadPixels` Untiling Bottleneck (`tools/owner-mainline/mali450_gles_demo.c`):**
    - Switched GBM surface allocation to **`GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR`** (`GBM_FORMAT_XRGB8888`) so Mali-450's hardware WB0 unit writes linear frames directly in `/dev/fb0`'s native BGRA8888 byte order (`gbm_bo_map()` zero-swap, zero CPU untiling!).
    - Added a 4-thread **ARM NEON SIMD** (`vld1q_u32` + `vzipq_u32` + `vst1q_u32` 32-byte burst writes) scanout worker pool across all 4 Cortex-A53 cores + 3 interactive GLSL ES 1.00 3D scenes switchable live via `--scene 0|1|2` or Vizio IR remote (`UP`/`DOWN`).
  - **M7 Live Real-Silicon Benchmarks (660/660 Linear GBM Frames, Zero Errors):**
    - **Native Full-HD `1920×1080 → /dev/fb0`:** **`10.92 FPS`** (`91.56 ms/frame`, `60/60 linear_maps`) — **4.17× faster** than M6's `glReadPixels` (`2.62 FPS` / `381.74 ms/frame`)!
    - **Scene 0 (Crystal Core + Tilted Z-Buffered Golden Torus, `960×540 → 1080p` 2× NEON):** **`19.37 FPS`** (`51.63 ms/frame`, `240/240 linear_maps`) — **2.40× faster** than M6 (`8.09 FPS`)!
    - **Scene 1 (Procedural 3D Exoplanet + Specular Ocean + Atmospheric Fresnel Rim + Twin Rings, `960×540 → 1080p`):** **`16.52 FPS`** (`60.54 ms/frame`, `180/180 linear_maps`)
    - **Scene 2 (12-Cube Orbital Stress Lattice + Cyber-Tunnel Grid, `960×540 → 1080p`):** **`15.10 FPS`** (`66.24 ms/frame`, `180/180 linear_maps`)
    - **Live Hardware Interrupts Across All 660 Frames:** `GIC-0 258 gp`: `1 -> 1,319` (**+1,318** GP IRQs), `GIC-0 257 pp_bcast`: `1 -> 661` (**+660** 4-PP Broadcast IRQs), `GIC-0 115 musb`: **158,915** side USB IRQs, `GIC-0 235 xhci`: **8,774** 5 GHz Wi-Fi IRQs, all 4 Cortex-A53 cores balanced (`4769 / 4925 / 4191 / 4120`).
  - **Live Mali-450 MP4 Hardware 3D Gallery (captured straight from linear GBM buffers over 5 GHz Wi-Fi):**
    - ![Scene 0: Crystal Core + Tilted Torus](images/mainline-612-mali450-3d.png)
    - ![Scene 1: Procedural 3D Exoplanet + Twin Orbital Rings](images/mainline-612-mali450-exoplanet.png)
    - ![Scene 2: 12-Cube Orbital Stress Lattice](images/mainline-612-mali450-lattice.png)
- [x] **M8 — Standalone On-TV Dual-Boot Launcher, Stay-Awake 5-Mode GPU Hub, Phone/Laptop Web Remote (`:8080`), Hardware PWM Night Clock & Live Online HTTPS `apk` (2026-12-06):**
  - **Zero-PC Standalone On-TV Mainline 6.12 Binder & Dual-Boot UI:**
    - Authored `tools/owner-mainline/mainline_bind_tv.c` (`42 KiB` static ARMv7 musl) + `tools/owner-mainline/launch-mainline-612.sh` (`--dry-run`, `--prepare`, `--commit`, `--launch`), reusing `/tmp/mnt/usb/sda1/owner-os/stock/` read-only while leaving the Legacy `3.18` Alpine OS completely untouched.
    - Upgraded `tools/owner-interactive/owner_bootd.c` (`127.0.0.1:8872`, original backed up as `owner-bootd.before-m8`) into a Dual-Boot Vizio-remote UI featuring **Launch Mainline 6.12 GPU OS** (`/api/launch-mainline` + `/api/dryrun-mainline`) alongside **Launch Legacy 3.18 OS** (`/api/launch`).
    - Verified live on stock TV (`dma_order10=0` scatter-gather at 21 m uptime): `owner-bootd /api/launch-mainline` probed 3 active 1080p OSD planes (`OSD=0x13498040`), bound `4,085,929` B (`OWNDCFG1@0x318`, `dtb=3769`), passed `arm=0 DRY RUN PASS!`, and warm-booted Mainline Linux `6.12.21` **100% standalone without a PC**!
  - **Stay-Awake Supervisor, HTTP `Date:` Clock Sync & Live Online HTTPS `apk`:**
    - When `mainline_hub=1` is passed on the kernel command line, `initramfs-net/etc/mainline-net.sh` starts a 15-second PDWNC watchdog keep-alive daemon (`pings` verified climbing `1..8+`, keeping Mainline 6.12 up indefinitely while preserving 45 s hardware auto-recovery on any hang), auto-mounts `/dev/sda1` -> `/mainline-612/rootfs.ext4`, and launches `tools/owner-mainline/mainline-612-supervisor.sh`.
    - Added automatic wall-clock sync via `dl-cdn.alpinelinux.org` HTTP `Date:` header (`Sun Dec 6 06:40:04 UTC 2026`), unlocking real online HTTPS `apk update` (`23,814` Alpine 3.21 packages) and `apk add --no-cache nano` (`GNU nano 8.2`) directly over open-source `mt76x2u` 5 GHz Wi-Fi!
  - **Custom 5-Mode Mali-450 GPU Hub (`tools/owner-mainline/mali450_gles_demo.c` + `m612_hub_ui.h`) & Web Remote (`tools/owner-mainline/mainline_webd.c` on `:8080`):**
    - Expanded `mali450_gles_demo` (`42 KiB` pure Alpine musl, `--hub` mode) with **Mode 3: Hardware-Dimmed Bedroom Night Clock** (huge 7-segment vector clock + gentle anti-burn-in drift + automatic hardware LED backlight PWM dim to `70` / 7% on entry and daytime restore on exit) and **Mode 4: Live System Telemetry HUD** (4-core SMP, Mali-450 `gp`/`pp_bcast` IRQs, RAM/USB storage, Wi-Fi/Web URL, live PWM duty progress bar, watchdog pings).
    - Added live Vizio IR remote controls (`UP`/`DOWN` cycle all 5 modes, `LEFT`/`RIGHT` 3D speed, `VOL+`/`VOL-` live hardware LED backlight PWM `25..1025`, `MUTE` night-dim toggle, `OK` pause, `EXIT`/`BACK`/`POWER` clean unmount + reboot to Stock Vizio).
    - Built `mainline-webd` (`18 KiB` pure Alpine musl HTTP server on `0.0.0.0:8080`): responsive dark-glass mobile/desktop UI with live telemetry cards, 5 mode buttons, live hardware LED backlight slider (verified live `POST /api/backlight?duty=640` -> `raw=0x40002801`), live TV frame capture rendered directly to HTML5 `<canvas>` (`/api/snapshot.ppm`), and 1-tap clean unmount + reboot (`/api/reboot`, verified clean recovery to Stock `3.18.25` with all 4 CPUs online and `owner-bootd.service` active)!
