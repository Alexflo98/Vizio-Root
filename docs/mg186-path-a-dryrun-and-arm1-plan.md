# MG186 Path A — dry-run result and arm=1 plan

Companion to [mg186-path-a-warm-handoff-design.md](mg186-path-a-warm-handoff-design.md)
and [mg186-b1-b2-static-gates.md](mg186-b1-b2-static-gates.md). Records the warm-handoff
dry-run result on the physical V505-G9 and the plan for the real on-silicon test. Honest
about what is proven and what is not. No persistent change was made to the TV.

## Dry run (arm=0) — PASSED on the physical TV

`owner_handoff.ko` was cross-built in CI against the vendor Linux 3.18.25 source (vermagic
`3.18.25 SMP preempt mod_unload ARMv7`, exact match), staged in TV RAM (`/tmp`), and loaded
with `arm=0`. Kernel log:

```
owner_handoff: soft_restart=c000ec68 setup_mm_for_reboot=c001ae44 cpu_reset=0 flush_cache_all=0
owner_handoff: disable_nonboot_cpus=c002415c cpu_down=c0402b30  (jump route: soft_restart)
owner_handoff: image=3496713 bytes order=10 stage_phys=0x17c00000 shim_phys=0x17f56000 dtb=0x0
owner_handoff: DRY RUN ok (arm=0). Symbols resolved, 10-order alloc succeeded, image valid.
not loaded (correct for dry run)
```

**What this proves (on real hardware, not emulation):**

- The MMU-off primitive resolves: `soft_restart` present (the chosen route); `cpu_reset`/
  `flush_cache_all` are macros, not symbols, so the fallback is correctly unused.
- `disable_nonboot_cpus` and `cpu_down` resolve — the secondary CPUs can be parked.
- A 4 MB physically-contiguous staging buffer allocates (`order-10` at `0x17c00000`) after
  `drop_caches` (free rose 230 MB → 345 MB); the shim sits in it at `0x17f56000`.
- The owner zImage is read and passes the magic check; `r2=0` (appended DTB).
- The module returned `-EAGAIN` and did not stay loaded; staging is RAM-only; nothing was
  written to flash.

**What this does NOT prove:** the dry run exercises everything up to, but not including, the
jump. The MMU-off transition, secondary-CPU parking actually running, the shim executing, the
zImage decompressing from `0x17c00000` to `0x8000`, and the owner kernel booting on real
silicon are all still unverified.

## arm=1 — the real on-silicon test (plan)

Goal: observe the owner kernel execute on the physical SoC and reach userspace (the plan's
Problem 1), power-cycle recoverable.

### The confirmation problem (the hard part)

The owner kernel's factory display driver will not load (see
[mg186-factory-driver-compatibility.md](mg186-factory-driver-compatibility.md): 4 symbols
still unresolved), so **the screen will be black**, and this retail board exposes **no serial
header**. So a successful boot is invisible unless the owner image records it somewhere
persistent or sends it over the network. Without that, a success and a hang look identical.

### Confirmation channel — findings (this is the current blocker)

The best channel is the one the owner init **already implements**: the USB marker. The owner
initramfs `/init` (a static ARM ELF) finds a FAT USB volume whose `MG186.ID` matches the trial
`85bebd15…` and writes `DONE.TXT` ("MG186 early userspace complete / PID=1 / trial=…"). After a
warm handoff, we power-cycle to stock and read the stick — `DONE.TXT` present ⇒ the owner kernel
reached userspace on silicon. No screen, serial, or Ethernet needed, and it is emulation-proven.

**But the current owner kernel build cannot do this on real hardware:**

| Driver | Owner `.config` | Needed |
| --- | --- | --- |
| USB host controller (`CONFIG_USB_MTK53xx_HCD`) | `=m` (module) | `=y` |
| USB storage (`CONFIG_USB_STORAGE`) | `=m` (module) | `=y` |
| Ethernet MAC (`star-eth`) | not enabled | n/a for USB path |

The initramfs ships **no modules**, so a module-only USB stack never loads — no stick
enumerates. The emulation marker test passed only because qemu presented the images as built-in
block devices (`BLK_DEV_SD=y`), **bypassing USB entirely**; it does not represent real hardware.

### Next step — hand-off to the kernel-build track (codex)

1. **Rebuild the owner zImage** with `CONFIG_USB_MTK53xx_HCD=y` and `CONFIG_USB_STORAGE=y`
   (built-in), keeping the existing marker initramfs and appended DTB. This is a two-line
   config change plus a rebuild; everything else is unchanged.
2. **Emulation parity with *real* USB:** boot that zImage under the emulator with a genuine USB
   device (`-device usb-storage` backed by a FAT image carrying `MG186.ID`), not a plain block
   disk, and confirm `DONE.TXT` is written through the USB stack. This proves the channel works
   before trusting it on hardware.
3. Only then attempt the hardware jump with a prepared USB stick inserted.

(The Ethernet-beacon route stays a fallback, but it needs a MAC driver added *and* a new beacon
init, so it is strictly more work than flipping two USB options.)

### Blast radius and recovery

- The jump is one-way: it abandons the running stock kernel. If the owner kernel hangs, the
  TV appears frozen; recovery is a **power cycle**, after which stock boots (observed to
  recover before). Nothing persistent is written, so this is not a brick path — but it is not
  a *validated* recovery either.
- The handoff runs from the live rooted session; once it jumps, SSH is gone. The beacon (or
  silence) is the only signal.

### What each outcome means

| Observation after `arm=1` | Meaning |
| --- | --- |
| Beacon received, owner build ID `44727eaf…` | Owner kernel booted to userspace on silicon — Problem 1 proven |
| No beacon, TV recovers on power cycle | Inconclusive: jump failed, kernel hung, or eth never came up |
| No beacon, TV does not self-recover | The real risk; mitigated only by the prior observations that stock recovers |

### Honest risk register

- The MMU-off jump + shim is untested on hardware; it may hang.
- Parking the CA17/CA7 clusters (`disable_nonboot_cpus`) may hang or leave a core live.
- In-flight DMA (display/demux) could corrupt staging between copy and jump.
- The owner kernel has only ever reached `/init` in **emulation**; real-silicon boot is
  unproven, and other drivers beyond display may also be incomplete.
- Debugging is nearly blind: no serial, no screen, feedback is "beacon or not" per
  power-cycle. Expect slow iteration.

## Reality check — how close

- **Dry-run milestone: done.** The warm-handoff mechanism is validated on real hardware up to
  the jump. That is a real, load-bearing result.
- **arm=1 (owner kernel runs on silicon): one brave test away, but genuinely uncertain.** It
  is gated on building a working Ethernet beacon into the owner image and on the jump +
  owner-kernel-boot actually working first try — with blind, power-cycle-only debugging if it
  does not. Plausibly a few focused sessions; plausibly a long slog.
- **A daily-use maintainable custom-firmware TV: far.** Persistence is closed (B1/B2), so this
  is warm-handoff only — stock must boot first every time. A genuinely usable owner kernel
  additionally needs the factory display/audio drivers loading (2 of the remaining symbols may
  not be sourceable), which is a separate, harder track. The already-working layer (owner SSH,
  TV-local Home, packages) remains the practical place for day-to-day use today.
