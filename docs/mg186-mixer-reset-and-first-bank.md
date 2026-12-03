# Mixer reset and the first PCM bank

The exact MG186 audio firmware confirms the transport's conditional first-bank
order **1 → 2 → 0**. It also shows why sending a factory mixer reset is not yet
a safe owner-attachment operation: the reset clears **73,728 bytes**, preserves
old host notification values and does not join an interrupted consumer.

These are offline instruction results, not a physical audio test. No TV was
accessed, no sound played and no firmware or owner-kernel Image changed. The
[critical path](mg186-audio-test-critical-path.md) still requires a real startup
or attachment backend before an audible owner-code test can be launched.

## Actual reset extent

The host sends header `(type << 8) | 6`, argument 1 = 3, argument 2 = 0, with
types `0xa`, `0xb` and `0xc` for the three mixers. Its normal startup path then
waits 20 ms and sets the selected enable word. That delay is not an acknowledged
ownership transfer.

The selected firmware callback calls `0xace8`, which resets a ten-word
descriptor and invokes helper `0x3f08`. The helper converts a count of `0x4800`
**words** into `0x12000` **bytes** before reaching the actual fill routine at
`0x64a3c`. The model executes its real stores; it does not substitute libc
`memset` or assume a word-addressed destination.

| Mixer | APROC CPU reset range, end exclusive | Nominal stereo PCM region |
| --- | --- | --- |
| 0 | `0x6bc6f0..0x6ce6f0` | `0x4800` bytes |
| 1 | `0x6c0ef0..0x6d2ef0` | `0x4800` bytes |
| 2 | `0x6c56f0..0x6d76f0` | `0x4800` bytes |

These are APROC CPU byte addresses, not established host physical aliases.
Each clear spans adjacent nominal regions. The finding establishes the write
extent; it does not establish their live users or prove live memory corruption.
Any reset-based attachment must account for the entire actual extent.

Seven bounded cases cover all three reset callbacks, both incoming IRQ
channels, an unmatched argument and a nonzero unaligned fill. Every clear's
store union, byte count and adjacent canaries are checked. The largest case
executes 9,681 instructions, within a 20,000-instruction limit per call.

## Source clearing does not identify a fresh reset

The full IRQ cases clear the incoming source after the reset returns. An
unmatched argument reaches the same source-clear operation without resetting a
mixer. The reset emits no distinct outgoing reply or cookie and preserves all
three old flag words `0x7e0..0x7e2` and consumed-bank words `0x7f0..0x7f2`.
No reset-path barrier or cache-maintenance helper was reached.

Reset also executes inside the IRQ callback. It does not invalidate saved
registers or stack values of a consumer interrupted midway through copying.
That consumer can resume after the reset. A zero bank value, a cleared incoming
source or a fixed delay therefore cannot independently establish a fresh stream.

## What first bank 1 now means

The separate consumer model executes the actual reset, bank-post callback,
consumer at `0xb9b0`, division, CPU copies, metadata helper and shared writes.
After reset, descriptor fields at `+0x14`, `+0x18` and `+0x1c` are zero. A call
with no post returns the empty result without copying.

When bank 1 is posted, the consumer increments `+0x14` before forming the copy
address, copies both planes of bank 1, then stores 1 to `+0x1c`. It publishes
the update flag before publishing the same bank value to the shared consumed
word. Subsequent posts 2 and 0 copy and report banks 2 and 0. Distinct contents
in all six plane/bank blocks and exact source spans distinguish these cases.

This supports the existing `first_bank=1` convention **after verified reset and
exclusive ownership**, and the transport's producer-versus-last-consumed gate.
It does not grant that ownership. In particular, the model explicitly clears
the old flag before each new post; reset does not do that for it. Flag and bank
publication are separate stores, not an atomic snapshot.

## Model boundary and next decision

The reset model uses synthetic byte-addressed RAM and input mailbox words. It
executes the callback, helper and IRQ instructions without callback stubs.
The consumer model executes the copy/cache-helper paths but supplies a 32-byte
cache-line observation, models CP15 effects and gives the cache controller
immediate completion. Neither model establishes concurrent scheduling, cache
or bus visibility, host address translation, peripheral DMA or sound.

Independent source reviews checked both proofs without rerunning them and found
no concrete defect within those limits. The initial reset harness omitted an
actual IRQ metadata store from its allowed-write set; that failed run is
preserved alongside the corrected seven-case result. Production code was not
changed to accommodate the model.

