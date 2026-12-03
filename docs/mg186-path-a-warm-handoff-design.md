# MG186 Path A — warm-handoff design

Companion to [mg186-cold-boot-plan.md](mg186-cold-boot-plan.md) and the gate results in
[mg186-b1-b2-static-gates.md](mg186-b1-b2-static-gates.md). Those established that **persistent**
custom firmware is not reachable (B1 enforcement is fuse-latched; B2 verifier is sound). This
document is the concrete design for the route that is still open: launching the owner kernel **from
the running, rooted stock kernel** (Path A). It records a design and open questions, not a working
result. Nothing here is persistent: every step is undone by a power cycle.

## Objective and safety envelope

Prove the owner kernel **executes on the real SoC and reaches userspace**, without touching U-Boot,
the enforcement fuse, or any boot slot. Recovery is a power cycle, because nothing on persistent
storage is written.

- **No persistent writes.** Staging lives in RAM allocated by the module. Flash/eMMC is untouched.
- **A wedged attempt hangs until power-off** — safe (no brick), but the panel may be black during
  the try. This is the known cost; it is why the first test does nothing but reach a shell.
- **Not cold-boot persistence.** Every power-on still boots stock; the owner kernel is relaunched
  from the running stock kernel each time. This helps when stock boots but something above the
  kernel broke; it cannot help if the stock kernel itself won't start.

## Inputs (verified artifacts)

| Item | Identity | Notes |
| --- | --- | --- |
| Owner kernel image | `zImage-with-stock-dtb`, SHA-256 `ea3f2d6c…`, 3,496,713 B | ARM zImage, magic `0x016f2818`; position-independent, self-decompressing |
| Owner initramfs | `mg186-usb-auto/initramfs.cpio.gz` | small; carries the diagnostic `/init` |
| Build identity | GNU build ID `44727eaf…` | the proof-of-which-kernel-ran signal |
| uImage wrapper | `mg186-44727eaf-offline.uImage`, `56f99afb…` | same payload; Load `0x8000`, Entry `0x8040` (U-Boot form; not used for warm handoff) |

Owner kernel config (relevant): `SMP=y`, `NR_CPUS=4`, `PAGE_OFFSET=0xC0000000`,
`FORCE_MAX_ZONEORDER=11`, `ARM_APPENDED_DTB=y`, `ARM_ATAG_DTB_COMPAT=y`.

Stock kernel config (live, from the handoff evidence): `MODULES=y`, `MODULE_SIG` unset,
`MODVERSIONS` unset, `THUMB2_KERNEL` unset, **`KEXEC` unset**, `DEVMEM=y`, `STRICT_DEVMEM` unset,
`modules_disabled=0`. An owner module already loaded and unloaded cleanly (Oct 31 test), so vermagic
matches.

## Why a module, not kexec

`CONFIG_KEXEC` is compiled out, so the kexec syscall and its in-kernel `machine_kexec` /
`relocate_kernel` machinery are absent. The handoff must be performed by an **owner kernel module
that does the relocate-and-jump itself**. This is the main work item and the main risk.

## Memory and boot facts

- RAM: `0x00000000–0x32f2ffff` (bank 0), plus `0x40000000–0x46a01fff` and `0x66808000–0x6fffffff`.
- Stock (and owner) kernel load: phys `0x00008000` = virt `0xC0008000`.
- The owner zImage self-decompresses to its ZRELADDR (the `0x8000` region), **relocating its own
  compressed payload out of the way first**. So we do *not* pre-place it at `0x8000`; we stage it in
  a scratch region and jump to it. Decompression then overwrites the (now-abandoned) stock kernel —
  acceptable, because the trampoline never returns.
- `ARM_APPENDED_DTB=y`: the DTB is appended to the zImage. `r2` may be `0`; the decompressor uses the
  appended blob. `ATAG_DTB_COMPAT` means a valid ATAG/DTB pointer in `r2` is also accepted.
- ARM boot protocol at the jump: **MMU off, I/D cache off, IRQ/FIQ masked, SVC mode**,
  `r0 = 0`, `r1 = 0xffffffff` (device-tree boot), `r2 = 0` (use appended DTB) — or `r2 = dtb_phys`.

## Mechanism

```
stock kernel (rooted)
   │  owner module insmod'd
   ▼
1. alloc_pages(GFP_KERNEL, order=10)   → 4 MB physically-contiguous staging   (FORCE_MAX_ZONEORDER=11 ⇒ order-10 = 4 MB ≥ 3.5 MB image)
2. copy owner zImage (+appended DTB) into staging; record staging_phys = virt_to_phys(stage)
3. disable_nonboot_cpus()              → park CA17/CA7 secondaries, leave only the boot CPU
4. local_irq_disable() + mask FIQ
5. flush + disable:  flush_cache_all → clean/invalidate L1 to PoC, invalidate I-cache/TLB,
                     clear SCTLR.M/C/I (MMU + caches off), barriers
6. jump to staging_phys with r0=0, r1=~0, r2=0
   ▼
owner zImage decompressor → owner kernel at 0x8000 → /init (init=/bin/sh), rootfs read-only
   ▼
power cycle → stock boots unchanged
```

### Strongly preferred simplification — reuse `soft_restart`

