# MG186 arm=1 warm-handoff — first hardware test (result)

Record of the first physical `arm=1` warm-handoff attempt on the retail V505-G9.
Companion to [mg186-path-a-warm-handoff-design.md](mg186-path-a-warm-handoff-design.md)
and [mg186-path-a-dryrun-and-arm1-plan.md](mg186-path-a-dryrun-and-arm1-plan.md).
No persistent storage was written; the test was RAM-only by design.

**Date:** 2026-11-22 (owner present at the TV).

## Setup

- Kernel: CI-built owner zImage with USB host controller + storage built-in,
  eMMC-trimmed test build (`zImage-owner-usb-builtin`, sha256 `c4d1eca0…`),
  staged in TV RAM at `/tmp/owner/`, read-back-verified.
- Module: `owner_handoff.ko`, vermagic `3.18.25 SMP preempt mod_unload ARMv7`.
- Confirmation channel: a FAT USB stick already inserted, `MG186.ID =
  `<USB_TRIAL_ID>`, no `DONE.TXT` present (clean target).
- Memory: `drop_caches` first (315 MB free), so the order-10 (4 MB) staging alloc
  succeeds.

## What happened

1. `insmod owner_handoff.ko image=/tmp/owner/zImage-owner-usb-builtin arm=1`.
2. The command **did not return** ("RETURNED" never printed) and the SSH session
   dropped immediately — the module executed its jump path rather than falling
   through.
3. The **TV screen blanked** (expected: the owner kernel has no display driver, so
   the stock kernel's display output stops).
4. Owner was given ~60 s, then power-cycled the TV.
5. The TV **cold-booted back to stock cleanly**, including the owner's TV-local
   ("bedroom") Home. Full recovery.
6. On stock, the USB stick was re-read: **`DONE.TXT` ABSENT**.

## What this establishes

- **The jump fires.** `insmod arm=1` executed the handoff (no return, SSH drop,
  display blanked) — the module's soft_restart/shim path ran and displaced the
  running stock kernel.
- **Recovery works on the physical TV.** A power cycle after the handoff returns
  the set to a normal stock boot with the owner's customizations intact. This
  validates the recovery path for this exact scenario — previously only assumed.
- **No persistent effect.** Flash, boot slots, U-Boot and the enforcement fuse are
  untouched; the stock system is unchanged.

## What this does NOT establish

- **Owner kernel reaching userspace on silicon is UNCONFIRMED.** No `DONE.TXT` means
  the owner kernel did not reach the point where its init writes the marker. Because
  there is no display and no serial header, we cannot see *where* it stopped: the
  jump may not have fully landed, the kernel may have hung early, or it may have
  booted but failed to bring up USB in time. The channels give a binary result only.

## Leading hypothesis for the miss

Most likely the owner kernel **hung on the MediaTek secondary-CPU check** — the same
`CPU3 is not in WFI/WFE mode` stall seen under Renode. That platform code expects
CPUs 1–3 parked in WFI, which is how **U-Boot** hands off. A warm handoff instead
comes from the *running* stock kernel; although `owner_handoff.ko` calls
`disable_nonboot_cpus()` before jumping, the offlined cores are probably not in the
exact WFI state the kernel's SMP bringup expects, so it can stall there even on real
4-core hardware. Unverified — it is the best-supported guess, not a measurement.

## Next-step options (not pursued yet)

- Address the SMP handoff state: ensure secondaries are genuinely parked in WFI (or
  held in reset) in the state the owner kernel's `mt53xx_smp` path expects, before
  the jump. Then retry.
- Any retry remains **blind** (black screen, no serial): each attempt is a jump +
  power-cycle with `DONE.TXT`-or-nothing feedback. Slow and uncertain.
- A faithful kernel (eMMC + complete source, Hisense overlay) would remove the
  trimmed-build asterisk but does not address the SMP-handoff theory.

## Honest status

The warm-handoff mechanism and its recovery are now proven on the physical TV. The
remaining goal — observing owner code execute to userspace on real silicon — is not
achieved, and closing it is a blind-debugging problem centered on the SMP handoff
state. Persistence remains closed (B1/B2). The already-working customization layer
(owner SSH, TV-local Home) is unaffected.