The subsequent static worker trace identifies two conditional boundaries,
described below. It adds no instruction cases or physical validation. Adoption
without reset is the preferred candidate because it avoids the overlapping
clear, provided actual ownership, valid stream history and fresh notification
handling can be established. It is not an implemented protocol yet.

Preservation of the complete inherited DSP arena, CPU handoff, ordered native
IO, notification handling, output control and recovery remain separate work.
This checkpoint adds firmware evidence; it adds no launch-ready audio image.

The [evidence index](evidence/mg186-mixer-reset-and-first-bank-2026-11-30.json)
pins the owner-held input, the sealed scripts/proofs and both independent
reviews. Private archive paths are provenance references, not files distributed
with this repository.

## The worker's disable/status path

The actual frame helper at `0x1c08c` reads enable words `0x144/0x14c/0x6a4`
and publishes mirrored status to `0x145/0x14d/0x6a5`. If its previous local
enabled state was 1 and enable is now zero, it calls the same reset routine in
worker context, then publishes status zero. Subsequent frame processing on this
branch outputs silence instead of reading the original PCM region.

Under a serialized selected worker and exclusive control writers, a fresh
observed status 1 → disable request → fresh status 0 can mark completion of that
worker-context reset. An already-zero status is insufficient: the worker skips
reset if it was already disabled. This route retains the entire `0x12000` clear
and does not establish physical downstream drain or silence of previously
buffered samples. It is therefore not the preferred attachment candidate.

## Adoption without reset

On the inspected normal path, the original PCM banks are copied to intermediate
storage at `0x276b40 + mixer*0x1800`. Later mixing reads that intermediate
storage. Descriptor `+0x1c` is updated after both original source copies, before
the notification wait. Reusing a completed source bank need not wait for all
downstream mixing to finish.

Use `R` for descriptor `+0x14` (selected before copy), `P` for `+0x18` (posted)
and `C` for `+0x1c` (completed copy). A candidate attachment sequence is:

1. Exclude the entire old feeder transaction and all bank-post, reset and
   lifecycle writers, retiring already-issued commands. Preserve the enabled
   stream, geometry and its valid bounded producer history. Mailbox ownership
   alone is insufficient: some factory transfer paths still store/flush PCM
   after posting a bank.
2. With `P` fixed, obtain fresh ordered geometry and `R/C/P` observations and
   wait for `R == C == P`. This requires a serialized selected consumer and the
   normal no-overrun history; equality cannot establish those prerequisites.
3. Continue or transfer actual notification handling. The consumer writes flag
   `0x7e0+mixer` before bank `0x7f0+mixer` and can wait on an old flag. Existing
   `pcm_flow` reads the bank word but does not clear that flag. A native backend
   must retire notifications and establish freshness; polling one word is not
   that protocol.
4. Initialize owner software at `(P+1)%3` and retain all ownership while staging,
   synchronizing and posting complete banks. No reset, enable toggle, PLL change
   or PCM clear is required by this conditional sequence.

The factory's normal producer-versus-cached-consumer gate supports at most two
outstanding banks under correct initialized history and truthful updates.
Without that history, even triple equality is ambiguous: a consumer can have
loaded old `R=0/P=1` before advancing R, while invalid later posts wrap P through
2 to 0. Memory then shows `R=C=P=0`, but saved execution can still copy bank 1.
More repeated scalar snapshots do not repair this missing ownership/history.

Eight normal frame calls process distinct streams serially in the inspected
`DSP Thread` path. The additional direct tail entry to the consumer is a
zero-size probe. Other wrapper callers were not exhaustively classified, so
this is not a whole-firmware nonreentrancy proof. No live stream state has been
accepted on this basis.

The private-descriptor route needs justified host access to those fields.
APROC CPU addresses cannot be treated as host physical offsets merely because
the DSP CPU mapping is identity. A smaller host-shadow alternative is described
below; it avoids making that descriptor alias a prerequisite.

## Prefer the existing host completion state when its history is retained

The actual factory feeder maintains next-producer `N` and cached-completed `C`
fields. Its three normal update callbacks read shared `0x7f0..0x7f2` through the
cache-invalidating host helper, then store the result in the corresponding
cached-completed field. Those shared values originate after the firmware's
source-copy completion store. The owner need not infer a private DSP address
to observe the host's normal completion state.

