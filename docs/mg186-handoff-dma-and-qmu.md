# MG186 handoff DMA review and bounded USB queue stop

November 30, 2026. This offline checkpoint identifies a missing handoff
requirement and implements one bounded USB queue operation. It does not add a
live backend or change the owner Image, loader, TV or flash. The source and
archive bindings are in the [evidence summary](evidence/mg186-usb-qmu-stop-2026-11-30.json).

## Why the memory inventory needs more than framebuffer pools

The package assembler already protects the low-memory range, inherited display
tables/surfaces, device-tree reservations and supplied supplemental spans. The
stock allocator also keeps allocated module, stack and staging pages distinct
before the jump. Those facts do not stop peripherals from writing after the
new kernel starts reusing ordinary RAM.

The reviewed source paths map USB request pages, Ethernet packet buffers and
MMC scatter/gather pages for DMA; they also allocate controller descriptors.
These allocations are not all in the factory framebuffer manager (FBM). Parking
CPUs and masking interrupts in the handoff does not stop those DMA engines.
Module references preserve module lifetime, not device inactivity.

The static FBM review pins 11 factory functions and 15 source dependencies. Its
printer examines 116 rows of 40 bytes (4,640 bytes); the separate OSD table has
a different layout. Audio metadata, its cached translations and the APROC map
can inform a later partial pool inventory. They cannot enumerate every DMA
buffer. `FBM_GetPoolInfo` can invoke initialization, and `u4GetDspWorkBuf` can
program registers and clear memory, so neither is a read-only collection call.
Address translation also consults a mutable registry; arbitrary pool addresses
must not be converted by a guessed constant subtraction.

The audio candidate `[0x65000000,0x66047c00)` and recorded graphics span
`[0x471f5000,0x4eec0000)` fall outside the archived System RAM banks.
A subsequent provenance check found that the cited audio model supplies
`0x65000000` as a literal candidate; that chain does not establish a captured
FBM allocation base. The archived static size query does establish `0x1047c00`.
Do not promote candidate exclusion into a current live allocation binding.
Reserving these constants again would not close the ordinary-RAM DMA gap.
Current controller ownership and a justified stop/drain or retention protocol
are the relevant next requirements. A full permanent reservation of every
stock module page is likewise not justified by the module's transition-tail
lifetime alone.

## What the candidate USB binary establishes

The inspected packaged `mtk-hcd.ko` has SHA-256
`269ce90cdcaa276d7faa9837cdacc44550e73c5af4ca8ab2887916220138df0d`.
It is a candidate archived module: the scoped search did not find a matching
live-module hash. This checkpoint does not identify the currently running USB
driver or the active hardware inventory.

Eighteen exact instruction-site checks and the callback relocation/dispatch
chain establish the following within that candidate and the pinned stock kernel:

- `MUC_stop` only conditionally logs. The driver's stop slot points to it, and
  the inspected `usb_remove_hcd` path calls that slot. This callback supplies no
  DMA stop operation.
- QMU code is present even though the saved configuration does not expose the
  corresponding option. The compiled profile has four receive queues and one
  transmit queue. Ordinary DMA uses seven channels with QMU or eight without it.
- `QMU_stop` reads the selected queue CSR, tests ACTIVE (`0x8000`), writes STOP
  (`4`) when active, and repeats until inactive. It has no timeout. Its 76 bytes
  have SHA-256 `30c019f2020311428eb40eb214d2687b159813fd45b4834318d6a98497f4377c`.

The selected receive CSR offsets are `0x810 + 16 * (endpoint - 1)` for RX1–4;
TX1 uses `0xa00`. These are offsets from an independently verified controller
mapping, not physical base addresses. The factory routine loads its base from
the controller object's offset `0x190`.

### Follow-up: normal removal and ordinary DMA have additional contracts

The logging-only stop callback does **not** establish that every normal USB
removal leaves DMA active. A subsequent exact-byte review follows stock
`usb_remove_hcd` through root-hub/child disconnect, endpoint disable/flush and
the candidate driver's dequeue callback before the final stop callback. The
current owner handoff does not perform that normal teardown.

