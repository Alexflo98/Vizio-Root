# owner_handoff.ko — warm handoff to an owner zImage (MG186 / V505-G9)

Diagnostic kernel module intended to launch the owner-built ARM zImage **from the running,
rooted stock kernel**, implementing Path A from
[../../docs/mg186-path-a-warm-handoff-design.md](../../docs/mg186-path-a-warm-handoff-design.md).
It does **not** touch U-Boot, the enforcement fuse, or any flash/eMMC slot, and
writes nothing to persistent storage. Recovery from any failure is a **power
cycle**.

> **Status: owner kernel and early userspace confirmed on the V505-G9.**
> `trace_reset=4`, a corrected decompressor mapping, and a kernel relocated to
> `0x01008000` produced a Linux console log. Leaving Trusty drivers unloaded and
> removing stale external-initrd DTB pointers allowed the diagnostic `/init` to
> write its expected PID-1 completion marker to the inserted USB volume.
> The watchdog restored factory SSH. TV playback and independent cold boot
> remain unverified. See
> [boot-log progress](../../docs/mg186-boot-log-progress.md) for current evidence.
> The subsequent display diagnostic registered three 1080p framebuffers and
> passed 51 pixel checks. The owner then confirmed color bars and `OWNER KERNEL`
> text on the physical TV; see [display evidence](../../docs/mg186-owner-display-progress.md).
> A later [zero-base variant](../../docs/mg186-zero-base-layout.md) preserves
> the same physical entry and restores factory-compatible address arithmetic.
> It also passed the display readback checks and automatic recovery.

The legacy `owner_handoff.c` described here remains unchanged. The separate
[low-memory generator](../owner-trial/README.md) now adds a
[checked terminal entry](../../docs/mg186-terminal-entry.md), including PM
exclusion, required preferred CPU offlining and a raw park on an ordinary jump
return. Those guarantees apply only to its newly pinned generated source and
module; they do not apply retroactively to this legacy loader or older builds.

The separate [Star external-observer backend](../../docs/mg186-star-external-io.md)
has a reviewed source and five-component ARM build. It connects retained native
context checks to four ordered external register observations. Its actual ARM
model passes 102 cases with modeled hardware/services. It is not part of this legacy loader or the newer generated
loader. It supplies neither DMA-drain proof nor permission to launch a TV trial.

The separate [Ethernet stop-request core](../../docs/mg186-star-stop-request.md)
implements the factory register subsequence with conservative action-bit refusal
and partial-write reports. Its portable tests pass; its result is only
REQUESTS_ISSUED. It supplies no live MAC backend or DMA completion guarantee.

The separate [USB sequence executor](../../docs/mg186-usb-terminal-sequence.md)
now applies one shared budget to a supplied QMU/DMA operation plan, rejecting
conflicts before callbacks and retaining partial reports after failure. Its
host and actual kernel-object models pass; it is not linked into this loader.
It supplies no live controller discovery. The following
[stock counter adapter](../../docs/mg186-terminal-clock.md) now provides a
separately built resolver and nanosecond conversion path; current counter
access and continuity are not yet physically verified. Neither component is
wired into this loader.

The separate [USB resource preparation coordinator](../../docs/mg186-usb-binding.md)
now checks acquisition/cleanup order and a one-way retention phase through
explicit callbacks. It passes host and compiled ARM models. The subsequent
[Linux binding adapter](../../docs/mg186-usb-linux-binding.md) has passed its
compiled ARM build/models and a live PM-held diagnostic for slot 1, mask `2`.
Preparation and reverse release passed; the helper and temporary file were
removed with boot/CPU/reference state and captured 80-line kernel-log tail
unchanged. Loader integration and complete physical-controller/DMA coverage
remain open. No register operation or handoff was performed.

The following [retained-module Linux checker](../../docs/mg186-usb-module-profile.md)
now implements pinning and exact selected-profile verification, with a generated
private data include. Its actual ARM object passes modeled tests; runtime device/
HCD/mapping acquisition and integration into this loader are still pending.

