# Owner read host core and bounded lane requests

This November 29, 2026 checkpoint implements the host half of the
[owner read protocol](mg186-owner-read-protocol.md) and a separate bounded
APROC lane-request core. Both are verified offline. The host core is linked
into a new owner-kernel Image; the lane core still needs a resident entry and
terminal park. No TV connection, new handoff, audio output or setting change
occurred. [Machine-readable evidence](evidence/mg186-read-stop-2026-11-29.json)
records the input hashes, results and remaining requirements.

## A read transaction with an explicit lifetime

[aproc_read.c](../tools/owner-audio/aproc_read.c) supplies initialization,
one-word reads and separate retirement. Its
[header](../tools/owner-audio/aproc_read.h) defines the backend obligations.
The exact accepted firmware is the preceding owner-read-v1 payload, SHA-256
`48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f`.
No normal preparation path installs that payload automatically.

Initialization copies the operation table and records the lease and first
nonzero cookie. It makes no hardware claim. Before a read, the backend must
validate that exact deployed image, the actual session object's unique lease,
an aligned target with understood read effects, and independent admission of
both request streams. Cooperative producer gates alone do not establish those
conditions. The guard runs before each callback and before publishing a usable
state; it must also enforce the whole-operation deadline.

The transaction then:

1. Samples the old reply cookie and refuses a candidate already present.
2. Consumes the candidate before any possible frame write. Submitted cookies
   never wrap or become available for retry.
3. Writes command `0x101`, address and cookie, applies the backend barrier,
   and posts the request once.
4. Waits within the supplied poll bound for its cookie. Zero and the original
   baseline may be intermediate observations; a third nonzero cookie is a
   protocol error.
5. Samples cookie, barrier, data, barrier, cookie. It publishes the caller's
   value only if both cookies match and the final guard still succeeds.

Success ends in `REPLIED`, not `READY`. The cookie commits before the firmware
IRQ source acknowledgement. `owner_aproc_read_retire` therefore invokes the
separate admission/retirement contract before another read can begin.

```mermaid
stateDiagram-v2
    READY --> ACTIVE: Read begins
    ACTIVE --> READY: Target denied or admission busy/cancel, final guard passes
    ACTIVE --> REPLIED: Ordered reply and final guard pass
    ACTIVE --> POISONED: Operational error or submitted timeout
    REPLIED --> ACTIVE: Explicit retirement
    ACTIVE --> READY: Retirement passes with cookies remaining
    ACTIVE --> EXHAUSTED: Retirement passes after final cookie
```

Post-submission cancellation, timeout, IO uncertainty, changed cookies or lost
ownership poison the session. A late reply does not reopen it. There is no
automatic retry, release, reset or recovery API. Caller output remains unchanged
on failure; diagnostic raw samples have separate validity flags and are not
successful replies. Other operational preflight failures, including image
mismatch, failed admission/IO callbacks and an initial stale-cookie collision,
also poison the session before a frame write. Once the final `UINT_MAX` cookie has been consumed and
retired, the session becomes exhausted instead of wrapping to zero.

Poll budgets are 1–1024, with no extra wait after the last poll. These bounds
cannot interrupt a stuck callback or bus instruction. Session state rejects
synchronous reentry; the caller still needs real concurrency exclusion. Do not
copy, reset or reseed a session to evade consumed-cookie or poisoned state.

## What the tests establish

The independent public host harness passes under ASan/UBSan and an optimized
build: **9 behavior groups, 50 callback fault injections and 53 reentry
boundaries per run**. Tests cover copied callback/context binding, the actual
session/lease identity, every reached callback failure boundary, effects before
write errors, partial/foreign/torn replies, final-guard failures, bounded loops,
separate retirement and exhaustion. These are source-core tests with a modeled
backend, not proof of Linux locking or mailbox hardware behavior.

The new isolated kernel links **23 audio components, 61 global audio functions
and the same 12 exported helpers**, without an audio initializer. Prior clock,
PLL, mute, IO and reservation objects remain byte-identical. Its Image SHA-256
is `43631357ed1323ff65a9b879354d9296f7a305f554e453561f582509a15175e9`.
It retains an old initramfs and has no fresh trial bindings: **never deploy it**.
The lane core is deliberately separate from this host kernel because its IO
addresses and execution context belong to APROC.

A separate **16-case paired test** executes the actual host code from that
Image against the actual patched APROC callback, helpers and IRQ paths. It
includes 40 host API calls and 12 APROC IRQ executions, with real linked
`memcpy` and `memset`. Cases cover immediate/delayed/partial replies, cookie
commit before source ACK, independent retirement, initial collisions, late
completion after timeout, actual other-channel overwrites, torn sampling,
final-guard loss, uncertain writes, deadline expiry and final-cookie exhaustion.
The 40-field structure layout comes from an object compiled by the same ARM
toolchain. Mailbox sharing, visibility, callback timing, ownership and admission
are explicit synthetic models; source ACK never grants admission by itself.
The initial verifier expected `__memzero`, but this compiler calls `memset`.
The coverage requirement was corrected to the actual path without stubbing a
memory helper or changing the core.