For an ordinary active transfer, the candidate's dequeue path releases its
DMA channel before returning the URB. The USB framework permits the recipient
to free, change or resubmit a returned URB. This supports a synchronous-abort
software contract; it is stronger evidence than the name of a status flag.
The candidate release clears the selected interrupt when present, writes the
channel control to zero, clears the endpoint DMA controls and marks software
state free. It performs no separate drain-acknowledgment wait.

The archived generic Mentor HSDMA implementation likewise treats channel abort
as synchronous, but its TX sequence differs: it clears DMA enable before DMA
mode, citing a programming guide, then clears channel control/address/count.
The MTK candidate clears control first and masks the TX bits together. Matching
register offsets alone do not justify substituting that other implementation's
ordering or claiming a matching IP revision/errata contract.

The candidate enqueue, dequeue and interrupt paths share a controller lock,
but completion callbacks can run after that lock is dropped. QMU dequeue gives
back URBs before its later unlocked, potentially unbounded queue-disable call.
Consequently a lock by itself is not complete submission/callback exclusion,
and invoking normal removal does not automatically integrate the bounded owner
QMU operation. These are concrete ordering requirements for an adapter.

The [follow-up evidence](evidence/mg186-usb-dma-ownership-2026-11-30.json)
separates the positive framework contract from the unresolved controller-wide
ownership, physical IP identity and memory-reclamation claims. It adds static
instruction/relocation checks only, without a device operation or new backend.

## The new owner component

[`usb_qmu_stop.c`](../tools/owner-handoff/usb_qmu_stop.c) and its
[public contract](../tools/owner-handoff/usb_qmu_stop.h) implement that operation
through read, write and monotonic-clock callbacks. Only RX1–4 and TX1 are admitted.
A request allows 1–128 status reads and a requested budget of 1–5,000,000 ns.
These are software bounds, not established physical timing requirements.

An admitted request is consumed before any callback and remains consumed on
every outcome. Time is checked before and after each register operation;
backward/wrapped time, callback errors, deadline expiry and poll exhaustion
refuse further progress. An expired inactive observation still fails. After
the last permitted ACTIVE read, the core refuses another STOP, so at most 127
writes are attempted. A one-read request is observation-only.

The report distinguishes initial inactivity from inactivity observed after a
STOP attempt, retains the last successful status read, and counts attempted
operations even when they fail. Invalid or repeated requests preserve the
report and make no callbacks. A write error may already have changed hardware.

The caller must already own the controller, queue, submission and IRQ state,
serialize the request, keep descriptors/buffers/mappings alive and provide
bounded callbacks. A clock check cannot interrupt a stalled callback. Every
outcome retains resources; the core does not restore registers or authorize
reclamation. ACTIVE clearing is not proof of bus drain, ordinary DMA idle,
full-controller inactivity or handoff readiness.

## Validation and its limits

| Check | Observed result | Scope |
| --- | --- | --- |
| Host ASan/UBSan and optimized builds | 958 cases / 868,159 checks per build | Scripted register, time and failure callbacks |
| GCC 4.8 kernel object under ARM QEMU | Same 958 cases / 868,159 checks | Exact new object with modeled callbacks and userspace compiler helpers |
| Actual candidate `QMU_stop` instructions under Unicorn | 30 returning traces and five instruction-bounded busy traces | Modeled queue status; no USB hardware |
| Owner object versus candidate | All 30 returning register traces match; all five bounded busy traces match a prefix | Owner refuses after 128 reads / 127 writes while the candidate keeps looping |
| Independent final source review | No concrete defect found | API, failure ordering, bounds and stated limits |

Coverage includes every poll cap, all supported queues, every callback-failure
position in the maximum-length trace, clock expiry/backward motion/wrap,
partial write effects, late inactivity and spent-request behavior.

The kernel object uses the saved GCC 4.8 build flags and prepared 3.18 headers.
Its SHA-256 is `9193182b88d5dd442c7f6fad45e4ad9290c1c0a1189e143b71f2537021850497`.
The prepared configuration retains six previously recorded differences from
stock; it is not asserted to be the exact factory configuration. The object
imports `memset` and `__aeabi_unwind_cpp_pr0`; the execution harness resolves
these through userspace libc/libgcc. The first build succeeded but an overly
strict zero-import check failed. That result and the corrected, explicit import
review are both retained. The algorithm was not changed to satisfy the check.

No new object is linked into the owner Image, stock module or launcher. No
physical controller base, MMIO ordering, active queue inventory, producer
exclusion or DMA-drain guarantee was established by these tests.