The [read-only diagnostic package](../../docs/mg186-usb-profile-diagnostic.md)
now joins pin/profile/permanent-mapping checks and a one-shot receipt wrapper.
The actual linked module passes 169 modeled cases and subsequently passed one
read-only run on the TV. The diagnostic and temporary file were removed, with
boot/CPU/reference state and the captured kernel-log tail unchanged. A follow-up found only slot 1
and a matching device-tree MAC resource; the later PM-held binding diagnostic
used mask `2` and passed separately. Later attempts still need fresh admission.
See its [runbook](USB-PROFILE-DIAGNOSTIC.md) for the scoped
load/read/remove procedure. It does not invoke this handoff loader or prove DMA
idle or owner-kernel audio.

## What it does

The separate [bounded USB QMU stop and ordinary DMA abort components](../../docs/mg186-handoff-dma-and-qmu.md)
are checked offline and are **not linked into this loader**. The reviewed candidate
USB driver's generic stop callback does not stop DMA. CPU offlining and IRQ
masking below do not replace peripheral ownership and drain/retention checks;
the new component alone does not make a handoff ready.

`CONFIG_KEXEC` is compiled out of the stock kernel, so the module performs the
relocate-and-jump itself:

1. reads the owner zImage into a physically-contiguous staging buffer
   (`alloc_pages`, order-10 → 4 MB, covering the ~3.5 MB image; `FORCE_MAX_ZONEORDER=11`),
2. builds a 6-word MMU-off register shim (`mov r0,#0; mvn r1,#0; ldr r2,=dtb; ldr pc,=zImage`),
3. parks the secondary CPUs and masks IRQ/FIQ,
4. turns the MMU off and branches to the shim. The shim sets the ARM boot-protocol
   registers and jumps to the zImage, which self-decompresses to `0x8000` and
   boots. No return.

### MMU-off route (two fallbacks, resolved via `kallsyms_lookup_name`)

A loadable module cannot easily place a from-scratch trampoline in an identity
mapping, so for the MMU-off transition the module **reuses the kernel's own
identity-mapped reset code**, in order of preference:

1. **`soft_restart(shim_phys)`** — the whole teardown (safe stack, flat map, cache
   flush, MMU off, branch) in one call. Preferred.
2. **`setup_mm_for_reboot()` → `flush_cache_all()` → `cpu_reset(shim_phys)`** —
   replicates `__soft_restart()`. `setup_mm_for_reboot` switches to the `idmap`
   page directory; `cpu_reset` (in `.idmap.text`) turns the MMU off and branches,
   so the shim is reached flat/physical. Used if `soft_restart` isn't resolvable.

In both routes the 6-word shim runs **after** the MMU is off (flat physical), sets
`r0/r1/r2`, and enters the zImage. The dry run prints which route resolved.

`handoff_asm.S` is a **standalone ARMv7 MMU-off stub and is NOT built in by
default**. It turns the MMU off itself, which only works if it is already running
identity-mapped (virtual == physical) — a module can't guarantee that for its own
page without extra idmap work. It's shipped for completeness / audit and for the
case where even `cpu_reset` can't be resolved. See its header before wiring it.

`r1 = 0xffffffff` (device-tree boot) and `r2 = 0` rely on the owner kernel's
appended DTB (`CONFIG_ARM_APPENDED_DTB=y`). Pass `dtb_phys=` only if you stage a
separate DTB.

## Build

Build against the **matching 3.18.25 source + config** with the same Linaro gcc 4.8
toolchain, or vermagic will not match and `insmod` will reject it.

```bash
make KDIR=/path/to/linux-3.18.25 CROSS_COMPILE=arm-linux-gnueabihf-
```

Copy `owner_handoff.ko` and the owner zImage to the TV (e.g. over owner SSH).

## Use — dry run FIRST

