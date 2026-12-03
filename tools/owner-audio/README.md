# MG186 audio inspection tools

The latest overall state is in the [handoff](../../docs/owner-kernel-handoff.md)
and [tutorial](../../docs/owner-firmware-tutorial.md). Sections below retain
their named checkpoints; a prior Image/count is not the latest build.

The [checked mailbox integration](../../docs/mg186-checked-audio-mailbox.md)
migrates PCM submission to fallible read/write/barrier callbacks. Partial payload
and uncertain trigger failures latch distinct faults and cannot advance or
automatically resend a bank. The legacy mailbox API remains separate. Host tests
and actual kernel-object ARM runs pass; hardware callbacks remain modeled.

The [fixed metadata reader](../../docs/mg186-audio-metadata-capture.md) adds
`audio_metadata_profile.c/.h`, `audio_metadata_capture.c/.h` and a pinned-input
profile generator. It acquires a real stock module reference, verifies selected
compatibility evidence and copies fixed metadata ranges without following their
values. Its actual objects pass 47 instruction cases plus four focused alias
checks. The separate
[diagnostic wrapper and offline decoder](AUDIO-METADATA-DIAGNOSTIC.md) add
one-observation orchestration and strict receipt parsing; package checks and
13 joined instruction cases pass with kernel services modeled. No TV result is
supplied.
The [feeder-retirement review](../../docs/mg186-audio-feeder-retirement.md)
documents a separate static prerequisite for eventual takeover.

The [fixed retained-memory checkpoint](../../docs/mg186-retained-audio-memory.md)
adds `retain_dtb.py` and a separate `owner_aproc_retained_ram_*` API through
`kernel/install_ram.py --retained`. It records raw allocation size separately
from page-cover reservation, freezes boot identity and excludes cold staging.
No current stock allocation, producer lease or playback is supplied by this API.
The cold dynamic profile remains unchanged.

The [mixer reset and first-bank checks](../../docs/mg186-mixer-reset-and-first-bank.md)
execute seven reset/helper/IRQ cases and four consumer cases from an owner-supplied
exact prepared payload. They establish the 73,728-byte reset extent and conditional
bank order 1 → 2 → 0, with scheduling/cache limitations stated explicitly.
The public scripts contain no vendor firmware and make no TV connection.
They are evidence tools, not startup or warm-attachment implementations.

The latest [terminal-resident checkpoint](../../docs/mg186-terminal-resident.md)
adds a separately linked APROC program, strict two-piece packager and public
instruction checker. It owns its stack, publishes a terminal result and parks;
30 instruction cases pass with modeled hardware. See
[`resident/README.md`](resident/README.md) for builds and the exact ABI.
Initial installation, physical staging/visibility and the combined host
transaction remain unimplemented. No speaker output is established.

The preceding [host-reader and bounded lane-request checkpoint](../../docs/mg186-owner-read-host-and-stop.md)
adds `aproc_read.c/.h`, `aproc_lane_stop.c/.h` and their independent public
tests. The host reader is linked into the 23-component kernel. The lane core
is now linked into the separate terminal resident. Neither supplies a
physical read/stop backend; see the exact contracts and tests below.

The [owner read-protocol checkpoint](../../docs/mg186-owner-read-protocol.md)
adds a 64-byte owner callback and an offline, pinned-input patcher. It replaces
the factory timed four-word read with a one-word reply carrying a committed
request ID. It retains the factory mailbox helper, has no default boot
integration and requires a matching owner host. The linked document separates
reply publication, request admission, complete ownership and physical bus
visibility; the generated payload is not a deployable image.