## Reproduce the public host checks

From the repository root, using a C compiler with sanitizer support:

```sh
clang -std=c99 -Wall -Wextra -Werror -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/usb_qmu_stop.c \
  tools/owner-handoff/test_usb_qmu_stop.c -o /tmp/test-usb-qmu-stop
/tmp/test-usb-qmu-stop

clang -std=c99 -Wall -Wextra -Werror -O2 -DNDEBUG \
  tools/owner-handoff/usb_qmu_stop.c \
  tools/owner-handoff/test_usb_qmu_stop.c -o /tmp/test-usb-qmu-stop-opt
/tmp/test-usb-qmu-stop-opt
```

These tests require neither proprietary inputs nor a device. The separate ARM
and candidate-instruction comparisons retain their scripts, commands, input
digests and outputs in local evidence; proprietary inputs are not published.
Archive hashes identify that retained evidence, not publicly downloadable files.

## Next integration requirement

### Ordinary DMA abort implementation

The subsequent owner [`usb_dma_abort.c`](../tools/owner-handoff/usb_dma_abort.c)
implements the candidate's register sequence with explicit read8/read16/read32
and write32 callbacks. The verified endpoint getters return nine including EP0,
so the API admits endpoints 1–8 and a separately bound seven/eight-channel
profile. It preserves aligned 32-bit read/modify/write operations for interrupt
acknowledgment and the upper-halfword endpoint CSR.

The selected channel is disabled before the optional TX conflict scan, matching
the candidate's ordering. A conflicting active TX channel returns an error in
place of the factory panic. At most 15 register operations occur (12 reads and
three writes), with monotonic time checks before/after every callback and a
requested budget no greater than 5 ms. An admitted request stays consumed on
every outcome. Errors preserve observed status and attempted-write evidence;
a failing write may already have taken effect.

`SEQUENCE_COMPLETE` describes completion of this operation sequence. The owner
core deliberately does not clear the vendor channel bitmap, mark a channel
FREE, give back a transfer or release any buffer. Controller identity, mapping,
submission/IRQ/PM exclusion and all resource lifetimes remain caller obligations.
There is no live backend and no new independent DMA-drain acknowledgment.

Host sanitizer and optimized builds each pass 2,168 cases / 185,452 checks.
The exact GCC 4.8 kernel object passes those cases under ARM QEMU. It imports
`memcpy`, `memset` and ARM unwind support; the harness uses libc/libgcc for those
helpers. The initial import gate rejected the newly observed `memcpy` after
successful compilation. That failure is retained; validation resumed with the
same object after the dependency review, without recompiling it or changing the
source. Prepared configuration differences remain explicit.

The actual archived ARM release routine completes 11 modeled cases and reaches
the intercepted panic path in two deliberate conflicts. Both the host owner
binary and exact kernel-object ARM executable match all 13 register traces,
including widths and conflict prefixes. The latter returns `TX_CONFLICT`
instead of panicking. An independent final source review found no concrete
defect. Vendor software allocation updates remain separate from MMIO parity.

Reproduce the public callback-model checks from the repository root:

```sh
clang -std=c99 -Wall -Wextra -Werror -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/usb_dma_abort.c tools/owner-handoff/test_usb_dma_abort.c \
  -o /tmp/test-usb-dma-abort
/tmp/test-usb-dma-abort
clang -std=c99 -Wall -Wextra -Werror -O2 -DNDEBUG \
  tools/owner-handoff/usb_dma_abort.c tools/owner-handoff/test_usb_dma_abort.c \
  -o /tmp/test-usb-dma-abort-opt
/tmp/test-usb-dma-abort-opt
```

The [abort evidence](evidence/mg186-usb-dma-abort-2026-11-30.json) binds this
implementation, exact-object execution and separately saved candidate traces.

Continue with whole-controller ownership and transition integration. QMU
queue status cannot cover ordinary DMA channels, queued submissions or IRQ
rearming. Preserve uncertain descriptors and buffers until an independent drain
or recovery contract permits release. Ethernet and MMC/MSDC require their own
evidence as well. Only then can complete memory protection and launch/recovery
integration be claimed. The offline autonomous goal remains active; owner audio
playback and independent replacement boot remain unproved.