The module defaults to `arm=0`, a **safe dry run**: it resolves the symbols, does
the 4 MB allocation, loads and validates the image, prints what it found, frees
everything, and refuses to stay loaded (`insmod` returns an error — expected).
This answers design open-questions 1, 3 and 5 **without any jump**:

```bash
# on the TV, as root — NO jump, just probes:
insmod owner_handoff.ko image=/lib/owner/zImage-with-stock-dtb
dmesg | tail
# expect: "soft_restart=... disable_nonboot_cpus=... cpu_down=..."
#         "image=... order=10 stage_phys=0x... shim_phys=0x..."
#         "DRY RUN ok (arm=0) ... Not jumping."
```

Only once the dry run is clean, and only with the minimal-blast-radius owner image
staged (owner zImage whose init is `/bin/sh`, rootfs read-only), perform the real
handoff:

```bash
insmod owner_handoff.ko image=/lib/owner/zImage-with-stock-dtb arm=1
# screen may go black; if the owner kernel boots you reach its shell.
# Confirm build ID 44727eaf... is the running kernel, then power-cycle to stock.
```

## Caveats / things to verify against the live kernel

- **MMU-off route (confirmed on this TV).** Live `/proc/kallsyms` has
  `soft_restart`, `setup_mm_for_reboot`, `disable_nonboot_cpus`, `cpu_down` and
  `kallsyms_lookup_name`, so the preferred `soft_restart` route resolves. Note
  `flush_cache_all` and `cpu_reset` are macros/asm on ARM, **not** kallsyms symbols,
  so the secondary `cpu_reset` fallback cannot resolve here — it is unused, because
  `soft_restart` is present. `handoff_asm.S` remains a last resort needing idmap work.
- **CPU offlining.** `disable_nonboot_cpus()` (preferred) or a
  `cpu_down()` loop must fully park the secondary CPUs. The latest live CPU identity is Cortex-A53. If a secondary is
  left running it will execute stale mappings after the MMU-off jump. Verify in the
  dry-run dmesg which primitive resolved.
- **`kernel_read` signature is 3.18-specific**: `kernel_read(file, pos, buf, len)`.
  On a different kernel this will not compile — intended, as a version guard.
- **Outstanding DMA.** Display/demux DMA masters may scribble on staging between
  copy and jump. Acceptable risk for the read-only probe; retry on failure (power
  cycle). Quiesce major masters first if you extend this.
- **Partial CPU offline on abort.** If `park_secondaries()` fails mid-way the
  module returns an error but secondaries may already be offline; bring them back
  with `echo 1 > /sys/devices/system/cpu/cpuN/online` or reboot.

## Files

- `owner_handoff.c` — the module (shim + dry-run gate + jump).
- `Makefile` — Kbuild wrapper; set `KDIR` / `CROSS_COMPILE`.

## Scope

