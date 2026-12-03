# V505-G9 boot logging, November 28, 2026

**Latest confirmed result:** the owner-built kernel and its `/init` reached
userspace on the physical TV. The successful trial recovered a 54,378-byte Linux
console log and a USB `DONE.TXT` containing `MG186 early userspace complete`,
`PID=1`, and the expected trial ID. The watchdog then restored factory SSH with
all four CPUs online. This establishes a temporary RAM boot and USB userspace
execution. Subsequent display trials registered three 1080p framebuffers and
passed 51 pixel-readback checks, with automatic stock recovery. In trial 4,
the owner also saw the color bars and `OWNER KERNEL` text on the physical panel.
HDMI playback and replacement of the cold-boot firmware remain unverified;
see [display evidence](mg186-owner-display-progress.md).

The subsequent [zero-base layout variant](mg186-zero-base-layout.md) restores
factory-compatible linear-address arithmetic while retaining kernel entry at
physical `0x01008000`. It reached PID 1, passed all 51 display pixel checks,
and recovered stock SSH automatically in 98.743 seconds.

The instrumented handoff loader transmitted a log over the existing owner SSH
connection. The recorder self-test passed before the launch. The loader then
resolved its reset functions, allocated the staging buffer, and reported the
following sequence.

```
checkpoint before_cpu_offline
Disabling non-boot CPUs ...
CPU1: shutdown
CPU2: shutdown
CPU3: shutdown
checkpoint cpus_offline_before_mmu_switch
```

The final checkpoint occurs before a two-second delay, interrupt masking, and
`soft_restart`. It establishes successful CPU offlining inside the actual loader.
The MMU transition, shim entry, decompression, and new kernel startup still need
an independent observation channel. The full local capture is stored at
`private/handoff-2026-11-28/handoff-live.log`.

Both earlier USB trials lacked `DONE.TXT` after recovery. The second image used
the live device tree's three RAM regions and board arguments, with `rdinit=/init`
and the factory filesystem mount arguments removed. Each image and loader was
read back from TV temporary storage before testing.

## Available logging paths

The TV is connected through Wi-Fi. Its Ethernet interface reports no carrier.
The MediaTek Ethernet source has a netpoll callback, but the current kernels
have netconsole disabled. Network logging would require a compatible rebuilt
kernel and a working wired link. It begins after network initialization.

The framebuffer reports 1280 by 720 pixels, 32 bits per pixel, a 5120-byte stride,
and a 130854912-byte allocation at 0x471f5000. This is a vendor graphics pool.
The metadata does not identify the active displayed surface. A simple framebuffer
console would need that surface's address and format established first.

The custom kernel configuration disables DEBUG_LL and PSTORE. Early serial
logging and RAM logging require a kernel rebuild. Earlier board research
identifies RX/TX/GND pads on donor boards, with the installed board's routing and
signal voltage still unverified.

## RAM retention and automatic recovery

The first `systemctl reboot` attempt did not recover and required a power cycle.
That experiment was inconclusive. Subsequent experiments used newly allocated
buffers and verified every byte before and after each reset:

- The TV's native reboot endpoint preserved all eight 64 KiB allocations.
- The factory immediate watchdog reset preserved all eight allocations.
- A five-second watchdog reset while `stop_machine` held all CPUs also preserved
  all eight allocations and restored SSH automatically.

Each allocation contained a unique 32-byte pattern repeated 2048 times. All 2048
chunks matched in every block for each successful test. The allocation module
remained loaded until reset. The readback utility maps only the specified test
allocation through `/dev/mem` with read-only access. Evidence is in
`private/handoff-2026-11-28/ram-retention-native.json`,
`ram-retention-watchdog-immediate.json`, and
`ram-retention-watchdog-paused.json`.

The factory driver's watchdog counter uses `0x7fffffff - 0x01b00000 * seconds`.
The stock driver normally refreshes it, so an expiry test must prevent that feeder
from running. The handoff loader arms it after CPU offlining and interrupt masking.
The selected delay is 45 seconds. This behavior is specific to the verified TV.

## Early RAM logging image