After the whole last feeder call finishes and all further producer/lifecycle
writers are excluded, `N == (C+1)%3` is a candidate empty-stream boundary. The
required invariant is precise: at most two posted banks remain **unacknowledged
by that host shadow**, with ordered, nonregressing completions in the same valid
initialization. The normal producer-versus-cached-consumer gate supports this
bound. Merely limiting firmware copies still outstanding is not sufficient if
the shadow can lag an entire cycle.

Under that invariant, the modulo equality means zero unacknowledged banks,
and N is already the next owner producer bank. Direct cached-index setters,
initialization/reset paths and bypass producers must also be excluded. Keep
real notification fan-out and flag retirement runnable while waiting; a lost or
delayed update can prevent convergence and must lead to refusal or timeout.
No delay or repeated stale snapshot may be interpreted as success.

This host-shadow route is preferred for the next ownership adapter because it
avoids requiring a new private-descriptor read protocol. It still needs a real
retained lease over complete feeder transactions, lifecycle and notifications;
the earlier cooperative-interface audit found no ready callable lease. The
arithmetic alone is not such an adapter, and no new polling wrapper was added.

## Retain the actual stock arena

The factory code establishes host shared addresses as
`VIRTUAL(P) + 0x493400 + 4*word`, where P is its actual processor image physical
base. PCM geometry word zero is a relative byte offset added to the actual
component-buffer anchor. Matching initialization sets that anchor to physical
work-base plus `0x41000`; it is not an absolute pointer supplied by firmware.
The same affine rule has not been established for private descriptor addresses.

The cold `reserve_dtb.py` creates a new dynamic arena, and its native RAM claim
explicitly rejects a fixed `reg` property. Neither binds an inherited stock
allocation. A separate retained profile must preserve the actual allocation
base/extent, mapping and lifetime; it must never invoke the cold stager's clear.
The current cold profile's 32 MiB size and 16 MiB alignment are not universal
properties of the stock allocation.

The subsequent [retained-memory implementation](mg186-retained-audio-memory.md)
now supplies that separate fixed profile and native lifetime API. It still needs
actual backing provenance and the feeder/notification lease; it does not infer
either from the supplied tuple.

The prior audio model uses candidate `[0x65000000,0x66047c00)` outside the
captured System RAM banks, as explained in the corrected
[handoff memory review](mg186-handoff-dma-and-qmu.md). The archived static size
query establishes `0x1047c00` bytes, but the cited model supplies the base as a
literal. That chain does not establish even a captured historical FBM base,
let alone a fresh current binding or permission to use those addresses.
A retained profile may make an existing exclusion
explicit, rather than necessarily removing additional ordinary RAM.
`FBM_GetPoolInfo` can initialize state and `u4GetDspWorkBuf` can clear memory;
neither is a read-only way to refresh that provenance.

## Reproduce the bounded checks

The public [reset checker](../tools/owner-audio/check_aproc_mixer_reset.py) and
[consumer checker](../tools/owner-audio/check_aproc_mixer_consumer.py) require
Python 3, Unicorn and your own exact prepared payload. The input is 578,048
bytes with SHA-256
`b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598`.
No proprietary payload is included. These scripts execute only the fixed
instruction cases described above; they do not connect to a TV.

From the repository root, choose output filenames that do not already exist:

```sh
python3 tools/owner-audio/check_aproc_mixer_reset.py \
  --payload /path/to/aproc-prepared.bin --output /tmp/mixer-reset-proof.json
python3 tools/owner-audio/check_aproc_mixer_consumer.py \
  --payload /path/to/aproc-prepared.bin --output /tmp/mixer-consumer-proof.json
python3 tools/owner-audio/test_aproc_mixer_checkers.py
```

The last command needs no firmware and checks input/output refusal and proof
preservation. Inputs must be regular files, with symlinks refused; FIFO inputs
cannot block waiting for a writer. A proof is created exclusively after the
model succeeds. Existing outputs, including dangling symlinks or files created
while the model runs, are preserved. Behavioral checks use explicit exceptions
and remain active under Python optimization. An IO failure while writing a new
proof can leave a partial file; no success is printed and the file is not reused.

The public versions passed all seven reset and four consumer cases with Python
3.9.6 and Unicorn 2.1.4. Their proof contents match the sealed originals except
for the checker digests. Model definitions and case bodies also retain AST
identity with the reviewed originals. Fourteen file/CLI guard groups, each
applied to both checkers, pass in normal and optimized Python. The actual
instruction models were run under normal Python; the optimized run covers the
guards, not a second firmware execution.