Mainline ARM already contains exactly the "flush caches, turn the MMU off, branch to a physical
address" primitive: `soft_restart(phys)` (arch/arm/kernel/process.c → `cpu_reset` via
`__soft_restart`). It handles step 5–6 correctly for this architecture. **If** it is callable from a
module on the live kernel, the module reduces to: stage the image (1–2), offline secondaries (3–4),
then `soft_restart(staging_phys)` — with the owner zImage placed so its entry is what `soft_restart`
lands on, and `r0/r1/r2` set up immediately before (soft_restart preserves the jump target only, so
the register handoff needs a 3-instruction shim the module points `soft_restart` at, which then
branches to the zImage). This avoids hand-writing and maintaining a cache/MMU-off trampoline.

**Live check needed:** is `soft_restart` (or `cpu_reset` / `setup_mm_for_reboot`) in the stock
kernel's `/proc/kallsyms` and resolvable by the module? If yes, take this path. If it is present but
not exported, a tiny `kallsyms_lookup_name`-based resolve (DEVMEM/kallsyms available) can reach it.

### Fallback — vendored trampoline

If `soft_restart` is unavailable, vendor the logic from mainline ARM `relocate_kernel.S` /
`__soft_restart`: an identity-mapped, position-independent trampoline page (phys == virt) that runs
with MMU off, performs the ARMv7 cache clean + `SCTLR` teardown, loads `r0/r1/r2`, and branches to
`staging_phys`. The module copies this trampoline to a reserved low page, builds an identity mapping
for it, offlines secondaries, then enters it. This is the kexec `machine_kexec` path reimplemented
for a single contiguous image (no segment-indirection list needed).

### Module skeleton (shape, not tested)

```c
// owner_handoff.ko  — launches the owner zImage from the running kernel. No persistent writes.
static int load_blob(const char *path, void **buf, size_t *len);      // read zImage from rootfs (RO)

static int __init handoff_init(void)
{
    void  *img;  size_t img_len;
    struct page *pg;
    void  *stage;  phys_addr_t stage_phys;

    load_blob("/lib/owner/zImage-with-stock-dtb", &img, &img_len);     // ea3f2d6c…
    pg    = alloc_pages(GFP_KERNEL, 10);                               // 4 MB contiguous
    stage = page_address(pg);
    memcpy(stage, img, img_len);
    __flush_dcache_area(stage, img_len);                              // image coherent to PoC
    stage_phys = page_to_phys(pg);

    disable_nonboot_cpus();                                            // park CA17/CA7 secondaries
    local_irq_disable();  /* + local_fiq_disable() */

    setup_registers(/* r0=0, r1=~0, r2=0 */);
    soft_restart(stage_phys);          // preferred; else enter vendored trampoline(stage_phys)
    /* never returns */
    return 0;
}
```

The register setup, the exact `soft_restart` entry contract, and the trampoline are the parts that
must be settled against the live kernel's symbols and the ARMv7 cache maintenance for this SoC.

## First test — minimum blast radius

Do nothing but prove execution:

1. Owner zImage + its small initramfs, kernel cmdline `init=/bin/sh`, **rootfs read-only, zero
   writes**.
2. Success = the owner kernel's build ID `44727eaf…` is the running kernel **and** its `/bin/sh`
   prompt is reached in that same boot. Treat build ID, boot ID, and any marker file as separate
   questions; one does not stand in for another.
3. Power-cycle back to stock.

Only after CPU-executes-owner-kernel → shell is observed should the owner `/init` do anything
further, and still read-only / power-cycle-recoverable.

## Open questions — need the live rooted TV

1. **`soft_restart` availability.** Is it (or `cpu_reset`/`setup_mm_for_reboot`) in live
   `/proc/kallsyms`? This decides preferred-vs-fallback and is the single biggest simplifier.
2. **Secondary-CPU offline on this big.LITTLE.** Does `disable_nonboot_cpus()` fully park the CA17
   and CA7 clusters (see `BIM_CpuCA17Down/Up`, `BIM_ClusterDisable`)? If `cpu_down` is incomplete,
   secondaries must be caught and held in `WFI` via IPI before the jump.
3. **4 MB contiguous alloc under live pressure.** Does `alloc_pages(order=10)` succeed on the
   running system? Fallbacks: boot-time carve-out via cmdline `mem=`, or CMA if configured.
4. **Device quiescence / outstanding DMA.** Display, demux, and other DMA masters may be mid-transfer
   and could scribble on staging between copy and jump. For the first test the owner kernel re-inits
   hardware, but large DMA engines should be stopped if reachable; otherwise accept the risk for the
   read-only probe and retry on failure (power cycle).
5. **Module symbols.** Confirm every symbol the module needs (`alloc_pages`, cache ops,
   `disable_nonboot_cpus`, `soft_restart`/resolve, `kernel_read`/`filp_open`) resolves against the
   stock kernel; vermagic already matches.

## Honest limits

This design asserts no working handoff. It establishes that the inputs (a PIC self-decompressing
owner zImage with an appended DTB, module loading enabled, 4 MB contiguous reachable, kexec absent)
make a module-driven relocate-and-jump the right approach, and names what must be verified live
before any attempt. It does not establish that the owner kernel will complete boot on real silicon,
only that the path to try it is recoverable by power cycle.