`kernel-build/owner_bootlog.c` reserves an allocated 64 KiB region selected by the
`ownerlog=` kernel argument. It registers a console immediately after
`setup_arch`, replays the printk buffer, and flushes subsequent text to RAM.
The buffer has a four-word header and a circular text payload:

- `SHM1`, stage 1: the loader's MMU-off shim executed.
- `OLOG`, stage 2: the kernel registered its early RAM console.
- Header words 3 and 4: next write offset and number of wraps.

The image retains the live board's memory map and USB arguments, a minimal
initramfs, and no eMMC driver. `initcall_debug` records entry and return of init
functions. The first combined trial used image SHA-256
`5977cf73ab7654a376c71a683cbd0a99928f83796e095ee14dd4ec2310d45b3d`
and allocation `0x1ac90000`. The dry run, image readback, RAM baseline, and
recorder self-test passed. The watchdog restored the factory kernel and SSH;
readback completed about 91 seconds after launch. The buffer had no recognized
header or retained pattern. This does not establish whether the shim or owner
kernel executed. Several other allocated low-memory blocks also changed.
Evidence is in `private/handoff-2026-11-28/bootlog-attempt1.json`.

The second trial used a stock high-memory allocation at
`0x24f00000`, mapped linearly in the owner kernel using `vmalloc=384M`.
The decompressor now writes to that allocated buffer through
`kernel-build/owner_decompress_log.h`, replacing its unbounded serial-output
waits. Stage 10 means decompression began; stage 11 means it completed.
Whether serial polling caused the earlier failure remains unproven.
A custom-kernel text capture has not yet been obtained.

## Isolating the reset transition

The second kernel trial also returned without a recognizable RAM header. All
eight allocated blocks had changed by the later comparison. Its image hash was
`4504ebf727845995e748e8cc524c1db14924a3fae57f6f13836351eb8f2e4218`.
These overwritten buffers cannot establish how far that kernel ran.

A separate control image contains only an ARM watchdog-reset program, padded to
the same allocation size as the kernel. It does not start Linux. Its instruction
flow was emulated, and its only hardware writes were verified against the factory
watchdog registers. The loader still supplies the MMU-off `SHM1` marker.

- First reset control: all 65536 bytes of the pre-seeded allocation at
  `0x1fef0000` survived unchanged. No `SHM1` marker appeared.
- Second reset control: an instrumented loader recovered `LDR1`, stage 103,
  from `0x1f630000`. This checkpoint is after interrupt masking and watchdog
  setup, immediately before the reset-function call. The MMU-off marker was
  again absent. Explicit cache maintenance for generated code was included.

This narrows the failure to the reset transition for these control trials. It
is not evidence that the decompressor or Linux initialization ran. Captures are
`reset-control-attempt.json` and `loader-stage-control-attempt.json` in the
private experiment directory. The actual factory reset instructions and identity
page-table descriptors were read and checked: the target reset routine disables
the MMU and branches to its argument; the expected identity mapping is present.

The experimental `trace_reset=1` path mirrors the factory reset steps. It
copies the module, stack, and log-page mappings into the reset page table so
those addresses remain accessible during tracing. The dry run resolves symbols
and checks pointers without changing the reset page table.

Further reset-only trials recovered `LDR1`, stage 114. The recorded SCTLR was
`0x10c52839`: the MMU remained enabled while instruction and data caches were
disabled. Neither the instruction snapshot after the logging call nor the
physical entry marker appeared. This establishes that the logger wrote stage
114, **not that its barrier completed or that it returned**.

`trace_reset=2` adds an identity-mapped assembly stub that writes `TRN1` stage
200 before disabling the MMU and stage 201 after it. That marker was not
recovered. Copying the kernel text's Normal-memory mapping attributes to these
identity mappings did not change the result. Temporary prefetch/data-abort
callbacks and a die notifier also produced no fault record; their silence does
not exclude an exception because the exception machinery may itself fail in
this state.

Additional checks and controls:

- Explicit generated-code coherency and data-cache clean operations did not
  advance the stock reset path beyond `LDR1`, stage 103.
