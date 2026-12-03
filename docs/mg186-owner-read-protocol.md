# Owner APROC read protocol and the lane-stop race

This checkpoint adds an owner-written firmware callback, an offline patcher
and narrower ownership/stop evidence. The callback supplies an explicit
request ID that the factory read command lacks. It is a development artifact,
not a working hardware read backend or a deployable TV image. No TV access,
RAM handoff, sound, setting change or flash write occurred.

Start with the [tutorial](owner-firmware-tutorial.md), the
[preceding protocol investigation](mg186-aproc-stop-protocol.md) and the
[current handoff](owner-kernel-handoff.md). The
[checkpoint evidence](evidence/mg186-owner-read-2026-11-29.json) records exact
artifacts, tests and remaining assumptions.

The following [host-reader and lane-core checkpoint](mg186-owner-read-host-and-stop.md)
implements the host transaction and bounded lane requests described here.
Physical backends and resident stop integration remain open; this document
preserves the callback and race investigation that justified those components.

## A defined reply instead of a timed copy

The owner callback replaces exactly the 64-byte type-1/command-1 function at
prepared-image offset `0xd70c`. It uses the existing command-record literal,
dispatcher and mailbox helper; it adds no code cave or new memory allocation.
Everything outside that span remains identical to the pinned input.

| Field | Owner protocol v1 |
| --- | --- |
| Request header | `0x101`, as in the existing type-1/command-1 route. |
| Argument 1 | One aligned, approved APROC-visible word address. |
| Argument 2 | A nonzero request ID, called a cookie. |
| Reply word 3 | Completion cookie; zero means not committed. |
| Reply word 4 | The one word read from the target. |
| Reply words 5–6 | Untouched by this callback. |

The callback clears the completion word, executes a zero-operand CP15 barrier,
reads the target once, publishes the data, executes another barrier and finally
publishes the cookie. It preserves the existing mailbox helper's otherwise
unexplained read of `0xf0008904` before each of its three writes. The code
preserves callee-saved registers and stack alignment.

