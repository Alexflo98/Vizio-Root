# One deadline across a supplied USB operation plan

November 30, 2026. The [aggregate executor](../tools/owner-handoff/usb_terminal_sequence.c)
now composes the existing bounded QMU stop and ordinary DMA abort primitives.
It validates the entire supplied plan before any callback, then applies one
shared monotonic budget across all operations and controller slots. Neither
individual primitive was changed. This component has no hardware backend and
is not linked into the generated loader.

## What the plan establishes

The caller supplies controller profiles and an ordered list of operations.
There are at most three unique slots. `DMA8` admits eight ordinary channels;
`QMU7` admits seven ordinary channels and the existing RX1–4/TX1 queue profile,
reserving physical channel 7 for QMU. Every selected slot must have an operation.
The bounded storage has 39 entries; the largest syntactically valid plan has
36 operations with three QMU7 profiles.

Admission rejects duplicate ordinary channels, duplicate same-direction
endpoints and QMU/ordinary overlap on a same-direction endpoint. Opposite RX/TX
directions at one endpoint number are distinct. The executor preserves the
supplied order; it does not discover the correct hardware order.

These checks establish consistency of a declaration, not its truth on a TV.
A selected slot does not identify a physical controller, an omitted operation
does not establish inactivity, and the plan does not certify a complete DMA
inventory. The later hardware adapter must obtain terminal observations and
bind the actual controller profile, accessible mappings and retained resources.
Repeated reads alone would not establish coherent state or ownership.

## Shared time and failure reporting

Admission consumes the request before the first clock callback. Invalid or
spent requests leave the request/report unchanged and invoke no callbacks.
After admission, every child clock check uses the same first/last/budget state.
The budget is 1–5,000,000 ns for the entire sequence, not per controller. Each
child also receives only the remaining budget. A transition sample precedes
each child, and a final sample must pass before aggregate success.

Clock errors, backward motion/wrap and elapsed time at or beyond the budget
stop the attempt. A shared timeout appears as aggregate `DEADLINE`, even though
the child sees its clock callback fail. The exact child result and partial
report remain available. A child failure stops immediately without another
clock callback or a later operation; successful children remain counted if
the following transition/final sample fails.

Reports and their child array reside in caller-provided storage. There are no
allocations, frees, restores, driver locks, transfer callbacks or retries.
Callbacks must themselves be bounded and usable after CPU/IRQ/FIQ exclusion.
The checks cannot interrupt a stalled callback or prove physical elapsed time
when a supplied clock is frozen. Fixed plan and queue-poll limits still apply.

`SEQUENCES_COMPLETE` means that the supplied child operations returned their
scoped success outcomes. It does not mean DMA drain, complete shutdown, safe
memory reuse or launch readiness. At a future terminal loader callsite, every
non-success result must enter the existing no-return park; this pure returning
function does not enforce that callsite.

## Reproduce the public host checks

From the repository root, with Clang available:

```sh
sequence_test_dir=$(mktemp -d)
clang -std=gnu99 -Wall -Wextra -Werror -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/usb_qmu_stop.c \
  tools/owner-handoff/usb_dma_abort.c \
  tools/owner-handoff/usb_terminal_sequence.c \
  tools/owner-handoff/test_usb_terminal_sequence.c \
  -o "$sequence_test_dir/sanitized"
"$sequence_test_dir/sanitized"
clang -std=gnu99 -Wall -Wextra -Werror -O2 -DNDEBUG \
  tools/owner-handoff/usb_qmu_stop.c \
  tools/owner-handoff/usb_dma_abort.c \
  tools/owner-handoff/usb_terminal_sequence.c \
  tools/owner-handoff/test_usb_terminal_sequence.c \
  -o "$sequence_test_dir/optimized"
"$sequence_test_dir/optimized"
```

Both host builds pass **201 cases / 10,252 checks**. The matrix covers mixed
controllers/operations, failures at each observed IO/clock position, partial
writes, transition/final expiry, exact budget boundaries, wrap, spent calls,
invalid/conflicting plans, QMU poll-limit and DMA TX-conflict propagation.

The same matrix passes with the actual GCC 4.8 aggregate kernel object linked
to the previously checked, unchanged QMU and DMA kernel objects under QEMU.
The initial import check stopped at the kernel's `__memzero` helper. After
reviewing its ARM header contract, a separately recorded test-only bridge to
libc `memset` allowed the harness to link without recompiling the object.
Other compiler memory/unwind helpers use libc/libgcc. No stock-kernel service or physical IO runs in this harness.

The aggregate's compiled entry frame reserves 156 bytes plus 36 bytes of saved
registers; this is not a bound on the complete nested call chain. The build uses
`-Werror -Wframe-larger-than=1024`. Its prepared kernel configuration retains
the six previously documented differences from the archived factory config.

The [evidence summary](evidence/mg186-usb-terminal-sequence-2026-11-30.json)
binds source, compiled objects, tests and local archives. Proprietary archived
inputs remain separately held; hashes do not make them available in a clone.
The next integration needs a terminal-safe clock provider, actual hardware
plan acquisition and controller mappings/lifetimes. Other DMA producers and
physical recovery/mute remain separate requirements. All changes remain local;
no TV connection, settings change, sound or deployment occurred.