- Immediate cached and `O_SYNC` readbacks matched. Earlier readbacks taken
  minutes apart differed because the factory kernel had reused the unreserved
  allocation; that observation does not demonstrate a cache-reader defect.
- The factory reset, cache-maintenance, and cache-disable instructions were
  read from this TV and disassembled. The cache-disable routine is a leaf
  function and clears the expected SCTLR bits.
- Calls to the C logger between the first cache flush and cache shutdown were
  removed. Stage 114 was still recovered, without its subsequent snapshot.
- All these reset-only trials restored the factory kernel and pinned SSH
  connection automatically. Recovery time includes normal startup and Wi-Fi;
  it does not by itself measure watchdog expiry.

Evidence includes `traced-reset-attempt.json`, `mmu-stub-attempt.json`,
`normal-memory-attempt.json`, `abort-recorder-attempt.json`,
`cache-transition-attempt.json`, and `stock-reset-clean-attempt.json`, with
corresponding buffer records and captures in the private experiment directory.

The next control, `trace_reset=3`, replaces the C tail after checkpoint 111 with
assembly. It preserves the verified factory flush/disable/flush sequence,
writes stages 115 and 116 around a barrier, and branches directly to the
identity-mapped stub. Its instruction flow, argument handling, clobbered caller
registers, marker writes, and branch target passed emulation; real cache and
MMU behavior require the hardware result.

At that point no custom-kernel console text had been recovered. No flash/eMMC, bootloader,
or fuse writes were performed. While the owner is away, a failure to recover
automatically is a stop condition for further live tests.

## Confirmed MMU-off entry

The first assembly-tail trial retained stage 111. Another selected buffer was
reused before readback, making that trial inconclusive. The allocation pool was
expanded from eight to 32 allocator-owned 64 KiB blocks (2 MiB total), and
selection now requires either the higher range used by earlier retention trials
or the 8–16 MiB range. Recovery reads now transfer and execute the read-only
reader in one SSH call to reduce delay. These measures improve the chance of
retention but do not reserve the allocation across a factory reboot.

The next assembly trace retained stage 122: execution immediately after
`cpu_v7_proc_fin`, before a barrier and the second full cache flush. Its SCTLR
field was still the earlier stage-111 snapshot; do not interpret it as a
post-disable read. The retained header also confirms the expected cache and
finish function addresses. Evidence: `asm-markers-retained-attempt.json`.

`trace_reset=4` keeps the first full cache flush and cache-disable routine, but
omits the second full cache flush. Marker writes made after the first flush and
before cache shutdown are explicitly cleaned. The verified finish routine is a
leaf and does not write to the stack. The final transition is assembly with no
C logger call or C return. Both assembly variants passed instruction-flow and
register-clobber emulation; this does not emulate the hardware caches.

The mode-4 reset control recovered `SHM1`, stage 1, at `0x00c00000`; cached and
`O_SYNC` readbacks were identical. Thus the identity stub cleared the MMU and
branched to the shim. This is the first direct observation of that entry.
The result supports investigating the second flush/transition sequence; it does
not by itself isolate every cache effect or establish that Linux runs.

Evidence: `single-flush-success-attempt.json`, `single-flush-success-buffer.json`,
`single-flush-success-image.json`, `single-flush-success-handoff.log`, and
`single-flush-success.ram`. The exact working source and module are archived as
`owner_handoff-single-flush-working.c` and
`owner_handoff-single-flush-working.ko` in the private directory.

A kernel trial now uses this exact module and a freshly rebuilt decompressor for
held allocation `0x21070000`. Image SHA-256:
`3f53d1bac8d066fa365839d785f2b9e8a0c5fc808b610bdfba63772ab2317383`.
Per-boot kernel images now live under private experiment storage; assembly checks
the raw kernel hash, allocation nonce, physical address, and boot ID against the
decompressor build record before constructing the manifest.

## First decompressor log and staging-map correction

The mode-4 kernel trial recovered `OLOG`, stage 10, with 22 text bytes:

```
Uncompressing Linux...
```

