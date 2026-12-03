# What is required for an audible owner-code test

The November 30 audit found no launch-ready owner-audio test image. The owner
now permits audible testing; the earlier nighttime quiet-only preference is no
longer the constraint. No new TV operation or sound occurred during this audit.

The concrete integration gap is larger than a missing test invocation. A scoped
production-source search finds no caller of `owner_aproc_boot_run` or
`owner_pcm_flow_push` outside their definitions and tests. The latest
[initial-staging checkpoint](mg186-initial-audio-staging.md) explicitly has no
audio initializer, and its old diagnostic boot metadata makes that Image
unsuitable for deployment. The [PCM API](../tools/owner-audio/pcm_flow.h) still
requires real bank ownership, shared-memory/cache operations and mailbox IO.

## Four different possible proofs

| Route | What audible output would establish | Current missing link |
| --- | --- | --- |
| A: owner kernel initializes DSP and plays PCM | Owner startup and speaker path on this board for the tested attempt | Justified processor transition, real initializer, runtime PCM backend, first bank, routing/gain/unmute, safe handoff and recovery |
| B: owner kernel attaches to inherited DSP | Owner host-side audio using the retained factory DSP state | Actual ownership transfer and a verified fresh stream/bank boundary, plus native IO, preserved arena and safe handoff |
| C: owner transport runs under the stock kernel | An intermediate physical test of the owner's transport code | Genuine cooperation with the factory feeder, stream/arena lifetime and first-bank establishment |
| D: a tone through the original stock ALSA driver | Factory speaker/routing baseline | A prepared attended playback attempt; prior physical evidence covers registration/control inspection only |

These results are not interchangeable. Generating samples in a new userspace
program while the vendor driver handles conversion and transport remains D.
Successful register reads or the mute-only diagnostic establish none of these
playback results.

## Why the apparent stock-kernel shortcut is not ready

A focused static review inspected 24 exact factory function spans totaling
8,284 bytes, their export/relocation records and prior semaphore/worker evidence.
It found no supported callable interface granting the combined lease required
by route C:

- Named stream allocators and the MultiPCM wrapper are unexported software
  selectors. Their slot-byte tests/updates do not provide atomic ownership;
  fixed ALSA initialization bypasses them.
- `AUD_PlayMixSndRingFifo` activates the factory feeder. Ordinary ALSA calls
  therefore use the vendor converter and transport.
- Stop waits for a real worker acknowledgment, but its loop is unbounded and
  its semaphore is released before return. It does not return a retained
  stream/bank lease. Other initialization/play paths can rearm the stream.
- Initialization resets software producer/consumer fields and issues a
  reset-like mixer command followed by a delay. Those observations do not
  establish a fresh firmware acknowledgment or transferable initial bank.
- Serializing mailbox commands alone does not exclude another writer's
  earlier PCM stores or give ownership of the arena and stream lifecycle.

This is a scoped negative result, not a claim that no other factory interface
could exist. It rules out treating the inspected calls, symbol addresses or
`request_mem_region` as an off-the-shelf cooperative owner-transport adapter.
No existing API has been patched and no factory code has been run by this audit.

The separate stock baseline assessment found that even opening a PCM stream
can initialize output pads and unmute before user samples are submitted.
`AUD_Init` polls state `0xa`; after 500 iterations it logs and continues rather
than timing out. Nonblocking userspace IO therefore cannot guarantee bounded
driver initialization. The exact module also selects its vendor stream using
PCM device number alone, so card/substream metadata does not establish a unique
mixer. These are reasons to prepare an attended baseline deliberately, not to
present it as a harmless control query or an owner-audio result. No playback
helper or live attempt was added by this audit.

## Next direct audio investigation

The [actual reset and first-bank trace](mg186-mixer-reset-and-first-bank.md)
now establishes the command arguments, a 73,728-byte overlapping clear and
conditional copied/reported banks 1 → 2 → 0. Reset preserves old notifications
and supplies no unique completion; it can interrupt and return to an older
consumer operation. An isolated reset wrapper is therefore not the next
implementation. A subsequent static trace identifies a worker-context disable/
reset/status boundary and a preferred conditional adoption path without reset.
The latter waits for the final posted bank to finish, under real producer
exclusion, valid bounded history, retired commands and serialized consumption.
Matching cursors alone is insufficient. The preferred next adapter can instead
use the existing host next-producer and cached-completed fields, under the
stronger bound of at most two posts unacknowledged by that shadow and ordered
completions. This avoids private DSP descriptor reads. A genuine complete feeder/
lifecycle lease, actual update-flag/IRQ transfer and stock-allocation binding are
the next concrete dependencies; `pcm_flow`'s bank-word read does not retire the
firmware's flag, and the current dynamic arena cannot serve as an inherited pool.

The [new retained-memory API](mg186-retained-audio-memory.md) supplies a separate
fixed-resource path without clearing or initializing contents. It is ready to
receive independently established allocation identity, but does not discover
that identity, implement the stream lease or make shared writes coherent.

A retained DSP would avoid reloading
its image, clearing its entire DSP arena and retuning PLLs for this particular test. That
is a hypothesis to verify, not an implemented attach mode.

The investigation must show whether a fresh completion can establish ownership
of the three banks without guessing from a stale consumer value or waiting an
arbitrary delay. If supported, the next implementation is the actual attach/
runtime IO path and a bounded PCM test caller. If unsupported, record the exact
missing protocol condition rather than constructing another success-shaped
callback wrapper.

A selected PCM-buffer reset is not automatically excluded by that proposal:
its actual write range, affected mixers and ownership/completion semantics need
to be established. It must not be assumed to touch only the selected stream
merely because the host command carries a mixer number.

Native output still needs controlled routing, gain and amplifier/codec state.
Audible testing is permitted, but that does not replace startup ordering or a
recoverable failure path. A physical attempt also needs a fresh correctly bound
image/package and an owner observation cue before launch.

## Handoff work remains a separate dependency

Ethernet memory coverage matters to the current RAM-reusing warm-handoff route,
but it is not an inherent prerequisite to C or D, and does not wire audio. The
new ring-inventory decoder is deferred at design only while the direct audio
protocol is investigated. Its static findings remain preserved; no decoder was
implemented or tested.

Existing `reserve_dtb.py` reserves the DSP arena; it does not restrict the whole
owner kernel to fresh stock-owned pages. The mute assembler preserves captured
RAM and supplied exclusions, with fixed low kernel/page-table output. A design
that retains all old RAM and boots solely in a separately owned arena would
require new allocator, image and handoff integration. It is not an available
flag or a justification for ignoring DMA coverage.

The [current handoff](owner-kernel-handoff.md) and
[tutorial](owner-firmware-tutorial.md) report these gaps separately from passing
component tests. There is no supported completion percentage or promised date
for an audible owner-kernel result.

The [audit evidence](evidence/mg186-audio-test-critical-path-2026-11-30.json)
records the scoped production-symbol search, relevant source contracts, focused
factory review and preserved design-only inventory findings.