[`check_aproc_cpu_map.py`](check_aproc_cpu_map.py) now provides a public
22-case instruction check of the pinned firmware's CPU address setup. Supply
your own exact prepared payload; none is bundled. It requires Python 3 and
Unicorn, records modeled CP15 effects, rejects unsupported inputs/optimized
execution and creates a new JSON proof without overwriting one. Eight CLI
rejection/preservation tests in [`test_aproc_cpu_map.py`](test_aproc_cpu_map.py)
need no firmware. See the [commands and scope](../../docs/mg186-aproc-stop-protocol.md#what-this-enables-next).

`inspect.c` opens ALSA **control** devices read-only and enumerates card and PCM
metadata. It never opens a PCM playback/capture device or compressed stream,
changes mixer controls, or invokes hardware playback. For a static ARM32 binary:

```sh
zig cc -target arm-linux-musleabi -mcpu=cortex_a17 -Os -static \
  -Wall -Wextra inspect.c -o audio-inspect
```

`abi_layout.c` is an offline layout collector. Compile it as a module object
against the exact configured owner kernel, then read the `owner_audio_abi`
symbol from the ELF object. Each record is a 64-byte name and an ARM32 unsigned
value. Do not load this object as a driver: it only records offsets and sizes.
The private evidence pairs these fields with the exact factory module's ARM
instructions and executes its PCM callbacks with controlled backend calls.

The audio module uses legacy `.devinit.text` and `.devexit.text` sections. The
[module veneer tool](../owner-modules/README.md) supports these sections while
preserving their metadata. The modified copy is intended for the owner kernel
and still requires real audio-engine providers. Registration or emulator tests
do not establish audible playback.

See [audio progress and evidence](../../docs/mg186-owner-audio-progress.md).

`mix_transport.c` implements bounded stereo S16_LE staging into the MG186's
three-bank, two-plane PCM layout. Samples occupy the high 16 bits of each
little-endian 32-bit output word. A request contains at most 768 stereo frames
and can span two banks, including bank 2 wrapping to bank 0. The returned plan
identifies each modified range and the next write position.

This is a CPU-memory component. The caller must own the destination banks; it
does not map device memory, check consumer progress, flush caches, issue DSP
commands, initialize hardware or make playback work by itself. It must not be
pointed at live DSP memory until those responsibilities are implemented.

Run the portable tests with address and undefined-behavior sanitizers:

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror mix_transport.c test_mix_transport.c -o /tmp/test-mix
/tmp/test-mix
```

The same test program can be compiled using the ARM32 Zig invocation above and
run with `qemu-arm`. It covers all 65,536 sample values, every bank/frame starting
position, wraparound, untouched surrounding bytes, rejected requests and
unaligned PCM buffers. Assertions stay enabled even when the compiler defines
`NDEBUG`. Build kernel objects with `-mlong-calls`, as required by the owner
kernel's module-to-text distance.

The private `audio-engine-2026-11-28/check-pcm-transfer.py` comparison additionally
executes both the kernel-built owner object and the exact relocated factory ARM
routine. Hardware operations are intercepted only in that emulator; no mock
audio providers are installed on the TV.

`aproc_mailbox.c` implements the known mixer-bank command with an explicit IO
callback contract. It checks busy status before posting, bounds the number of
polls, allows cancellation and returns without writing when the mailbox stays
busy. It requires exclusive mailbox ownership and ordered IO from its caller.
There is deliberately no live device backend here; queuing a command is not
proof that the DSP accepted it or that a bank is ready to be consumed.

The standalone offline test builds with the same sanitizer flags:

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_mailbox.c test_aproc_mailbox.c -o /tmp/test-mailbox
/tmp/test-mailbox
```

The private `audio-mailbox-2026-11-28/check-mailbox.py` executes the factory and
kernel-built owner senders against an emulated register window. This verifies
normal payload/order agreement and the intentional timeout behavior change;
the factory path still writes after its busy timeout, while the owner path
returns an error without writing.

`pcm_flow.c` integrates the staging and mailbox components with fresh
consumer-position reads and PCM cache-sync callbacks. It writes only banks
different from the reported consumer position, submits complete banks after
both channels are synchronized, and preserves pending data across busy,
cancellation and IO failures. Every return includes `accepted_bytes`; callers
must advance their input by that amount even when the status requests a retry.
A zero-byte call retries a full pending bank without padding a partial one.
After a failed mailbox write attempt, the new checked path instead latches a
mailbox/uncertain-submission fault. Even a zero-byte push then performs no IO;
external recovery is required before the bank can be resubmitted.

The shared read callback must fetch words `0x7f0 + mixer` with appropriate cache
invalidation and ordering. These are the normal factory PCM worker's update
words, not the separate diagnostic bank-query words. The callback must report
failure rather than return a stale or uninitialized value as success.

This component accepts stereo S16_LE at the processor's 48 kHz rate; it does not
resample or implement the factory front end's other advertised formats. Initial
bank ownership must be established by real processor setup. The software init
function neither initializes hardware nor stops queued audio. A protocol fault
requires external stopping/resynchronization before software state is reset.

Run its offline integration model with:

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror pcm_flow.c mix_transport.c aproc_mailbox_checked.c \
  test_pcm_flow.c -o /tmp/test-pcm-flow
/tmp/test-pcm-flow
```

The earlier implementation ran as an ARM32 executable under QEMU. The private
`audio-flow-2026-11-28/check-flow-arm.py` also executes factory consumer
callbacks and that earlier owner kernel-built integrated object in Unicorn.
Those archived results do not cover the new checked-callback ABI. No tool in
this flow provides or installs live hardware callbacks.

`aproc_controls.c` adds observed main-stream gain writes with readback, mixer
disable/readback, stable descriptor validation within a verified DSP reservation,
and decoding of the factory boot notification. These are offline components:
there is no physical IO backend or processor startup implementation. Shared-word
readback is not DSP acknowledgement, stopped DMA or acoustic mute. Gain units
are native integers, not the TV's 0–100 volume scale. Keep an independently
verified physical mute asserted when integrating these controls.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_controls.c test_aproc_controls.c -o /tmp/test-controls
/tmp/test-controls
```

All 185 cases passed on macOS with sanitizers and ARM32 under QEMU; the component
also compiled against the owner Linux 3.18 kernel. Subsequent execution of the
factory and owner ARM code passed 10 gain, 36 descriptor, four disable and 72
boot-notification cases. Executing `DSP_SetMixsndVolume` also confirmed that it
performs no writes in this exact factory module. IO remains simulated.

## DSP image preparation

`aproc_container.c` selects the single `mcd_ms12b_aarm_full.bin` record from the
matching owner-supplied `adspbin` container. It validates the full declared
record chain, rejects truncated records and duplicate targets, and preserves the
output on failure. It permits partition padding outside the declared container.
This validates structure, not provenance or compatibility; verify the exact
archive digest documented in the audio progress notes separately.

`aproc_image.c` reproduces the normal factory loader's 64-byte block permutation.
It requires a nonempty whole-block image and nonoverlapping CPU buffers, accepts
unaligned byte buffers, and rejects invalid lengths/capacity before writing.
The code neither maps hardware nor releases processor reset. The caller must
own the DSP reservation, keep physical output muted and synchronize caches.
Successful preparation does not establish DSP boot completion.

Run the standalone checks with:

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_image.c test_aproc_image.c -o /tmp/test-image
/tmp/test-image
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_container.c test_aproc_container.c -o /tmp/test-container
/tmp/test-container
```

The container test optionally accepts the archived `adsp.bin` path and verifies
the known payload offset and length. No firmware payload belongs in Git.

Validation passed 404 image cases and 524 container cases on both the sanitizer
host and ARM32 QEMU, plus the actual archive. The kernel-built functions also
matched the factory ARM loader in 81 comparisons, including all 578,048 bytes
of the real payload. The combined kernel object selected and prepared that
payload directly from the archive and rejected its truncated form. Evidence is
under `private/audio-image-2026-11-29/`; see the
[current checkpoint](../../docs/owner-kernel-handoff.md) for remaining work.

## DSP memory planning and staging

`aproc_memory.c` derives the factory's seven-entry processor map from a supplied
physical reservation and its matching linear CPU mapping. It checks 32-bit
range arithmetic, page alignment, the image plus the native extra cache line,
the known shared-word area and the buffer anchors. It also resolves individual
shared words and computes bounded 64-byte cache-line spans. These functions
only calculate addresses: the caller must establish ownership and the mapping.

The image begins at reservation offset `0x41000`. Dataport, shared registers
and AQ anchors are at processor offsets `0x491400`, `0x493400` and `0x496400`.
The `0xbe0` shared words are bounded individually. Complete dataport/AQ sizes
and firmware runtime workspace extents remain unverified; keep the whole
verified reservation owned, rather than reserving only the calculated spans.
The modeled 16 MiB test window is not an established owner-kernel reservation.

`aproc_stage.c` connects container selection, memory planning and image
preparation. Its caller supplies an exclusive CPU arena corresponding to the
whole reservation. All validation precedes writing: failure preserves the
arena and result; success changes only the image bytes at `arena + 0x41000`
and the result. The returned cache span includes the native loader's extra
64 bytes, but staging does not modify that padding or synchronize caches.
The archive and all metadata must be separate from the arena and each other.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_memory.c test_aproc_memory.c -o /tmp/test-memory
/tmp/test-memory
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_stage.c aproc_memory.c aproc_container.c \
  aproc_image.c test_aproc_stage.c -o /tmp/test-stage
/tmp/test-stage
```

The stage test optionally takes two paths: the local archived `adsp.bin` and
the independently prepared reference image. It compares the full payload and
checks every byte outside it. Both test programs also run on ARM32 under QEMU.

Validation passed 48,161 memory checks and 10 staging cases on each platform,
plus full archived-payload staging. The kernel-built memory planner matched
the actual factory `vAprocMemInit` across 48 modeled mappings. The combined
kernel-built staging object also produced the exact factory-ARM image, left
the entire surrounding arena unchanged, and rejected eight preflight failures
without writing to it. Evidence is under `private/audio-memory-2026-11-29/`.
None of these checks booted the processor or accessed the TV.

## Bounded boot controller

`aproc_boot.c` sequences board mute, verified processor/DMA hold, preparation,
IRQ capture setup, processor release and notification polling. Each operation
is supplied by an explicit backend contract; no live backend is installed.
Preparation must include image staging, the complete shared boot parameters,
clock/memory configuration and cache synchronization. Holding the processor
also requires quiescing old IRQ work before preparation changes memory.

The controller accepts only a matching, nonzero boot-status notification from
the current attempt. Its epoch checks reject previously tagged events, but
freshness still depends on the backend draining pending IRQs and coupling event
capture to the new release. Reading a mailbox and attaching a new epoch is not
sufficient. The callback contract includes capture of an immediate completion
during release.

Each attempt permits 1–1024 nonblocking event reads and at most one fewer
bounded waits. Callback duration determines wall time; the poll limit cannot
interrupt a hung backend. Cancellation, IO errors and timeout each trigger all
three cleanup actions: mute, hold and disarm. Cleanup failures are returned
separately while retaining the original cause and failing phase in the report.
There is no automatic restart or unmute, and memory stays owned on every path.
Success retains mute and IRQ capture; it means boot notification, not playback
readiness. `owner_aproc_boot_stop` performs explicit cleanup afterward.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_boot.c aproc_controls.c test_aproc_boot.c \
  -o /tmp/test-boot
/tmp/test-boot
```

All 2,148 scenarios passed on the sanitizer host and ARM32 QEMU. The compiled
kernel controller passed 93 additional ARM-emulation cases, including execution
of the real compiled image-staging function inside the modeled prepare backend.
A truncated archive prevented IRQ arming/start and preserved the entire arena.
Hardware callbacks remain simulated. Evidence, including separate execution of
selected factory startup instructions, is in `private/audio-boot-2026-11-29/`.

## Complete CPU preparation and register primitives

`aproc_prepare.c` plans the archived primary-DSP layout, bounds its PTS table
and primary FIFO ranges, stages the image, clears the 3,040 shared words and
writes the eight observed startup values. It validates everything before any
arena write. All other arena bytes, including cache padding, remain unchanged.
The returned plan includes image/shared cache spans, full PTS and FIFO spans,
the info anchor, software mixer queue spans and the primary DRAM bank.

The factory `FBM_GetPoolSize(0x1c)` returns **0x1047c00**, including four 64 KiB
software queues at offsets `0x1007c00..0x1047c00`. This requires at least
**0x1048000 bytes** in a page-aligned reservation. The older 16 MiB test window
remains useful for image staging alone and is rejected by complete preparation.
The primary DSP FIFOs use low-24-bit addresses and must stay in the selected
bank; the CPU software queues are physical spans and may extend into the next
bank. The owner planner supports primary bank selectors 0..0x7f.

`aproc_registers.c` implements the observed control-bit hold/release, DRAM-agent
setup, bank/image binding and IRQ0 snapshot/acknowledgement through ordered IO
callbacks. Offsets refer to the verified register mapping corresponding to
stock physical `0xf0000000`. No mapping or live backend is provided. IO errors
and control-state/readback mismatches stop the operation; a failure may leave
partial effects and requires the boot controller's cleanup. Register readback
does not establish DMA quiescence. The IRQ helper requires real source/freshness
validation and serialization outside the helper.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_prepare.c aproc_memory.c aproc_container.c \
  aproc_image.c test_aproc_prepare.c -o /tmp/test-prepare
/tmp/test-prepare
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_registers.c test_aproc_registers.c -o /tmp/test-registers
/tmp/test-registers
```

The preparation test optionally accepts the local archived container and the
factory-prepared image paths, checking every arena byte. ARM32 QEMU and exact
kernel builds are also exercised. Private evidence includes 32 complete
factory/owner map and boot-word comparisons, real preparation inside the
emulated boot lifecycle, 576 register-write comparisons, 12 IRQ snapshots,
27 IO-failure cases and 15 state/readback guards. No check accessed the TV.

## Board mute primitive

`aproc_mute.c` supplies a mute-only operation for the pinned V505-G9/MG186
profile: amplifier-enable GPIO205 low, codec-mute GPIO211 high. It uses the
existing ordered register-IO contract. The backend must establish board
identity, exclusive pin ownership, the correct mapping and exclusion shared
with every writer of the affected PDWNC and pinmux words.

Each pin's output latch is written and checked before enabling output and
selecting GPIO mode. Every stage is verified before the next. The helper always
attempts both pins independently, then reports per-pin routing, direction,
latch and input-sampler observations. It retains any IO uncertainty even if
later readback looks correct. Repeated requests reassert both pins; there is
no cached-state shortcut, unmute, automatic retry or rollback.

The exact owner kernel's `mtk_gpio_get_value` changes a pin to input before
reading it. `mtk_gpio_status` preserves direction but leaves its pinmux output
untouched. Neither is sufficient by itself to verify mute. The new helper uses
separate, non-mutating register readbacks, including the factory-derived mux
fields. Register success is not proof of electrical or acoustic silence.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_mute.c aproc_boot.c aproc_controls.c \
  test_aproc_mute.c -o /tmp/test-mute
/tmp/test-mute
```

All **169 scenarios** passed on the sanitizer host and ARM32 QEMU, including
every IO failure, incorrect readback, repeated assertion and integration with
the boot controller. The combined kernel object also passed 68 final-register
comparisons against real factory pinmux plus owner-kernel GPIO instructions,
52 IO faults, 14 readback faults and 28 boot-controller cases. The real kernel
GPIO status/getter behaviors were checked 136 times each. Critical sections,
MMIO and pad response were modeled; the TV was not accessed. The combined
object retained the existing 32 factory preparation comparisons and both
full-payload/truncation lifecycle cases. Evidence is under
`private/audio-mute-2026-11-29/`.

## IRQ event state and release transaction

`aproc_events.c` adds eight fixed event slots and an explicit software lifecycle:
`CLOSED -> ARMED -> STARTING -> LIVE`. The backend supplies serialization shared
by its IRQ handler and boot worker. After hardware source/controller draining,
`begin` opens provisional capture immediately before release; `finish` commits
only if release succeeded and no capture fault occurred. Events captured during
STARTING cannot be consumed. ARMED captures are acknowledged and discarded.

The IRQ0 adapter uses the tested mailbox snapshot/ack helper. Any read/ack error
faults the attempt and discards queued notices, even a previously valid boot
completion. Overflow also faults rather than silently losing events. Faults
remain latched until explicit close and a new arm. Each arm requires a strictly
increasing epoch; close preserves it and wrap is rejected. These rules reject
old software events but do not make stale hardware mailbox data fresh.

The backend still must identify the dedicated source, own/register/mask its IRQ,
drain device and controller pending state, synchronize handlers, serialize every
queue operation, and preserve the actual release boundary. A faulty handler
must arrange masking; the software queue cannot stop interrupt delivery.
`close` does not touch hardware or unregister resources. No live backend or
module initializer is installed by this component.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_events.c aproc_registers.c aproc_boot.c \
  aproc_controls.c test_aproc_events.c -o /tmp/test-events
/tmp/test-events
```

Both host sanitizers and ARM32 QEMU passed 100,000 FIFO/order operations and 76
lifecycle/fault cases. The exact kernel-built object passed 4,096 FIFO checks,
15 capture cases, 11 boot integrations and six epoch-reuse guards. Two more
integrations execute full image/shared preparation together with real compiled
mute, capture, release and boot code, checking every arena/archive byte.
MMIO, IRQ delivery, processor/DMA hold and physical resource ownership remain
modeled. Private evidence: `private/audio-events-2026-11-29/`.

Do not use the factory `BIM_IsIrqPending` or `BIM_ClearIrq` as drain proof: both
are constant-success stubs in this module. Exact owner-kernel tests show that
default masking relies on GIC masking while leaving BIM enable bits set, and
the level-IRQ acknowledgment clears the BIM aggregate before handler dispatch.
Consequently, an aggregate-pending check inside the handler cannot by itself
validate the DSP source. Device ack, aggregate ack and GIC delivery must be
handled as distinct parts of the future physical backend.

## Explicit Linux IRQ0 adapter

`aproc_irq_linux.c` now connects the event queue to the exact owner's Linux IRQ
APIs. It has no module initializer or automatic hardware action. A board caller
must supply owned, ordered IO and a verified drain operation, and must hold the
processor and keep mute asserted before attaching IRQ194.

The adapter initializes all handler-visible state before requesting a dedicated
nonthreaded interrupt. Auto-enable may deliver an interrupt before registration
returns; that handler acknowledges/discards it and masks once. Attach then
synchronizes outside the queue spinlock. A failed request never frees or disables
another consumer; a failed early acknowledgment unwinds its own registration.
An existing NOAUTOEN depth of one is adopted after successful registration,
without changing descriptor flags or adding a second disable.

Process control uses a mutex; queue/handler state uses an IRQ-shared spinlock.
The handler masks once on capture failure or overflow. Start drains while
masked, performs register release and commits the queue, then enables outside
the spinlock. Immediate completion is retained; immediate faults are reported.
Disarm closes delivery, masks once, synchronizes and drains. Detach also frees
its registration even when drain fails, preserving the failure for the caller.
Neither operation authorizes freeing DSP memory or unmuting the board.

The board drain callback is deliberately mandatory. `aproc_drain_linux` now
supplies its source/aggregate/kernel sequence with a required external physical
quiescence guard. It must establish both hardware and Linux pending/replay state;
masking and numeric IRQ ownership alone do not establish a fresh boot. The
remaining DSP IRQ channels also need verified handling/masking before live use.

```sh
cc -std=c99 -DOWNER_AUDIO_IRQ_TEST -pthread -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror \
  aproc_irq_linux.c aproc_events.c aproc_registers.c test_aproc_irq_linux.c \
  -o /tmp/test-irq-linux
/tmp/test-irq-linux
```

The test-only platform header models Linux services with real pthread locks;
production builds include real Linux headers. **182 cases** passed ASan/UBSan,
ThreadSanitizer and ARM32 QEMU, including 32 controlled concurrent shutdown
interleavings and 128 rearm cycles. The real kernel ABI build passed 20 adapter
cases, five boot integrations and two full-payload integrations executing actual
mute, preparation, handler, queue, capture, release and boot code. Kernel IRQ
services, device IO, processor/DMA hold and board drain remain modeled. Evidence:
`private/audio-irq-linux-2026-11-29/`.

## Kernel masking and replay drain additions

`kernel/resend_owner.inc`, `kernel/gic_owner.inc` and `kernel/owner_irq_drain.h`
add explicit APIs inside the pinned genirq and GIC sources. `kernel/install.py`
requires an explicit source-tree path, rejects source drift and has `--check`.
It performs no build, loading or device access. Keep the baseline tree separate;
these APIs are absent from the existing owner Image and need a future rebuild.

The exact kernel's `irq_disable()` is lazy for the MTK chip. Consequently the
adapter's `mask_held` means a logical disable depth is owned; it does not mean
hardware is masked. `owner_irq_drain` checks registration identity/exclusivity,
one disable and idle state, then explicitly calls genirq `mask_irq` under its
descriptor lock. Its callback must verify producer stop and clear/verify the
actual source and aggregate before invoking `owner_gic_drain_pending`.

Cleanup takes the existing resend tasklet RUN lock with a try operation. Busy
returns an error, including when a replay was already dequeued. No tasklet is
killed, disabled or waited on. Success clears only the target software bitmap
bit and pending/replay flags. A callback error preserves that software state
and leaves the IRQ disabled; hardware effects cannot be rolled back. The
callback executes with local IRQs disabled and must not sleep or call genirq.

The GIC helper validates the registered controller/domain, actual hardware IRQ,
SPI range, hardware-disabled state and inactivity. It clears only the target
pending bit, verifies pending/active/enable readback and never clears active
state. It uses the driver's own layout, not a copied private structure. The
register interpretation also matches the upstream Linux v4.4 GIC state APIs:
[upstream source](https://github.com/torvalds/linux/blob/v4.4/drivers/irqchip/irq-gic.c#L210-L255).
This source comparison does not establish physical MG186 behavior.

```sh
cc -std=c99 -pthread -O1 -g -fsanitize=address,undefined \
  -fno-omit-frame-pointer -Wall -Wextra -Werror test_irq_drain.c \
  -o /tmp/test-irq-drain
/tmp/test-irq-drain
```

**4,280 cases** pass host ASan/UBSan, ThreadSanitizer and ARM32 QEMU, including
128 concurrent replay exclusions and every valid GIC SPI with surrounding bits
preserved. **88 kernel-built ARM cases** run the actual additions, the pinned
kernel's disable/mask/MTK callback and ARM bit operations. They reproduce lazy
disable, verify the explicit hardware mask and execute real software resend
creation/cancellation. Locks, lookup and MMIO remain modeled. The separate ABI
probe copies have identical helper instruction bytes to the production objects.

Producer/DMA quiescence, other DSP IRQs and resource mappings remain open. Source
drain and full offline linkage are described below. Kernel-helper evidence and
build scripts: `private/audio-irq-drain-2026-11-29/`.

## Source/aggregate callback and full offline kernel link

`aproc_drain_linux.c` supplies the adapter's board drain entry point. Initialize
it with the exact IRQ registration identity, owned ordered non-sleeping IO and
a required `owner_aproc_quiescence.verify` callback. It calls the new genirq
helper, verifies quiescence/run state, acknowledges IRQ0 at `0x81b8`, then clears
and checks BIM aggregate state at `0x8088`/`0x8080` under the real exported
`mt53xx_bim_lock`. After GIC cleanup it checks the aggregate and held state
again. No message is published, no retry is hidden, and no output is enabled.
All uncertain source/guard/controller results prevent startup from releasing.

The guard must represent actual exclusive producer/DMA quiescence. This code
does not implement that board-specific proof, and a software flag or run-bit
readback alone is insufficient. Factory instruction tests confirm that its
software-idle predicate does not inspect hardware, APROC close lacks a DMA-idle
check, and legacy DSP reset/hold at `0x5080` is separate from APROC at `0x8908`.

```sh
cc -std=c99 -DOWNER_AUDIO_IRQ_TEST -pthread -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror \
  aproc_drain_linux.c test_aproc_drain_linux.c -o /tmp/test-source-drain
/tmp/test-source-drain
```

**67 cases** pass host ASan/UBSan, ThreadSanitizer and ARM32 QEMU. The compiler-
generated source/aggregate callback, kernel helpers and IRQ adapter pass **32
combined ARM cases**, covering every source IO failure during arm and final
pre-release drain, guard failures, stale replay, late source/hold changes and
cleanup errors. **298 factory instruction cases** support the stop-path limits.
The previous adapter's 182 cases were rerun after extending its test IRQ model.

A full `vmlinux`/`Image` links all 15 audio C files: 45 global audio functions
plus the two exported genirq/GIC helpers. The 32 integration cases also pass
using only code from that linked Image, with standalone helper execution
explicitly rejected. Registration/enable/delivery, lock scheduling, MMIO and
the physical quiescence guard are still simulated. The audio object contains
no initializer. Configuration matches the baseline; its sources remain intact
under a separate local VM overlay. Legacy linker stack/RWX warnings are recorded.

The Image is **offline link evidence, not a hardware trial**. It retains old
diagnostic boot metadata and has not been booted. A future trial needs fresh
metadata and layout-compatible modules. Evidence/reproduction:
`private/audio-source-drain-2026-11-29/` and
`private/audio-kernel-link-2026-11-29/`.

## Fresh boot reservation and no-map failure handling

`reserve_dtb.py input.dtb output.dtb` creates a **separate standalone DTB** for
offline assembly work. It never replaces an existing output, assembles a boot
image, renews diagnostic metadata or contacts a device. The bounded FDT v17
reader preserves existing property bytes, node order, boot CPU and reserve-map
entries. It requires the archived MT53xx compatible and explicit 32-bit root
cells, validates phandles and RAM geometry, and reserves a slot in the exact
kernel's 16-entry reserved-memory table. An already edited tree is rejected.

The new `/reserved-memory/owner-aproc-dma` requests a dynamic **32 MiB**
`shared-dma-pool`, aligned to **16 MiB**, in `[0x01000000, 0x80000000)`, with
`no-map` and without `reusable`. The kernel chooses the actual address at boot.
The matching `/owner-aproc` consumer remains **disabled**. Existing memory
nodes and historical reservations stay unchanged. The builder's fit check is
only necessary geometry; it does not promise that boot allocation will succeed.

The minimum workspace is `0x1048000` bytes. This kernel has CMA disabled and
`MAX_ORDER=11`, so the ordinary buddy path cannot supply it contiguously.
The declared coherent pool's bitmap allocator rounds this request to order13,
or 32 MiB; a pool containing only the minimum byte count cannot satisfy it.
The alignment keeps the three primary FIFOs inside their selected 24-bit bank.

The exact kernel has a failure-path bug: it publishes `res_base` before
`memblock_remove` succeeds, and its caller can then initialize a pool that is
still ordinary RAM. `kernel/reserve_memory_fix.py /path/to/isolated/kernel`
fixes this pinned source, keeping the output zero on failure, releasing the
failed allocation, and publishing the base only after successful removal.
`--check` performs no writes; source drift and partial installations are
rejected. Install this fix before using the new reservation for a future build.

```sh
python3 -m unittest -v test_reserve_dtb.py
python3 kernel/test_reserve_memory_fix.py /path/to/original/of_reserved_mem.c
```

Seven DTB regression groups and 13 no-map-fix installer cases pass. The archived tree also
passes 215 independent libfdt property comparisons. Exact linked-kernel ARM
execution covers nine reservation scenarios, five direct allocator cases and
five bitmap cases. Filling the boot RAM table reproduces the original no-map
failure without stubbing allocation, and the fixed Image rejects/unwinds it.
Successful modeled allocations also pass the real owner boot planner. The
existing 32 source/IRQ integration cases pass on the rebuilt Image.

This establishes an offline boot-allocation path, **not a physical reservation,
CPU mapping or cache backend**. The generic pool uses `ioremap` and clears an
allocation while holding its IRQ-disabling bitmap lock. Its device initializer
also ignores an already-associated device's assignment error. Do not silently
bind it to the current normal-memory stager: exclusive ownership, suitable
mapping attributes, initialization/ordering and teardown still need explicit
implementation. Board DMA stop and alias exclusion remain prerequisites.
Evidence: `private/audio-reservation-2026-11-29/` and
`private/audio-reservation-link-2026-11-29/`. Both the edited DTB and linked
Image retain OLD diagnostic metadata and must not be deployed as trial images.

## Exclusive owner RAM arena

The runtime ownership path now uses `kernel/owner_aproc_ram.h` and
`kernel/aproc_ram_owner.inc`, built into the exact kernel's reserved-memory
implementation. `kernel/install_ram.py /path/to/isolated/kernel` preflights five
destinations and installs both this addition and the earlier no-map failure
fix. `--check` makes no edits. Use this combined installer for subsequent builds;
the earlier fix-only installer correctly rejects the appended source.

For this backend, build the separate DTB with:

```sh
python3 reserve_dtb.py input.dtb output.dtb --owner-arena
```

This selects **only** `owner,mg186-aproc-ram`, with no generic shared-pool fallback.
The consumer still stays disabled. The 32 MiB geometry is retained from the
verified boot fixture; this private arena does not use the generic pool's bitmap
allocator and could be reduced after a separate layout/allocation change. The
minimum primary workspace remains `0x1048000`. The builder's default generic
pool remains an offline allocator-investigation fixture, not this backend.

The metadata-only early callback validates geometry, no-map properties, full
reservation coverage and exclusion of every page from ordinary RAM. It creates
no CPU mapping and binds no device. Generic reserved-memory device assignment
is unavailable for this arena. Explicit `owner_aproc_ram_claim` requires an
enabled exact owner consumer, one phandle and an unused device/arena. It repeats
the ownership checks, obtains an exclusive iomem resource, requests a WC IO
mapping, pins the device and publishes a generation-tagged view. It does not
clear memory, change DMA ops, or access DSP registers.

`owner_aproc_ram_release` verifies the full view and owner identity before
calling a mandatory stop check. Failure retains the mapping, device pin and
resource. Success unmaps/releases those resources while keeping physical RAM
boot-reserved. Old generations cannot release a later claim. CPU users, IRQ
work, binding and board lifecycle must remain externally serialized; the stop
callback must prove actual exclusion, not a software idle flag. Raw IO mapping
addresses must not be dereferenced as ordinary cached C memory.

Registration lives in the separate `owner_aproc_ram_init.c`. Placing its linker
section beside the table walker made the old toolchain resolve the table start
to that local section, skipping the earlier generic handler. Exact Image tests
caught this. The verifier now requires an undefined external table-start
relocation and correct linked handler order, in addition to running both paths.

**77 host ASan/UBSan, ThreadSanitizer and ARM32 cases** cover failure cleanup,
32 concurrent claims, stale generations and retained ownership after failed
stop. **19 actual linked-Image cases** execute FDT unflattening/lookup, memblock
validation, and the real iomem resource tree, including a conflicting owner.
Heap allocation, lock scheduling, device pins, mapping results and the stop
callback are modeled. All **19 prior allocation cases** and **32 audio/IRQ
integration cases** also pass on the new Image. Fifteen installer cases and
seven DTB test groups pass. No actual page table mapping or cache/DMA behavior
is verified by these tests.

Evidence: `private/audio-ram-2026-11-29/`. Next work is ordered IO initialization
and DSP-image/shared-word preparation into this owned mapping, followed by the
remaining board stop/clock and other-IRQ work. No physical boot or audio occurred.

## Ordered IO preparation

`aproc_io_linux.c` now provides the transfer into the dedicated arena. It checks
the complete archive and address plan, transforms the DSP image in temporary
CPU memory, and prepares the shared words before writing to the IO mapping.
`owner_aproc_ram_access` validates the current claim and holds its mutex through
the transfer callback. Release cannot unmap the arena during that callback;
the callback receives a copy of the live view and must not reenter RAM APIs.

Preparation clears the entire owned 32 MiB arena, then writes the image and
all 3,040 shared words through aligned, relaxed 32-bit IO. Each chunk is at most
64 KiB, followed by a write barrier, complete readback comparison, read barrier
and a process-context scheduling point. The real archived image requires 522
chunks and 523 stop-guard calls, including the final check before publishing
the result. The pinned ARM build emits `dsb st` and `dsb sy`. Its bulk IO helpers
operate byte by byte, so this path deliberately uses the aligned word helpers.

The required `owner_aproc_io_guard` runs with IRQs enabled and the RAM mutex
held. It is distinct from the IRQ-drain guard, which runs with IRQs disabled.
It must maintain actual board mute and producer/DMA stop across scheduling;
software idle flags or the APROC run bit alone do not establish that. Physical
stop, firmware provenance, board ownership, alias exclusion and the actual BSP
chip-version value remain caller prerequisites.

On any failure the caller's result remains unchanged and all ownership stays
held. After the first IO write the arena may be partially changed: retain
mute/hold and do not start. There is no rollback, release, clock change, unmute
or automatic retry. Readback checks CPU-visible bytes; it does not prove real
DSP visibility, mapping attributes or interconnect/cache behavior.

From `tools/owner-audio`:

```sh
cc -std=c99 -DOWNER_APROC_IO_TEST -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror \
  aproc_io_linux.c aproc_prepare.c aproc_memory.c aproc_container.c aproc_image.c \
  test_aproc_io_linux.c -o /tmp/test-owner-aproc-io
/tmp/test-owner-aproc-io
# Optional comparison, requiring your own matching local archive and reference:
/tmp/test-owner-aproc-io /path/to/verified/adsp.bin /path/to/factory-prepared-golden.bin
cc -std=c99 -pthread -O1 -g -fsanitize=address,undefined \
  -fno-omit-frame-pointer -Wall -Wextra -Werror test_aproc_ram.c \
  -o /tmp/test-owner-aproc-ram
/tmp/test-owner-aproc-ram
```

The IO suite passes 27 synthetic cases plus the complete archived image under
ASan/UBSan, ThreadSanitizer and ARM32 QEMU. The RAM suite now passes 88 cases,
including controlled concurrent access/release and errors that retain ownership.
Exact linked-Image execution checks the transfer, actual barriers, full arena
contents and failure paths while retaining the real claim seeded by FDT,
memblock and iomem operations. Allocation, scheduling, lock implementations and
the physical stop callback remain modeled. The earlier allocation, ownership
and audio/IRQ integration cases also pass against the new Image.

Evidence and reproduction scripts: `private/audio-io-2026-11-29/`. The full Image
links 16 audio components and all five IRQ/RAM kernel helpers, with no audio
initializer. It retains OLD diagnostic metadata and is not a live trial package.
The RAM property reader also separates boot-only flat-DTB access from runtime
live-node checks; object relocations and detailed modpost verify that runtime
text no longer retains the earlier boot-only function reference.
Next work is the board-specific stop/clock path and remaining IRQ sources,
followed by runtime PCM integration and physical verification when available.

## Prepared owner compound-image transfer

The [initial staging checkpoint](../../docs/mg186-initial-audio-staging.md) adds
`owner_aproc_prepare_terminal_io_linux` for the exact prepared compound base and
separate terminal extension. It checks both complete SHA256 pins before RAM
access, clears the arena, stages raw base then extension, installs boot words
and verifies the final guard before publication. It does not pass prepared
bytes through the stock decoder. Both entries retain ownership on failure.

Its 39 synthetic and three exact-artifact host cases pass alongside the 27
stock regressions. Thirteen separate cases execute the actual new Image's
transfer/SHA and legacy-control instructions with explicit service models.
The same checkpoint adds `owner_aproc_register_legacy_hold(io, dsp)` for the
selected DSP0/1 bit clear at shared `0x5080`, with selected-bit readback.
The register suite has 653 cases, including 157 new cases. Control readback
does not establish DMA idle or authorize the first physical installation.
See the linked findings for commands, pins, complete evidence and remaining work.

## Bounded audio clock observation

`aproc_clock.c` supplies `owner_aproc_measure_audio_clock` for the two archived
audio PLL selectors, APLL1=3 and APLL2=5. The configured MT5886 kernel CKGEN enum
and actual factory instructions agree on those selectors. This observes the
audio PLLs; it does not configure them or establish APROC core-clock readiness.
The misleading factory `vAprocSysClockSelection` function is a no-op here.

The observed factory meter uses control offset `0xd0c0`, count `0xd0cc`, a
24-MHz reference and a 2,048-cycle window. The owner observer preserves the
five masked control-write values and their order, verifies setup/readback,
and requires an observed busy-to-idle transition. Immediate idle returns
`OWNER_CLOCK_UNOBSERVED`: preemption may have hidden a valid completion, but
an ignored start must not turn an old count into an accepted sample.

Every control read also checks the configured MT5886 header's `CALI_FAIL`
bit 31 and `SOFT_RST_CAL` bit 30. A failure flag returns `OWNER_CLOCK_FAILED`;
a reset-control bit returns `OWNER_CLOCK_RESET_SET`. Failure takes precedence
if both are set. Initial rejection performs no writes. The reset bit's polarity
and clearing behavior are unverified; rejection is conservative, with no
attempt to clear flags or reset the meter. A late flag also prevents publishing
the sample, including when it appears after the counter read.

The poll budget is 1–1,024 reads, with bounded 1-us waits between busy samples
and a 10-us settling wait after observed completion. The selected source,
window/divider and idle state are rechecked around the counter read. Checked
64-bit arithmetic preserves the factory's kHz truncation before Hz conversion
while avoiding its 32-bit multiply wrap. Zero is a valid measurement, not
evidence that a clock is ready. Errors leave the result unchanged.

The caller must own the shared CKGEN meter, excluding all other drivers and
firmware users, and provide ordered register IO plus a bounded delay callback.
Call in process context with IRQs enabled. The implementation does not acquire
that ownership or map registers itself. The selected meter configuration stays
in place, as in the factory path. Failure may leave a measurement active;
retain ownership for verified recovery. There is no guessed reset, restoration,
automatic retry, PLL change, DSP start or unmute.

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_clock.c test_aproc_clock.c \
  -o /tmp/test-owner-aproc-clock
/tmp/test-owner-aproc-clock
```

314 host ASan/UBSan, ThreadSanitizer and ARM32 QEMU cases pass. The factory
trace has 68 cases, including its indefinite IRQ-disabled wait on a stuck
meter. 241 exact linked-Image cases pass, with 34 direct comparisons of factory
write sequences and ordinary counter conversion. Twenty flagged factory
samples are explicitly rejected by the owner observer. IO, completion and delays
remain models. A real meter owner/backend, physical reference/clock behavior,
expected-frequency acceptance and PLL programming are still outstanding.
Evidence: `private/audio-clock-status-2026-11-29/`, including copies and hashes
of both configured MT5886 headers. The earlier clock checkpoint is preserved
in `private/audio-clock-2026-11-29/`. No physical TV test occurred.

## Clock reset diagnostic and Linux adapter

`aproc_clock_diag.c` traces one bounded invocation of the archived
`GetPLLCounter` sequence: clear divider/window, select APLL1 or APLL2, set reset,
wait 20 us, then start. It does not invent a reset-clear pulse. It records each
write's before/attempted/after values, status bits, polling and bracketed raw
counter. A valid failed attempt publishes partial evidence. It requires an
observed busy-to-idle transition, caps polling at 1,024 and checks known
configuration fields throughout. Unknown bits are preserved from each fresh
read. The existing strict observer remains unchanged.

This diagnostic permits inherited bit 31 and records bit 30 after requesting
reset. `COMPLETE` means a raw diagnostic trace completed; it establishes no
reset success, counter freshness, frequency, PLL lock or audio readiness. The
factory helper performs full 32-bit read/modify/write even for byte masks:
clearing bit 31 could result from writing a one back before the reset step.
Physical flag semantics remain unknown.

`aproc_clock_linux.c` supplies explicit claim/measure/trace/release APIs for the
16-byte meter window at `0xf000d0c0`. Claim requires the exact `/chosen`
`owner,clock-meter-profile = "mg186-clock-diagnostic-v1"` declaration, reserves
the resource, maps device IO, pins the owning module and issues a nonrepeating
generation token. It performs no MMIO. Every operation requires process context
with interrupts enabled, validates ownership and holds the common mutex. The
poll cap is supplemented by a 5-ms monotonic deadline checked around callbacks;
this cannot interrupt stalled hardware or scheduling delays.

Any failed operation after an attempted write permanently poisons that lease.
Further operations and release refuse while retaining mapping, reservation and
module pin. Failed post-write release checks also poison it. There is no guessed
recovery or rollback. A never-written lease releases without MMIO; a changed
lease requires two idle, flag-clear observations with the expected configuration.
A module holding a lease must stay loaded, including after diagnostic failure
in its init function, and rely on the pre-armed watchdog for a trial failure.

The profile declaration and Linux reservation establish only cooperative
ownership. They do not revoke the existing static IO mapping, raw-memory aliases
or unknown firmware access. A physical diagnostic additionally requires the
audited dedicated PID 1/initramfs and module set, one CPU, Trusty/TIPC blacklist,
no suspend/hotplug/rebinding and fresh artifact/boot bindings. Current boot
images used for the initial offline integration do not contain the declaration.
The later dedicated diagnostic below supplies it explicitly.

Offline evidence is in `private/audio-clock-linux-2026-11-29/`. A separate VM
overlay links 19 components and nine exported kernel helpers, without audio
initializers. The configuration and prior clock/IO/reservation objects are
unchanged; baseline and working reference builds are preserved. This offline
Image still embeds the old diagnostic initramfs and must never be deployed.
The new trace has 258 host sanitizer cases, 179 exact linked-ARM cases and
14 archived factory write-sequence comparisons. The unchanged strict observer
passes 241 cases against the new Image. Hardware completion remains separate.
The Linux adapter passes 169 host cases under ASan/UBSan and separately TSan,
including deterministic contention, stale leases, resource/pin unwind and
deadline expiry before and after writes. Linux services and MMIO remain models.
Another 210 cases execute the linked ARM adapter, its real context checks,
clock cores and inline IO instructions while modeling external Linux services
and the meter. They confirm the compiled boundary behavior, not physical clocks.

```sh
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  aproc_clock_diag.c test_aproc_clock_diag.c -o /tmp/test-owner-clock-diag
/tmp/test-owner-clock-diag
clang -std=c11 -O1 -g -pthread -fsanitize=address,undefined -Wall -Wextra -Werror \
  aproc_clock.c aproc_clock_diag.c test_aproc_clock_linux.c \
  -o /tmp/test-owner-clock-linux
/tmp/test-owner-clock-linux
```

The subsequent physical trial in `private/audio-clock-diag-2026-11-29/` ran the
same 19-component audio object with a dedicated PID 1 and guarded module.
Claim succeeded; reset-request readback changed `80000300` to `00000300`;
start showed `00008300`, then completion `80000300` after 53 polls. The bracketed
raw counter was 12,583. The earlier divider/window/source writes had preserved
bit 31. Release correctly refused the final flagged state and retained the lease
until watchdog recovery. Matching RAM/USB logs and return to stock in 93.829
seconds establish this physical sequence. Bit 31's meaning, general recovery,
counter freshness and PLL health remain unresolved; the strict observer is
unchanged. No audio was started. The trial's boot bindings are expired.

## Bounded APLL1 startup

`aproc_pll.c` implements the default factory APLL1 programming sequence through
explicit register, guard, delay and validated-frequency callbacks. The actual
factory `BSP_GetIcVersion` reads the full word at `0xf000d064`. Two read-only
observations on this TV returned `0x58860002`, selecting the normal path.
Exactly `0x58900001` selects the archived special path; this binary distinction
does not authorize the backend on other hardware.

The sequence updates the observed fields at `0x6101c`, then makes at most three
attempts using `0xd3fc`, `0x53d4` and `0x53d8`, relative to physical
`0xf0000000`. Each attempt requests a wait of at least **1000 us**, then a
validated fresh source-3 observation. The factory's `x_thread_delay(1)` uses
milliseconds, not microseconds. Only successful observations outside the
inclusive **147,156,000–147,756,000 Hz** band retry. Accepted observations permit
the two masked divider writes at `0xd080` (divisor 8 normal / 16 special).

The guard runs before every IO, delay and measurement callback. Guard, IO,
wait and measurement failures stop immediately. Unlike the factory wrapper,
exhausted range failure stops **before divider programming**. Partial results
record attempted writes, phase, callback failure and the last valid observation;
an uncertain write is never silently rolled back or retried. The function adds
no speculative command-register readbacks, APLL2 programming, shared routing,
processor release, unmute or resource release.

The caller must establish actual board/profile identity, exclusive ownership
of every affected register and meter, independent board mute, and quiescent
audio consumers/DSP/DMA/IRQ writers. Callbacks must be bounded and a future
adapter must impose an overall monotonic deadline. **A raw clock diagnostic
returning zero cannot implement `measure_hz`.** Physical bit-31 semantics and
validated measurement remain unresolved; this core does not bypass either.
Success describes completed callback operations and an accepted supplied
frequency, not PLL lock, processor readiness or speaker playback.

Run from `tools/owner-audio` with Clang and its sanitizer runtime:

```sh
clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=address,undefined \
  aproc_pll.c test_aproc_pll.c -o /tmp/test-owner-apll1
/tmp/test-owner-apll1
clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=thread \
  aproc_pll.c test_aproc_pll.c -o /tmp/test-owner-apll1-tsan
/tmp/test-owner-apll1-tsan
```

Each host run passes **799 cases**, including 400 concurrent independent calls;
the same 799 cases pass as a static ARM32 userspace program under QEMU. Those
are independent callback contexts, not permission to program one physical PLL
concurrently. Separately, 69 actual factory ARM cases establish both PLL
sequences and shared routing. Another 143 cases execute the new APLL1 function
from the final kernel Image, matching factory success traces and stricter
failure prefixes. IO, elapsed delays and validated frequency callbacks remain
modeled in these checks.

The isolated offline Image links 20 audio components and 53 global audio
functions, retaining nine exported helpers and no audio initializers. Its
SHA-256 is `919a9f16da24fc45899308b1ab9d73217a78bae622b8de2f057de16584968cd5`.
It contains the old diagnostic initramfs and **must never be deployed**.
Prior clock/IO/reservation objects, reference builds and completed physical
trials are preserved. Local evidence is under `private/audio-pll-2026-11-29/`;
the [shareable summary](../../docs/evidence/mg186-audio-checkpoint-2026-11-29.json)
records hashes and validation scope without redistributing factory binaries.

The expanded factory evidence also corrects an earlier generalization: default
APLL2 parameter 5 uses the same 147.456 MHz target, while parameters 4/7 use
135.4752 MHz (both ±300 kHz). APLL2's HDMI bank depends on software port state.
Those paths and the shared routing are research findings, not implemented by
this APLL1 API. The only TV action in this checkpoint was read-only chip
identification; no PLL write or audio startup occurred.


## Default APLL2 and shared routing

`aproc_pll2.c` adds the default factory APLL2 startup and an integrated
`owner_aproc_initialize_audio_clocks` entry point. The combined operation
validates every input before any callback, then initializes APLL1, initializes
APLL2 and applies the shared routing only after both current-call operations
succeed. Callers cannot supply a stale readiness flag to enable routing.
The existing APLL1 source and physical meter policy are unchanged.

The immutable APLL2 configuration contains a resolved HDMI digital-bank offset
(`0`, `0x1000` or `0x2000`), the exact factory Mclk enum (`0..5`), and a boolean
no-retry policy. Actual factory bank initialization maps ports 1/2/3 to those
three offsets; current-switch-zero selects `0x1000`. These are source findings,
not a measurement of the currently owned HDMI bank. The caller must resolve
and exclusively own the selected bank and every affected full register word.

The supported path is factory Fs parameter **5**, with the same inclusive
147,156,000–147,756,000 Hz acceptance band as APLL1. Analog setup precedes the
HDMI sigma-delta sequence, including its explicit bit-7 set/clear pulse. Each
attempt preserves the separate 100-us and 900-us delays, analog-bit write and
final 100-us wait before a validated fresh source-5 observation. Only numeric
out-of-band observations retry, up to three attempts (one with no-retry set).
Every callback is guarded. A failed pulse-clear operation leaves uncertain
state and stops immediately; no speculative cleanup clear follows.

Mclk enums 0..4 select the observed divider. Standalone enum 5 reproduces the
factory NO-OP and reports `divider_skipped`, never `divider_programmed`.
The combined startup rejects enum 5 before touching either PLL, so it never
claims to have configured an inherited divider. Alternate Fs4/7 frequency paths
and runtime sample-rate changes remain outside this default-startup API.

Shared routing updates the observed fields at `d21c`, copies its low three bits
into `d438`, directly writes `524c=02220823`, then updates `d214`, `d218` and
`d36c` (offsets relative to physical `0xf0000000`). A fresh aligned read of `d21c`
replaces two factory byte reads from that already-readable word and checks the
selected fields before downstream writes. A mismatch returns -7. This access
adaptation and added refusal are explicit differences from the factory trace.
No speculative readback is added to the direct `524c` write.

Failure retains separate APLL1, APLL2 and routing reports, attempted-write
counts and the last successful frequency observation. Completed earlier
changes remain in effect; the API performs no rollback, resource release,
processor start or unmute. Actual mute, consumer/DMA quiescence, register and
meter ownership, a validated measurement policy, bounded callbacks and an
adapter-wide monotonic deadline remain required. The existing meter lease
alone does not own the broader analog/audio/HDMI register set. Raw diagnostic
success cannot satisfy the frequency callback; bit 31 remains unresolved.

From `tools/owner-audio`, run the public synthetic tests:

```sh
clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=address,undefined \
  aproc_pll.c aproc_pll2.c test_aproc_pll2.c -o /tmp/test-owner-apll2
/tmp/test-owner-apll2
clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=thread \
  aproc_pll.c aproc_pll2.c test_aproc_pll2.c -o /tmp/test-owner-apll2-tsan
/tmp/test-owner-apll2-tsan
```

Each host run passes **3,791 cases**, including 400 independent concurrent
contexts. The same suite passes as a static ARM32 program under QEMU. Independent
factory instruction execution covers 124 cases; 414 comparisons execute the
actual combined code in the final kernel Image (773,558 ARM instructions).
They check successful operation sequences and intentional failure prefixes,
including uncertain writes and every callback/guard boundary. Concurrent test
contexts do not authorize concurrent physical access to one clock subsystem.

The offline Image links 21 components, 55 global audio functions and nine
exported helpers, with no audio initializers. Image SHA-256:
`78b7fbe2dee2e3c011c90b3035ab08cf5666988128ba651822198b686c8135a0`.
It retains an old initramfs and **must never be deployed**. The prior APLL1,
clock, IO and reservation objects are unchanged. Local evidence:
`private/audio-pll2-2026-11-29/`; portable results and hashes:
[APLL2 evidence summary](../../docs/evidence/mg186-audio-pll2-2026-11-29.json).
No TV access or physical PLL programming occurred in this checkpoint.

The companion [quiescence findings](../../docs/mg186-audio-quiescence.md) identify
additional input controls but no hardware acknowledgment that proves all audio
transactions have drained. A cleared enable bit is not enough to make the
physical stop guard return success.

## One-shot Linux mute diagnostic

[`aproc_mute_linux.h`](aproc_mute_linux.h) and
[`aproc_mute_linux.c`](aproc_mute_linux.c) connect the existing mute core to the
pinned kernel's MMIO, ownership and lock services. This is an explicit
diagnostic, with no initializer, audio start or unmute. Claim requires the exact
`owner,mute-profile` property, one online CPU and the audited USB GPIO arrays;
it pins the caller, reserves 76 bytes at `0xf0028640` and maps them without MMIO.

One admitted operation holds both its nonblocking control mutex and the actual
`mt53xx_bim_lock` across all preflight/core reads and writes. It first requires
both target pins to be GPIO outputs already. The five permitted register words
are output, direction, input and the two pinmux words; input is never writable
through this adapter. Every callback checks a 5 ms monotonic deadline before
and after MMIO. No new access is issued after expiry, but a stalled bus access
cannot be interrupted by this deadline. Partial reports identify which reads
and stages were valid.

The external dedicated profile must exclude target-pin/pinmux writers, unlocked
GPIO output-query paths, hotplug, suspend and vendor driver rebinding. Audited
USB power GPIO213 shares words but uses the common lock; overcurrent GPIO404
does not alias either target pin. The exact platform object has no conditional
delayed-backlight timer. A property/resource claim alone cannot establish these
conditions or exclude unknown MCU access and existing static mappings.

Every attempted hardware write permanently retains the lease, resource and
module pin until reboot, including a successful assertion. Never-written
attempts can release. The diagnostic caller must keep permanent owner storage
and return successful module init after claim, even when assertion/release
fails. Readback establishes digital register/sampler results only; a verified
production mute guard and electrical/acoustic result remain open.

From this directory, reproduce the public host model:

```sh
clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=address,undefined \
  aproc_mute.c test_aproc_mute_linux.c -o /tmp/test-owner-mute-linux
/tmp/test-owner-mute-linux
clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=thread \
  aproc_mute.c test_aproc_mute_linux.c -o /tmp/test-owner-mute-linux-tsan
/tmp/test-owner-mute-linux-tsan
```

Each run passes **153 cases**, including all 62 MMIO deadline boundaries and
deterministic contention using real pthread locks. A separate private harness
passes **196 cases** executing the final Image's actual mutex, BIM spinlock,
IRQ/context checks, core and MMIO instructions. Resource/DT/time/pad services
remain modeled. These are different layers of evidence, not physical mute.

Image SHA-256:
`51c8f8f7bf6145918498354a1f055093a159f57e510a32141d19081091743979`;
22 components, 58 global audio functions, 12 exported helpers, no audio
initializers. Its old initramfs means **never deploy this Image**. Private
archive: `private/audio-mute-linux-2026-11-29/`.
See the [public evidence summary](../../docs/evidence/mg186-audio-mute-2026-11-29.json)
and [dedicated diagnostic sources](../owner-modules/README.md#one-shot-mute-diagnostic).

## Owner read host transaction

[`aproc_read.h`](aproc_read.h) and [`aproc_read.c`](aproc_read.c) implement the
matching host side of the owner-read-v1 callback. Initialization captures an
immutable callback table/context, a lease and a nonzero initial cookie; it does
not itself establish ownership. The backend guard must bind the actual session
object to the full ownership lifetime, exclude both request streams and raw
clients/lifecycle changes, and enforce a total deadline.

The transaction verifies the exact deployed payload, approves an aligned target,
requires independent admission, refuses an initial matching cookie, consumes
the candidate before possible writes and posts once. It accepts output only
after ordered cookie/data/cookie sampling and a final guard. Success leaves
`REPLIED`; `owner_aproc_read_retire` separately establishes permission for the
next request. A submitted failure poisons the session and retains ownership;
there is no auto retry or recovery API. Cookies never wrap. A poisoned session
must not be copied, reinitialized or reseeded. External serialization is still
required; the state checks only reject synchronous reentry.

The backend supplies all actual IO, barriers, bounded waits, image binding,
target semantics and request retirement. Poll limits cannot bound a stalled
callback. No Linux physical reader or approved live target window is included.
Changing any payload bytes, including a future command3 stop patch, invalidates
the current full-image binding and requires an explicit update/revalidation.

From the repository root:

```sh
clang -std=c99 -Wall -Wextra -Werror -pedantic -O1 -g \
  -fsanitize=address,undefined tools/owner-audio/aproc_read.c \
  tools/owner-audio/test_aproc_read.c -o /tmp/test-aproc-read
/tmp/test-aproc-read
```

The independent suite passes nine groups, 50 callback fault injections and 53
reentry boundaries under both sanitizers and optimized compilation. The exact
isolated kernel adds three reader functions: 23 audio components, 61 global
audio functions, the same 12 exported helpers and no audio initializer.
Image SHA-256:
`43631357ed1323ff65a9b879354d9296f7a305f554e453561f582509a15175e9`.
It has an old initramfs and is **not deployable**. The component/link evidence is
held in `private/audio-read-host-review-2026-11-29/` and
`private/audio-read-host-kernel-2026-11-29/`.

`private/audio-read-paired-2026-11-29/` adds 16 cases pairing that exact Image
with the patched APROC IRQ code. Actual linked memory helpers execute; the
mailbox bridge, timing, guards and independent admission remain models. Its
40-field compiler-produced ABI probe avoids assuming host-machine C layouts.

## Bounded APROC lane requests

[`aproc_lane_stop.h`](aproc_lane_stop.h) and
[`aproc_lane_stop.c`](aproc_lane_stop.c) implement only the identified masked
prefix: three banks, six explicit lanes each and bounded per-lane polls. They
preserve the observed register read/update sequence, including the distinction
between software-cleared requests and requests cleared outside this helper.
They do not perform the factory routine's later zeroing, reconfiguration or
IRQ reenable. IO addresses are absolute APROC-visible values, not host aliases.

`OWNER_LANE_REQUESTS_CLEAR` reports observed clear bits and a successful final
guard. It is not a hardware-drain acknowledgment. The backend must establish
persistent IRQ/worker/rearm exclusion before entry and keep it after both
success and failure. A resident caller must park or transfer only to another
state preserving that exclusion. This core has no resident entry, staging,
publication, release, reset or unmute implementation. Failure preserves partial
reports and stops IO immediately; uncertain writes may have taken effect.

```sh
clang -std=c99 -Wall -Wextra -Werror -O1 -g \
  -fsanitize=address,undefined tools/owner-audio/aproc_lane_stop.c \
  tools/owner-audio/test_aproc_lane_stop.c -o /tmp/test-aproc-lane-stop
/tmp/test-aproc-lane-stop
```

All 967 public sanitizer cases pass. Another 62 private comparisons match
raw IO against archived factory ARM traces. The ARMv6 object compiles, but
linking it requires its rodata and EABI helpers as well as enough owned stack;
the measured core stack alone is 736 bytes. The APROC core is not linked into
the host kernel. See the [placement and terminal-entry requirements](../../docs/mg186-owner-read-host-and-stop.md#place-the-resident-extension-deliberately)
and [current evidence](../../docs/evidence/mg186-read-stop-2026-11-29.json).
