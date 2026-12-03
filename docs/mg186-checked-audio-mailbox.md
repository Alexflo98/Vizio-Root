# Preserve PCM state when command submission fails

The playback flow now uses a fallible mailbox interface. Previously its write
and barrier callbacks returned `void`, so a native backend could not report an
uncertain write before the flow advanced to the next bank. The new checked
transaction stops at the first failure and distinguishes an untouched mailbox,
possibly partial payload and possibly posted trigger. The existing legacy
`owner_aproc_queue_bank` remains unchanged for its existing callers and evidence.

[`aproc_mailbox_checked.c`](../tools/owner-audio/aproc_mailbox_checked.c) is the
portable transaction; [`pcm_flow.c`](../tools/owner-audio/pcm_flow.c) now calls it
directly. This is an implementation step toward the retained audio backend, not
a hardware backend or successful playback. Host tests and execution of the exact
compiled ARM objects pass, with all hardware callbacks modeled.

## Preserve uncertainty at the callback boundary

The checked read takes an output pointer and returns a status. Writes and
barriers also return a status. Zero means the operation met its contract;
nonzero means failure, potentially after a side effect. The bounded wait returns
zero to continue, a positive value to cancel, or a negative IO failure.

For mixer/bank IDs 0..2, the transaction reads busy at offset `0x920`, writes
header `((0xa+mixer)<<8)|6` at `0x880`, argument 2 at `0x884` and the bank at
`0x888`, orders that payload, writes trigger 1 at `0x920`, then performs a final
ordering step. At most 201 status reads and 200 waits occur. Each native callback
must itself be bounded; these counts do not create a wall-clock deadline.

The returned report contains status, the exact failed callback result, stage,
read/wait counts and separate attempted/completed masks for writes and barriers.
An attempted bit is set **before** the callback. Completion is recorded only on
zero return. This records calls and their reported outcomes; it cannot prove
whether a failed device write physically took effect.

| Outcome | Meaning |
| --- | --- |
| `INVALID` | Inputs refused before callbacks |
| `BUSY`, `CANCELLED`, `IO_ERROR` | No write attempted; retry requires still-valid ownership |
| `DIRTY` | At least one payload write attempted; trigger not attempted; no rollback established |
| `POSSIBLY_QUEUED` | Trigger attempted and its write or following ordering step failed |
| `QUEUED` | All writes and both ordering steps reported success |

Neither `QUEUED` nor a completed trigger bit proves DSP acknowledgment, bank
consumption or audible playback. The report is returned by value; invalid input
returns deterministic zero counters/masks with the validation stage, not a
partially initialized output object.

## Advance the PCM bank only on checked success

`owner_pcm_io.mailbox` now uses `owner_aproc_checked_io`. This is a source/ABI
contract change despite the similar pointer-sized structure layout. Existing
void-return callbacks must not be cast into it. All clients must rebuild with
the new header; the inspected source tree has only the flow test as a caller,
with no native production initializer yet.

The flow preserves its bank, frame count and pending data on every failed
submission. Failures before a write remain retryable. `DIRTY` latches
`OWNER_PCM_MAILBOX_FAULT`; `POSSIBLY_QUEUED` latches
`OWNER_PCM_SUBMISSION_UNCERTAIN`. Subsequent valid pushes return the corresponding
fault without callbacks, staging, bank advancement or automatic resend. The
software init function is not a hardware recovery operation and must not clear
a live fault without external stopping/resynchronization.

`accepted_bytes` still includes input copied into the pending bank before the
error. A caller must honor it even when submission fails. Only checked `QUEUED`
advances the bank once and clears pending state.

The staging arena must remain ordinary CPU memory. The eventual retained WC
mapping needs aligned ordered copies through `sync_pcm`; passing it to the
byte-oriented PCM stager is not supported. Shared completion/notification
ownership is also still a separate backend obligation.

## Offline validation

The checked mailbox passes 60 scenarios / 5,645 checks under ASan/UBSan and an
optimized build. They cover every write/barrier failure, effects before error,
exact callback prefixes, outcome masks, bounded polling and admission refusals.
The migrated flow passes its 45 existing streaming scenarios plus 78 checked
failure scenarios, including full/partial/pending input boundaries and repeated
calls after a latched fault. Those harnesses perform 729,865 flow calls per run.
The unchanged legacy mailbox separately passes its 14,756 cases once.

The configured GCC 4.8.5 build compiles the checked mailbox, changed flow and
unchanged PCM stager as actual kernel objects. The same two test harnesses link
those objects without recompiling their bodies and pass under ARM Linux-user
emulation with unchanged counts. An independent comparison verifies all seven
executable/read-only section checks across the two executables, applying only
the eight expected ABS32 relocation instances. Callbacks and libc services are
userspace models; stock kernel services, caches and hardware do not execute.
The prepared configuration retains six recorded differences from archived stock.

Source/test review found no concrete defect. The
[evidence index](evidence/mg186-checked-audio-mailbox-2026-11-30.json) records
exact source, native object, linked-byte and run identities. No TV access,
register operation, module/Image build or sound test is part of this work.

From `tools/owner-audio`, the focused host checks can be reproduced with:

```sh
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_mailbox_checked.c test_aproc_mailbox_checked.c \
  -o /tmp/test-checked-mailbox
/tmp/test-checked-mailbox
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror pcm_flow.c mix_transport.c aproc_mailbox_checked.c \
  test_pcm_flow.c -o /tmp/test-checked-pcm
/tmp/test-checked-pcm
```

This transaction can now be connected to a retained-memory copy/backend adapter.
It does not implement that adapter, completion-event retirement, physical
allocation binding, first-bank ownership or output setup.