The barrier encoding already occurs in the pinned firmware. The
[ARM1176JZF-S reference, sections 3.2.22 and 6.7.5](https://documentation-service.arm.com/static/5e8e294efd977155116a6ca3)
identifies it as a data synchronization barrier and requires a zero operand.
That architecture reference does not identify this chip's exact CPU or prove
cross-domain mailbox visibility on this SoC. The execution verifier checks the
barrier sites and zero operands, then skips their hardware effects; physical
visibility remains a backend requirement.

This changes the meaning of command 1. **The factory `vReadProc` four-word
wrapper is incompatible.** The patch is separate from normal image preparation
and is not installed in the current owner kernel. It belongs with a matching
owner host implementation, not with an active stock reader.

## Reply completion and request admission are different

A matching cookie addresses response identity. It does not by itself prove
that the request slot can be reused: the firmware commits the reply before its
enclosing IRQ handler clears the pending source. A future host transaction
must keep these two events separate.

The required host contract is:

1. Bind the exact patched image and retain exclusive ownership of both request
   channels, response words and lifecycle. Establish that no inherited request
   is still executing; taking a semaphore alone does not establish this.
2. Approve the target address and its read effects. The callback deliberately
   has no address whitelist, alignment check, abort recovery or timeout.
   An arbitrary peripheral read can stall or have side effects.
3. Allocate a nonzero cookie not used by any request in the ownership period,
   including failed attempts. Reject a cookie already present before submission.
   Do not wrap or reset the sequence while old work could remain.
4. Submit only into a proven admissible request slot. A fresh reply is not
   request-admission evidence, and the factory sender's busy-timeout overwrite
   behavior must not be copied.
5. Read cookie, apply the required host ordering, read data, then read cookie
   again with the required ordering. Accept only if both cookies equal this
   request's ID, with ownership maintained throughout. Data before commit,
   initial cookie matches and cookie reuse cannot establish freshness.
6. Bound the wait. A timeout after submission leaves possible outstanding work;
   retain ownership and require retirement/recovery before reuse. Do not return
   stale data or start another transaction merely because the wait ended.

No production implementation of that complete host contract is claimed here.
The new callback makes it possible to define one without treating a fixed
sleep or undocumented pending-clear relationship as response completion.

## What the factory locks actually cover

The new writer inventory identifies five callers of the ordinary sender.
`vReadProc`, `vWriteProc` and `vAproc_NotifyAdsp` use the access semaphore;
`vAprocCmdSet` and `vAprocCmdInit` use the command semaphore. The second sender's
two direct wrappers, `vAprocCmdOpen` and `vAprocCmdClose`, use the command
semaphore and issue commands 3/4. The known wrappers therefore do not issue
the read command on channel 1, although the firmware dispatcher accepts it.

Both gates are nonrecursive binary semaphores. New execution cases show that
holding both blocks the seven cooperating wrappers before mailbox writes.
Try-locking them in a consistent order can roll back partial acquisition;
calling a stock wrapper while holding its own gate would recurse into that
nonrecursive lock. Tested close-done and SRC consumers can still complete
without those gates. An initially suspected SRC-to-command path was ruled out
by executing its actual mode-2 branch, which writes shared registers instead.

This is not complete ownership. The low-level senders have no locks, exported
raw BIM writes can alter request or reply words, and factory close can delete
the semaphore handles. All such clients and lifecycle changes need exclusion.
The bounded inventory does not prove the absence of arbitrary indirect MMIO
writers. It gives concrete integration requirements for the owner backend.

## A concrete lane-stop race

The factory bank-reconfiguration routine starts at `0x1cf8`. Its active prefix
masks two IRQ-control words, requests all six lanes individually and then zeros
the lane controls. The full routine continues into configuration and re-enables
IRQ controls, so it is not a reusable shutdown operation. A separate selector
value 6 enables the first three lanes together; it does not mean stop six lanes.
The proposed stop adaptation ends **before `0x1db8`**, excluding the subsequent
full-word zeroing, reconfiguration and IRQ reenable.

The three APROC-visible bank bases are `0xf0000c00`, `0xf0000e00` and
`0xf0001000`. They are not established host physical aliases. For each bank:

| Lane | Control offset | Raw enable bit | Raw request bit |
| --- | --- | --- | --- |
| 0 | `0` | 20 | 28 |
| 1 | `0` | 21 | 29 |
| 2 | `0` | 22 | 30 |
| 3 | `0` | 23 | 31 |
| 4 | `0xc` | 20 | 28 |
| 5 | `0xc` | 21 | 29 |

The helper shifts the control right by eight, modifies its normalized fields
and shifts back before writing; the low byte is discarded. It does not preserve
every unrelated bit. Raw bit17 selects between a software-cleared request and
a request polled without that software clear. Neither branch supplies a
certified drained/idle meaning, and the factory polling branch has no timeout.

There is now a demonstrated software race in the instruction model. While
`0xf08` polls lane 3's request bit 31, the actual `0xf994` interrupt path can
clear that same bit in `0x2b34` on pointer inequality, then re-enable lanes 0–2
through `0x2dc8`. The lane wait returns without a modeled hardware clear of
lane3's request, and the stop prefix can finish with lanes enabled again.

This makes local interrupt/rearming exclusion part of the stop algorithm.
The useful next implementation is an APROC-resident, bounded adaptation of
the six-lane masked prefix, with exclusion maintained until the hold boundary.
Its result must distinguish request-bit clearance from independently justified
transfer completion. The factory dirty flag is cleared before the first lane
request, so it cannot serve as proof of success or permission to retry.

## Reproduce the owner patch offline

The public sources are [the callback](../tools/owner-audio/aproc_read_v1.S),
[the patcher](../tools/owner-audio/patch_aproc_read_v1.py) and
[payload-free checks](../tools/owner-audio/test_patch_aproc_read_v1.py).
Python 3 runs the patcher and guard tests; Clang with its ARM target is needed
for the independent assembly-identity test.

```sh
python3 tools/owner-audio/test_patch_aproc_read_v1.py

python3 tools/owner-audio/patch_aproc_read_v1.py \
  --payload /path/to/aproc-prepared.bin \
  --output /path/to/new-aproc-owner-read-v1.bin
```

Paths are placeholders. The input must be the owner's matching 578,048-byte
prepared payload, SHA-256
`b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598`.
The patcher refuses other inputs, preserves its source and creates only a new
output file. The reviewed output SHA-256 is
`48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f`.
No vendor payload is distributed. The generated file is an offline development
artifact; these commands neither load it into a TV nor make it deployment-ready.

The independent [execution verifier](../tools/owner-audio/check_aproc_read_v1.py)
requires Python with Unicorn and the exact patched output. It runs 18 bounded
cases through the actual callback, original helper and complete IRQ/dispatcher
paths. The [eight CLI/API checks](../tools/owner-audio/test_check_aproc_read_v1.py)
also require that payload. All verifier checks remain active under optimized
Python; an existing proof file is never overwritten.

```sh
python3 tools/owner-audio/check_aproc_read_v1.py \
  --payload /path/to/new-aproc-owner-read-v1.bin \
  --output /path/to/new-owner-read-proof.json

python3 tools/owner-audio/test_check_aproc_read_v1.py \
  --payload /path/to/new-aproc-owner-read-v1.bin
```

The cases verify one target load, all three original helper reads, two
zero-operand barrier sites, register preservation, partial-publication states,
both channels and full exception return. Misuse cases demonstrate stale
acceptance from an initially matching or reused cookie. Supplied port-register
values are models and barrier effects are skipped; the cases do not establish read safety or
physical mailbox ordering. The 33 host-ownership and 48 lane-stop comparisons
use separately held exact factory inputs and archives. The kernel is unchanged;
no new kernel execution result is claimed for this callback-only change.

The preceding checkpoint's unavailable historical log text was also recovered
exactly: restoring its known header to the unchanged instruction body reproduces
the original 4,586-byte digest. This additive recovery leaves the earlier
erratum and frozen archives intact; it changes provenance status, not hardware
readiness.

The current kernel, physical mute status and speaker-playback status are
unchanged. Overall replacement-firmware completion remains **approximately 36%**.