This asserts no working handoff and no persistence. It is the concrete,
power-cycle-recoverable mechanism for testing whether the owner kernel executes on
real silicon (the plan's Problem 1). It does not establish that the owner kernel
completes boot — only a recoverable way to try.

## Capture handoff checkpoints over SSH

The optional `trace_pause_ms` parameter accepts 0 through 5000 milliseconds.
Its default is zero. With `arm=1`, the loader emits checkpoints before CPU
offlining and after successful offlining, before interrupt masking and
`soft_restart`. Each checkpoint pauses for the requested interval so a remote
reader can transmit the record.

Build `kmsg-follow.c` as a static ARM Linux executable and copy it to the TV's
RAM-backed `/tmp` directory. Run it over the existing owner SSH connection and
save stdout on the Mac. It opens `/dev/kmsg`, seeks past historical messages,
prints `RECORDER_READY`, and streams new records for up to 180 seconds. Start
that recorder before the handoff command. A unique test message written to
`/dev/kmsg` verifies delivery before launching the image.

Use `trace_pause_ms=2000` with the usual preparation test and subsequent
`arm=1` command. On November 28, 2026, the V505-G9 transmitted CPU1, CPU2 and
CPU3 shutdown records and `cpus_offline_before_mmu_switch` to the Mac. The
checkpoint precedes a two-second scheduling delay, interrupt masking, and the
reset function. Later RAM checkpoints observe cache shutdown during traced reset controls.
Capturing messages from the new kernel still requires its own output path.

## Retained RAM console and watchdog

The optional `bootlog_phys` parameter selects a 64 KiB allocation that the caller
must hold until handoff. It must be 64 KiB aligned, at least `0x00800000`, and
below `0x27000000`. An arbitrary unused-looking physical address is insufficient.
The 14-word diagnostic shim writes `SHM1` and stage 1 after MMU shutdown, then
enters the zImage with the same ARM boot registers as the default six-word shim.

The matching kernel console is `kernel-build/owner_bootlog.c`. Add it to
`arch/arm/kernel/Makefile` and call `owner_bootlog_init()` immediately after
`setup_arch(&command_line)` in `init/main.c`. Pass the same allocation address as
`ownerlog=0x...` in the appended device tree. The early parameter reserves that
memory before normal allocation. The console uses an `OLOG` header followed by
stage, write offset, wrap count, and 65520 bytes of circular text. It flushes the
buffer after each write so a watchdog reset can preserve the log.

`watchdog_reset=1` uses this TV's verified `pPdwncIoMap` watchdog registers. After
offlining secondary CPUs and masking interrupts, it arms a 45-second timer and
continues directly to the handoff. It is disabled by default and is board
specific. The dry run resolves the register mapping but does not write it.
A five-second expiry with all CPUs held and RAM readback was verified separately.
The first combined diagnostic boot also returned to the factory kernel
automatically; its selected RAM buffer had been overwritten by readback.

Read the allocation back immediately after automatic recovery. A power cycle
invalidates RAM-retention evidence. An unchanged pre-seeded buffer, `SHM1`, and
`OLOG` distinguish increasingly late checkpoints; none alone establishes a
working display or complete firmware replacement.

`kernel-build/owner_decompress_log.h` supplies an earlier output path. Include it
in the decompressor's `misc.c` in place of the serial `putstr` implementation,
with `OWNER_DECOMP_LOG_PHYS` set to the same held allocation. Call
`owner_decomp_init()` at entry to `decompress_kernel` and `owner_decomp_done()`
after decompression succeeds. It writes the same circular format with stage 10
(started) or 11 (finished), replacing serial polling with RAM output. This
address is specific to that allocation and boot; do not reuse the image after a
reset without allocating and verifying its buffer again.

The second trial allocated the buffer from stock high memory and used
`vmalloc=384M` in the owner kernel so its linear mapping includes that buffer.
The early console checks the actual mapping limit before touching the address.
This avoids the stock direct-mapped heap region that was overwritten in the
first combined boot. It does not guarantee retention across every reboot.

## Trace the factory reset sequence

The loader also records `LDR1` checkpoints when `bootlog_phys` is supplied:
100 before CPU offlining, 101 after it, 102 after interrupt masking, and 103
after watchdog setup. The first page is mapped with `kmap` and each header update
is explicitly flushed. Stage 103 was recovered in the reset-only control test.

`trace_reset=1` is an experimental alternative to the single `soft_restart`
call, specifically for this verified ARMv7 target. It resolves the actual
`v7_flush_kern_cache_all`, `cpu_v7_proc_fin`, `cpu_v7_reset`, `idmap_pgd`, and
`init_mm` symbols. After CPU offlining, it copies the current module, stack,
and log-page mappings into the reset table, then records:

- 110: about to switch page tables;
- 111: page-table switch returned;
- 114: logger reached after the second cache flush; return from this logger is
  not established by that marker.

Checkpoints 112 and 113 were removed so no logger calls intervene between the
first flush and cache shutdown. The logger flushes its header only when SCTLR.C
is enabled; its barrier remains in both states.

The tracing modes require `bootlog_phys` and `watchdog_reset=1`, and default off. These table changes exist only
in RAM for the current boot. A successful dry run does not validate execution of
this path. Inspect the experiment record for the current hardware result.

`trace_reset=2` uses an additional identity-mapped stub. Its `TRN1` stages 200
and 201 mark execution before and after clearing SCTLR.M, followed by the usual
`SHM1` shim. The temporary identity mappings use the kernel text's memory
attributes. Tracing modes also install RAM-only abort callbacks immediately
before the committed reset. `PAB1`, `DAB1`, and `FLT1` identify fault records.
A missing fault record does not exclude a fault in this transition.

`trace_reset=3` preserves the factory flush/disable/flush calls but performs the
final tail in assembly, with no C logger call or C function return after the
last flush. Stages 115 and 116 bracket a data-synchronization barrier before
branching to the identity stub. Its instruction-level emulation is a control
for register handling and memory writes, not a simulation of this SoC's caches.

See the progress document for test results. `LDR1` alone is evidence from the
stock loader, not a custom-kernel boot log. Readback must be prompt: allocations
held before a reset are no longer reserved in the factory kernel after reset.

`trace_reset=4` is the first variant to recover `SHM1` in the reset-only hardware
control. It skips the second full cache flush, preserving the first flush and
verified leaf cache-disable routine. Assembly markers 120 (entry), 121 (first
flush returned), 122 (cache-disable returned), and 123 (subsequent barrier
returned) narrow the transition. Header word 6 is updated after cache disable in
the current assembly version. Stages 115 and 116 follow the optional final flush.

The first successful mode-4 result proves MMU-off shim execution, not a Linux
boot. Its exact module is archived in the private experiment directory. Keep the
watchdog and held-buffer checks in place for subsequent kernel trials.

The first owner-image decompressor capture is archived as
`private/handoff-2026-11-28/kernel-single-flush.log`. The diagnostic
`kernel-build/decompress-staging-4mb.patch` addresses the old decompressor's
2 MiB execution mapping when this 3.4 MB image is staged above its default
256 MiB RAM window. Apply only with the verified 4 MiB-aligned allocation and
image/workspace bounds; this fixed-size patch is not a general image loader.

The 4 MiB mapping trial completed decompression; its text is archived as
`private/handoff-2026-11-28/kernel-map-4mb.log`. The separate
`decompress-exit-trace.patch` and `owner_decompress_trace.h` instrument the
subsequent transition. The reusable assembly patch requires a generated
`owner_decompress_address.h` containing `OWNER_DECOMP_LOG_PHYS` for the held
allocation. Use the same define in `misc.c`. The private experiment builder
currently binds explicit defines in both sources and checks their manifest. OLOG stages 20–26 are
assembly checkpoints and must not be presented as Linux console output.

`kernel-entry-trace.patch`, `owner_early_trace.h`, and
`decompress-entry-handoff.patch` extend the diagnostic into the uncompressed
kernel. They require ARM, non-LPAE, a fixed PHYS_OFFSET of zero or `0x01000000`, and the
RAM-console changes already described. A tagged r3/r12 extension conveys the
held allocation without embedding a per-boot address into the kernel payload.
Stages 30–35 trace ARM entry through MMU enable; 40 and 41 bracket early C startup
and return from architecture setup. The saved address lives in `.data`, and one
initial linear section mapping allows the logger to survive MMU enable.

The separate-RAM diagnostic also changes `zreladdr` to `0x01008000`; its output
extent must not overlap the staged image or held log. A successful LZO return
does not establish correct output on this TV: verify the decompressed Image
before branching. The diagnostic captures input and output checksums, translation
metadata, output prefixes, and bounded write/restore controls in the held log.
These scratch records are overwritten when the kernel RAM console initializes.
