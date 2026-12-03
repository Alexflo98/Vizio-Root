# From a retained MUSB binding to bounded terminal operations

The slot-1 MUSB path now captures a fixed controller snapshot, validates the
observed channel/queue mappings and executes the resulting bounded operations
through a Linux IO backend. The decoder, backend and their dependencies compile
against the prepared MG186 kernel headers. This checkpoint is entirely local
and offline. The subsequent [joined loader](mg186-usb-loader-integration.md)
now integrates this backend; **physical stop testing remains open**.

The earlier [live binding diagnostic](mg186-usb-linux-binding.md) established
reversible preparation for selected slot 1. It did not capture this terminal
snapshot or stop DMA. The new backend builds on that binding API without
turning the earlier diagnostic into a hardware-stop result.

## Preparation, capture and selection

[`owner_musb_io_prepare_stock`](../tools/owner-handoff/musb_io_linux.h) accepts
a genuine held Linux binding with mask `2` and a fresh prepared terminal clock.
Under the same task's PM/device mutex ownership and CPU0 affinity, it freezes
the retained objects, selected register mapping, clock and execution context.
Preparation performs no register or counter access and acquires no additional
references, locks or mappings.

The eventual loader must complete CPU offlining, arm the watchdog, disable
preemption once, mask IRQ/FIQ and retain the binding before terminal execution.
The backend checks the same task/thread, physical and logical CPU0, CPU0-only
online state, ARM execution mode, mask/preemption state, actual mutex owners and
unchanged binding/clock. Device PM, HCD RUNNING/accessibility/nondead state and
pending-resume checks reject unsupported transitions. These witnesses do not
prove the history of CPU offlining or guarantee electrical/bus access.

Terminal capture reads the fixed `0x700`-byte private image and all eight
ordinary control registers. QMU7 additionally observes the selector, queue
enable word and five queue CSRs: 15 discovery register accesses, versus eight
for DMA8. Partial byte counts and validity masks remain available on failure.
No URB, list, ring or transfer-buffer pointer is followed.

The [pure decoder](../tools/owner-handoff/usb_controller_snapshot.h) checks:

- Profile/count consistency, used channel identities, enabled-control mappings,
  every nonnull reverse endpoint backlink, and same-direction conflicts.
- All five supported QMU enable/ACTIVE pairs, reserved channel 7, unsupported
  engines, and overlap between ordinary DMA and enabled queues.
- Five initialized ring geometries, indices, address extents and same-domain
  overlap. These bounds do not establish allocation ownership or buffer retention.

Used software-FREE channels still produce ordinary abort operations. Stale
software queue flags alone do not select a queue. Enabled-but-inactive queues
are included; ACTIVE without enable is refused. The derived order is enabled
RX queues, enabled TX1, then occupied ordinary channels in ascending order,
with at most 12 operations. This is a deterministic scoped composition, not a
proven factory whole-controller stop order.

An empty plan returns a separate observation-only outcome with `sequence_ran=0`.
It is never reported as aggregate success or a complete-controller idle result.

## Shared budget and failure behavior

One local interval of at most 5 ms starts before capture. Every later clock
sample also checks the caller's absolute deadline in the same frozen epoch.
Capture, decoding, empty-plan completion and execution share these bounds; the
[aggregate executor](mg186-usb-terminal-sequence.md) receives only the remaining
time. Equal clock values still encounter fixed work and queue-poll limits.
Deadline checks cannot interrupt a stalled load, store or counter instruction.

The backend preserves the existing QMU STOP and ordinary abort access widths
and aligned read-modify-write operations. It admits only the selected profile's
read offsets and primitive write classes. Guards surround counter/register
operations; the first backend failure latches permanently. Completed reads
remain recorded after a failed post-check, and stores count before their effect.
There is no terminal lookup, allocation, driver callback, giveback, cleanup or
retry. Every outcome retains resources, and the integrating caller must park
on terminal failure.

## What passed offline

The [public evidence summary](evidence/mg186-musb-terminal-io-2026-11-30.json)
binds the source, build and model results:

- Sanitized and optimized native decoder builds each pass **506 cases / 3,544
  checks**. The same matrix passes with the actual GCC 4.8 decoder kernel object
  under QEMU. Synthetic observations cover valid plans, incomplete captures,
  stale state, mapping conflicts, ring bounds and output preservation.
- The actual ARM backend, decoder, aggregate, primitives and clock pass **49
  focused cases**, with a maximum of 207,357 modeled instructions. Cases include
  DMA8/QMU7 execution, empty observations, malformed mappings/rings, capture-time
  deadlines, guard loss after reads/writes and permanent error latching.

The ARM model supplies synthetic retained binding/kernel metadata, CPU/counter
outcomes and register behavior. Stock division instructions execute; memory
services are bounded models. Binder acquisition, scheduler/hotplug behavior,
physical IO and loader/handoff execution are outside this test. Prepared kernel
headers/configuration are recorded and are not claimed identical to stock.

From the repository root, reproduce the public decoder matrix with Clang:

```sh
musb_test_dir=$(mktemp -d)
clang -std=gnu99 -Wall -Wextra -Werror -Wframe-larger-than=1024 \
  -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/usb_controller_snapshot.c \
  tools/owner-handoff/test_usb_controller_snapshot.c \
  -o "$musb_test_dir/snapshot-sanitized"
"$musb_test_dir/snapshot-sanitized"
clang -std=gnu99 -Wall -Wextra -Werror -Wframe-larger-than=1024 -O2 \
  tools/owner-handoff/usb_controller_snapshot.c \
  tools/owner-handoff/test_usb_controller_snapshot.c \
  -o "$musb_test_dir/snapshot-optimized"
"$musb_test_dir/snapshot-optimized"
```

Each run prints `PASS 506 cases / 3544 checks; fixed synthetic observations, no IO`.
These commands need no TV, private firmware or kernel build. The separately
archived ARM checks require pinned private build inputs; their hashes identify
evidence rather than making those inputs part of the public repository.

The [joined loader](mg186-usb-loader-integration.md) now connects this path to
its PM owner, retained lifetimes and shared clock. Next complete remaining
controller/other-peripheral DMA coverage and the recovery workflow. Neither this component nor
the separate [xHCI loader path](mg186-xhci-loader-integration.md) proves full DMA
drain, safe memory reclamation, physical watchdog recovery, owner audio or cold
boot readiness. No owner Image, firmware storage or TV state changed here.