## A bounded lane-request operation

[aproc_lane_stop.c](../tools/owner-audio/aproc_lane_stop.c) adapts the identified
factory prefix, stopping before full control-word zeroing, reconfiguration and
IRQ reenable. It processes three banks with six explicit lanes each and a
1–1024 poll budget for each lane. IO uses **absolute APROC-visible addresses**;
these values are not established host MMIO aliases.

For each bank it clears the observed two source-mask fields. For each lane it
reproduces the enable/request update and samples raw bit 17. One branch performs
a fresh read and clears the request in software; the other leaves clearing to
something outside this helper. Both branches then poll the selected request
bit. The report preserves which branch ran, valid observations, poll counts,
completed lanes and partial/uncertain writes. Failed read output is not accepted.

The result `OWNER_LANE_REQUESTS_CLEAR` means all 18 selected requests were
observed clear and the final guard passed. It does not establish final enable
readback, request acceptance, stable hardware state, cache completion or bus
drain. In particular, the preceding actual factory-IRQ trace shows another
software path clearing lane 3 and rearming lanes 0–2. The new backend must
prevent that path from running throughout the operation and afterward.

**967 public sanitizer cases** cover the branches, cumulative masks, budgets,
every guard/read/write failure boundary and uncertain writes. **62 private
comparisons** match the compiled owner core's raw IO against frozen actual
factory instruction traces: eight branch combinations and 54 timeout prefixes.
The archived per-bank traces have independently seeded mask words; the replay
does not claim a cumulative physical register model. Public tests separately
exercise cumulative mask preservation.

The freestanding ARMv6 compile also identifies integration requirements: this
compiler's report is 668 bytes, core stack use is 736 bytes before callbacks and
helpers, and the object references `__aeabi_memclr8`, `__aeabi_memcpy4` and a
12-byte constant table. Copying just function text or borrowing an assumed tiny
IRQ stack would omit required runtime storage.

## Place the resident extension deliberately

Two new executions of actual reset/runtime code stop before main. Each executes
220 instructions and 57 stores. Poisoned unloaded RAM demonstrates that this
startup prefix does not blanket-clear the runtime workspace. The prepared
payload's `0x8d200` length is not a free-space boundary: runtime writes and
stack/heap metadata extend beyond it. The observed IRQ/SVC stack tops also do
not establish their full extents.

The proposed next extension is a new 128 KiB suballocation at APROC virtual
`[0x01800000,0x01820000)`. Under the existing base-relative convention it maps
arithmetically to owner-arena offsets `[0x01841000,0x01861000)`, beyond the
known `0x1047c00` factory pool and within the 32 MiB owner reservation. The CPU
table gives this section the same attributes as other low-memory sections.
These facts support the offline layout; actual SoC decode, cache visibility and
exclusion from other allocators/DMA remain unverified.

A defined one-instruction command-3 no-op slot can branch to that region without
overwriting its neighbor. The next implementation must pin that slot, the
dispatch table, full patched image and separately linked extension. Adding the
stop patch changes the full-image digest: today's host read core must reject
it until an explicit version/binding update is built and revalidated.

Do not enlarge the ordinary contiguous image over existing dataport/shared
regions. Stage the extension separately into its checked suballocation after
the whole-arena clear, while ownership, physical mute and processor hold are
established. Verify all bytes and required visibility before release.

The resident entry must mask IRQ and FIQ, switch to its owned stack, run the
bounded lane operation, publish an explicitly terminal result even on failure,
and remain in a local park loop. It must never return to the dispatcher or
restore ordinary worker execution. Because the enclosing IRQ epilogue will not
run, source acknowledgement/pending clearance may never occur. This terminal
transition needs its own host state; ordinary read retirement is unsuitable.
A mailbox cookie identifies publication, not physical drain. A rich RAM report
additionally requires justified cache and visibility handling.

These are the concrete next implementation requirements. No resident stop
wrapper, extension staging path, physical backend or new combined payload is
delivered by this checkpoint.

## Run the public tests

From the repository root, with Clang and sanitizer support:

```sh
clang -std=c99 -Wall -Wextra -Werror -pedantic -O1 -g \
  -fsanitize=address,undefined tools/owner-audio/aproc_read.c \
  tools/owner-audio/test_aproc_read.c -o /tmp/test-aproc-read
/tmp/test-aproc-read
clang -std=c99 -Wall -Wextra -Werror -O1 -g \
  -fsanitize=address,undefined tools/owner-audio/aproc_lane_stop.c \
  tools/owner-audio/test_aproc_lane_stop.c -o /tmp/test-aproc-lane-stop
/tmp/test-aproc-lane-stop
```

Neither test needs a TV or proprietary payload. Exact factory and linked-kernel
comparisons require separately retained owner-held inputs; published hashes
identify those results without redistributing the artifacts.