Cached and `O_SYNC` reads matched. The factory boot ID changed and owner SSH
returned automatically. This confirms entry into `decompress_kernel` in the
owner-built image. It does not establish completed decompression, Linux
initialization, userspace, or a working display. The archived capture is
`kernel-single-flush.log`, with `kernel-single-flush-attempt.json` and the
corresponding manifest and RAM dump.

Inspection of the exact decompressor source and ELF found a concrete mapping
gap. `__setup_mmu` normally maps the first 256 MiB as Normal RAM, then maps only
two additional 1 MiB sections around its own execution address. The handoff
stages the image above 256 MiB in a 4 MiB-aligned allocation. The compressed
payload extends from offset `0x3801` through `0x339125`; its tail and decompressor
heap therefore extend beyond that two-section window. The remaining descriptors
have Strongly-ordered/XN attributes. Unaligned accesses to such memory can fault
or have unpredictable behavior under ARMv7; this is a plausible explanation for
the observed decompression stop, not yet an observed abort. See the
[ARMv7-A/R architecture reference, alignment restrictions](https://documentation-service.arm.com/static/5f8dc043f86e16515cdbbc92).

`kernel-build/decompress-staging-4mb.patch` expands that additional mapping to
four sections for this diagnostic image and allocation. The compiled mapping
routine was emulated at three observed staging bases. All 4096 descriptors and
the preserved caller register checked correctly; only the intended extra two
sections change. The linked image plus 256 KiB of workspace fits in 4 MiB.
The exact cache, alignment, and bus behavior still require hardware validation.

The corrected trial uses allocation `0x211a0000`, the same working handoff
module, and image SHA-256
`0aa300ca22ac1f6de06d7d4335b9b889572366798892b8555b40e88a927c3a09`.
The corrected trial recovered `OLOG`, stage 11, containing:

```
Uncompressing Linux... done, booting the kernel.
```

Cached and `O_SYNC` reads were identical. Owner SSH returned under a new factory
boot ID automatically. The mapping fix therefore advanced the observed execution
from decompression start to decompression completion. It does not yet establish
entry into the uncompressed kernel. Evidence is in `kernel-map-4mb.log`,
`kernel-map-4mb-attempt.json`, and their matching buffer/manifest/RAM artifacts.

A further diagnostic adds `owner_decompress_trace.h` and
`decompress-exit-trace.patch`. Assembly stages are 20 after the C decompressor
returns, 21 after its cache flush, 25 after the cache-off routine clears M/C,
26 after that routine's additional flush, 22 after cache-off returns, and 23
immediately before the branch to the uncompressed kernel. Each macro changes
only r0/r3 and the stage word; all six compiled instances passed emulation for
boot-argument preservation and selected-buffer writes, with cache effects
excluded from the simulation. The new address define in `head.S` must be rebuilt
alongside the one in `misc.c` for every allocated buffer.

This exit-trace image has SHA-256
`9abd38901f4994e7a4de52e9a04ea7b049a95673994a77e8225e06ea6299822c`
and uses allocation `0x22190000`. It recovered stage 23 with both read methods
matching and the factory kernel returning automatically. Stages 21/22/23 were
therefore reached: both decompressor cache operations returned, and execution
reached the final branch into the uncompressed kernel. This rules out a stall
inside those decompressor cache routines for this trial. It does not establish
that the branch target executed.

Evidence is archived as `kernel-exit-trace-attempt.json` and matching
buffer/image/handoff/RAM/log files. The next image instruments the uncompressed
Linux entry and early C startup. This requires rebuilding the kernel payload,
not merely relinking the decompressor. The rebuild is in progress in the `mg`
VM, with host log `build-kernel-entry.log`.

## Uncompressed kernel entry tracing

The full kernel rebuild succeeded. The new protocol is diagnostic-only: the
decompressor preserves standard r0/r1/r2 boot arguments, passes the held log
address in r3, and supplies `OWNR` in r12. The kernel accepts this only when the
tag and aligned physical-address bounds match. It saves the address in a data
variable that survives BSS clearing and adds one normal linear section mapping
for that RAM. Assembly checkpoints are:

- 30: uncompressed ARM entry;
- 31: processor lookup returned;
- 32: boot-parameter validation returned;
- 33: initial page tables built;
- 34: CPU setup returned, before enabling the MMU;
- 35: virtual kernel entry after MMU enable;
- 40: early `start_kernel`;
- 41: `setup_arch` returned, before the RAM console registration.

The exact compiled entry path passed emulation with tracing enabled and disabled,
including processor lookup, boot-argument preservation, the log mapping, and
survival of the saved pointer across BSS clearing. CPU setup/fixup routines and
cache/MMU effects were stubbed: this validates instrumentation, not a hardware
boot. The decompressor-to-kernel register extension was separately checked.

A fresh live `/proc/cpuinfo` read identified implementer `0x41`, part `0xd03`,
variant 0, revision 2: **Cortex-A53 executing the 32-bit kernel**, not Cortex-A17.
The check now uses MIDR `0x410fd032` and selects the kernel's existing
`__v7_ca53mp_proc_info` / `__v7_ca53mp_setup` path. This supersedes earlier CPU
assumptions used when choosing a generic ARMv7 utility compiler target. Arm's
[processor reference identifies part 0xD03 as Cortex-A53](https://documentation-service.arm.com/static/6040c321ee937942ba301626).

The first Unicorn run using that MIDR stopped on the A53-specific setup
instruction because the simulation had only stubbed the generic setup entry.
Stubbing the correctly selected A53 setup function made the instrumentation
check pass; this emulator limitation is not evidence of a hardware instruction
fault.

The live image uses allocation `0x22180000`, the same validated handoff module,
and SHA-256
`b8e7db2739b1b5f2af185839f4c989fd3791ab4a73015e8dbb801e955ddeba62`.
This trial again recovered stage 23, with no kernel-entry stage 30. The factory
kernel and SSH recovered automatically and both RAM reads agreed. The absence
of stage 30 leaves the final branch, its instruction visibility, and the first
entry operations unconfirmed; it does not justify blaming later CPU setup.
Evidence is archived as `kernel-entry-first-attempt.json` and matching artifacts.

The actual LZO payload was decompressed offline and matched the rebuilt raw
kernel Image SHA-256
`b6688be85b19072f743646492b2615ff9c359df04c6a6e641e384caa1e3ce905`.
A final-entry snapshot now records r4 (branch target), r1/r2 (boot arguments),
SCTLR, TTBR0, TTBCR, SP/LR, and the first 64 decompressed bytes at physical
`0x8000`. The snapshot has a `DMP1` tag at log offset 252; registers begin at
256, code at 288, and the r3/r12 extension at 352. Stage 28 marks preparation of
that extension. The compiled routine passed bounds and register tests before
launch; CPU/cache behavior is not emulated.

Snapshot image SHA-256:
`b2fe568f901cfc79c18b6dd19daded9f33e95faa4cad8d235da18dbb1a13887e`,
using held allocation `0x201a0000`. The capture completed and recovered stage 28.
The target was `0x8000`, SCTLR was `0x00c57830` (M/C clear), TTBR0 was `0x4000`,
and TTBCR was zero. The tagged r3/r12 extension was correct. However, all 64
entry bytes matched the **stock** kernel, including its branch to the stock
`__hyp_stub_install` at physical `0x179a0`. They did not match the rebuilt Image.
Evidence is archived under `entry-snapshot-*` in the private experiment folder.

## Decompressed output investigation

The actual packaged LZO payload, the VM's `piggy.lzo`, and `.piggydata` extracted
from the object all had SHA-256
`1b660488e32f14e8a3e5d0a61663f6df35bd54230a3f49f41d36fc6dd120163a`.
Offline extraction reproduced the new 6,059,008-byte Image exactly. Executing
the final ARM `do_decompress` machine code in Unicorn also returned zero and
reproduced that entire Image, SHA-256
`b6688be85b19072f743646492b2615ff9c359df04c6a6e641e384caa1e3ce905`.
This rules out a stale packaged payload and tests the compiled decoder, but
does not emulate the TV's MMU, memory controller, or caches.

An output-clean diagnostic records an `OUT1` tag at offset 508, output address
and size at 512/516, and 64-byte prefixes before and after an explicit
clean/invalidate-by-MVA pass at offsets 528 and 592. It cleans every 32-byte step
of the bounded output range to PoC, then executes `dsb sy`. CLIDR, ID_MMFR1,
CTR, and SCTLR are captured at offsets 660, 664, 668, and 672.

This trial used buffer `0x26310000` and image SHA-256
`1c9cb66caf74ab99ada31f5412e52497ede4f76ccfd492571a0adc52304bb9cf`.
It recovered stage 28 and the complete decompressor text. Both the pre-clean
and post-clean prefixes, as well as the final MMU-off prefix, still matched the
stock kernel. The explicit output flush therefore did not fix the mismatch.
SCTLR during the C snapshot was `0x00c5783d`; the recorded output start and size
were correct. Cached and uncached readbacks agreed, and factory SSH returned
automatically. Evidence: `output-clean-*`.

The input diagnostic records live input pointer/length/checksum, the actual
output pointer, a 128-byte input prefix, TTBR0, its first section descriptor,
and a privileged-read translation result for the output address. These are
read-only observations apart from writing the held log allocation. The output
checksum is also recorded. This distinguishes an unexpected runtime payload or
pointer from memory behavior; memory protection is only a hypothesis at this
point.

That trial recovered stage 28 and the full decompressor text. Runtime input was
`0x18803b42`, length `0x335985`; its complete FNV-1a checksum was `0x5488ee9c`,
matching the packaged payload. The entire 128-byte prefix also matched. The
output pointer was `0x8000`, TTBR0 was `0x4000`, its first descriptor was `0xc0e`,
and the translation result was `0x827c` (successful translation to the `0x8000`
physical page). The output checksum was `0x4a7e32c7`, versus expected
`0xaf4f9f51`. Evidence: `input-snapshot-*`; image SHA-256
`d8f5bbbc25330c0a2a7db8008e7be844812bc88afc9fc47fc78102e487d33bbb`.
The factory kernel returned with all four CPUs online.

A further bounded diagnostic tests and restores one word at each end of the
decompressed output and one word in the held log as a control. It runs only after
CPU shutdown, interrupt masking, and watchdog arming; the old kernel has already
been abandoned. Before-write, after-write, after-clean, and restored values are
recorded. Per-64-KiB output checksums locate which regions differ. A mismatch
guard now halts with a retained error message and lets the watchdog recover,
instead of branching into an output image that failed verification.

The write probe recovered stage 15 and the explicit output-verification error.
At `0x8000`, original word `0xeb003e66` became test value `0x4e5a02a5` in the
immediate read, but reverted to `0xeb003e66` after clean/invalidate to PoC. The
same operation at output tail `0x5cf3fc` and in the held log retained the test
value after cleaning, then restored the original successfully. The first 89
64-KiB output blocks (`0x8000..0x597fff`) differed; the final four blocks
(`0x598000..0x5cf3ff`) matched the expected Image. The coarse block comparison
does not identify an exact protection boundary. This is direct evidence of
region-dependent write persistence, consistent with protection of the old
kernel code; its hardware mechanism has not been identified or changed.

Evidence: `write-probe-*`, image SHA-256
`73b83bacd2f511dc82da5f86445cee8eb87394bb066b32ac61860daa38282091`.
The factory kernel returned automatically with boot ID
`1e8e3f37-d4c4-4669-a373-8e5a3d2dc581`.

An output-only control now decompresses the same payload at `0x01008000`, in
known System RAM beyond the stock kernel. It verifies the output and deliberately
waits for the watchdog, without attempting to execute this zero-base kernel at
the new address. The staged image and held log do not overlap this output range.
The first allocation attempt had no buffer in the preferred retention ranges,
so no handoff occurred. The allocation module was unloaded, caches reclaimed,
and a newly verified held allocation at `0x1fbc0000` was obtained before retrying.

The alternate-output control recovered the message
`Alternate RAM output verified; waiting for watchdog.` Its whole-image checksum
was `0xaf4f9f51`, and all 93 per-block checksums matched. The first 64 bytes
matched the new kernel entry. Direct write/clean/restore tests at `0x01008000`
and `0x015cf3fc` also succeeded. The last retained stage was 15, rather than the
intended later stage 16; the message confirms the successful verification branch,
but not completion of the subsequent logger flush. The factory kernel recovered
with boot ID `cc49b9a5-4505-4ad7-bdf0-9ae29571b7be`.

Evidence: `alternate-output-*`, image SHA-256
`973f2e782b0fa7c68af1dc43cf83f07bee9ec356b962e7ae0788202db33ad9c9`.

## Kernel relocation to separate RAM

The next build sets fixed `CONFIG_PHYS_OFFSET=0x01000000` and
`zreladdr=0x01008000`. The initial page table moves to `0x01004000`. Entry tracing
now includes `PLAT_PHYS_OFFSET` in physical symbol references and subtracts it
when constructing the log's linear mapping. The console rejects a log below
`PHYS_OFFSET`. Runtime physical/virtual patching remains disabled; this is a
specific diagnostic build for the established RAM range.

The watchdog source check found no enabled watchdog feeder driver in this
configuration. Board code touches the watchdog for reset and suspend; no suspend
is requested by the diagnostic. MMC remains disabled. The output checksum guard
must be regenerated from the completed relocated Image before staging.

The relocated build completed successfully. Its 6,059,008-byte raw Image has
SHA-256 `a516eaf118a5f126ecfd9147e41064936aaad51eefb87e4d3ebe304600f144ac`
and FNV-1a `0x2d429a5f`; the output guard was rebound to those bytes. Compiled
entry tracing and page-table creation passed with instrumentation enabled and
disabled. CPU/cache operations remain outside the emulator's scope. One new
assertion initially expected r8 to retain the physical base, but the actual
entry source deliberately assigns TTBR1's page-table address to r8 before CPU
setup; the check now verifies `0x01004000` at that point.

The final-entry snapshot check found a real diagnostic defect: its copy still
read fixed `0x8000` instead of the recorded branch target. It now copies from r4.
The corrected compiled snapshot passed register and write-bounds checks. All
4096 decompressor page-table descriptors passed at three staging bases, and
the exact ARM decoder reproduced the relocated Image byte-for-byte offline.

The hardware trial uses fresh held allocation `0x21600000`, a per-boot bound
image with SHA-256
`7590a2fa0235b5de8b0764dc30c1b1ae5aa7350d9449179a52dbbb9d45a959a4`,
and `maxcpus=1` for initial startup. The hardware result recovered **OLOG stage 2**
with 54,215 bytes, zero wraps, and identical cached/uncached reads. The log begins
with `Booting Linux on physical CPU 0x0` and the owner VM's kernel build identity.
It confirms the new memory offset, active RAM console, interrupts, scheduler,
initcalls, USB host initialization, and the initial RAM filesystem population.

## First Linux crash and minimal follow-up

At approximately 0.648 seconds, `trusty_virtio_start` returned `-31`, and the
driver reported failure `-19`. Its removal path then dereferenced NULL at
virtual `0x14c`: PC `_del_vqs+0x14`, called by `tipc_virtio_remove`, reached from
`trusty_virtio_probe` cleanup. The kernel explicitly stopped with interrupts
disabled. The automatic watchdog returned stock boot ID
`3f6a52ea-c2fe-4714-9724-04851e6f2cd3` about 98 seconds after launch.
Evidence: `relocated-kernel-*`; the full text is `relocated-kernel-log`.

The same log exposed stale `/chosen/linux,initrd-start` and `linux,initrd-end`
properties, pointing at physical `0x02000000..0x02800000`. The internal archive
was accepted; unpacking that inherited external region produced `junk in
compressed archive`. The embedded CPIO independently parsed correctly with
both a header walker and `bsdtar`, including its ARM `/init` and trailer.

The follow-up retains the exact relocated Image and removes both external
initrd properties from the appended DTB. Its command line uses the kernel's
existing, source-verified `initcall_blacklist=` support to leave
`trusty_driver_init`, `trusty_fiq_driver_init`, `tipc_init`,
`trusty_irq_driver_init`, and `trusty_virtio_driver_init` unloaded. This is a
minimal Linux/USB diagnostic; secure-world messaging and TV playback are not
validated by it. The complete command line is checked to fit below 1024 bytes.

## Confirmed owner kernel and PID 1 on the TV

The minimal follow-up succeeded. Its image SHA-256 is
`ac4b6ff5d49985c55b7f49bf318ed0699cb7b988aeaf81c81703522f88f762f1`,
with fresh held log `0x1fbc0000`. The raw kernel Image is unchanged from the
relocated trial. All five named initcalls were explicitly reported blacklisted.
There was no external-initramfs unpacking error or kernel Oops in the retained
log. Initialization completed, unused init memory was freed, and the actual
USB mass-storage device and FAT partition were enumerated.

After automatic recovery, the inserted USB volume still had the expected
`MG186.ID` and contained this 76-byte `DONE.TXT`:

```
MG186 early userspace complete
PID=1
trial=<USB_TRIAL_ID>
```

The marker was absent in the earlier recorded USB check. This result combines
the owner VM's kernel identity in the console log, successful kernel startup,
the unchanged diagnostic `/init` embedded in that Image, and the matching USB
completion record. The marker alone is not a kernel-identity check. Its FAT
timestamp reflects the TV's unset diagnostic clock and is not a wall-clock
measurement of the experiment.

The last factory boot ID is `fd12e582-7505-43ce-8430-e4335ea6f622`; pinned SSH
worked and `/sys/devices/system/cpu/online` read `0-3`. Recovery/readback completed
about 93 seconds after launch. The log has OLOG stage 2, 54,378 text bytes, no
wraps, and matching cached/uncached reads. Evidence is archived as:

- `private/handoff-2026-11-28/minimal-success-boot.log` — complete Linux text;
- `minimal-success-attempt.json`, `minimal-success-image.json`,
  `minimal-success-buffer.json`, and `minimal-success-binding.json` — provenance;
- `minimal-success-ram` and `minimal-success-uncached.ram` — independent reads;
- `usb-result-minimal.txt` — returned factory identity and USB marker;
- `minimal-success-proof.json` — combined hashes and observations.

The remaining functional work is display/input integration and a usable TV
runtime. This diagnostic runs one CPU, leaves Trusty unloaded, and has no MMC
driver. It has not installed a persistent firmware image or established an
independent cold boot.

### Continuing from the successful build

The active Lima tree is configured for the relocated **owner** kernel. Keep the
known-good **stock-kernel loader** module
`private/handoff-2026-11-28/owner_handoff-bootlog-final.ko`, SHA-256
`fc6609ee1a29c4b8ccdac778506dc3c92a4ad26709041a9f6f76eb1b9b414b1a`.
Do not rebuild that loader against the current relocated config: its physical
address translation must match the running stock kernel's zero physical base.

The private helpers capture the current procedure: `allocate-bootlog.py`,
`rebind-relocated-kernel.py`, `stage-bootlog.py`, then `capture-bootlog.py`. Binding
regenerates the decompressor's log address and output checksum, appends the
corrected DTB, and records a per-boot manifest. A fresh held allocation and nonce
are mandatory after every reset; archived images contain an expired log binding
and are evidence, not reusable stand-alone boot images. If no preferred buffer
is available, unload only `ram_probe`, reclaim caches, and allocate again before
building or staging. Do not run multiple capture processes concurrently.

`check-kernel-relocated.py 0x01000000 kernel-relocated`,
`check-relocated-decompress-mapping.py 0x01000000`,
`check-relocated-entry-snapshot.py 0x01000000 kernel-relocated`, and
`check-lzo-payload.py kernel-relocated` exercise the compiled instrumentation and
payload using the existing `driver-analysis-env` Python. These checks do not
replace hardware validation. While the owner is away, failure of automatic
recovery remains a stop condition for further live tests.
