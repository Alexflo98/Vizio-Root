# MG186 audio driver bring-up, November 28, 2026

This is a chronological research log; later entries supersede earlier next
steps. Start with the [tutorial](owner-firmware-tutorial.md) or
[current handoff](owner-kernel-handoff.md) for the latest state. Local
`private/` paths name retained evidence, not files included in a GitHub clone.
The [latest direct-audio evidence summary](evidence/mg186-checked-audio-mailbox-2026-11-30.json)
records fallible mailbox submission and PCM fault handling, including actual
kernel-object ARM tests. Metadata diagnostic instruction validation also passes.

The factory ALSA module is now prepared for the relocated owner kernel, and its
PCM callbacks passed offline execution against that kernel's data layouts.
The original signed module also registered successfully on the physical TV's
stock kernel and was unloaded cleanly. The owner PCM staging implementation now
matches the factory ARM transfer routine in 384 offline cases. **Audio playback under the owner kernel
is not yet established:** its mixer/DSP backend still resides in `dtv_driver.ko`.

The owner requested audio work without connecting anything. This session needed
no cables, power cycle or owner-kernel reboot. The initial hardware check opened only
ALSA control devices to inspect metadata; no PCM playback/capture stream was
opened, no volume was changed and no audible result is claimed.

**November 28 nighttime constraint:** the owner does not need testing tonight
unless playback can be very soft and quiet. Volume, routing and startup behavior
are not yet verified for owner-kernel audio, so this continuation performed only
offline work. Do not start a speaker test under this constraint merely because
the PCM sample amplitude is low; the output path must also be controlled.

## Exact module and dependency boundary

The archived V505-G9 module is `lrfs/basic/modules/snd-mtk.ko`, SHA-256
`bfd15249eab925242249d6a62546479258ea80b4b50d6aa95bb3bdc648b5eeb5`.
It requires 48 imports. The successful owner kernel supplies 36; the other
12 come from the main factory TV driver.

Seven provide the PCM mixer path:

| Interface | Role observed in the module |
| --- | --- |
| `AUD_InitALSAPlayback_MixSnd` | Playback-open setup |
| `AUD_DeInitALSAPlayback_MixSnd` | Playback-close cleanup |
| `AUD_GetMixSndFIFOStart`, `AUD_GetMixSndFIFOEnd` | FIFO mapping and capacity |
| `AUD_GetMixSndReadPtr` | Playback progress |
| `AUD_SetMixSndWritePtr` | Application write-pointer publication |
| `AUD_PlayMixSndRingFifo` | Playback format and ring setup |

The write-pointer call also occurs in an unnamed `.text+0x78` helper reached
from the PCM trigger and timer; looking only at named functions would miss it.
The five `AUD_SetDSP*` imports are already single `bx lr` returns in this exact
factory driver. That observation does not establish compressed-offload support.
No replacement success routines were installed into the owner kernel.

Published MediaTek ALSA source helps identify the interface family, but it
differs from the archived Vizio module. The binary's actual instructions and
relocations are the authority for the checks here.
[Pinned MediaTek ALSA source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/sound/drivers/mtk/alsa_pcm.c)

## Owner-kernel module preparation

The [veneer transformer](../tools/owner-modules/arm_veneers.py) now also accepts
the module's legacy `.devinit.text` and `.devexit.text` sections, with their
matching unwind tables. These sections retain their original names, flags and
lifetimes. Previously transformed TV-driver copies remain byte-identical.

The prepared unsigned owner copy redirects 210 calls through 51 veneers,
adding 408 executable bytes and 408 unwind bytes. The actual compiled owner
kernel relocator accepted all 540 runtime relocations in Unicorn. All redirected
destinations and unwind entries were checked; 54 distinct branch cases preserved
registers, flags and stack. The 12 missing audio imports received synthetic
addresses **only in the emulator**, never in the output module or on the TV.

Owner copy SHA-256:
`463722188d6f5a8b024ce09ef58b465dbc63f1b0a529569d3e8de9f522b4750e`.
The original signed file remains intact. The transformed copy was not inserted
into either running kernel; it still requires the real audio backend.

## Data layout and playback callback checks

[`abi_layout.c`](../tools/owner-audio/abi_layout.c) was compiled against the
successful owner tree and records 43 offsets/sizes. Nineteen explicit field
operands in the factory registration/open code match those compiled layouts,
including platform devices, sound cards, PCM objects, runtime pointers and
timer structure fields. This is a scoped ABI check, not a claim about every
structure used by the entire TV driver.

The transformed module's actual ARM PCM callbacks then ran in Unicorn using
those owner-kernel offsets. Eighteen configurations cover stream IDs `0..2`,
mono/stereo, and 8,000/44,100/48,000 Hz, signed 16-bit little-endian PCM.
There were 324 callback executions covering:

- Open and private-state/timer initialization.
- Prepare, format arguments, silence size and untouched surrounding bytes.
- Four playback positions, including ring wraparound.
- Timer start/restart, six simulated read-pointer advances, write-pointer
  publication, period notifications and stop.
- Rejection of a FIFO one byte too small before silence or playback calls.
- Close and private-state release.

ALSA service calls and hardware-backend calls were controlled mocks in these
tests. Writes were confined to the fixture and stack; no audio hardware ran.
The factory FIFO guard checks requested size against `end-start`; it is not a
general validation of malformed or reversed hardware addresses.

## Physical TV: stock registration verified

Before the check, `/proc/asound/cards` reported no sound cards and `snd_mtk`
was absent. The exact original signed module was staged in `/tmp`, checked by
readback, and inserted into the matching stock kernel. The
[control-only inspector](../tools/owner-audio/inspect.c) reported:

- Three cards: `mtk`, `mtk_1`, `mtk_2`.
- Six PCM devices on card 0 and one on card 1.
- Seven advertised playback and seven advertised capture endpoints, each with
  two available substreams. Advertised capture is not validated recording.
- ALSA control protocol `0x20007`.

The inspector did not open any PCM device or compressed stream. The module's
reference count returned to zero and `rmmod snd_mtk` succeeded. No sound cards
remained, and the boot ID was unchanged.
This establishes registration on stock, not playback on the owner kernel.

## Remaining audio-engine work

The sound module is an ALSA front end. `AUD_InitALSAPlayback_MixSnd` reaches
`AUD_Init`, pad/mute controls, DSP configuration and Aproc state. The vendor
mixer has worker threads that feed the audio processor, perform conversion,
maintain ring state, flush caches and issue processor commands. Registering an
ALSA card or resolving symbol names alone does not recreate those workers.

The PCM packing, bank segmentation, mailbox submission and producer flow are
implemented below and integrated in an offline model. Connecting them to the
processor still requires verified initial bank ownership, real device mappings
and cache operations, command acknowledgement, initialization and cleanup.
Reusing the full native TV driver also
retains its three unresolved storage interfaces and wider ABI requirements;
see [module compatibility progress](mg186-owner-module-progress.md).
The first audible owner-kernel test can target the built-in speakers; it need
not depend on a newly connected HDMI source.

Private disassembly, hashes, transformed module, ABI object, emulator checks,
stock registration output and cleanup proof are in
`private/audio-2026-11-28/`. All checks in this report use owner Image SHA-256
`f558d39aa9f77fea8c0022f63353b91bf362539faeb774a93d37f0c6815c6c27`.

## PCM transfer implementation and live metadata

The read-only metadata pass first checked eight live driver functions byte for
byte against the original module with its current relocations. It then read
named static globals through the existing `/dev/kmem` reader. The boot ID was
unchanged. No audio sample buffer was read, no hardware register was accessed,
and no processor command was issued.

The audio processor reports enabled. Three mixer records each describe three
banks of 3,072 bytes per channel and two channels. Each bank therefore holds
768 samples. The processor's memory map is populated, and four software PCM
FIFOs each span 65,536 bytes. These observations are metadata on the stock boot;
they do not prove the mappings or running processor survive an owner-kernel
handoff. Addresses are retained in the private evidence, not hardcoded into
the owner staging code.

[`mix_transport.c`](../tools/owner-audio/mix_transport.c) now converts interleaved
stereo S16_LE into separate left/right little-endian 32-bit planes, with the
sample in the high 16 bits and zero in the low 16 bits. It accepts at most one
bank's worth of input, splits at a bank boundary, wraps bank 2 to bank 0, and
returns exact modified ranges and the next cursor. Invalid sizes, cursors,
address overflow and overlapping input/output/result ranges are rejected before
writing output. It is a pure staging component for caller-owned memory.

Validation includes:

- **384 comparisons against actual factory ARM instructions.** The owner
  kernel's compiled relocator loaded the transformed native driver, applying
  201,548 relocations. The reference routine was `vSoftTransferAprocSrc`, whose
  sixth ARM argument is the internal stream ID. Both the native routine and the
  new kernel-built ARM object executed in Unicorn. Output bytes, canaries,
  rollover, remaining samples, cache-range arguments and the native command
  arguments matched for four internal streams and all three banks, including
  exact-boundary, split-boundary and zero-byte cases. The owner object used the
  actual owner kernel's `memset` instructions.
- **13,839 portable cases on both macOS and emulated ARM32.** These cover every
  starting frame in every bank, all 65,536 S16 patterns, undersized buffers,
  invalid cursors and lengths, overlap, address overflow and unaligned sample
  buffers. The macOS run enabled address and undefined-behavior sanitizers.
- **Clean compilation against the exact owner Linux 3.18 tree** with GCC 4.8.5
  and `-mlong-calls`. The object is 676 bytes of executable code and has one
  executable relocation, to `memset`. It is not a loadable driver on its own.

The native transfer sends a mixer command before packing the bank at an exact
or split boundary. Its helper maps mixer IDs to commands and calls
`vAprocCmdSet(command, 2, bank)`. That ordering was observed, not copied into a
new hardware protocol: queue ownership and command acknowledgement still need
tracing. The owner implementation returns memory ranges only. Native
translation, cache, logging and processor-command endpoints were intercepted
in the emulator. No hardware success shims were introduced.

New evidence is in `private/audio-engine-2026-11-28/`, including live metadata,
the two ARM implementations' comparison, the kernel object, build log and host
and ARM32 test logs. The owner kernel image and TV boot were unchanged; no PCM
stream or audible test was started during this work.

The owner also requested a dimmer panel during the session. The paired TV API
set **backlight to 25** and read it back successfully. The separate black-level
Brightness control remains 45. Preserve the requested backlight setting in
subsequent tests.

## Processor mailbox sender, offline only

[`aproc_mailbox.c`](../tools/owner-audio/aproc_mailbox.c) implements the known
mixer-bank message for the three observed mixer records. Its IO callbacks have
no hardware backend in this project. The caller must supply an independently
verified device mapping and retain exclusive mailbox ownership throughout the
operation; it must also establish buffer ownership, cache maintenance and output
control before connecting this component to live audio.

The native `vAprocCmdSet` path locks a semaphore and passes message type 6 to
`u4AprocCommSignal_send`. That routine checks busy bit 0 and writes the command,
argument, bank value, then the trigger at offsets `0x880`, `0x884`, `0x888`,
`0x920` from its register mapping. The owner sender matches those payloads and
write order and requires an explicit ordering barrier before the trigger.
Its success result means **queued**, not acknowledged or played.

The factory routine waits up to 201 busy iterations, marks a rescue flag on
timeout, and still posts the command. The owner sender deliberately does not
copy that timeout behavior. It permits 1–201 status reads, stops without any
payload or trigger write if the processor remains busy, and supports cancelling
between polls. The wait callback defines the bounded polling interval; the
read-count limit is not a claim about a measured hardware time limit.

Validation for this component:

- 14,756 cases on macOS with address/undefined-behavior sanitizers, and the same
  cases as an ARM32 binary under QEMU. Cases exercise all observed mixers/banks,
  every busy duration through the maximum, multiple poll limits, unrelated
  status bits, every possible cancellation point and invalid arguments.
- 108 comparisons executing both the actual factory command chain and the
  kernel-built owner ARM object in Unicorn, plus three owner ARM cancellation
  cases. Normal submissions matched the factory register sequence. Eighteen
  persistently busy cases confirmed the intentional no-write timeout behavior.
- Clean GCC 4.8.5 compilation against the exact owner Linux 3.18 tree. The owner
  function occupies 288 bytes and has no executable relocations.

All register accesses in these checks target emulator memory. There were no TV
connections, speaker tests, module loads, device mappings or kernel image
changes during this continuation. Evidence is in
`private/audio-mailbox-2026-11-28/`. DSP acknowledgement, consumer-bank selection,
initialization and quiet output remain integration work; this sender alone does
not establish playback.

## Integrated PCM producer flow, offline only

[`pcm_flow.c`](../tools/owner-audio/pcm_flow.c) now connects sample staging to
consumer-position checks, cache synchronization and mailbox submission. It
accepts bounded stereo S16_LE chunks at the processor's 48 kHz rate, accumulates
partial banks and submits only a complete 768-frame bank. Both channel ranges
are synchronized before posting the command. Input that spans a bank boundary
is handled in separate steps, each checking the reported consumer position.

The factory's normal playback worker uses `_gsAprocMixSndBufInfo[].+28`, updated
by `vA2MMixSound{0,1,2}UpdateRp` from shared words **0x7f0, 0x7f1, 0x7f2**.
`fgIsSoftTransferable` permits a write when its producer bank differs from that
reported position. The similarly named `AUD_Aproc_Get_MixSnd_Bank` instead reads
**0x147, 0x14f, 0x6a7** for these mixers. These are distinct paths; the new flow
uses the words feeding the actual PCM worker. The real factory read routine
invalidates the translated cache range before loading the shared word.

The owner flow adds explicit handling for interrupted progress:

- A full bank remains pending when the mailbox is busy or a wait is cancelled.
  Retry publishes that retained bank before accepting new input.
- Shared-memory read and cache-sync failures preserve staged data. No command
  is posted until both channel synchronizations succeed.
- Every result reports how much input was already accepted, including on
  errors. The caller must not resubmit those bytes. Zero input retries a pending
  full bank without adding silence or submitting an incomplete bank.
- An invalid consumer index, or a reported consumer reaching an unpublished
  partial/pending bank, latches a protocol fault. Further calls perform no IO
  until external stopping and resynchronization have established valid state.

The caller must establish the initial producer bank during verified processor
setup. The code intentionally does not guess a free starting bank from an
arbitrary snapshot. It requires serialized access and a processor that consumes
only published banks. These are integration preconditions, not properties
proven by the emulator. Software initialization/fault reset is not hardware
initialization or an audio stop command.

Validation includes:

- **45 streaming scenarios, 729,517 flow calls per test run**, on both macOS
  with address/undefined-behavior sanitizers and emulated ARM32. The scenarios
  cover all three mixers, all starting banks and input chunks of 1, 17, 48, 256
  and 768 frames, each spanning 97 complete banks plus a partial bank. An
  independent processor model checks that its reported bank stays untouched,
  complete sample data precedes synchronization/submission, and accepted input
  is neither duplicated nor lost across wraparound and stalls.
- Targeted cases cover a pending-bank retry with new input, busy/cancellation,
  either channel's cache-sync failure, shared-read failures before and after
  staging, invalid requests, overlapping buffers and latched protocol faults.
- **36 actual factory ARM callback/gate comparisons**, plus 16 invalid-index
  guards and three checks distinguishing the diagnostic register path. The
  reference executes real shared-word address calculation, cache-line-size
  selection, consumer-state updates and the native transfer gate. Address
  translation and cache maintenance themselves are intercepted in the emulator.
- The integrated object was built against the exact owner kernel with GCC
  4.8.5 and `-mlong-calls`. Its compiled ARM initialization and eight feed/retry
  calls ran in Unicorn using the owner kernel's actual `memset` instructions.
  Partial writes, cache/command order, busy retention, retry, blocked-bank
  behavior and fault latching passed. All IO callbacks target simulated memory.

Evidence is in `private/audio-flow-2026-11-28/`. The combined object is a
component for a future driver, not an installed module or a complete ALSA
backend. Physical mappings/cache operations, processor startup, acknowledgement,
mute/volume/routing and cleanup remain. No TV connection, reboot, firmware
write or speaker test occurred during this continuation.

## Startup and gain controls: paused checkpoint

The next component, `tools/owner-audio/aproc_controls.c`, implements shared-word
main gain writes with readback, mixer disable/readback, descriptor validation
and boot-notification decoding. **185 cases passed** on macOS with address and
undefined-behavior sanitizers and on ARM32 under QEMU. It also compiled cleanly
with GCC 4.8.5 against the exact owner Linux 3.18 tree. These checks use simulated
IO; the newest controls have not yet been compared by executing both factory
and owner ARM routines. No new hardware test or kernel-image change occurred.

Disassembly of the archived factory driver established the following next-work
constraints:

- First-open `AUD_InitALSAPlayback_MixSnd` initializes the audio subsystem,
  enables two output pads and calls `ADAC_Mute(0)`. It cannot establish a quiet
  output path merely by choosing low-amplitude input samples.
- `DSP_SetMixsndVolume` is a single return instruction in this firmware.
  `_AUD_DspMixSndMute` only updates software state. Neither establishes hardware
  mute. The actual main/channel-17 `_VolumeCtrl` path writes shared words
  **0x211 and 0x214**, encoding nonzero native gain as `(gain << 6) - 1`.
- Mixer descriptor bases are **0x140, 0x148, 0x6a0**, with enable at base + 4.
  The new reader requires enable zero before and after two identical descriptor
  reads, the observed three-bank stereo layout, and the entire 18,432-byte
  arena inside the caller's verified reservation. It does not infer DMA stop
  or initial bank ownership from those reads.
- `vAprocMain_Init` loads DSP code, configures memory and IRQs, and waits for
  `_gsu4AprocKernelDoneFlag`. The IRQ0 command table routes command 1/type 8,
  argument 1 equal to 1, to `vA2MCommNotifyKernelDone`, which copies argument 2
  exactly into that flag. Startup waits for nonzero. A stale mailbox value or
  the similarly named `vA2MCommKernelOpenDone` does not prove a fresh DSP boot.
- Normal `u4AudAprocLoadCode` applies a block/word permutation; blindly copying
  the payload is not equivalent. Physical mute also depends on board-bound
  codec/amplifier callbacks that remain unverified.

Integration still needs real ordered/cache-coherent IO, reserved DSP memory,
clock/reset and code loading, fresh IRQ completion with a bounded timeout,
verified routing and physical mute, initial bank ownership, acknowledgement
and cleanup. No sound is claimed. Local evidence is archived under
`private/audio-startup-2026-11-28/`; see the
[handoff](owner-kernel-handoff.md) for the precise resume point.

## November 29: compiled control checks and DSP image preparation

Work resumed offline while the owner was away. No Vizio connection, live test,
reboot, module load or flash write was performed. The existing kernel image
and the last verified backlight setting of 25 were not changed.

The formerly pending control comparison is complete. It executed the actual
factory routines and the GCC 4.8.5 owner object, checking **10 main-gain cases,
36 descriptor cases, four stream-to-mixer disable mappings and 72 boot IRQ
messages**. The factory IRQ handler acknowledged its simulated interrupt and
copied argument 2 only for the expected notification. Owner output stayed
unchanged for other messages. A separate execution confirmed the factory
`DSP_SetMixsndVolume` is a no-op. Shared-word IO, logging and the software FIFO
stop callback were intercepted in the emulator; these tests do not establish
physical mute, stopped DMA or processor readiness. Evidence:
`private/audio-startup-2026-11-28/controls-arm-proof.json`.

The original `vAdspBinMemInit` obtains its firmware from an `adspbin` container.
Its named-record lookup populates the source/length used by
`u4AudAprocLoadCode`. The relevant record is **mcd_ms12b_aarm_full.bin**, already
present in our local matching firmware archive. No download or device read was
needed. The native loader permutes sixteen four-byte words within each 64-byte
block, selecting one of two maps by the first word's parity after XOR with
`0x784508a2`. Byte order within each word is retained.

Two new CPU-memory-only components implement that path:

- [`aproc_container.c`](../tools/owner-audio/aproc_container.c) validates the
  declared container and every record, then returns one payload offset/length.
  Truncation, invalid spans, duplicate target records and incomplete image
  blocks fail without changing the result. Unlike the factory traversal, the
  owner parser verifies that the whole declared record chain fits before use.
- [`aproc_image.c`](../tools/owner-audio/aproc_image.c) prepares the selected
  image using the observed permutation. All bounds and overlap checks precede
  copying. It rejects zero/partial blocks rather than following the factory
  loader's partial-block truncation behavior. It does not implement the
  factory's separate raw override path.

The following hashes identify the exact local evidence; neither the archive
nor the proprietary DSP payload is redistributed in this repository:

| Item | Size / offset | SHA-256 |
| --- | --- | --- |
| Archived `adsp.bin` | 2,031,796 bytes | `423748e61d23b19675022b6694fff0783af9a01b79aa3924c4b85ae303ffca2a` |
| Encoded AARM payload | 578,048 bytes at `0x162eb4` | `f314e779adb932e3da3213ea7b8c3c46e9cbf3baf5b90926ccdd830fc0da8567` |
| Prepared AARM image | 578,048 bytes | `b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598` |

Validation passed **404 image cases** and **524 container cases**, each on
macOS with address/undefined-behavior sanitizers and ARM32 under QEMU. Coverage
includes both permutation maps, unaligned buffers, untouched guards, source
preservation, overlapping ranges, incomplete blocks, truncation at every byte
of a synthetic container, record bounds, duplicate targets and malformed tails
after an otherwise valid target. Both platforms also selected the real archive's
expected payload.

The exact owner-kernel build produced a combined 904-byte text/constant object
with GCC 4.8.5 and `-mlong-calls`. In Unicorn, **81 factory-versus-owner ARM
comparisons covered 10,840 blocks**, including the complete real payload. All
bytes matched. The combined kernel object's container-to-prepared-image path
also matched, using the actual owner's kernel unsigned-division routine, and
rejected the truncated archive without changing the result. Translation and
cache-sync calls were intercepted only in the reference emulator.

Evidence and compiled objects are under `private/audio-image-2026-11-29/`.
This completes image selection/preparation, not a hardware firmware loader.
Reservation/physical mappings, cache maintenance, clock/reset, fresh IRQ
completion with a bounded timeout, board-specific mute/routing and cleanup
still need integration before speaker playback can be tested.

## November 29 continuation: DSP memory map and integrated image staging

The next offline step traced `u4GetDspWorkBuf`, `vDspMemInit`, `vAprocMemInit`
and the native cache wrapper. Factory allocation obtains FBM pool `0x1c`,
clears it and uses a registered physical-to-CPU translation. An address from
the stock runtime is therefore not automatically a valid owner-kernel mapping.
No allocation or clearing routine was run on the TV.

[`aproc_memory.c`](../tools/owner-audio/aproc_memory.c) now derives the seven
processor-map entries from an explicitly supplied physical window, its linear
CPU mapping and two buffer anchors. It bounds all arithmetic in 32 bits,
requires page-aligned bases/extent, resolves the known `0xbe0` shared words,
and computes 64-byte cache-line spans. Errors preserve the output.

The recovered fixed offsets are:

| Region | Offset | Verified boundary |
| --- | --- | --- |
| Processor image | `0x41000` from work-buffer base | Whole image plus extra cache line before dataport |
| Dataport | `0x491400` from processor base | Anchor only; complete extent unverified |
| Shared registers | `0x493400` from processor base | `0xbe0` four-byte words |
| AQ data | `0x496400` from processor base | Anchor only; complete extent unverified |
| DRAM/component buffer 3 | Supplied physical addresses | Aligned anchors within the processor portion of the reservation |

The full firmware runtime workspace remains unverified. The caller must own
the whole verified reservation; these spans are not a replacement reservation
size. Tests use a modeled 16 MiB window and do not establish that allocation
under our kernel. The archived stock addresses are test fixtures only.

[`aproc_stage.c`](../tools/owner-audio/aproc_stage.c) combines the checked
container reader, planner and image transform. The caller supplies an exclusive
CPU mapping for the entire window and a separate immutable archive. All
preflight checks happen before copying. A failure leaves both the whole arena
and result unchanged; success writes only the image and result. The native
cache wrapper requests image length plus 64 bytes: for this payload the result
therefore describes **578,048 image bytes** and a **578,112-byte cache span**.
Staging leaves padding untouched and performs no cache maintenance itself.

Verification completed:

- **48,161 memory checks** and **10 staging cases**, each on the sanitizer host
  and ARM32 QEMU. Coverage includes shared-word bounds, cache-line edges,
  physical/CPU overflow, alignment, overlapping inputs and failure preservation.
  Both platforms additionally staged the complete archived payload and checked
  every byte outside it in the modeled arena.
- **48 map comparisons** between actual factory `vAprocMemInit` and the
  kernel-built owner planner, plus four compiled-ARM invalid-window guards.
  Only the reference's physical/virtual translation was intercepted; its
  address arithmetic and map writes executed directly.
- The **combined GCC 4.8.5 kernel object** executed the full container-to-arena
  path in Unicorn. All payload bytes matched the independently recorded
  factory-ARM result. The entire surrounding arena, source archive and input
  metadata stayed unchanged. **Eight invalid preflight cases** produced no
  arena/result writes. The actual kernel unsigned-division helper ran; no
  algorithm or hardware callback was substituted in this integrated path.

The combined object contains 2,364 bytes reported in the ELF text column,
including constants/unwind metadata, and no allocated data/BSS. Evidence is
under `private/audio-memory-2026-11-29/`, including `memory-arm-proof.json`,
`stage-arm-proof.json`, the compiled object, logs and a source-hash manifest.

This completes CPU-side planning and staging for the observed image layout.
It does not allocate memory, establish physical mapping/ownership, perform
cache maintenance, release reset, handle IRQs or mute an amplifier. Real
clock/reset sequencing, fresh bounded boot completion, board mute/routing,
initial bank ownership and cleanup remain prerequisites for playback. The TV,
known-good kernel image and last verified backlight setting were untouched.

## November 29 continuation: bounded boot orchestration

The factory reset helper and selected instructions from `vAprocMain_Init` were
executed offline against emulated registers. Six initial register patterns
confirmed the following exact operations; they are observations, not a complete
board initialization recipe:

- The prologue sets bit 29 at `0xf0006000`, clears `0xf0005250`, clears two
  software completion flags, sets bit 1 and clears bit 0 at `0xf0008908`, then
  sets bit 0 at `0xf0008904`.
- Image-address binding preserves the low ten bits of `0xf0008904` and ORs in
  the processor's physical image base.
- `vAprocReset` clears and sets bit 0 at `0xf0008908`. Readback of that bit alone
  does not establish that all DSP/DMA memory writers have stopped.
- Eight isolated wait-loop cases confirmed that a nonzero completion flag
  exits the loop and that every fifth wait toggles the run bit. With no notice,
  the emulator had to stop execution after 16 waits and three toggles. The
  disassembly contains no timeout path. Logging, delay and address lookup were
  intercepted; this did not execute complete initialization or boot a DSP.

[`aproc_boot.c`](../tools/owner-audio/aproc_boot.c) now implements the owner
startup lifecycle through explicit backend callbacks: mute, hold/quiesce,
prepare, arm IRQ capture, release, then poll for a boot notice. The existing
notification decoder is reused. Preparation must eventually connect the proven
image stager to real clocks, reserved memory, shared boot parameters and cache
operations; none of these hardware callbacks has been installed.

A nonzero attempt epoch is checked on each captured event, followed by the
observed command/type/argument match and nonzero status requirement. The epoch
does not prove freshness by itself: the backend must drain/synchronize old IRQ
work and establish a capture boundary at processor release. Old mailbox words
must never be relabeled as new events. Immediate completion during the release
callback is supported. Success leaves the processor running with output muted
and IRQ capture armed; playback readiness and bank ownership remain separate.

The controller permits **1–1024 polls**, with at most `polls - 1` bounded waits.
It has no automatic retry/reset cycle. This bounds callback invocations, not a
wall-clock deadline if a backend hangs. Any operational failure attempts mute,
hold and disarm independently. A cleanup failure takes precedence in the return
code while the report retains the original cause, failing phase and a bit for
every unsuccessful cleanup action. The reservation remains owned throughout.
An explicit stop operation also performs all three cleanup actions.

Validation passed **2,148 scenarios on both the sanitizer host and ARM32 QEMU**:
every poll-budget boundary, first/final/late completion, stale and irrelevant
events, zero and full-width status, cancellation, invalid callbacks, each
normal callback failure and all eight cleanup-failure combinations. The model
allows an operation to change state before reporting failure.

The GCC 4.8.5 kernel-built controller and existing image stager were also linked
together and executed in Unicorn. **93 cases passed**, including success/stop,
timeout, cancellation and fault cleanup. Two cases execute the actual compiled
staging function from the prepare callback: the full archived payload produces
the known factory-ARM bytes, while truncation prevents arm/start and preserves
the whole modeled arena and staging result. All physical effects, IRQ capture
and cache work are still simulated; the actual kernel division helper executes
as needed by the parser.

Evidence is archived under `private/audio-boot-2026-11-29/`, including
`factory-boot-proof.json`, `boot-arm-proof.json`, build/test logs, source hashes
and the compiled objects. This adds a tested startup controller, not a live
hardware driver. Real reservation/mapping, shared initialization, clock/reset,
IRQ/mute backends, runtime descriptors and cleanup verification remain open.
No TV connection, sound, boot test, kernel-image change or flash write occurred.

## November 29 continuation: full pool, boot words and register operations

Execution of the actual factory `vDspMemInit(0)`, `vAprocMemInit` and the shared
initialization portion of `vAprocMain_Init` established the primary layout and
all eight startup words. Address translation and shared writes were intercepted
only in the reference emulator. The owner code now stages the image and writes
the complete shared block through [`aproc_prepare.c`](../tools/owner-audio/aproc_prepare.c).

| Shared word | Factory meaning / value |
| --- | --- |
| `1` | Physical processor image base: pool + `0x41000` |
| `0x113` | Info anchor relative to processor base: `0xaf4ea0` |
| `0x114` | PTS table relative to processor base: `0xc43fc0` |
| `0x115` | PTS table size: `0x10000` |
| `0x116`, `0x117`, `0x11e` | Primary FIFO physical addresses masked to 24 bits |
| `0x8c` | Zero for chip version `0x58900001`, one otherwise |

The FIFO offsets are `0xe6dc00`, `0xefdc00`, `0xf45c00`, ending at `0xf8dc00`.
They must fit the reservation and the selected primary DRAM bank. The PTS table
occupies pool offsets `0xc84fc0..0xc94fc0`. The info pointer is validated only as
an anchor; complete firmware-internal workspace behavior is not proven.

An additional factory query corrected the reservation size: **FBM pool 0x1c
declares 0x1047c00 bytes**. `u4GetMixSoundStartByteAddr3` and its size helper
place four CPU software queues at `pool + 0x1007c00`, each `0x10000` bytes;
their final end exactly equals the declared pool end. The new planner requires
at least **0x1048000 bytes**, rounded for page alignment. The earlier 16 MiB
fixture established image/map arithmetic only and is now explicitly rejected
by complete preparation. These CPU queue spans are distinct from the primary
DSP's bank-relative FIFO pointers.

All 3,040 shared words are zeroed before the eight values are written. Image
and shared cache spans include the native extra line, while staging leaves that
padding untouched. The backend still must initialize the full owned workspace,
complete the separate legacy DSP handshake and synchronize caches. No allocation,
clock programming, reset release or hardware IO occurs in CPU preparation.

The compiled owner map and all eight values matched actual factory instructions
across **32 physical/CPU/chip combinations**. The pool and software queue extents
are also compared with the actual factory helpers. A combined kernel-built
lifecycle test executed the full real image and shared preparation, matching
the reference bytes and preserving every other arena byte. A truncated image
prevented arm/start and left the whole arena/result unchanged.
The final preparation tests passed **530 scenarios** on both the sanitizer host
and ARM32 QEMU, including rejection of the earlier undersized 16 MiB window.

[`aproc_registers.c`](../tools/owner-audio/aproc_registers.c) adds ordered-IO
primitives for control hold/release, DRAM-agent setup, primary-bank and image
binding, and IRQ0 capture. It preserves unrelated bits, checks held state before
configuration/release, and checks readback where the factory demonstrates that
the register is readable. Register `0x5250` is written without inventing a
readback requirement. There are no automatic reset/retry loops.

IRQ capture reads offsets `0x8800/0x8804/0x8808` and acknowledges with `0x80` at
`0x81b8`. It attempts acknowledgement even after a read failure, returns the
error and publishes no incomplete event. The backend must mask/synchronize the
real interrupt and establish freshness; an epoch label alone cannot do that.

Register validation passed **496 host sanitizer and ARM32 QEMU scenarios**,
plus **576 actual factory/owner write comparisons**, **12 IRQ snapshot/ack
cases**, **27 injected IO failures**, and **15 state/readback guards** in the
kernel-built ARM object. These helpers are not complete board callbacks:
physical mute, clock readiness, DMA/IRQ quiescence and coherent mappings still
require implementation and later hardware verification.

Private evidence is under `private/audio-prepare-2026-11-29/` and
`private/audio-registers-2026-11-29/`. The archived owner DTB's System RAM ranges
exclude the historical DSP window `0x65000000..0x66048000`; that observation is
not proof of current allocation ownership or that no other peripheral uses it.
No TV connection, output test, kernel-image change or flash write was made.

Further execution of the pinned module's actual option queries returned GPIO
211 and active-high polarity for codec mute, GPIO 205 and active-high polarity
for amplifier enable, and no secondary codec-mute GPIO. Those query paths read
no mutable globals. With GPIO and semaphore operations intercepted, the real
factory functions requested `(205, 0)` to disable the amplifier followed by
`(211, 1)` to assert codec mute. Both values of the amplifier-type predicate
produced the same requests; the predicate affects an enable/unmute delay that
was not entered. Repeating the requests produced no GPIO write because the
factory functions trust cached state. This is not proof of electrical or
acoustic mute. Owner-kernel GPIO mapping/direction/readback and physical board
verification remain open. Evidence: `audio-prepare-2026-11-29/board-inputs-proof.json`
under `private/`.

## November 29 continuation: board mute and interrupt mapping

[`aproc_mute.c`](../tools/owner-audio/aproc_mute.c) now implements a mute-only
operation for the archived board profile. Actual factory pin-routing code and
the exact owner kernel's compiled GPIO routines establish this mapping:

| Purpose | GPIO / PDWNC bit | Muted level | GPIO-mode selector |
| --- | --- | --- | --- |
| Amplifier enable | 205 / 5 | 0 | `0xf0028684`, bits 17:15 = 0 |
| Codec mute | 211 / 11 | 1 | `0xf0028688`, bits 8:6 = 0 |

Both use output latch `0xf0028640`, output enable `0xf002864c` and input sampler
`0xf0028658`. Only the selected pin/field bits are changed. The component uses
ordered IO callbacks and requires exclusive ownership plus exclusion shared
with other writers of these register words. It supplies neither a live mapping
nor pin reservation, and must not run concurrently with a competing controller.

The factory selects GPIO mode before setting the latch/direction. The owner
path intentionally preloads and verifies the desired latch, enables/verifies
output, then selects/verifies GPIO mode. It does not change routing after a
failed earlier stage. Both pins are attempted independently, followed by fresh
readbacks for each pin; a failure on the amplifier path cannot skip codec mute.
IO errors remain errors even if later observations happen to look correct.
No cached state, unmute operation, retry loop or automatic pin release exists.

Execution of the exact kernel demonstrated two API traps:
`mtk_gpio_get_value` changes direction to input before reading, and
`mtk_gpio_status` leaves its pinmux output untouched. The latter does preserve
direction and read latch/input, but cannot establish GPIO routing. The owner
helper reads the verified register fields directly through its backend contract.

Validation passed **169 host sanitizer and ARM32 QEMU scenarios**. The combined
GCC 4.8.5 kernel object matched the factory's final register state across **68
starting patterns**, preserving unrelated bits. Actual kernel status and getter
semantics were each checked **136 times**. Kernel-built tests also passed **52
IO-failure cases**, **14 wrong-readback cases**, and **28 boot integration cases**,
including refusal to prepare/start after a mute error and independent cleanup.
The combined object retained all **32** full preparation comparisons and the
full-payload/truncated-image lifecycle checks. Critical sections, device IO and
pad behavior remain modeled, so none of this establishes electrical/acoustic
mute or speaker readiness.

The next interrupt-backend investigation has also established that the factory
`x_reg_isr` path maps raw DSP vectors **90, 91, 92, 93** to Linux IRQs **194,
195, 196, 197**. The exact wrapper uses offset 104 and passes a non-threaded
handler to `request_threaded_irq`; its dispatch wrapper subtracts the offset.
This agrees with the owner source configuration `CONFIG_ARCH_MT5886=y` and
`CONFIG_ARM_GIC=y`. Registration, dispatch and removal were exercised with
kernel IRQ calls and DSP handlers intercepted. On request failure the factory
wrapper leaves its callback table populated, so it must not be reused as the
owner lifecycle implementation. Resource ownership, masking, source draining,
capture ordering and a real fresh-release boundary still need implementation.

Private evidence is under `private/audio-mute-2026-11-29/`, including
`mute-arm-proof.json`, `combined-arm-proof.json`, `irq-map-proof.json`, scripts,
build/test logs and source/object hashes. No TV connection, sound, settings
change, boot-image deployment or persistent-storage write occurred.

## November 29 continuation: bounded capture and combined startup

[`aproc_events.c`](../tools/owner-audio/aproc_events.c) now implements a fixed
eight-slot IRQ0 queue with explicit `CLOSED`, `ARMED`, `STARTING`, `LIVE` and
`FAULTED` states. It is allocation-free and requires a backend lock shared by
the IRQ handler and boot worker. It does not register or enable any interrupt.

The backend arms only after stopping old producers, synchronizing handlers and
draining hardware pending state. Captures while ARMED are acknowledged and
discarded. Immediately before release, `begin` permits provisional capture;
`finish` makes those events available only after release succeeds. A failed or
uncertain release discards provisional notices. Read/ack failure or overflow
also faults the entire attempt, empties queued notices and takes precedence
over an apparent boot success. The IRQ handler must arrange hardware masking
on failure; queue state cannot stop an interrupt storm by itself.

Each arm requires a strictly increasing, nonzero epoch. Closing preserves the
last epoch and diagnostics; epoch wrap/reuse is rejected. These checks stop
old software events from crossing attempts. They cannot detect stale hardware
bytes tagged with a new epoch, which is why real source/controller draining
and the release boundary remain separate backend requirements.

Host ASan/UBSan and ARM32 QEMU each passed **100,000 FIFO/order operations plus
76 lifecycle/fault cases**. Tests cover ring wrap, all capture read/ack failures,
overflow during provisional/live capture, late events, every release IO failure,
registration-failure cleanup, timeout and immediate completion during release.
The exact GCC 4.8.5 combined object passed **4,096 FIFO checks**, **15 capture
cases**, **11 boot integrations**, and **six epoch-reuse guards** in Unicorn.

Two additional combined tests execute the real compiled mute primitive,
complete image/shared preparation, IRQ snapshot/ack, register release, event
queue and boot controller together. The full archived container produces the
known factory image/shared bytes, preserves every other arena byte and reaches
a modeled fresh completion. A truncated container prevents IRQ arming/release
and leaves the entire arena/preparation result unchanged. Both verify that the
archive remains unchanged. The emulated memory reservation is **0x1048000**
bytes; no physical reservation or DSP execution is established by this test.

Further source-drain research found two factory traps: `BIM_IsIrqPending` and
`BIM_ClearIrq` are both `return 1` stubs, verified by executing 16 vector/function
combinations. They perform no pending check or acknowledgment. The owner
kernel's real IRQ-chip callbacks were also executed across **128 cases** for
IRQs 194–197, both BIM modes and varied initial bits. In the pinned Image,
`bim_default_on` starts at 1: masking calls GIC masking but does not clear the
BIM enable bit. Mask/ack calls GIC mask/EOI and clears the BIM aggregate.
The kernel level-handler source confirms that this occurs before device-handler
dispatch. Thus an aggregate-status test inside the DSP handler alone would not
establish source validity. This is an inference from the verified call order;
electrical source behavior has not been measured.

Device acknowledgment at `0xf00081b8`, aggregate acknowledgment at
`0xf0008088` and GIC pending delivery must be addressed separately by the real
backend. Do not infer a source-status register from neighboring offsets. The
next step is kernel resource/locking integration with explicit, evidence-backed
drain requirements. The source has `IRQ_NOAUTOEN` as a descriptor flag; there
is no `IRQF_NO_AUTOEN` request flag in this kernel.

Evidence, scripts, exact object hashes and logs are in
`private/audio-events-2026-11-29/`. All register effects, input response,
interrupt delivery, DMA/processor quiescence and physical resource operations
remain modeled. No TV connection, sound, settings change, deployment, flash
write or Git push occurred.

## November 29 continuation: Linux IRQ resource adapter

[`aproc_irq_linux.c`](../tools/owner-audio/aproc_irq_linux.c) connects the tested
IRQ0 queue to the owner's Linux 3.18 APIs. The object contains no initializer
and was not deployed. Explicit board integration must own IRQ194, supply
ordered non-sleeping IO, hold producers and mute, and implement verified drain.

A control mutex serializes process operations; an IRQ-shared spinlock protects
event and mask state. Registration uses a dedicated `IRQF_NO_THREAD` handler
without changing descriptor flags. Because the kernel may deliver an interrupt
before `request_irq` returns, all callback state is initialized first. An early
handler acknowledges/discards and masks once. Attach then synchronizes with no
queue lock held. Failed requests do not disable/free a different consumer.
Early acknowledgment failure frees only the adapter's successful registration.

The adapter also handles a descriptor already configured with NOAUTOEN: after
exclusive registration it reads the disabled/depth state under the descriptor
lock and adopts the initial depth of one. It does not add a second disable.
Fault handling, disarm and detach use the same mask accounting. Start drains
again while masked, performs the actual register release and commits event
state, then enables outside the spinlock. An immediate handler failure is
reported; a successful immediate completion remains queued.

Disarm closes delivery, masks once, synchronizes and drains after the caller
has held producers. Detach also removes its handler even if drain fails; the
error and diagnostics remain visible. A drain error does not authorize freeing
DSP memory, clocks, mappings or other device resources. Repeated cleanup cannot
accumulate disable depth. IO callbacks may not sleep; chips with sleeping bus
lock callbacks are rejected before requesting the IRQ.

**182 cases passed** on host ASan/UBSan, host ThreadSanitizer and ARM32 QEMU.
These include failed registration, early delivery/ack failure, both auto-enable
modes, all capture/release IO failures, each drain stage, overflow, 128 rearm
cycles and 32 controlled concurrent shutdown interleavings. A pending handler
is deliberately held while disarm closes delivery; synchronize waits without
the queue lock, the old event is discarded, and drain runs only after it exits.
The tests use real pthread locks but model Linux IRQ services and device IO.

The production code also compiles against the exact owner kernel, with all
imports resolved to that Image's symbols. A separately compiled layout probe
confirms the ABI offsets used by the emulator; it is not linked into production.
The actual kernel-built adapter passed **20 cases**, **five boot-controller
integrations**, and **two full-payload integrations**. The latter execute actual
mute, image/shared preparation, Linux adapter including handler, event queue,
snapshot/ack, release and boot code. Full arena/archive bytes are checked, and
truncated input prevents release/unmask. Kernel services, IRQ delivery,
processor/DMA hold, GPIO exclusion and board drain remain modeled.

The drain callback is still mandatory and unimplemented. Further inspection
found that Linux software resend also matters: `check_irq_resend` suppresses
replay for a descriptor marked level, but otherwise can schedule a software
resend. The inspected handler-installation code does not itself set that flag.
The owner configuration enables `CONFIG_HARDIRQS_SW_RESEND=y`, and the platform
chip initializer supplies no hardware retrigger callback.
The current evidence does not establish the live descriptor trigger state.
The GIC header supplies pending/active register offsets, but a verified owned
SPI helper and full source/aggregate/controller quiescence are still needed.
Channels 195–197 also require verified handling/masking before physical startup.

Evidence is under `private/audio-irq-linux-2026-11-29/`, including the exact
combined object, layout probe, tests, source excerpts and manifests. No TV
connection, sound, settings change, boot-image deployment or flash write occurred.

## November 29 continuation: hardware mask and stale replay boundary

Further inspection found a material distinction in the previous adapter:
`disable_irq_nosync` owns a logical disable, but this kernel's `irq_disable`
leaves hardware unmasked when the chip has no `irq_disable` callback. The MTK
chip has `irq_mask` instead. Exact owner instructions reproduced that behavior.
The adapter documentation now explicitly identifies `mask_held` as accounting,
and its mandatory drain must force the real mask before source cleanup.

New additions under `tools/owner-audio/kernel/` implement that kernel boundary.
`owner_irq_drain` checks the exact nonshared/nonthreaded action identity, depth,
idle state and supported handler. It excludes software replay using the existing
resend tasklet RUN trylock under the IRQ descriptor lock. A running tasklet
returns busy without waiting, including a replay already removed from its bitmap
but not dispatched yet. The helper calls actual genirq `mask_irq`, then the
hardware callback, and clears only this IRQ's software pending/replay and bitmap
on success. It preserves unrelated bitmap bits and the scheduled tasklet flag.
It does not change trigger flags or infer the physical trigger configuration.

`owner_gic_drain_pending` lives inside the GIC source and checks controller/domain
provenance before dereferencing private data. It uses actual `hwirq`, requires a
disabled/inactive SPI, clears its pending bit and verifies readback. No active
interrupt is cleared. Register interpretation is consistent with the upstream
[Linux v4.4 GIC state implementation](https://github.com/torvalds/linux/blob/v4.4/drivers/irqchip/irq-gic.c#L210-L255),
while all ABI details come from the exact local 3.18 source/configuration.

The production additions compile with the owner GCC 4.8.5 toolchain. The separate
ABI probe copies have byte-identical helper instructions. **4,280 cases** pass
ASan/UBSan, ThreadSanitizer and ARM32 QEMU, covering all valid GIC SPIs and 128
controlled concurrent replay exclusions. **88 ARM instruction cases** execute
the new helpers, actual owner disable/mask/MTK callbacks and ARM atomic bitops.
The tests demonstrate lazy disable, real masking, target-only pending cleanup,
error-state preservation and cancellation of an actual queued software resend.
Kernel locks/lookup, MMIO and interrupt timing are still modeled.

The source-hash-checked installer was applied only to an isolated source overlay.
The existing baseline source and pinned owner Image remain unchanged. No full
new Image, physical boot or acoustic result is claimed. The actual source and
BIM aggregate callback still needs implementation and producer/DMA hold needs
verification. The exact platform header identifies aggregate status at BIM
offset `0x80` (`0x8080` relative to the register mapping), providing the next
source-backed readback target. Other DSP channels remain an integration task.

Evidence: `private/audio-irq-drain-2026-11-29/`. The IRQ adapter was rebuilt after
its comment/contract clarification and its complete combined ARM proof rerun.
No TV connection, sound, setting change, deployment or flash write occurred.

## November 29 continuation: source cleanup and complete kernel linkage

`aproc_drain_linux` now connects the IRQ adapter to the real source/aggregate
sequence and new genirq/GIC helpers. It requires a separate physical quiescence
guard, checks held APROC control, acknowledges IRQ0, clears/checks the BIM
aggregate under the kernel's shared BIM lock, drains GIC pending state, and
rechecks the aggregate, guard and run state. Every failure keeps software
pending/replay intact and prevents startup release. There are no automatic
retries, enables or initializer calls.

**67 host/ARM cases** pass ASan/UBSan, ThreadSanitizer and ARM32 QEMU. **32 ARM
integration cases** execute the compiled source callback, kernel helpers, IRQ
adapter, real kernel disable/synchronize paths, capture and release. Every IO
failure is injected during both arm and final pre-release drain; guard/replay/
controller errors and late source/hold changes are covered. The old adapter's
182 tests also pass after extending its test-only IRQ structure. The kernel ABI
probe now explicitly records the Linux IRQ field (offset4, distinct from hwirq
at offset8); the GIC/replay harness was corrected and its 88 cases rerun.

**298 factory instruction cases** establish limits on possible stop checks.
The archived `fgADSPIsIdle` predicate reads software state only. APROC main-close
clears run and deletes semaphores without a DMA-idle readback; APROC reset
reasserts run. `HdStpDsp` tail-calls legacy DSP hold at `0x5080`, and
`vDspPowerOff` then updates software state. Those functions do not prove physical
APROC/DMA quiescence at `0x8908`. The required guard remains unimplemented, rather
than returning a guessed success.

A complete offline kernel now links all 15 audio C files, 45 global audio
functions and the two exported kernel helpers. The audio object has no initcalls.
The **same 32 integration cases pass directly from the linked Image**; the
emulator rejects execution from the earlier standalone helper objects in this
mode. Its translation cache is invalidated when replacing the baseline Image,
so old branch targets cannot survive the replacement. Config/source hashes,
link symbols, helper exports and absence of audio initializers are checked.

The build uses a separate local VM overlay and leaves baseline source/vmlinux
intact. Legacy executable-stack/RWX link warnings are retained in the log. The
result retains old diagnostic boot metadata and is **link evidence only**, not
a RAM-trial package; it must not be deployed or combined with modules patched
for the old symbol layout. No physical boot or audio output was attempted.
MMIO, quiescence, interrupt delivery and lock scheduling in these tests remain
models. Next work is actual resource/memory/cache ownership, processor/DMA stop,
clock readiness and handling of the other DSP IRQ channels.

Evidence: `private/audio-source-drain-2026-11-29/` and
`private/audio-kernel-link-2026-11-29/`.

## November 29 continuation: fresh RAM reservation and allocation failure fix

The memory backend investigation found a concrete allocation limit in the exact
owner kernel: CMA is disabled and `MAX_ORDER=11`. Its ordinary buddy allocation
cannot provide the primary `0x1048000`-byte workspace. The reserved coherent
pool allocator also needs a full order13 (32 MiB) bitmap region for that single
request. A minimum-size pool would fail despite containing enough nominal bytes.

[`reserve_dtb.py`](../tools/owner-audio/reserve_dtb.py) now creates a standalone
offline DTB with a fresh dynamic 32 MiB pool, 16 MiB alignment, `no-map`, and an
allocation range below `0x80000000` and above the low 16 MiB. It preserves the
archived tree's 33 existing nodes and all three reserve-map entries. The owner
consumer is disabled, and the original image is never changed or repackaged.
Strict bounds/grammar, root compatibility/cells, phandle uniqueness, RAM ranges,
reserved-table capacity, repeated edits and output replacement are checked.
Six regression groups pass, plus **215 independent libfdt property comparisons**.

The exact linked Image's FDT scanner, reserved-memory setup, memblock allocator,
`pfn_valid` and bitmap allocator were then executed in ARM emulation. The
archived RAM fixture selects `0x6e000000`; reserving that candidate first moves
the pool to `0x6c000000`. These are **modeled choices, not live addresses**.
No-map removes both ends of each successful pool from ordinary RAM, and its
selected base passes the actual owner boot planner's FIFO/bank constraints.
Address-ceiling, fragmentation, exhausted RAM and a full 16-slot reserved
table are covered. Prior reservations and the linked kernel extent are modeled
as occupied; allocator and FDT instructions are actual kernel code.

The failure tests exposed a real old-kernel issue. With a full 128-entry RAM
table, `memblock_remove` cannot split a range. The original helper has already
published its allocation address, so `__reserved_mem_alloc_size` mistakes the
nonzero base for success and initializes a pool that is still ordinary RAM.
This was reproduced with actual allocator instructions, without substituting
an allocation-error callback.

[`reserve_memory_fix.py`](../tools/owner-audio/kernel/reserve_memory_fix.py)
now installs an exact-source-checked fix in an isolated tree. It initializes
the output to zero, unwinds a failed no-map allocation, and publishes the base
only on success. Thirteen installer cases cover drift, partial edits, idempotent
reruns and check-only behavior. The full owner Image was rebuilt with all 15
audio sources and this fix. **Nine reservation scenarios, five direct allocator
cases and five bitmap cases** pass against that Image; the reproduced failure
now leaves no usable descriptor or leaked allocation. The existing **32 audio
source/IRQ integration cases** also pass from the new Image. Its audio object
is byte-identical to the previous linked checkpoint.

New Image SHA-256:
`3bca5975253c4494e805c5a29d69dec02303fd9c5602b9b38850a0763a69c652`.
It remains offline evidence with OLD diagnostic metadata, not a deployable
trial. Baseline source/artifacts and the previous host archive are preserved.

Next, the actual memory backend must own its reservation and mapping exclusively.
The stock generic pool maps through `ioremap`, clears its requested bytes while
holding the IRQ-disabling bitmap lock, caches pool metadata across device
release, and ignores an occupied device's assignment failure. These facts rule
out blindly wiring a generic allocation into the current CPU stager. Mapping
attributes, ordering, initialization, resource exclusion, physical DMA stop
and teardown remain open. No physical allocation, cache behavior or boot was
tested, and the TV was not contacted.

Evidence and reproduction scripts: `private/audio-reservation-2026-11-29/`
and `private/audio-reservation-link-2026-11-29/`.

## November 29 continuation: exclusive arena claim and retained teardown

The kernel now has explicit `owner_aproc_ram_claim` and
`owner_aproc_ram_release` APIs. The new `--owner-arena` DTB-builder option uses
only `owner,mg186-aproc-ram`, retaining the tested 32 MiB/alignment geometry and
disabled consumer. The private arena does not use the generic pool's bitmap,
cached device association or large IRQ-disabled clear. Its early callback only
validates and tags the reservation; it creates no mapping or device binding.

Claim checks the exact enabled consumer, a single phandle, unused device/arena,
full reserved-range coverage and **every page's** absence from ordinary RAM.
It obtains an exclusive iomem resource, requests a WC IO mapping, validates the
returned range, pins the device and publishes a generation-tagged view. Failures
leave output unchanged and unwind only acquired resources. There are no memory
clears, DMA-operation changes or DSP register accesses.

Release validates device/owner, all view fields and generation, then calls the
mandatory stop guard. Failure retains the mapping, resource and device pin.
Successful release leaves physical RAM boot-reserved; old generations cannot
release subsequent claims. Caller serialization still covers all CPU users,
IRQ work, binding and hardware lifecycle. A generic resource claim does not
prove that firmware DMA or an uncooperative direct mapper is absent.

Testing caught a toolchain-specific integration bug in the first candidate.
Putting `RESERVEDMEM_OF_DECLARE` in the same translation unit as the table
walker turned its external table-start relocation into a local section
reference, skipping the earlier generic handler. Registration now lives in
`owner_aproc_ram_init.c`. The fixed object's undefined external reference,
linked handler order and both actual initialization paths are verified. The
failed candidate is retained solely as evidence, not a usable image.

Validation passes:

- **77 cases** each under host ASan/UBSan, ThreadSanitizer and ARM32 QEMU,
  including 32 concurrent claims, stale views, mapping errors and failed-stop
  retention.
- **19 new linked-Image cases**, executing real FDT unflattening/lookup,
  memblock validation and iomem resource operations. A real conflicting
  resource survives a failed claim; an interior ordinary-RAM page or a hole in
  reservation coverage prevents mapping.
- All **19 prior allocator cases** and **32 source/IRQ integration cases**
  against the same rebuilt Image.
- **15 combined-installer cases**, **seven DTB regression groups**, source and
  config hashes, both RAM exports and registration relocation checks.

Heap allocation, locking, device reference counts, mapping results and the
stop callback are modeled. These tests do not establish a real page-table
mapping, CPU cache behavior, DSP stop or audio output. The CPU stager must still
be connected through an ordered IO transfer path; its plain-memory contract
must not be applied directly to the IO mapping.

Newest Image SHA-256:
`ad957637008ae9574a7a138921d3184d7de9ee0eaaaf5f39003c31a94324b1e3`.
All 15 original audio components remain linked with a byte-identical audio
object. The VM baseline and previous host archives are preserved. This Image
and DTB retain OLD diagnostics and are offline evidence only. Nothing was
deployed, sounded, changed on the TV, committed or pushed.

Evidence/reproduction: `private/audio-ram-2026-11-29/`; public interfaces and
installers: `tools/owner-audio/kernel/`.

## November 29 continuation: ordered transfer with retained ownership

[`aproc_io_linux.c`](../tools/owner-audio/aproc_io_linux.c) now connects the
verified image and startup-word preparation to the owned IO mapping. The entire
archive and layout are checked before allocation or IO. The transformed image
and all 3,040 shared words are prepared in temporary CPU memory, separately
from the physical arena. The transfer clears the complete 32 MiB owned region,
then copies the image at `+0x41000` and shared words at `+0x4d4400`.

The new `owner_aproc_ram_access` API validates identity, generation and every
view field under the claim mutex. Its callback receives a copy of the live view
and retains the mutex throughout IO, including scheduling points. Concurrent
release waits; access failures do not unmap or release anything. Callbacks must
terminate and must not reenter RAM APIs. External board, CPU/IRQ and DMA
lifecycle serialization remains a prerequisite.

Each transfer chunk is at most 64 KiB and uses aligned relaxed 32-bit writes,
a write barrier, complete 32-bit readback comparison, a read barrier and
`cond_resched`. This avoids the pinned kernel's byte-at-a-time bulk IO helpers.
The exact linked ARM code contains `dsb st` and `dsb sy`, including a read
barrier on mismatched readback. A complete archived-image preparation uses
512 clear chunks, nine image chunks and one shared-word chunk: 522 total.

A mandatory guard runs before every chunk and once before success publication.
`owner_aproc_io_guard` has a process-context, IRQ-enabled contract with the RAM
mutex held; it is intentionally separate from the IRQ-disabled source-drain
guard. It must actually maintain mute and producer/DMA stop across yields.
The guard is still modeled: software idle flags and a cleared run bit alone
cannot supply the missing board proof. There is no DSP start or register/clock
change in the transfer code.

Errors preserve the caller's result and retain all ownership. If IO has begun,
the arena may be partially changed. Keep mute/hold and never start from that
failure. There is no rollback or automatic retry. Exact archive provenance and
digest, real chip version, mapping attributes, exclusion of aliases and DSP
visibility remain requirements that CPU readback does not establish.

Validation passes:

- **27 synthetic IO cases plus the full archived image** under host ASan/UBSan,
  ThreadSanitizer and ARM32 QEMU. These check every chunk's operation ordering,
  both chip branches, full-arena contents and failure preservation.
- **88 RAM cases** under the same three modes, expanded from 77 with access
  validation, callback-error retention and controlled concurrent access/release.
- **15 exact linked-Image IO cases**, with a real claim seeded through FDT,
  memblock and iomem code. Actual IO, barrier, transformation, planning and RAM
  access instructions execute. Both full-image cases match the factory-prepared
  bytes, all shared words and zeroed remaining arena. Guard failure at multiple
  stages and readback corruption in clear/image/shared spans stop correctly.
- All **19 allocation**, **19 ownership** and **32 audio/IRQ integration** cases
  on this Image, plus **15 installer** cases, source/config hashes, all five
  exports and the reserved-memory registration relocation/order regression.

The IO emulator models allocation, mutex implementations, scheduling and the
physical mute/stop callback. It does not boot the full kernel or validate actual
page tables, cache attributes, interconnect ordering or DSP/DMA behavior.

Inspecting the detailed build warnings also exposed a retained reference from
the RAM property reader's runtime text to boot-only `of_get_flat_dt_prop`.
The intended runtime branch used live nodes, but the flat-tree branch remained
in that same function. Boot and runtime readers are now separate callbacks;
only the `__init` path can select the flat-tree reader. Object relocations
confirm all flat-tree references stay in `.init.text`, and detailed modpost
reports no section mismatch. The linked-Image tests were repeated after this
fix. The preceding Image/source/warning remain archived in `pre-section-fix/`.

The full Image now links **16 audio components, 46 global audio functions and
five exported IRQ/RAM helpers**, with no audio initializer. SHA-256:
`b68500510837b164c7b6732302c76b16df5b549552e7c55d315085476d97e565`.
Original 15-component sources, baseline kernel and prior Images are preserved.
This Image retains OLD diagnostics and must not be deployed as a trial.
No TV access, sound, setting change, persistent write, commit or push occurred.

Evidence/reproduction: `private/audio-io-2026-11-29/`. Continue with the board
stop/clock sequence and remaining IRQ sources, then runtime PCM integration.

## November 29 continuation: bounded audio PLL observation

The factory stop/clock investigation established that
`vAprocSysClockSelection` is just `bx lr` in this firmware. Actual audio PLL
setup is in `AudPllInit`/`_AudPllInitial`. Their readiness observation calls
`BSP_GetClock`, whose audio path reaches `_CalGetPLLCounter`. The archived
MT5891 CKGEN header identifies APLL1=3 and APLL2=5; the factory uses those
same selectors. These are audio PLL observations, not proof of APROC core-clock
readiness or processor/DMA stop.

Executing the actual factory instructions confirms five masked control writes
at `0xd0c0`: clear source, clear measurement window, clear divider, select source,
start. The counter is read at `0xd0cc` after busy clears and a 10-us wait. The
conversion uses a 24-MHz reference and a 2,048-cycle window, truncates to kHz,
then multiplies by 1,000 for Hz. The byte-mask helper actually performs aligned
32-bit read/modify/write under critical-section exclusion.

The factory's busy wait has no timeout and holds IRQs disabled. Its intermediate
32-bit `counter * 24000` also wraps above counter 178956. **44 factory cases**
record register sequences, conversion, nested critical sections and execution
stuck in that loop when completion is withheld. Clock completion, counters,
delays and critical-section services are modeled; factory instruction bodies
and register-write operations are actual compiled code.

[`aproc_clock.c`](../tools/owner-audio/aproc_clock.c) now implements a bounded
observer through ordered IO and delay callbacks. It rejects an already-active
meter, preserves the observed masked write sequence, verifies setup, and polls
at most 1–1,024 times with 1-us waits between busy samples. It requires an
observed **busy-to-idle transition**. Immediate idle returns UNOBSERVED, even
when preemption could have hidden a genuine completion; accepting it could
otherwise return a stale counter after an ignored start write.

After observed completion, the owner waits 10 us and checks config/idle both
before and after reading the counter. Checked 64-bit arithmetic preserves the
ordinary factory conversion while rejecting unrepresentable Hz. A measured
zero remains an observation, not a ready clock. Every error leaves the result
unchanged. No PLL programming, DSP start, unmute, automatic retry or guessed
meter reset/restore occurs. A failed attempt may leave the meter active, so
ownership must be retained for verified recovery.

The caller must own the shared CKGEN meter, exclude every firmware/driver user,
and provide a verified mapping and bounded process-context waits with IRQs
enabled. The observer does not provide those Linux/backend prerequisites.
Clock reference accuracy, acceptable frequency, stability/lock and physical
counter behavior still need verification.

Validation passes:

- **234 cases** under host ASan/UBSan, ThreadSanitizer and ARM32 QEMU, covering
  each IO/wait failure, maximum polling, ignored start, unobserved completion,
  drift, post-completion busy, arithmetic boundaries and unrelated-bit retention.
- **135 exact linked-Image cases**, including **34 direct factory comparisons**
  of normal write sequences and conversion. IO/completion/waits remain models.
- The earlier **15 IO**, **19 allocator**, **19 RAM ownership** and **32 audio/IRQ
  integration** cases execute against the same final Image; no audio initcall
  or new section mismatch is introduced.

The full Image now links **17 components, 47 audio functions and five IRQ/RAM
helper exports**. SHA-256:
`875792d01518ea17a974157059e3a04043b148fc481093cb603935dca60ad8a9`.
The previous sixteen sources/RAM implementation and baseline kernel remain
unchanged. The Image retains OLD diagnostics and is not a live trial package.
Evidence/reproduction: `private/audio-clock-2026-11-29/`.

The owner returned home during this work and offered to assist with physical
tests. This checkpoint still involved no TV connection, settings, sound,
reboot or persistent write, and remains local/uncommitted/unpushed. Next is
real CKGEN ownership/IO and a bounded silent diagnostic, followed by the
remaining board clock/stop work. Prepare fresh trial metadata before any boot.

## November 29 continuation: reject failed or reset-controlled clock samples

Review of the actual owner `.config` confirms `MACH_MT5886`/`ARCH_MT5886`,
native GPIO enabled, and CPU frequency scaling disabled. Both configured MT5886
CKGEN headers confirm APLL1=3/APLL2=5 and define control bit 31 as `CALI_FAIL`
and bit 30 as `SOFT_RST_CAL`. The earlier MT5891 reference agreed on selectors,
but the observer had incorrectly treated these two fields as unrelated bits.

Every control read now rejects a set failure flag with `OWNER_CLOCK_FAILED`
(-9), or a set reset-control bit with `OWNER_CLOCK_RESET_SET` (-10). Failure
takes precedence if both are set. Initial rejection performs no writes, and
late flags prevent publishing a sample even after the counter has been read.
The implementation does not infer reset polarity, self-clearing behavior or
failure clearing from the field names. It conservatively refuses to continue
and leaves recovery to the exclusive owner; no reset or automatic retry is
added. Existing busy, stale-counter, bounded-wait and checked-conversion
requirements remain.

Validation passes **314 host ASan/UBSan, ThreadSanitizer and ARM32 QEMU cases**,
including each flag combination at every control read. The expanded archived
factory trace has **68 cases**. The final Image passes **241 clock cases**:
**34 direct normal factory comparisons**, plus **20 flagged factory samples**
that the owner deliberately rejects. The same Image also passes the prior
**15 IO, 19 allocator, 19 RAM and 32 audio/IRQ integration cases**. IO and
completion timing remain modeled; none establishes physical PLL behavior.

The full Image still links **17 audio components, 47 audio functions and five
IRQ/RAM exports**, with no audio initcalls or section mismatches. SHA-256:
`4780229e67fc5b6247835e66cbcd91d16e62234a1040846cf47836f203369405`.
The original sixteen audio components, RAM implementation and baseline kernel
remain unchanged. Old diagnostic metadata remains unsuitable for live use.
Evidence and source snapshot: `private/audio-clock-status-2026-11-29/`.

The ownership review found existing CKGEN mappings and aliases in platform,
GPIO, UART and NAND code. The reviewed GPIO register ranges and NAND call sites
are separate from meter offsets `0xc0`/`0xcc`; UART's CKGEN access macros have
no call sites in that source. This limited review does not establish global
exclusion against firmware or other modules. A private lock or cooperative
iomem reservation alone cannot supply it. The Linux meter adapter and a fresh,
bounded silent diagnostic remain the next steps. No TV connection, settings,
sound, reboot or persistent write occurred during this checkpoint.

## November 29 continuation: read-only stock clock baseline

After the owner returned home, a bounded read-only SSH check verified the stock
kernel's MT5886 identity and all four CPU cores online. The existing MMIO page
mapping was checked before reading control/count/control three times. All three
snapshots returned control `0x80000200` and counter `27648`: CALI_FAIL is set,
busy and reset-control are clear, and selector 2 is SYSPLL_D2. The counter was
not converted into a frequency because no new measurement was requested and
factory users were not excluded. This is not an audio-clock diagnosis or an
explanation of the frozen firmware.

The small reader used O_RDONLY and read-only mappings. It was uploaded only
to verified `/tmp` tmpfs, checked against its local hash and removed afterward.
The boot ID stayed unchanged and CPUs remained `0-3`. No calibration, register
write, reboot, sound or setting change occurred. Evidence and the bounded
reproduction script are in `private/audio-clock-live-2026-11-29/`.

The observed inherited failure flag makes conservative preflight rejection
relevant on the real board. Before a calibration trial, the owner must establish
both meter ownership and verified recovery. The first fresh owner-kernel probe
can read and log status without programming the meter or audio hardware.

Further archived execution traces cover `GetPLLCounter`, which sets bit 30 and
waits 20 us before starting calibration. Twenty-four instruction cases verify
its five masked writes, raw count return and unbounded poll. The factory accepts
modeled sticky failure/reset flags and an ignored start; neither its return nor
a self-clearing reset model proves recovery. Its per-write critical sections
also do not serialize a whole measurement. `BSP_CkgenInit` clears only the
window field. Evidence: `private/audio-clock-reset-2026-11-29/`. No reset was
attempted on the TV.

## November 29 continuation: compiled read-only owner-kernel probe

[`clock_status_probe.c`](../tools/owner-modules/clock_status_probe.c) now builds
as a standalone diagnostic module against owner Image
`4780229e67fc5b6247835e66cbcd91d16e62234a1040846cf47836f203369405`.
It performs three control/count/control snapshots using the real ordered ARM
`readl` sequence, emits the raw values to the kernel log, and releases its
temporary 16-byte mapping. It writes no registers, configures no clocks, starts
no audio, and creates no worker or persistent state. It explicitly does not
interpret the count as a fresh frequency or claim shared-meter ownership.

Ten cases run the actual module initialization/cleanup after applying all
twelve relocations with the exact owner Image's compiled loader. The four
imports resolve to real exported symbols; no synthetic unresolved address or
veneer is needed with long calls. Mapping failure and interrupt/IRQ-disabled
contexts perform no register reads. Successful cases make exactly nine reads
and preserve raw failed/reset/busy/changing values in the log arguments. An
MMIO write traps the harness; none occurs. These are compiled-code checks with
modeled mapping, registers and logging, not a live module test.

Evidence: `private/audio-clock-probe-2026-11-29/`. Next is fresh diagnostic PID 1
integration, per-boot metadata/log binding and a monitored RAM-only trial.
The TV has not been rebooted or handed off during this continuation.

## November 29 continuation: physical clock-status RAM trial passed

The latest owner kernel completed a monitored physical RAM boot. Its dedicated
[`clock_status_init.c`](../tools/owner-modules/clock_status_init.c) reached PID 1,
started the existing USB logger, loaded only the read-only clock module and
waited for the armed watchdog. The deterministic
[`pack_clock_status.py`](../tools/owner-modules/pack_clock_status.py) archive
contains no audio startup, compatibility test, framebuffer driver or drawing
program. The configuration differs only in its initramfs source; the complete
17-component audio object is byte-identical to the prior reference build.

The actual ARM decompressor reproduced the complete packaged Image offline,
and the kernel's actual module relocator/init path passed ten probe cases against
that exact Image before launch. The physical RAM/OSD bindings, USB marker,
uploaded hashes and cached/uncached log tag were checked against the same stock
boot. The initial loader dry run failed to allocate a contiguous 4 MiB block.
Reclaiming clean page cache/slabs allowed a second dry run to pass. No stock
reboot or process termination was used to obtain the staging block.

One display plane was disabled, with a zero hardware bitmap. This clock-only
trial preserves its descriptor-table pages without asking it to scan a display
surface; enabled planes still pass the strict descriptor/bitmap checks. Both
metadata captures agreed on the table pointer and boot ID, and the pointer was
rechecked immediately before handoff. The image drew nothing to the screen.

The physical log reports:

```text
0.678 s: owner-clock-init entered PID 1
3.283 s: USB log setup rc=0
3.284 s: owner-clock-status completed three snapshots
3.284 s: init_module rc=0 errno=0
3.327 s: USB log close rc=0; awaiting watchdog recovery
```

All three control/count/control snapshots were
`0x80000200 / 27648 / 0x80000200`, matching the earlier stock baseline. The
field labeled CALI_FAIL remains set across the handoff; reset and busy are clear.
Selector 2 is SYSPLL_D2. No calibration was started, so the counter is stored
state and supplies no fresh audio frequency, PLL-lock proof or fault diagnosis.

Stock SSH recovered automatically after **94.323 seconds**. All four CPUs were
online and the diagnostic modules were absent. The **55,619-byte RAM log has
no wraps**, cached/uncached copies agree, and the **56,863-byte USB log** contains
the same three samples plus the unique final marker. No clock-register write,
audio start, display rendering, eMMC, bootloader or fuse write was issued by
the diagnostic. Panel appearance and speaker output were not evaluated.

Image SHA-256:
`eddace48e73ba78e3b7c4473b030d52d9ef625bec0fa67d52286934df0803da7`.
Bound zImage/DTB SHA-256:
`fcff1a11673bf8dd3ed51800f35f0e18d19ab815aaf2ca8436c0ef3425b34332`.
Evidence, exact sources, logs and reproduction scripts:
`private/audio-clock-trial-2026-11-29/`. The isolated VM overlay is
`/var/tmp/mg-clock-trial-2026-11-29/tree`; the prior reference build and baseline
remain unchanged. These per-boot bindings expired when stock recovered and must
never be reused for another handoff.

This establishes that the rebuilt owner kernel can initialize and execute the
read-only clock path on the physical TV. DSP preparation/start, fresh clock
calibration, DMA stop, sound, inputs and autonomous startup remain open. The
overall estimate remains **approximately 35%** toward dependable replacement
firmware. The next milestone is bounded clock ownership/calibration/recovery,
followed by the remaining board stop and startup integration.

## November 29 continuation: bounded clock diagnostic and Linux ownership

The new raw diagnostic reproduces the factory reset-request sequence while
bounding every poll and retaining partial observations. It records bit 31 and
post-request bit 30 without assuming what clears either field. A completed
trace is not a frequency, reset-success or audio-readiness result. Factory
full-word RMW may write an inherited flag back before requesting reset, so a
cleared flag alone cannot identify which step changed it. The strict observer
continues to reject the physical `0x80000200` baseline without writing.

The Linux adapter now owns the cooperative resource reservation and module pin,
serializes the whole operation, checks context and stale generation tokens, and
adds a 5-ms deadline around real IO/delay callbacks. An uncertain failed write
poisons the lease; subsequent operations and release refuse and retain ownership.
Post-write release also requires two idle, flag-clear, configuration-consistent
observations. These checks do not prove exclusion of existing static/raw-memory
aliases or unknown hardware actors. The exact profile declaration and dedicated
boot environment are prerequisites, and an external watchdog remains necessary.

The new isolated build links 19 components and nine exported helpers without
initializers. Its configuration and prior clock/IO/reservation objects are
unchanged; the working reference and baseline are preserved. The diagnostic
passes 258 host sanitizer and ARM32 userspace model cases, plus 179 cases against
the exact linked kernel, including 14 archived factory write comparisons. The
Linux adapter passes 169 ASan/UBSan cases and a separate TSan run, including
contention, deadline and retained-ownership failures. The unchanged observer
passes 241 exact-Image cases. These results use modeled MMIO and services.
The Linux adapter also passes 210 exact-Image cases, executing its actual ARM
context checks, inline IO and core calls with external Linux services modeled.

Image SHA-256:
`27486c67c1ff16597d1761015239f87cfceb6106253766fee066bc37ce6a692c`.
Evidence and reproduction scripts: `private/audio-clock-linux-2026-11-29/`.
This is an offline integration Image with an old initramfs, not a deployable
trial. No TV access, clock write or sound occurred during this checkpoint.

Overall completion remains **approximately 35%**. This advances the diagnostic
infrastructure; physical fresh-clock behavior, DSP stop/start and usable audio
remain open. Next is a dedicated one-shot diagnostic module and newly bound RAM
trial, followed by physical interpretation of the recorded clock behavior.

## November 29 continuation: physical bounded clock diagnostic completed

The 19-component owner kernel ran the new one-shot clock module on the TV.
Dedicated PID 1 required successful USB logging before loading the module with
`arm=1 source=3 max_polls=128`. Claim succeeded with generation 1. The diagnostic
completed all five writes, observed busy then idle across 53 polls and recorded
raw counter **12,583**. It neither programmed the audio PLL nor started audio.

| Step | Before | Attempted | Readback |
| --- | --- | --- | --- |
| Divider zero | `80000200` | `80000200` | `80000200` |
| Window zero | `80000200` | `80000200` | `80000200` |
| Select APLL1 | `80000200` | `80000300` | `80000300` |
| Request reset | `80000300` | `c0000300` | `00000300` |
| Start once | `00000300` | `00008300` | `00008300` |

After the 20-us reset wait, control remained `00000300`. The last poll and both
counter-bracketing reads were `80000300`. Thus the earlier setup writes did not
clear bit 31, the reset-request readback had both high bits clear, and bit 31
was set again at the observed completion. This is one physical sequence, not a
general proof of bit polarity, reset recovery, count freshness or PLL lock.
The count differs from the earlier stored SYSPLL_D2 value of 27,648. No validated
physical frequency or healthy-clock claim is derived from it. The strict production observer stays
unchanged until the status semantics are resolved.

Offline inspection of the compiled factory `_AudPllInitial` supplies a useful
numerical cross-check. Its active APLL1 path accepts 147,156,000–147,756,000 Hz.
The factory's assumed 24 MHz reference and mode-zero arithmetic convert 12,583
to 147,457,000 Hz, inside that band. This is numerical consistency, not an
independent measurement of the reference or proof of PLL lock. A legacy CLI
lists a doubled target, but its `BSP_Calibrate` calls for selectors 3/5 are no-ops
in this compiled module; that target must not replace the active startup band.
The inspected factory meter readers poll bit 15 and use the count without
interpreting bit 31. The factory calibration-failure message is driven by a
frequency comparison. None of these observations resolves bit 31's semantics.
Exact instructions, literals and search limits are recorded in
`private/audio-clock-diag-2026-11-29/status-interpretation-review.md`.

Release returned `-EBUSY` because the final flag remained set. The adapter
retained its resources/pin and latched the lease unavailable. Module init still
returned zero, preserving its permanent owner identity until the watchdog.
The TV returned to stock automatically in **93.829 seconds**, with four CPUs
online and diagnostic modules absent. All 11 diagnostic lines match between
the USB and retained-RAM logs; cached/uncached RAM copies agree. The RAM log used
56,392 bytes without wrapping, and the USB log contains 57,659 bytes and the
unique final marker. No sound, unmute, framebuffer drawing, eMMC, bootloader or
fuse write was issued by this diagnostic.

Before launch, 90 cases executed the actual module init and linked backend/trace
instructions against this Image. The actual kernel relocator applied 29
relocations; all eight imports were checked against real export entries, with
no synthetic imports. PID 1 passed 17 sanitizer scenarios, and six packaging
test groups checked archive contents and malformed ELF rejection. PID 1 and its
archive reproduce byte-for-byte from the saved source snapshot. The exact ARM
decompressor reproduced the complete Image; staging and entry checks passed.

The loader's first dry run could not allocate a contiguous 4 MiB staging block.
One clean-cache/slab reclaim made the second dry run succeed; no stock reboot,
process termination or sync call was used. Fresh USB/RAM/OSD bindings, upload
hashes and recorder readiness were rechecked before the single handoff.

Image SHA-256:
`6395bdb90d3299f25193bcaf486eb5ab65c8ba37693b0e136cd9b6850a42c8d9`.
Bound image SHA-256:
`943071d4de835e62b0c921761706258966d7d135a8c7b0d9c83f8de30f07cc0b`.
Evidence, source snapshot and reproduction scripts:
`private/audio-clock-diag-2026-11-29/`. The previous owner builds remain
unchanged. All bindings from this completed boot have expired.

Overall completion is now **approximately 36%**. The new capability is a
bounded clock transaction and retained-lease behavior exercised on the real
TV. Next is resolving the recurring status bit against factory behavior and
implementing the remaining board clock/processor startup requirements. Working
speaker playback, dependable DMA stop, inputs and autonomous boot remain open.


## November 29 continuation: bounded APLL1 startup verified offline

The owner requested ongoing publication of findings and handoffs as a tutorial.
The new [reader walkthrough](owner-firmware-tutorial.md) links source-only tests,
physical results and explicit remaining work. The repository remains private;
readers need access. The [evidence summary](evidence/mg186-audio-checkpoint-2026-11-29.json)
contains portable hashes/results; raw logs, owner identifiers, factory binaries
and per-run boot bindings stay in local archives.

The archived factory `BSP_GetIcVersion` reads the full word at `0xf000d064`.
Two same-boot, read-only physical reads returned **`0x58860002`**. The temporary
hash-checked helper was removed afterward. This is distinct from the APROC
firmware response `0x5886d133` and selects the normal APLL1 branch. It was the
only TV interaction in this checkpoint; there was no handoff, clock programming,
setting change or audio startup.

`aproc_pll.c` now reproduces default APLL1 analog setup, PCW/strobe programming,
a minimum 1000-us wait, and source-3 observation, with at most three attempts.
Only successfully measured values outside the inclusive 147,156,000–147,756,000
Hz band retry. A valid result permits the observed divider writes. Every IO,
delay and observation is guarded; callback errors or exhausted attempts stop
before the divider. The factory's void wrapper continues to divider programming
even after initialization fails; that behavior was deliberately not copied.
Partial reports preserve the last valid observation and uncertain write attempts.
There is no rollback, unmute, processor release, APLL2 setup or shared routing.

Independent review/tests passed 799 host ASan/UBSan cases and a separate 799-case
TSan run, each including 400 concurrent independent contexts. The same source
passed 799 cases as a static ARM32 userspace program under QEMU. Separately,
69 actual factory ARM cases trace masked writes, both chip branches, PLL1/PLL2
and full routing. Another 143 cases execute the actual new APLL1 function in
the final linked Image (102,265 ARM instructions), matching successful factory
traces and the intentionally shortened failure paths. The review found no
actionable defect within the callback contract. Hardware effects, elapsed waits,
physical guard state and validated-frequency callbacks remain modeled.

The isolated build links 20 audio components and 53 global audio functions,
retains nine exported helpers, and has no audio initializers. Prior clock,
clock diagnostic, Linux clock adapter, IO and reserved-memory objects are
byte-identical to the preceding reference; the baseline and completed physical
trials are preserved. Image SHA-256:
`919a9f16da24fc45899308b1ab9d73217a78bae622b8de2f057de16584968cd5`.
It embeds an old initramfs and **must never be deployed**. Reproduction scripts,
source snapshots, reviews, proofs and hashes are retained under
`private/audio-pll-2026-11-29/`.

New factory findings refine two details. `x_thread_delay(1)` reaches a
millisecond-to-jiffies conversion, so the APLL1 wait is at least one millisecond,
not one microsecond. Default APLL2 parameter 5 uses the **same 147.456 MHz**
target; parameters 4/7 select **135.4752 MHz**, both with ±300 kHz tolerance.
The earlier private status review's generic APLL2 sentence omitted that branch
distinction; its original artifact is preserved and this correction supersedes
that sentence. APLL2's HDMI sigma-delta bank depends on software-selected port
state and includes an explicit set/clear pulse. Full `AudPllInit` also programs
shared audio routing even after failed PLL wrappers. None of those later paths
is implemented or exercised physically by the APLL1 core.

Physical meter bit 31 remains unresolved. Searching primary-source material
provided no matching authoritative polarity/acknowledgement explanation. The
strict observer therefore stays unchanged. Raw diagnostic success cannot act
as the new core's validated measurement callback. Exclusive register/meter
ownership, independent board mute and held/quiescent consumers/DSP/DMA remain
physical backend requirements.

Overall completion stays **approximately 36%**. This adds verified startup
logic and a better reproducible handoff, but no new physical audio capability.
Next: implement APLL2/shared routing from the archived evidence while resolving
meter validity and the board mute/stop requirements needed for real startup.


## November 29 continuation: default APLL2 and shared routing verified offline

The new `aproc_pll2` component completes the software sequence for the factory's
default Fs5 audio-clock startup. Its combined entry validates all inputs before
any callback, runs the unchanged APLL1 core, runs APLL2, then applies shared
routing only if both current-call operations succeed. There is no caller-supplied
readiness flag and no continuation into routing after a failed PLL operation.
No TV access, audio, setting change or storage flashing occurred in this checkpoint.

Exact factory bank initialization supplies a new concrete dependency: ports
1/2/3 initialize HDMI digital offsets `0`, `0x1000`, `0x2000`. The wrapper selects
`0x1000` when its software current-switch value is zero. The owner API accepts
only those resolved offsets; it does not interpret invalid ports as bank zero
or claim that a geometrically valid bank is the currently owned one.

Default APLL2 uses the inclusive 147,156,000–147,756,000 Hz band. Setup and each
attempt preserve the observed fresh RMW ordering, explicit sigma-delta bit-7
set/clear pulse, and separate 100-us/900-us/100-us waits. A successful numeric
out-of-band observation may retry up to three times (one with no-retry set).
Every guard, IO, delay or measurement failure stops immediately, including
uncertain writes between the pulse edges. No guessed cleanup clear or rollback
is performed. Default divider values vary with the Mclk enum. Standalone enum 5
reports the factory divider NO-OP distinctly; combined startup rejects it before
APLL1 begins. Alternate Fs4/7 paths and runtime rate changes are not implemented
by this default-startup component.

Shared routing updates the observed fields at `d21c`, copies the observed low
three bits to `d438`, directly writes `524c=02220823`, and updates `d214`, `d218`
and `d36c`. One aligned read of the already-readable `d21c` word replaces the
factory's two byte loads and verifies the selected fields before proceeding.
This deliberate adaptation and stricter mismatch refusal are recorded in the
comparison contract. Each stage retains its own partial report. Successful
callback execution and accepted supplied frequency values remain separate from
physical PLL lock, actual consumer idle and processor readiness.

Validation passed **3,791 cases** under ASan/UBSan and separately TSan, each
including 400 independent concurrent calls. The same 3,791 cases passed as a
static ARM32 program under QEMU. An independent harness executed 124 factory ARM
cases, including actual initialization of the three HDMI bank-table entries.
Another **414 cases** executed the new functions and unchanged APLL1 directly
from the final kernel Image, totaling 773,558 ARM instructions. These compare
successful traces and permitted error prefixes at every callback/guard boundary,
including uncertain writes, invalid inputs, retries and routing mismatches.
No actionable defect was found within the pure callback contract. Hardware
side effects, timing, guard state and validated measurements remain models.

The final isolated build links **21 components, 55 global audio functions and
nine exported helpers**, with no audio initializers. Image SHA-256:
`78b7fbe2dee2e3c011c90b3035ab08cf5666988128ba651822198b686c8135a0`.
It retains an old initramfs and **must never be deployed**. The prior APLL1,
clock, clock diagnostic, Linux clock adapter, IO and reserved-memory objects are
byte-identical. Local proofs, source snapshots and reproduction scripts are
under `private/audio-pll2-2026-11-29/`; the
[shareable summary](evidence/mg186-audio-pll2-2026-11-29.json) records hashes and
limits. Previous completed trials and archives are preserved.

The first link attempt exhausted the build VM's 9-GiB disk. The VM was stopped
normally and expanded to 16 GiB using its existing manager, preserving its
configuration except disk size. After restart, all six overlay mounts were
restored and all 20 protected baseline/reference/trial artifact hashes matched.
The link then passed. No earlier build artifacts were deleted to make space;
the failed link log and mount/configuration evidence are archived.

A parallel [quiescence investigation](mg186-audio-quiescence.md) inspected 114
byte-identical factory function bodies and matching kernel excerpts. It found
input-control bits at `5018`, `501c`, `5060`, and suspend/resume clock-field
writes, including a word shared with video. It did not find a hardware idle or
outstanding-transaction acknowledgment. Factory suspend powers PLLs down before
APROC close, and several apparent stop/flush routines use software flags or
shared-memory commands. Those findings do not justify a successful physical
stop guard. This inspection was not a hardware test or a new executed ARM suite.

Overall completion remains **approximately 36%**. Default clock-startup logic
is now implemented and verified, but this checkpoint adds no physical audio
capability. Next is resolving real ownership/mute and hardware or firmware
acknowledgments that prove quiescence, alongside a defensible meter-validity
policy. Physical DSP startup and speaker playback remain unestablished.

## November 29 continuation: Linux mute diagnostic and firmware-side close

The new [mute Linux adapter](../tools/owner-audio/aproc_mute_linux.h) supplies
the actual kernel mapping, ownership, context, common-lock and deadline layer
for a one-shot diagnostic. Claim checks the exact dedicated profile, all 20
USB configuration cells and one online CPU, pins its caller and reserves/maps
the 76-byte register span without MMIO. Assertion holds `mt53xx_bim_lock`
through the entire five-read preflight and two-pin primitive. Both pins must
already be GPIO outputs; unfamiliar direction/routing refuses before any write.

The audited normal USB GPIO users share this lock. USB power GPIO213 shares
register words, so unrelated bits must be preserved. Overcurrent GPIO404 maps
to a different PDWNC bit. An unlocked native output-query path and vendor
pinmux paths must be excluded by the dedicated profile. The exact platform
object contains no conditional delayed-backlight timer. Existing static aliases
and unknown firmware/MCU access are not revoked by the iomem claim.

Each callback checks the inclusive 5 ms deadline before and after MMIO. Any
attempted write retains the mapping, resource and module pin until reboot,
even after success; late errors preserve that uncertain effect. Never-written
attempts can release. A caller that successfully claimed must keep its BSS
owner identity and stay loaded regardless of the diagnostic result. The
adapter has no automatic initializer, unmute, audio start or PLL operation.

Validation passed 153 ASan/UBSan and 153 separate TSan source-model cases,
covering all 62 before/after-MMIO deadline boundaries, staged acquisition
failures, profile mismatch, stale generations, real pthread lock contention,
partial evidence, forbidden offsets and unrelated-bit preservation. Another
196 cases execute the actual linked adapter, mute core, mutex, BIM spinlock,
IRQ/context and MMIO instructions. DT/resource/time/pad behavior remains
modeled; execution does not establish hardware effects or acoustic mute.

The new Image is
`51c8f8f7bf6145918498354a1f055093a159f57e510a32141d19081091743979`, with
22 components, 58 global audio functions, 12 exported helpers and no audio
initializers. Earlier PLL/clock/IO/reservation objects are unchanged. It retains
an old initramfs and **must never be deployed**. Exact build and evidence:
`private/audio-mute-linux-2026-11-29/`.

The dedicated mute-only module also compiles and passes 156 actual
module/backend instruction cases. The kernel's real relocator applies 22
relocations using seven genuine exports, with no synthetic imports. The sole
`arm` parameter defaults false; owner identity/lease reside in BSS and exit is
null. Tests execute the real module init, while surrounding loader lifecycle
is modeled. The new PID 1 requires USB logging before its single `arm=1` load
and waits for recovery; 17 sanitizer cases and eight packer groups pass. Static
ARM compilation used nondeployable placeholder IDs. No new full trial Image or
live bindings were assembled. Local archives are
`private/audio-mute-module-2026-11-29/` and `private/audio-mute-init-2026-11-29/`.

A separate read-only stock check recorded three identical decoded snapshots
in the same boot: chip `0x58860002`; GPIO205 route0/direction1/latch1/input1;
GPIO211 route0/direction1/latch0/input0. The reader was removed. No GPIO, clock
or audio setting was written. These are historical stock observations, not
owner-kernel mute assertion or continuing ownership evidence.

The selected prepared audio payload is raw ARM/Thumb code. Its command-4
callbacks update software state; inspected workers acknowledge close and return
to open-command waits. The sender's polled bit is a mailbox handshake, with
unbounded factory loops. Twenty-two fragment instruction cases pass with
modeled RAM and mailbox responses. They do not cover complete decoder paths,
all workers or physical bus completion. The follow-up transfer inspection
identifies CPU ring copies and a concrete address-driven audio-port mechanism;
the latter's mapping, direction and disable/drain semantics remain open. Its
29 instruction cases include IRQ-driven address/control rearming after the
close callbacks, not after a modeled complete worker-acknowledgement lifecycle.
Shared/cache waits and a pointer helper's counter-limit return also show why
software callback completion is not yet the port's drain contract.
The [quiescence document](mg186-audio-quiescence.md#firmware-side-close-and-transfer-investigation)
records the offsets, address-space distinction and precise next investigation.

Whole-member byte searches inspected 3,319 U-Boot files and 51,399 Linux files
from the cached Panasonic EUIDTV19M packages. The named queries found matching
header fields but no meter consumer resolving bit 31. This is bounded search
coverage, not absence of a specification or of differently named code. The
factory count multiplication wraps above 178,956, independently of hardware
counter width. An additive correction also preserves the earlier research
mistake: default Fs5 APLL2 has the same 147.456 MHz target as APLL1; 135.4752 MHz
is the alternate Fs4/7 target. Selector changes alone do not predict different
counts. The strict meter policy is unchanged.

Overall completion remains **approximately 36%**. The new backend and firmware
trace advance implementation and narrow the physical questions; they add no
verified owner-kernel audio capability. Next is the separately bound mute-only
trial and resolution of the identified port/clock contracts. Sources and
sanitized evidence are indexed in the [current summary](evidence/mg186-audio-mute-2026-11-29.json);
the tutorial, handoff and evidence are updated together for GitHub readers.

## November 29 continuation: APROC address, close and IRQ protocol

This continuation adds offline evidence for the specific remaining backend
contracts. The 22-component kernel and mute-only diagnostic are unchanged;
there was no TV connection, RAM handoff, sound or setting change.

The [new protocol document](mg186-aproc-stop-protocol.md) records five layers:

- **22 firmware CPU-map cases.** Actual reset/runtime and CPU setup construct
  the complete 4,096-entry table. The inspected port section-address bits are
  identity within APROC, with CP15 selecting a peripheral-port region. This
  does not establish a same-numbered host address or a fixed-offset alias.
- **57 firmware close/proxy cases.** Tests now execute selected worker cleanup
  through all five close acknowledgements and next-open checkpoints. The
  actual IRQ subhandler can subsequently rearm each modeled port bank. This
  extends the earlier callback-only result without reconstructing prior
  in-flight history. The per-lane request helper has an unbounded wait and
  still lacks validated completion semantics.
- **35 factory host cases**, with 53 byte-identical function extracts. The
  existing four-word target-memory proxy is a real alternate access route.
  Its host wrapper merely requests a 1 ms delay, accepts stale/mixed replies,
  overreads for count five and submits after exhausting busy waits. Other
  writers to its request channel hold a different semaphore. Both incoming
  firmware channels can overwrite the same reply words. No fresh reader or
  physical stop guard was added.
- **102 factory IRQ cases.** Channels 0–3 have different payloads and literal
  source-ack stores. Channels 0/2 share 37 consumers, some of which directly
  read source0 argument2 regardless of the dispatch source. Registrations are
  shared; close leaves callbacks installed while deleting semaphore handles.
  A deliberately injected later IRQ2 reaches a deleted handle in the model,
  not in an observed physical late interrupt.
- **512 exact-Image kernel IRQ cases.** Actual lock/IRQ/GIC/BIM instructions
  distinguish source ack, aggregate cleanup and GIC delivery. The compiled
  aggregate-default policy does not clear BIM enable when masking. Modeled
  IRQ/hwirq values test field selection, not a live domain-map observation.

Known ordinary, source2 and log producers use mailbox words disjoint from the
proxy's response slots. This bounded audit does not identify source3's producer
or exclude arbitrary indirect writers. A future reader needs complete
request/reply ownership, aligned windows with understood read effects, and a
bounded fresh-completion contract. Four target reads are not atomic. The
firmware source-clear instruction follows response publication, but its
hardware relationship to host pending-clear and visibility remains open.

These results replace a vague “DMA might still be running” concern with a
finite set of port, worker, cache and interrupt contracts. They do not prove
physical quiescence. **Overall completion remains approximately 36%.** Next is
the justified read/stop protocol and the separately bound mute-only trial when
the owner is available. The [evidence summary](evidence/mg186-aproc-protocol-2026-11-29.json)
pins the exact inputs, scope and proof hashes; the preceding checkpoints remain
separate historical evidence.

The CPU-map harness is now a public, pinned-payload checker with explicit input
and new-output paths. Its 22-case result matches the private reference apart
from script identity and runtime-version metadata. Eight public CLI tests
verify unsupported/missing inputs, disabled-assertion refusal and preservation
of existing output. No vendor payload is included. The corrected private host
replay also reproduces the same 35-case proof while preserving 80 prior
file snapshots; an additive erratum records the historical loader side effect.
Another additive audit records one unresolved historical disassembly-text
binding, verifies its finalized replacement against 120 pinned instructions
and preserves all 87 IRQ archive files. The 102/512 executable IRQ results do
not depend on that text. The evidence summary retains this distinction.

## November 29 continuation: owner read callback and the lane-3 stop race

The [owner read-protocol checkpoint](mg186-owner-read-protocol.md) adds actual
owner-written APROC code: a 64-byte replacement for the pinned type1/command1
callback. It reads one target word and commits an echoed request ID after
publishing the data. Three original mailbox-helper calls preserve their
discarded register read; two zero-operand barriers separate invalidation,
data and commit. The stock four-word wrapper is incompatible. This remains
an offline development payload, separate from default image preparation and
without a production host adapter or new TV trial.

Eleven public patcher/assembly checks pass, including independent ARM assembly
identity, resolved helper branches, unsupported-input rejection with optimized
Python, and preservation of existing input/output files. The patcher pins both
input and output digests and modifies nothing outside the callback span.
The independent public verifier adds 18 actual-instruction cases through both
full IRQ dispatch paths and eight CLI/API checks, including optimized Python.
It preserves the modeled pending registers instead of inventing their clear
semantics. Partial publication, initial matching cookies, cookie reuse and
both-channel overwrite have explicit cases. A committed cookie is reached
before the source-ack helper, separating reply identity from request admission.

New host evidence adds 33 actual-ARM cases. Both nonrecursive producer gates
exclude seven identified normal wrappers, while tested close-done and SRC IRQ
consumers still complete. Raw senders/BIM writes bypass those gates, lifetime
changes can delete them, and prior requests can remain in flight. Try-lock and
rollback are viable for cooperating writers; they are not complete ownership.
An initially suspected IRQ-to-sender call path was disproved by executing its
actual mode-2 branch. The next host transaction must bind the owner payload,
never reuse a submitted cookie, validate ordered samples, and distinguish reply
completion from permission to issue another request.

Another 48 firmware cases locate the exact masked six-lane prefix and prove
a concrete completion race. The real interrupt path can clear lane3's bit31
in software while its stop helper polls, then reenable lanes0–2. No hardware
clear is modeled for that lane. The bounded APROC-resident stop adaptation
must maintain IRQ/rearm exclusion and end before `0x1db8`; full-word zeroing,
reconfiguration and IRQ reenable are outside that prefix. Request-clear is
still not physical drain. The dirty flag is cleared before the first request
and cannot establish success or authorize retry.

The matching source audit examined 1,961 platform source members and nine
byte-identical factory function extracts without finding a specification that
binds host pending-clear to fresh reply visibility. This is bounded source
inspection, not an execution test. The new cookie protocol makes response
identity explicit while retaining the board-specific visibility requirement.

An additive provenance recovery also reproduces the exact earlier 4,586-byte
log-disassembly text and its original SHA-256 from the known header and
unchanged instruction body. The prior “unresolved” erratum remains historical;
none of its frozen files was rewritten.

The kernel and physical audio capability are unchanged. **Overall completion
remains approximately 36%.** The [evidence summary](evidence/mg186-owner-read-2026-11-29.json)
and handoff distinguish the new owner payload from the unchanged kernel and
retain the requirements for a later, separately bound physical trial.

## November 29 continuation: bounded host reader and APROC lane core

The [host-reader and lane-core checkpoint](mg186-owner-read-host-and-stop.md)
implements the two operations justified by the preceding investigation. No TV
was contacted and no sound, setting, flash or RAM-handoff change occurred.

The host reader captures its backend and lease, verifies the exact owner-read-v1
image, requires target approval and independent admission, and consumes each
nonzero cookie before possible writes. Ordered cookie/data/cookie sampling and
a final guard gate caller output. Successful replies remain `REPLIED` until
separate retirement; submitted errors poison the session, and late completion
cannot authorize retry. Cookie exhaustion never wraps. The independent suite
passes nine behavior groups, 50 callback faults and 53 reentry boundaries under
ASan/UBSan and optimized compilation. These checks do not establish concurrent
Linux ownership or physical mailbox ordering.

An isolated owner-kernel build links the reader as its 23rd audio component,
bringing the total to 61 global audio functions while retaining the same 12
exports and no audio initializer. Prior clock, PLL, mute, IO and reservation
objects are byte-identical; baseline and physical-trial artifacts remain
unchanged. Image SHA-256:
`43631357ed1323ff65a9b879354d9296f7a305f554e453561f582509a15175e9`.
Its old initramfs and lack of fresh trial bindings make it an offline artifact,
not a deployable Image. A 40-field ABI probe compiled by the same ARM toolchain
records exact callback/session/report layouts for instruction-level testing.

Sixteen paired cases then execute that exact host Image against the actual
patched APROC callback/helpers/IRQ paths: 40 host API calls, 12 APROC IRQ
executions and real linked `memcpy`/`memset`. Partial/delayed/foreign replies,
late completion after timeout, source ACK without admission, uncertain writes,
final-guard/deadline failures and cookie exhaustion pass. The bridge models
visibility, scheduling, timing and ownership; no source-clear hardware relation
is invented. The initial verifier expected `__memzero`, whereas the compiler
uses `memset`; only the harness coverage requirement needed correction.

The separate APROC core adapts only the masked lane-request prefix, using
absolute APROC addresses and finite polling across three banks and six lanes
each. It preserves the two clear branches and partial observations. All 967
public sanitizer cases and 62 archived factory-trace comparisons pass. Its
result is request-clear, not physical drain. A real resident caller must keep
IRQ/rearm exclusion after success and failure. The ARMv6 object needs its
constant table, two EABI helpers, a 668-byte report and at least the measured
736-byte core stack plus callback/helper headroom.

Two new reset/runtime-prefix cases show that startup writes beyond the loaded
payload and does not blanket-clear unloaded RAM. They stop before main; the
untouched candidate extension does not prove later allocator/DMA exclusion.
The placement analysis therefore proposes a new 128 KiB suballocation beyond
the known factory pool, with separate staging and a private stack. A defined
one-word command3 no-op can branch to it. That patch changes the full firmware
hash, requiring an explicit reader binding update and revalidation.

The next resident entry must mask IRQ/FIQ, run the bounded operation, publish
an explicitly terminal result and park. It cannot return to the original IRQ
epilogue or workers. Source ACK may therefore never happen; terminal publication
cannot use the ordinary reader's retirement-to-ready contract. Physical SoC
addressing, cache visibility, full ownership and actual port drain remain open.

**Overall completion remains approximately 36%.** This checkpoint advances the
offline implementation and exact build, while speaker playback, complete
device operation and persistent replacement boot are still unproved. The
[evidence summary](evidence/mg186-read-stop-2026-11-29.json) keeps those boundaries
separate from successful software tests.


## November 29 continuation: terminal resident and unlaunched mute trial

The [terminal resident](mg186-terminal-resident.md) now links the lane-request
core with register-only entry checks, an owned 8 KiB stack, local memory
helpers, terminal mailbox publication and permanent park. The extension is
128 KiB; code/rodata uses 2,868 bytes and observed stack high-water is 744 bytes.
Thirty actual-ARM modeled cases pass. A caught implementation issue mattered:
checking interrupt state after masking again hid a lost exclusion condition;
the final wrapper checks first and publishes guard failure instead.

The strict packager changes only four base bytes and binds the separate base
and extension with a deterministic profile. Twenty-six public package tests,
27 private exact-artifact checks, 26 structural build checks and 16 checker CLI
tests pass. These are separate suites, not hardware observations. The old host
reader rejects the new base as intended. The combined host transaction,
physical staging and executable visibility remain open.

A first-start dependency audit also established that this command cannot
prepare the conditions for its own installation into running factory firmware.
The initial transition needs an independently established reset/hold state or
an existing factory transition with verified ownership. No such complete
physical route is established by the new resident.

The owner made a short physical window available for the mute-only test.
A fresh diagnostic Image passed 156 compiled modeled cases, with four audited
objects unchanged. Preparation woke the TV and allocated 32 owned RAM blocks,
but every block fell outside the supported retained-log range. The range guard
refused them and unloaded the helper. No mute GPIO, PLL/APROC write, kernel
handoff, memory reclaim or reboot occurred. Final DT and address-bound
decompressor generation were not reached. This is an unlaunched trial, not a
failed mute measurement.

When the owner needed to sleep, power readback confirmed standby, temporary
modules were absent and all four uploaded helpers were removed. Development
continues offline. The immediate implementation is a bounded logger allocation strategy, keeping full-block validation and
failure cleanup while accounting for different stock/owner memory zones. A future attempt
requires a new physical window and fresh bindings; the unlaunched trial stays
preserved.

**Overall completion remains approximately 36%.** This adds a complete offline
APROC resident and identifies the practical logging-preparation failure; it
adds no new physical audio capability. The [current evidence](evidence/mg186-terminal-resident-2026-11-29.json)
records exact artifact identities and separates modeled checks from the
aborted physical preparation. Speaker playback remains unproved.


## November 29 continuation: stock-layout logger allocation

The [new logger profile](mg186-ram-log-allocation.md) addresses the preparation
failure without reusing a stale buffer. The initial idea of merely using
low-memory flags was wrong: stock DMA ends at physical `0x1f000000`, exactly where
the old orchestration window began. Stock uses vmalloc 512 MiB; the owner kernel
uses 384 MiB and has a different direct-map extent.

The separately versioned `mg186-stock-low-log-v1` profile uses whole 64 KiB
blocks in `[0x10000000,0x1f000000)`, within both direct maps and outside the first
256 MiB decompressor window. The helper requests at most 32 order-4 DMA blocks,
without direct reclaim/compaction or kswapd wakeup, and keeps rejected blocks
until the bounded search ends. It initializes only a verified owned candidate,
retains exactly one on success, and frees all pages on failure. Its 100 ms checks
cannot interrupt a stalled kernel call. Load context must be ordinary non-RT;
the allocator's RT watermark concession is not disabled by these flags.

The root receipt checker requires stable before/after fields, the expected
boot and fresh tag, exact profile and complete cached/uncached 64 KiB readbacks.
Its 10 tests pass in normal and optimized Python. A receipt deliberately leaves
layout, exclusive lifetime, physical retention and launch readiness unproved.

Fourteen actual compiled logger guard cases, four kernel-entry cases at the
new boundaries and two reference decompressor table builds pass with explicit
modeled services. Fourteen additional predicate cases check bounds and supplied
protected-span overlap. Those predicate cases do not establish a complete
live inventory, and the reference decompressor is not a future bound image.

No TV access, setting change, sound or kernel handoff occurred. The owner is
sleeping; continue offline until a new physical window. Existing trial scripts
and completed evidence remain preserved. **Overall completion remains about
36%**: this improves diagnostic preparation and allocation behavior, while
speaker output and the initial audio-processor transition still need proof.

The stock-compatible helper compiles offline and its 16 imports match actual
export records in the pinned stock kernel image. The generated configuration
is not identical to stock: 27 namespace differences include six active
crypto/FIQ changes. Independent review found none of those six in either
actual compile dependency record and matched module/page structure layouts
to the previously loaded helper. The 47-case actual-source host suite passes
ASan/UBSan and optimized compilation. These checks do not establish a real
module load or retained log. The [evidence summary](evidence/mg186-ram-log-allocation-2026-11-29.json)
keeps the build, modeled execution and physical limitations separate.

## November 29 continuation: offline mute-package assembly and guarded staging

The [new workflow](mg186-mute-package-workflow.md) assembles actual diagnostic
artifacts with byte-derived capture checks, full logger readbacks and explicit
DT conversion. It canonicalizes memory exclusions, reserves supplied audio/
other supplemental spans and rechecks the actual emitted DT. Thirty public
behavior/filesystem groups pass in normal and optimized Python. A matching
hash verifies identity; independent build/behavior review is still required.

Review exposed two boot-path problems. First, the old dry run frees staging;
its allocation cannot establish a later invocation's layout. The separately
generated loader now validates its actual 4 MiB block, all 1,024 page mappings
and supplied exclusions before any image copy. Nineteen compiled ARM guard
cases pass with explicit service/relocation/page models. Its 35 imports match
actual archived stock export records. The old loader and trial archives are
unchanged. The inherited GFP_KERNEL attempt has no hard latency guarantee.

Second, the old ATAG compatibility code tries physical zero and then 0x100
even with the input argument pointer zero. Three actual old-head executions
show modeled tags replacing the fresh DT's bootargs, memory and external-initrd
settings. The new 22-component mute build disables conversion. Two actual
new-head cases ignore those tag addresses and preserve the appended DT. The
actual LZO decoder reproduces its complete 6,116,480-byte Image, and 156 mute
replay cases pass against that exact Image with the real owner relocator.

The real-binary assembly rehearsal rejected the generic stock DT's conflicting
USB-power arguments. Its successful template and all capture identities are
explicitly synthetic. The package must never be deployed and reports
launch_ready=false. A complete live inventory, continuing ownership, fresh
collector, exact upload/loader binding and recovery orchestration remain open.
No TV connection, sound, setting change or handoff occurred; the owner is
sleeping. No electrical/acoustic mute or owner-kernel playback was established.

**Overall completion remains approximately 36%.** This completes an offline
diagnostic package workflow and fixes concrete launch-preparation faults; it
does not advance physical playback. The [evidence summary](evidence/mg186-mute-workflow-2026-11-29.json)
separates host tests, actual compiled execution, synthetic captures and the
remaining hardware work. The main audio backend still needs a justified first
processor transition and controlled quiet PCM output.

## November 30 checkpoint: prepared compound transfer and legacy hold

Work begun November 29 now includes a pinned Linux transfer path for the
prepared base and separate terminal extension, plus the selected legacy-DSP
control-hold primitive. Both are linked into the broader 23-component owner
Image. The stager hashes private copies of both complete artifacts before
claim access, clears the 32 MiB arena, transfers both pieces without another
permutation and installs shared words. A final guard precedes locked result
publication. Partial-write failures retain ownership and do not start a core.

Host results include 39 synthetic and three exact-artifact transfer cases plus
27 stock regressions in sanitizer and optimized modes, and 653 sanitizer
register cases, including 157 new legacy-control cases. Thirteen actual owner
Image cases execute transfer, kernel SHA math and selected legacy-control
paths with explicit service/device models. Nineteen new factory ARM cases
show startup ordering, size truncation and retry behavior; inherited flags
and run/control bits do not establish a fresh reset or physical drain.

The first build's strict raw-object equality check failed despite successful
compilation. Independent inspection found all 21 unaffected components retain
allocated bytes and resolved relocation/symbol semantics; only 11 are fully
byte-identical. Debug data and compiler-local names account for the remainder.
The original failure is preserved alongside the qualified final result. A
separate additive note corrects an earlier review's unavailable draft trace
binding to the retained final 19-case trace; it adds no execution cases.

The saved host/build/ARM runs completed before the usage limit. November 30
closure verified their bindings and documented the checkpoint without rerunning
them or accessing the TV. This development Image retains an old initramfs and
ATAG compatibility and must never be deployed. **Overall completion remains
approximately 36%**: staging is implemented, but first-start integration,
physical mute and speaker playback remain unproved. See the
[implementation walkthrough](mg186-initial-audio-staging.md) and
[exact evidence summary](evidence/mg186-initial-audio-staging-2026-11-30.json).

## November 30 bounded block: RAM logger collection

The owner paused broad autonomous development to control usage, then authorized
one offline preparation block. The new `collect_ram_log.py` performs the missing
logger acquisition step: explicit expected boot/tag, already installed readers
with independently reviewed pins, two complete memory readbacks, and both
allocation snapshots. The final snapshot follows the second reader-file check
so the boot/state observation brackets all remote operations. This does not
exclude unload/reload between snapshots or establish an ongoing allocation lease.

All eight commands are read-only under the reader contract. Output and elapsed
time are bounded; failures do not retry, reuse an output directory or produce
a successful observation. Raw inputs are retained, and the complete success
record is published last. Killing local SSH cannot prove the remote reader has
exited. Reader binaries themselves still require independent behavior review.

Eighteen test groups pass in normal and optimized Python. They cover changed
identities, absent/not-live modules, invalid geometry, changed reader hashes,
first/last-byte corruption, short/long buffers, every command failure, clock
changes, existing outputs and publication failure. Synthetic integration uses
the existing assembler fixture; local child processes test output caps, errors
and timeout cleanup. No SSH, TV access, VM build, audio or handoff occurred.

This completes only the RAM logger collection component. Memory/display/USB
collection, continuous ownership and launch/recovery integration remain before
a live mute trial. Work stops at this checkpoint. The earlier 36% estimate was
withdrawn because it was not calculated from a fixed acceptance checklist;
historical entries retain it, but it is not the current project measurement.
See the [collector instructions](../tools/owner-trial/README.md#collect-an-existing-ram-logger-allocation)
and [saved evidence](evidence/mg186-ram-log-collector-2026-11-30.json).

## November 30 next bounded block: display, memory and USB collection

`collect_tv_context.py` supplies the remaining six artifact types and both
register maps consumed by the mute assembler. It uses existing separately
reviewed metadata/register readers; no upload, module load, setting change,
memory/MMIO write, mount or handoff is part of this collector.

Unlike an archived address list, current `.text` and `.bss` come from the
loaded module's sysfs fields. Both are bounded, and the initial snapshot
brackets boot ID and live state. The collector hashes the exact owner-supplied
factory module, resolves the selected getters' ABS32 relocations against those
addresses and requires all 12 instruction bodies to match before reading their
metadata. The metadata pointer must fit the supported direct map and captured
RAM. The relevant page-directory entries are checked before table/MMIO reads.
The existing assembler validates all five planes and both complete OSD tables.

The memory map is reread in full. USB checks read the selected vfat mount,
block path, USB subsystem/vendor ancestor and exact marker twice. Relevant
mount/device/content changes fail; unrelated mounts and the understood OSD
status bit are allowed. Final reader-file hashes precede the last boot/module
snapshot. Every read is bounded, failures stop without retry, and success is
published last in an exclusive local directory. Captured getter bytes remain
private vendor data.

Twenty groups pass in normal and optimized Python from retained source copies.
Coverage includes all 38 command failure positions, live-code mismatch, changed
boot/module/USB/memory/display data, invalid mapping before pointer use, short
reads, an active bitmap with a table crossing a 1 MiB section boundary, CLI
simulation and the unchanged synthetic assembler. The fake factory module
requires a test-only fixed-hash substitution; the assembler fixture uses its
existing module-hash substitution. No SSH was invoked.

A separate comparison uses the actual 13,476,669-byte factory module and the
earlier independent ELF reader. All 12 selected getters (796 bytes total per
layout) match at two supplied section layouts. These 24 comparisons execute no
ARM instructions and obtain no new live evidence. Matching snapshots do not
establish exclusive ownership, unique/writable USB evidence or a complete
protected-memory inventory. The next block joins both collectors into one
bounded capture session; launch/recovery remains afterward. Work stops here.
See the [context instructions](../tools/owner-trial/README.md#collect-display-memory-and-usb-context)
and [evidence summary](evidence/mg186-tv-context-collector-2026-11-30.json).

## November 30 autonomous resume: joined capture and module keeper

The owner resumed autonomous development across checkpoints. New work stays
local under the active goal; the earlier one-block pauses are historical.
No TV window reopened.

`capture_mute.py` now runs logger/context/logger in one 54-read session with a
single 60-second deadline. It compares all four allocation snapshots, rereads
serialized component records and artifacts, reuses full RAM/display validation
and publishes the assembler-compatible capture last. Fourteen groups pass in
normal and optimized Python, including every command failure position and
actual synthetic assembler consumption.

`owner_trial_lease.c` separately pins the existing logger and factory modules
against normal unload. An ordinary open misc FD retains this keeper through
`fops.owner`; the keeper retains both targets. It neither stops DSP/DMA nor
freezes display state. Twenty-three host-model cases pass with sanitizers and
optimized. An isolated ARM build passes 16 actual stock export checks, full
module/file/fops ABI comparison against a previously loaded helper, and
independent stock instruction review of the misc layout and owner-ref path.
The inherited prepared configuration differences are recorded, not silently
treated as exact factory identity. No new module was loaded on the TV.

The [implementation and retained archive pins](mg186-mute-capture-lifetime.md)
explain these components and their limits. Persistent transport integration now
keeps the ordinary FD open between capture commands and post-capture heartbeats.
Seventeen local process groups pass in sanitized/optimized builds, including
the actual host adapter and C worker. Eleven adapter groups pass in
normal/optimized Python. Static ARM builds and six QEMU Linux-user rehearsal
groups pass; production device acquisition remains unexecuted. The next
integration joins package assembly under the held session. Complete inventory,
final package/recovery binding and physical verification remain required; no
overall percentage is assigned.

## November 30 continuation: held package preparation and full-table reader

The next offline component, `prepare_held.py`, now carries the same open reader
through pinned build inputs, the actual 54-read capture, actual package
assembly, complete saved-file verification and a final heartbeat. It links
`prepared.json` last, leaves the session open on success and permanently
invalidates it on failure. Seventeen groups pass in normal and optimized
Python with the existing synthetic factory/mute fixtures. Freshness is still
enforced in rehearsal; no deadline or failed session is renewed.

A source and actual-binary review found an older helper incompatibility:
`read-kmeta` rejects requests larger than 4,096 bytes, below the complete
5,760-byte OSD table. The new public `read_kmeta.c` accepts up to 8,192 bytes in
the retained virtual window and performs one exact read using 64-bit offsets.
It closes only its own descriptor, preserving the inherited keeper FD, and
handles partial/interrupted output explicitly. Sixty-six syscall-model cases
pass on sanitized/optimized host builds and compiled ARM under QEMU. The static
production reader is built but never executed; no device memory was accessed.

Old binaries and trial scripts remain unchanged. The other RAM/register reader
sources match their interfaces, but complete original build commands were not
found in the scoped evidence. The next work establishes fresh reproducible
reader bindings and ownership before completing inventory/recovery preparation.
See the [walkthrough](mg186-mute-capture-lifetime.md) and
[source-bound evidence](evidence/mg186-held-preparation-2026-11-30.json).

## November 30 continuation: reviewed memory readers and immutable copies

The remaining RAM/register helpers now have public bounded implementations,
reproducible static ARM binaries and 144 syscall-model cases per build mode.
They preserve inherited descriptors and validate complete inputs before device
IO. Production readers remain unexecuted. The fixed RAM modes differ by the
`O_SYNC` request; physical cache behavior is not established by their names.

An exact stock-archive review supports a new sealed-copy worker mode. Each
reader is copied to a private memfd, fully sealed, hashed and checked as a
static ELF before the worker acknowledges the four-role bundle. Execution uses
that retained descriptor. A generic inode writer-count extension was rejected
because stock anonymous-shmem writers need not acquire that count.

Linux tests pass 39 hash vectors, five bundle cases and 46 component process
cases, plus 11 worker groups, in sanitized and optimized builds. They execute
only benign fixtures. ARM checks seal and dump the actual four reader binaries
byte-for-byte, then run six rehearsal-worker hash/protocol groups without
executing their device paths. Capture/host/preparation suites now pass 17/16/19
groups per Python mode. A separate final integration review found no concrete
defects; source hashes and its limited scope are archived.

Capture and preparation bind the same immutable copies and explicitly label
their digest scope. Original paths are not pinned. Worker/BusyBox bootstrap,
complete memory inventory, fresh recovery and physical runtime checks remain
open. No TV access, sound, handoff, settings change, flash write or new kernel
build occurred. All changes remain local; the autonomous goal continues.
See the [walkthrough](mg186-sealed-readers.md) and
[new source-bound summary](evidence/mg186-sealed-readers-2026-11-30.json).

## November 30 continuation: offline mute-result and recovery verification

The next block fixes an interpretation gap: after a successful claim the mute
module returns init success even if its assertion fails, preserving retained
owner storage. `module_loaded=1` alone therefore cannot establish mute success.
The new byte-only parser checks the complete ordered RAM/USB transaction,
preflight/valid/mismatch fields, pin observations, six-write success, deadline,
return-code agreement and retained lease. Complete supported failure reports
stay failed; incomplete or contradictory evidence is refused.

The file wrapper binds these logs to the independently pinned assembled
package, run, original boot, USB trial and logger address. It verifies a single
recorded launch and consistent changed/stable recovered boot, release, CPU and
module observations. Those fields neither authenticate kernel bytes nor prove
that the watchdog caused recovery. Both limitations remain explicit.

The parser passes 32 groups and the wrapper 21 groups per normal/optimized
Python mode. Wrapper tests use the actual synthetic assembler and generated
logs; no proprietary payload is executed. A format-only replay of old clock
console text and 857 USB records exposed two vendor ANSI resets. The parser
now accepts that exact format while preventing resets from hiding fault or
target messages. That check wraps the old console text in a synthetic header
and establishes no mute result. Independent final source reviews found no
concrete defects after the corrections.

The [workflow](mg186-mute-result-verification.md) documents the schema, CLI and
exit statuses; the [summary](evidence/mg186-mute-result-2026-11-30.json) records
source and archive pins. No TV connection, settings change, sound, handoff or
kernel/module rebuild occurred. All work remains local and the autonomous goal
continues with complete inventory and recovery acquisition/launch integration.

## November 30 continuation: handoff DMA gap and bounded USB queue stop

The protected-memory review found that known FBM pools cannot enumerate USB,
Ethernet and MMC DMA buffers in ordinary System RAM. The historical audio and
graphics pools are already outside the captured System RAM banks. Module refs
and transition-tail mappings preserve software lifetime, not peripheral idle.
The reviewed factory FBM getter can initialize state, so it is not a read-only
collector. Its printer's 116 rows also differ from the separate OSD table.

An exact packaged USB-module review verifies a logging-only `MUC_stop`, the
driver's callback relocation and the stock kernel's dispatch to it. The candidate
contains QMU despite the saved configuration lacking its option. Its queue-stop
function polls ACTIVE and writes STOP indefinitely; no timeout is present.
Candidate package identity is established, current running-module identity is not.

The new owner core implements that operation for RX1–4 and TX1 with a consumed
request, monotonic deadline checks and at most 128 reads / 127 STOP attempts.
All outcomes retain caller resources; initial inactivity and post-STOP inactivity
are distinct observations. Neither establishes bus drain or whole-controller idle.
It is not wired into the loader and has no live MMIO backend.

Sanitized and optimized host builds each pass 958 cases / 868,159 checks. The
exact GCC 4.8 kernel object passes the same cases under ARM QEMU with explicit
hardware callbacks and userspace compiler helpers. Thirty completed traces match
actual candidate ARM instructions under Unicorn; five always-active cases match
a bounded prefix and fail instead of following the factory's indefinite loop.
The initially overstrict zero-import check failed after a successful build;
the preserved correction records the actual libc/libgcc helper substitutions.
Independent final source review found no concrete defect.

The [walkthrough](mg186-handoff-dma-and-qmu.md) and
[source-bound summary](evidence/mg186-usb-qmu-stop-2026-11-30.json) retain the
contracts, configurations, evidence and reproduction commands. No owner Image,
live module, loader, TV setting or flash changed. Work continues locally with
ordinary USB DMA/controller ownership and the other peripheral drain/retention
requirements. Owner audio and independent replacement boot remain unproved;
no overall percentage is assigned.

## November 30 continuation: ordinary USB abort contracts and recovery status

The follow-up USB audit supplies a positive software contract: the candidate's
ordinary dequeue releases DMA before giving the URB back, and the framework
allows the returned buffer to be reused. Normal removal disconnects devices
and flushes endpoints before the logging-only final stop callback. That callback
alone therefore does not show normal removal leaves DMA active. The current
owner handoff still needs a complete transition; it does not execute normal USB
removal. Generic Mentor abort ordering differs from this exact candidate.

One static checker run binds 14 candidate code ranges, 20 relocations, seven
branches, four instruction sites, ten stock teardown call edges and three
dispatch sites. No factory instructions were executed. QMU dequeue gives back
transfers before later unlocked, unbounded disable; PM uses a different lock.
The next offline implementation can reproduce the ordinary release sequence
under its driver contract, preserving actual 32-bit register accesses, without
claiming a new independent bus-drain acknowledgment. See the
[follow-up](mg186-handoff-dma-and-qmu.md#follow-up-normal-removal-and-ordinary-dma-have-additional-contracts)
and [evidence](evidence/mg186-usb-dma-ownership-2026-11-30.json).

The separate recovery-status collector performs five fixed bounded reads in
one monotonic budget and reuses the existing observation parser. All 20 test
groups pass in normal and optimized Python with synthetic transports; no SSH
command was executed. Failures preserve returned partial evidence, and success
links the verified manifest last. Rehearsal provenance remains explicit. An
initial test expectation was corrected because symlink refusal raises OSError.
Independent final source review found no concrete defect.

This subrecord covers only the status-read boot bracket. A future complete
capture must also bracket the RAM/USB logs and bind the actual launch; no
watchdog causality, authenticated kernel identity or RAM retention follows from
it. The [workflow](mg186-mute-result-verification.md#subsequent-recovery-status-acquisition-component)
and [evidence](evidence/mg186-recovery-status-2026-11-30.json) record its source
pins and limits. All work remains local and the autonomous goal remains active.
No TV access, sound, setting change, module load or flash write occurred.

## November 30 continuation: bounded ordinary USB DMA abort

The ordinary abort core now preserves the candidate's mixed-width reads and
aligned 32-bit interrupt/CSR writes. Endpoint getters restrict the profile to
EP1–8, with seven/eight ordinary channels supplied explicitly. It disables the
selected channel before the optional TX conflict scan and returns an error
instead of invoking panic. The request is consumed before callbacks, with at
most 15 register operations and monotonic checks before/after each. No outcome
updates vendor allocation state or releases buffers.

Sanitized and optimized host builds each pass 2,168 cases / 185,452 checks.
The exact GCC 4.8 kernel object passes the same suite under ARM QEMU. An initial
helper-import gate rejected memcpy after successful compilation; the preserved
review identifies the larger report copy, and validation resumed with that same
object. The harness explicitly substitutes libc memcpy/memset and libgcc unwind
support. No owner Image or loader was changed.

The separately saved factory ARM experiment covers 11 completing traces and
two deliberate conflict/panic prefixes. Vendor FREE/bitmap writes are recorded
separately from register events and are intentionally absent in the owner core.
The [walkthrough](mg186-handoff-dma-and-qmu.md#ordinary-dma-abort-implementation)
and [evidence summary](evidence/mg186-usb-dma-abort-2026-11-30.json) record the
final comparisons and source bindings. This completes another offline component;
controller admission, PM/IRQ/callback exclusion, live identity and peripheral
drain/retention integration remain open. The autonomous goal remains active,
all changes remain local, and no TV operation occurred.

## November 30 continuation: controller-wide writers and early recovery guard

Exact candidate review found endpoint configuration before USB-core admission,
two uncanceled driver timers, delayed QMU reinitialization and platform removal
that cleans QMU rings before core teardown. These are counterexamples to a
simple endpoint-lock/admission-flag wrapper. Normal managed removal remains a
framework teardown; it is not a retained-resource ownership barrier. The
archived runtime-PM option is disabled, so generic-source wakeup-work handling
was not claimed as a compiled path.

The aggregation review identifies a bounded pure decoder for the candidate's
0x700-byte controller state plus register observations. It must reject duplicate
ordinary mappings and genuine same-direction QMU/ordinary overlap while treating
stale software queue flags separately. It cannot certify writer exclusion or
execute the resulting plan. It remains a possible separate validation component.

The watchdog investigation pins eight factory functions, including two feeder
bodies, their thread-creation path, hardware enable/disable and PM writers.
The normal feeder reloads the handoff counter in a recurring loop. Therefore
arming earlier while stock remains scheduled does not reproduce the current
post-IRQ-mask recovery guard. A sleeping teardown would require a new feeder
exclusion protocol.

The final design review selected a more direct route: perform bounded raw
controller operations after the loader's existing CPU stop, IRQ/FIQ mask and
watchdog arm. Prebind lifetimes/mappings beforehand; use terminal hardware reads
instead of trusting earlier mutable channel state. Do not take driver locks,
sleep, invoke callbacks, free resources or resume stock after attempted writes.
This avoids the early-watchdog dependency. Backend implementation, aggregate
ordering/budgets, CPU-stop witnesses and the other peripherals remain open.

The new public static checker passes exact-input checks in normal/optimized
Python and rejects an altered module or existing output. These are file checks;
no factory code, timer cancellation, watchdog operation or TV access occurred.
See the [controller walkthrough](mg186-usb-controller-ownership.md) and
[evidence](evidence/mg186-usb-controller-ownership-2026-11-30.json). All work
remains local and the autonomous goal stays active.


## November 30 continuation: strict generated-loader terminal entry

The low-memory generator now requires the reviewed PM mutex and preferred
CPU-offline API, checks affinity and CPU0-only state before and after masking,
and arms the existing watchdog only after the final witness. A normal return
from the C jump path reaches a two-instruction ARM park without logging,
freeing storage or restoring interrupts. The legacy loader remains unchanged.
Precommit rejection is not full rollback, and CPU offlining can block before
the watchdog is armed.

The actual GCC 4.8 module builds. Generated C host tests pass 35 cases and
1,509 checks per sanitizer/optimized build; eight Python groups pass in normal
and optimized modes. Exact ARM models pass 34 guard, four resolver-fragment
and eight raw-park cases. Rebased allocation checks pass 19 cases, including
full 1,024-page checks on both accepted paths, and stop before copying. The
compiled init success/failure ordering is reviewed separately. Kernel services,
cache effects and offlining are models; no whole boot or physical test occurred.

See the [terminal-entry walkthrough](mg186-terminal-entry.md) and
[evidence summary](evidence/mg186-terminal-entry-2026-11-30.json). The next work
composes bounded USB operations under one aggregate deadline and explicit
mapping/conflict rules. No peripheral shutdown is integrated yet, no module
has been loaded, all changes remain local, and the autonomous goal stays active.


## November 30 continuation: shared USB transition budget

A new pure executor validates the entire supplied QMU/DMA plan before callbacks
and applies one shared monotonic budget across all selected controllers. It
preserves child partial reports and the aggregate timeout cause, stops on the
first failure and performs no cleanup or retries. The existing primitive
sources and their prior compiled objects remain unchanged.

Sanitized and optimized host builds each pass 201 cases / 10,252 checks. The
same matrix passes under QEMU with the actual GCC 4.8 aggregate kernel object
and both previously checked child objects. The initial import gate refused the
ARM kernel's `__memzero`; its header/call contract was reviewed and a test-only
libc bridge added to the harness. The production object was not recompiled.
The prepared build inputs remain unchanged.

See the [aggregate walkthrough](mg186-usb-terminal-sequence.md) and
[evidence](evidence/mg186-usb-terminal-sequence-2026-11-30.json). This completes
a shared-budget component, not hardware plan acquisition, DMA drain or loader
integration. The next step is a terminal-safe clock and actual controller
binding/observations. No TV access or owner-kernel audio claim occurred. The
autonomous goal remains active and all changes stay local.


## November 30 continuation: bound stock counter and exact division

The archived counter review found that both differently named CP15 readers
use the physical-counter opcode. The cached frequency may originate in a DT
property, so neither a hardcoded 24 MHz rate nor a CNTFRQ equality check is
justified. A new Linux resolver checks exact symbol addresses and function
bytes, then the clock core freezes the actual supported selector and nonzero
cached rate under the caller's PM/CPU0 prerequisites.

The core converts raw elapsed ticks with overflow and backward/wrap rejection.
Its kernel build uses the real special-ABI division helper; the prepared helper's
nonzero path matches the archived stock instructions. Host sanitizer/optimized
builds and the actual clock/aggregate/child/division objects under QEMU each pass
154 cases / 3,216 checks. A separate compiled resolver/preparation model passes
64 cases, including execution of the actual cached-rate getter against synthetic
RAM. Physical counter instructions are deliberately not executed by either test.

See the [clock walkthrough](mg186-terminal-clock.md) and
[evidence summary](evidence/mg186-terminal-clock-2026-11-30.json). Runtime counter
access/rate accuracy/continuity and actual USB device/mapping/lifetime binding
remain open. No generated-loader/owner-Image integration, TV access, timer
programming or audio test occurred. All work remains local; the goal is active.

## November 30 continuation: USB preparation lifetime coordinator

The [USB preparation coordinator](mg186-usb-binding.md) now implements consumed
acquisition, reverse preterminal cleanup and permanent terminal retention with
explicit resource-transfer callbacks. Host sanitizer/optimized builds and the
actual GCC 4.8 kernel object each pass 150 cases / 9,740 checks. The accompanying
candidate review corrects two assumptions: slot 2 is skipped by registration,
and the HCD resource-start field contains a virtual address. A bounded retained
module profile is specified. Actual Linux acquisition/profile callbacks and
PM-held loader integration are still unimplemented; no resource was acquired
on the TV and no hardware operation occurred. This completes the portable
lifetime component, not device binding or complete controller coverage. Next
implement the retained module/profile adapter, then actual held device/mapping
acquisition and terminal hardware-plan observation. All new work remains local.

## November 30 continuation: retained USB module compatibility adapter

The [retained USB module checker](mg186-usb-module-profile.md) now implements
real Linux pin/profile entry points: completed-init module retention, bounded
section/note reads, exact symbol binding, selected relocated code and platform
fields, with output published only after full success. The public generator
passes 14 cases / 65 checks; the actual GCC 4.8 adapter passes 2,241 modeled ARM
cases, including individual corruption of all 1,852 selected bytes. Kernel
services remain modeled and no TV state was inspected. A mapping review also
corrects the assumption that ioremap always allocates an independent alias:
the archived static IO mapping covers the MAC aperture and can be reused.
Actual device locks/HCD references, runtime mapping provenance, OF resources
and PM-held loader integration are next. Complete peripheral/DMA coverage,
physical mute/watchdog results and speaker playback remain open. This is a
local offline checkpoint, not deployment or launch approval.

## November 30 continuation: packaged read-only USB diagnostic

The [read-only USB diagnostic package](mg186-usb-profile-diagnostic.md) is now
built and checked as one linked module. It joins real pin/profile/mapping code,
releases the target reference before publishing a clear PASS/FAIL receipt, and
retains no binding. The exact linked `.ko` passes 169 modeled cases (138 direct
mapping, 31 joined wrapper), including actual execution of the stock static-map
observer on synthetic lists. Kernel services remain modeled; no TV or MMIO
operation occurred. The private package and load/read/remove runbook are ready
for a separately reopened owner testing window. Next collect that limited live
snapshot when authorized, while continuing actual device/HCD/OF/PM binding
offline. Complete DMA coverage, handoff/mute/watchdog validation and speaker
playback are still unproved. All changes remain local.

## November 30 continuation: MUSB terminal snapshot and IO backend

The [MUSB terminal path](mg186-musb-terminal-io.md) now joins the previously
implemented retained Linux binding, frozen clock and bounded USB operations.
It captures the fixed slot-1 controller and register observations after terminal
exclusion, checks ordinary/QMU mappings and ring geometry, and derives its own
operation list before writes. Stale software flags do not stand in for hardware
enable state; incomplete or conflicting observations refuse execution. Empty
plans have a separate observation-only outcome. Capture, decoding and execution
share the local 5 ms budget and caller's absolute deadline.

Sanitized and optimized decoder builds each pass 506 cases / 3,544 checks; the
same matrix passes with the actual GCC 4.8 kernel object under QEMU. The joined
actual ARM backend/decoder/aggregate/primitive/clock path passes 49 focused
cases, including capture-time deadlines, malformed observations and guard loss
after IO. CPU/counter/register behavior and retained kernel metadata are modeled;
no actual scheduler, hotplug, binder acquisition or hardware operation is run.
See the [evidence summary](evidence/mg186-musb-terminal-io-2026-11-30.json) and
the public host-test commands in the walkthrough.

This checkpoint does not integrate MUSB into the loader, release any stock
resource or establish full DMA drain. Next connect it to the existing loader
PM owner, retained lifetimes and terminal clock, then complete other controller/
peripheral coverage and launch/recovery integration. No TV access, owner Image
change, physical stop, audio playback or cold-boot result occurred. All changes
remain local and the autonomous goal stays active.

## November 30 continuation: joined selected-USB loader

The [joined USB loader](mg186-usb-loader-integration.md) now prepares the bound
xHC and registered MUSB slot1 under one PM owner before CPU offlining. It retains
both before counter/register operations, uses one shared absolute deadline and
accepts MUSB EMPTY only as its separate observation outcome. Precommit cleanup
attempts both releases in reverse order; unconfirmed cleanup self-pins once.
That fallback preserves residency, not recovered device state or safe exit of
a task retaining device locks. All terminal failures park without cleanup.

The strict 17-unit build passes; 54 imports match stock exports, and all 16
dependency executable bodies/relocations match their separately checked builds.
The actual joined loader fragments pass 146 cases / 73 groups, with a maximum
of 563 modeled instructions. Kernel/component APIs are synthetic; earlier init
admission and the MMU/cache jump remain outside the model. Final proof preserves
one reviewed run, not another rerun. The public generator's 22 tests pass in
normal and optimized Python, including exact default/xHCI/joined output pins.

The initial root build-input manifest accidentally included its own empty file;
verification refused before compilation. The erroneous manifest is preserved,
and a corrected source-only manifest admitted the successful build. A model ABI
parser initially considered an ELF FILE symbol; restricting it to STT_OBJECT
resolved that harness-only refusal. Neither required production code changes.

Next investigate remaining peripheral coverage, beginning with Ethernet, and
complete launch/recovery integration. No TV access, physical stop/recovery,
owner Image change, speaker playback or cold boot occurred. All changes remain
local; the autonomous offline goal is still active.

## November 30 continuation: static Ethernet stop/access findings

The [Ethernet review](mg186-ethernet-stop-access.md) follows the exact stock
`star_mac_disable` and matching `drivers/net/ethernet/star/` family. TX/RX STOP
requests are followed by software descriptor-COWN stores and packet reclaim,
without a hardware stop-acknowledgment poll. NIC power-ready and WOL suspend
cannot substitute for DMA drain. A separately scheduled resume worker can also
continue changing power and MAC state after its PM callback returns, leaving a
specific prior-worker completion/access gate unresolved.

The private static record pins 15 function spans and four source files, with all
11 original extraction files preserved. No instruction model, TV test or new
implementation occurred. The next software unit is a bounded worker-completion
phase inside the actual Ethernet binding. A separate static follow-up requires
continuous PM and device-mutex ownership, coverage of every matching worker and
non-cancelling exit observation; delayed resume prevents a PM-only fence. Other
writers, hardware access and safe RAM reuse remain separate gates. The
[evidence summary](evidence/mg186-ethernet-stop-access-2026-11-30.json)
records the exact private manifest/review identities. The joined USB loader
remains the latest implementation checkpoint; this entry changes no testing
authorization or home-window preparation.

## November 30 continuation: compiled Ethernet/task ABI

Two focused GCC 4.8.5 ARM objects compile with strict warnings. Of 111 emitted
constants, 47 match independently anchored stock instructions and 64 remain
observations. All 11 wrapper imports match archived export target/name pairs;
15 protected prepared-build inputs remain unchanged. No function executed.
The [Ethernet review](mg186-ethernet-stop-access.md#compiled-abi-checkpoint)
records the scope and links the sealed evidence.

The worker's initial device lookup was also checked against its actual argument
flow. A suspected global-device substitution was a source-reading error: the
parameter shadows the similarly named global, and archived instructions use
the incoming argument. No public gate design correction was required. Actual
worker traversal/lifetimes, binding ownership and hardware access remain work
ahead. No TV connection, owner-kernel handoff or audio result occurred.

## November 30 continuation: attended xHCI and audio baseline

The owner confirmed being home, opening the prepared testing window. The exact
xHCI diagnostic passed its single load/preparation/release attempt. Its receipt
confirmed no retained binding or self-pin; normal unload and removal of the
unique tmpfs upload were verified. All 27 transport steps succeeded without
timeout. Boot identity, four online CPUs, selected driver and the captured
80-line kernel-log tail matched before and after.

A separate pinned read-only helper captured three ordered GPIO and stored-meter
batches. GPIO 205 remained output/high and GPIO 211 output/low, both on the GPIO
route and matching input samples. Meter control was `0x80000200` before and after
each stored count `0x6c00`; no fresh measurement was started. The helper was
removed and final boot/CPU/driver comparisons passed. This is neither mute
assertion nor electrical/acoustic proof. See the
[attended record](mg186-attended-checks-2026-11-30.md) for the exact scope.

No controller halt, CPU change, owner-kernel launch, settings write, sound or
physical action by the owner was needed. Remaining handoff/DMA and playback
requirements are unchanged; these are physical diagnostic milestones, not a
percentage-based completion estimate. All evidence and changes remain local.

## November 30 continuation: bounded worker-completion core

The [portable Ethernet worker gate](mg186-star-worker-gate.md) completes one
capped sentinel traversal, retains all matches, waits outside RCU under one
absolute deadline/global poll budget and releases every reference on all
admitted outcomes. It consumes requests once and checks final success after
cleanup. Error-plus-reference callbacks and malformed aliases do not leak the
transferred references. No cancellation or wake operation exists.

Both native sanitizer/optimized builds and the actual GCC 4.8.5 kernel object
pass 68 cases / 2,482 checks. Kernel-object execution uses a QEMU userspace
harness with synthetic callbacks; no real Linux task/lock or hardware operation
executes. Independent source review found no concrete defect. Additional static
evidence grounds task-list/stack geometry and shows why ordinary RTNL unlock
cannot be treated as bounded cleanup.

Next implement the actual retained Linux binding and task operations, then the
remaining hardware-access/DMA and launch/recovery requirements. This component
is not linked into the loader or owner Image and adds no physical audio result.
The earlier attended tests remain separate. All work stays local.

## November 30 continuation: real Ethernet metadata/worker adapter

The [Linux Star binding](mg186-star-linux-binding.md) now verifies an exact
retained compatibility profile and acquires the real device lifetime/mutex under
the caller's existing PM owner. Its actual worker adapter performs bounded RCU
traversal, task locking, checked stack-data observations and reference handling.
It waits before RTNL, then validates registered net-device identity/backlinks and
takes a real reference. Preterminal cleanup uses the separately bound non-draining
RTNL helper; it never queues or processes registration work. Unknown cleanup
ownership preserves resources and requires caller residency, not claimed recovery.

Four components plus an ABI probe compile under strict GCC 4.8.5 checks. All
23 actual stock export records match. The portable gate and profile checker
retain executable/symbolic-relocation identity with their prior checked objects.
Separate actual ARM models pass 132 profile, 62 worker/core and 122 binder cases.
The binder models the other two component calls; kernel services are synthetic
throughout. Eight additional binder mock-admission checks are separate from the
ARM case count. Both final new models passed independent review.

The failed initial compile preserves a callback/Linux-macro naming collision;
a rename alone fixed it. Binder harness development corrected the clock union's
hidden return pointer and stack-depth accounting. Review then caught a synthetic
device address that the real worker would reject. A new, separately sealed model
uses valid kernel-object fixtures, enforces admission and pins build/source/object
identities. The earlier sealed model remains preserved and superseded. No
production behavior changed for those harness fixes.

No Ethernet module, register operation, CPU-offline integration, owner Image
change or TV test occurred in this checkpoint. Next package the reversible
metadata diagnostic, establish the controller mapping/access and DMA-protection
contracts, and validate loader/recovery integration. Speaker playback remains
unproved. All source, tutorial, handoff and private evidence remain local.

## November 30 continuation: packaged Ethernet metadata diagnostic

The [Star diagnostic](../tools/owner-handoff/STAR-BINDING-DIAGNOSTIC.md) now links
its actual PM/deadline/receipt wrapper with the profile, binder, Linux task
observer and portable worker gate. The module builds with 29 exact archived
export pairs; all four reused components preserve their executable/symbolic
relocation identities. A single 250 ms absolute allowance covers the observation;
known cleanup still runs after expiration, and the final time sample can refuse
success. This is not a hard scheduler or cleanup time guarantee.

The complete compiled module passes 49 ARM model cases: five PASS, 39 clean FAIL
and five unconfirmed/self-pin outcomes. Kernel services are modeled, but all five
production components execute together. Every case also verifies repeat-init and
exit do not trigger more service/resource work or change the first receipt.
Observed maximum execution is 50,115 instructions and 584 bytes of native stack,
excluding modeled kernel-service frames. Self-pinning preserves residency only,
not recovered lock state or safe exit of a task that still owns a mutex.

The private coordinator passes 23 mocked test groups in both normal and optimized
Python. It accepts five PASS and 37 known clean FAIL receipts from those compiled
cases, preserving the five unconfirmed outcomes and two clean admission failures
whose invalid run identities cannot be attributed to its fresh attempt. It
checks exact bytes, freshness, stable boot and receipt, live module and zero
references before ordinary unload; a timeout never causes a second load.

The final evidence and runbook distinguish modeled results from actual physical
observations. No preflight/result, TV connection, settings change, owner Image
change or sound test occurred in this block. Next establish the exact Ethernet
mapping/access and DMA-protection contracts, then integrate loader/recovery
sequencing. The earlier attended xHCI/read-only baseline remains the latest live
result. Speaker playback and independent startup remain unproved. All work is local.

## November 30 continuation: retained Star mapping observer

The [mapping observer](mg186-star-mapping.md) validates five saved private
pointers and the net-device base-address backlink, repeats the exact global
compatible-node lookup used by stock probe, refuses ambiguous inventory and
checks each current OF memory resource against conservative source-family
address/extent policy. It verifies the full declared windows fit the exact
permanent identity map. Static OF creates no dynamic node reference; no mapping
is allocated or released. Genuine current PM/device/RTNL ownership and a retained
net-device are prerequisites and rechecked before publishing. Failure preserves
output. The code never reads a controller register or changes the binding.

The actual adapter/ABI objects compile under the prepared GCC 4.8.5 configuration.
Eight archived export target/name pairs match; 38 ABI constants are emitted and
20 grounded comparisons pass. Source review found no concrete defect. The prior
sealed diagnostic and prepared kernel build inputs remain unchanged.

The actual mapping object passes 110 focused ARM cases. All 24 safe-read failure
positions, per-window lookup/resource failures, malformed metadata, ambiguous OF
inventory and final pointer/owner changes are covered. Failure preserves output.
Maximum observed execution is 1,932 instructions and 416 bytes of native stack,
excluding modeled kernel services. The genuine held binding is a synthetic
fixture rather than an executed binder; the static lookup body and other kernel
services are modeled. Independent model review found no defect. One harness-only
bytearray API error was corrected before the passing run; its log is retained.
The reviewed completed proof was promoted unchanged without an extra rerun.

The resource review identifies an access-contract gap: proposed IPLL offsets
+0x164 and +0x1c0 exceed Star's declared 0x140-byte clock resource. A separate
source-family CKGEN node declares a larger extent, but it must be explicitly
bound and validated at runtime before being used. Permanent/page mapping size
cannot substitute for that resource contract, nor can any map prove power state.

A separate static audit of 13 archived function spans and 30 selected words
recommends eventual Star preparation after successful CPU offlining and the
unmasked CPU0-only witness, while PM/scheduling remain available. This avoids
new Star device/RTNL locks across hotplug callbacks and leaves worker observation
before RTNL. No specific deadlock is claimed. The exact hotplug helper sends
frozen-task notifier events without freezing ordinary tasks; the existing
loader's missing freezer sequence and other notifier dependencies remain open.
No production loader change or rollback proof is supplied by the audit.

This checkpoint remains local/offline. No TV connection, diagnostic upload/load,
settings write, sound test, owner Image change or handoff occurred. Mapping
metadata, hardware accessibility, DMA protection and speaker playback remain
separate requirements.

## November 30 continuation: separate external control resources

The [control-resource wrapper](mg186-star-control-resources.md) validates current
unique CKGEN and PDWNC index-0 resources at their separately declared 0x1000
extents. Their bases must match the held Star observations and their full windows
must fit the permanent map. The original mapper executes before and after; its
0x140 resource descriptions remain intact. No dynamic references, allocation,
hardware read or binding transition is introduced. Output stays unchanged on
failure. Shared platform mappings do not confer Ethernet-exclusive ownership.

The wrapper and ABI probe compile, and a relocatable composite includes the
exact earlier mapper object. Eight actual export target/name pairs match. The
probe emits 41 constants, with 20 prior grounded comparisons and three new output
layout checks. The actual two-component object passes 46 ARM composition cases,
including final revalidation and original-mapper failure propagation. Maximum
observed execution is 4,107 instructions and 776 bytes of native stack, excluding
modeled kernel services. The retained binding is a synthetic input; no actual
binder or kernel-service body executes in this model. Independent source and
model reviews found no concrete defect. The sole passing composition proof was
promoted byte-for-byte without an additional run.

Static grounding supports a later four-read external observation: PDWNC+0x90,
then+0x94; only after matching prerequisites, CKGEN+0x164 then+0x1c0. Stop at the
first mismatch and never read MAC in that observer. Matching those fields would
report selected external bits only, not successful full initialization, actual
clock delivery, DMA drain or RAM reuse. Actual factory power-on additionally
accesses MAC+0x31c outside the small resource; it is not a reusable read-only
helper. Ambiguous platform/UART symbol names and discarded init code are avoided
by the new current-OF metadata contract.

The separate [CPU-policy review](mg186-cpu-offline-policy.md) covers seven selected
notifier callbacks and eight freezer/suspend functions, with 26 static word
checks. Keep the exact existing helper; the configured deadline/cpuset policy
differences do not establish a hard ordinary-task-freezing precondition or justify
a new global freezer transaction. Precommit return can retain changed CPU,
hotplug and scheduler-policy state. Normal-workload rollback and a complete
runtime notifier inventory remain unproved. No loader/source policy changed.

All work remains local/offline. The old diagnostic package, mapper, generated
loader and owner Image remain unchanged. No TV access, register operation,
setting change, sound or physical recovery test occurred. Next implement the
bounded external observation policy and continue actual access/DMA integration.

## November 30 continuation: bounded external-prerequisite observer

The [portable observer](mg186-star-external-observer.md) implements the four
ordered external samples, short-circuiting at the first mismatch or failure.
One caller absolute monotonic deadline surrounds each read and a final success
sample; the operation admits at most four reads and nine clock callbacks. There
is no local allowance, poll, retry, write or MAC access. Invalid/spent requests
preserve storage. Admitted calls consume before callbacks and publish complete
or partial reports once. Successful raw data survives a post-read time failure;
clock-error precedence does not discard an independently recorded IO error.

Both strict Clang ASan/UBSan and optimized host builds pass 209 scenarios /
12,501 checks. The actual GCC 4.8.5 kernel object passes the same unchanged tests
under Linux-user ARM emulation within a 60-second process cap. The complete 620-byte text
section and the 64-byte predicate table match the linked executable after the
three expected relocations. Memory functions and callback state use the userspace
harness; no stock kernel service or hardware backend ran. The prepared config
retains six differences, and prior build inputs remained unchanged.

The preliminary host pass had 209 scenarios / 12,433 checks; 68 additional
stage/phase assertions preceded both full final host runs. A later header-only
clarification permits a containing callback context to reference/read the
mutually separate request/ops/report without mutating or reentering them.
Preprocessed host units remain byte-identical. The final ARM build uses that
clarified header. Independent source review found no behavioral defect.

This is a scoped observation policy, not permission for MAC access or proof of
clock delivery, initialization, DMA drain, RAM reuse or audio. Native retained
Linux/terminal callbacks and their instruction checks are the next integration
work. No diagnostic package, loader or owner Image changed; no TV access,
settings operation, sound, CPU hotplug or physical recovery test occurred.
All code, tutorial, handoff and evidence remain local.

## November 30 continuation: native external observer build

The [native external-observer backend](mg186-star-external-io.md) now implements
consume-once preparation against the actual control-resource mapper, retains
CPU0/task/thread/owner identities and the frozen clock, and runs the bounded
four-read policy with native checks around every register/counter attempt.
A completed register read remains in raw evidence if its post-check fails.
The first backend error latches; the counter post-check also runs on conversion
failure, preserving the original clock result separately.

Independent source review found no concrete defect. All five component objects
and the typed ABI probe compile under the strict prepared ARM flags. Ten actual
stock exports match both target and name; 142 ABI constants include 35 grounded
comparisons. All four reused dependencies retain executable/read-only bytes,
function shapes and symbolic-relocation parity. The actual register load is
followed immediately by DSB SY. The sealed build's 69 artifacts were rehashed.

Compiled control-flow modeling is in progress; this entry does not claim an
execution-model pass. The prepared configuration retains six differences from
stock. The source/backend is not linked into any diagnostic, loader or owner
Image. No TV access, register operation, setting change, sound or recovery test
occurred. Next complete the actual ARM model and review, then continue justified
MAC access and DMA protection. All changes remain local.

## November 30 continuation: bounded Ethernet stop-request core

The [stop-request core](mg186-star-stop-request.md) implements the exact seven
register operations from the factory mask/TX/RX/status subsequence. It adds
explicit conservative refusal of sampled START/RESUME commands and all-ones
reads before the following write. Other sampled bits remain preserved. Every IO
has pre/post checks against one absolute deadline, plus a final check; partial
raw data and separate attempted/successful write masks survive later failure.
No descriptor ownership stores, buffer reclamation, retries or rollback occur.

Both strict sanitizer and optimized host builds pass 119 scenarios / 11,758
checks. The preliminary harness passed 11,143 checks; 615 added assertions cover
raw/write-result retention across all clock failures and exact clock stage/phase.
Production source remained unchanged. Independent final source/test review found
no concrete defect and rechecked the three archived factory function spans.
The actual GCC kernel object passes the same unchanged 119/11,758 harness under
ARM emulation. The complete 832-byte text and two expected memset/memcpy
relocations match the linked executable; the core was not recompiled. Three
archived export target/name pairs match, but those memory/unwind services are
provided by userspace in this test. The prepared kernel's six configuration
differences remain; this does not rebuild or validate an owner Image.

A separate static access review covers 13 functions / 7,176 instruction bytes.
It confirms START/RESUME rewrite ambiguity, historical-only `opened` state and
packet-buffer reclaim/replacement outside retained object references. The factory
assumes initial MAC accessibility; no new initialization token or DMA completion
certificate was found. The next integration needs justified native MAC access
and complete terminal ring/buffer coverage or another protection contract.
REQUESTS_ISSUED is not DRAINED or permission for owner RAM reuse. No TV access,
register operation, sound or loader/Image change occurred; everything is local.

## November 30 continuation: actual native observer ARM model

The native external-observer composite now passes 102 actual ARM cases. All five
component bodies execute, including both original-mapper passes and the archived
__do_div64 arithmetic helper. CPU witness values, counter leaves, MMIO and kernel
services remain modeled; genuine binding acquisition/offlining history is a
fixture prerequisite. Checks cover fixed read/barrier ordering, partial raw
retention, every read/counter guard position, shared clock epochs, conversion
failures with simultaneous context loss, consume-once handling and direct
callback reuse after a latched error. Maximum observed steps are 15,387 and
stack use is 808 bytes, excluding modeled service frames.

A preliminary 101-case model and its fixture failure are preserved. The failure
expected context refusal where changed current-task identity first causes
ownership refusal. Review moved the alternate-reader fixture before actual
preparation, tightened modeled memory destinations and asserted archived division
execution. The 102-case candidate passed; a final refinement asserts and records
the exact frozen counter leaf, and the same 102 cases passed again. Production
source did not change. Independent final model review found no concrete defect
and checked 28 input identities. No TV, loader or owner Image operation occurred.

## November 30 priority correction: direct audible-test critical path

The owner expected audio proof and clarified that audible testing is now allowed;
the earlier late-night quiet-only preference is superseded. The
[audio-test audit](mg186-audio-test-critical-path.md) separates owner initialization,
warm attachment, cooperative owner transport under stock and ordinary stock
playback. A scoped production-source symbol search found only definitions and
declarations for owner_aproc_boot_run and owner_pcm_flow_push, not a caller.
The current staging Image explicitly lacks an audio initializer and is not a
launchable audio test. Passing peripheral models did not close those gaps.

The Ethernet ring decoder is deferred at design only. Its static inventory
research remains sealed: 19 selected function spans / 6,552 bytes, two DMA tables
and ten source records. It grounds geometry and six skb words, preserving TX
map-length versus padded descriptor extent and RX map-length versus inferred
extra-offset extent. DMA/CPU/physical domains remain distinct. No decoder,
execution model or new image was produced from this design.

A focused cooperative stock-route review examined 24 exact spans / 8,284 bytes
and export/relocation evidence. No inspected API grants a retained combination
of unique stream, quiescent feeder, arena lifetime and verified first bank.
Ordinary ALSA calls start the vendor feeder; stopping it releases the semaphore
before returning. A new userspace tone would remain a stock-path baseline.
The stock initialization path can unmute before samples and keeps waiting after
its nominal 500-iteration logging threshold; it is not hard-bounded by nonblocking
userspace IO. No playback helper, stock PCM open or sound test was performed.

Next investigate the actual firmware's isolated mixer reset/start and first-bank
completion for a possible warm owner-kernel attachment. Avoid assuming that a
mixer number makes a reset stream-local or that a delayed software consumer value
establishes bank ownership. This route is unimplemented and retains the separate
handoff/old-arena protection requirements. No TV access occurred; all work stays
local, with no new completion percentage or promised audible-test date.

## November 30 continuation: actual reset extent and first consumed bank

The [focused firmware trace](mg186-mixer-reset-and-first-bank.md) resolves two
direct audio questions. Seven actual ARM reset/helper/IRQ cases establish an
exact 73,728-byte clear per reset, spanning neighboring nominal PCM regions.
The reset preserves old shared flags and consumed-bank words; an unmatched
command also receives the incoming source clear, so that clear is not a unique
reset acknowledgment. A reset interrupt can return to an older consumer frame.

Four separate consumer cases execute the actual copy, metadata and shared-write
paths. No post after reset returns empty; posts 1, 2 and 0 copy and report those
same banks. This supports the existing conditional first-bank convention, with
fresh flag clearing and exclusive initialization explicitly supplied by the
fixture. CP15 effects/cache completion are modeled; no hardware visibility is
established. Independent source reviews found no concrete defect in either proof.
The initial reset harness's omitted allowed IRQ metadata store is preserved with
its failed log; the corrected fixture passes without changing production code.

Next assess the actual worker completion/status path and possible adoption of
the initialized stream without resetting it. Neither route is implemented yet.
No TV access, sound, firmware change, owner Image build or new completion
percentage is claimed. All evidence and documentation remain local.

Public reset/consumer reproduction scripts now accept only the exact owner-held
prepared payload, refuse special-file inputs without waiting, and create proofs
exclusively. Their actual 7 + 4 cases match the sealed results except checker
digests; model definitions/case bodies retain AST identity. Fourteen file/CLI
guard groups pass for both scripts in normal and optimized Python. This adds
reproducibility for a repository reader without distributing vendor firmware.

## November 30 continuation: conditional adoption without resetting

Eleven additional static spans (2,340 bytes) identify the actual worker's
enable/status sequence. A transition from previously enabled to disabled calls
the same oversized reset in worker context before publishing status zero. An
already-zero status skips that reset and cannot identify a fresh initialization.

The smaller candidate is adoption of a valid initialized stream without reset.
The normal consumer records completion after copying both source planes into
intermediate storage; later frame mixing reads the intermediate storage. With
all complete producer/lifecycle transactions excluded, prior commands retired,
valid bounded ring history and serialized selected consumption, fresh convergence
of selected/completed/final-posted indices can identify the next reusable bank
as (posted+1)%3. A saved-work/modulo-wrap counterexample shows why equality alone
does not establish this contract. Known serial callers support the normal path
but do not prove every possible indirect invocation is excluded.

The actual notification protocol also remains necessary: the firmware can wait
on its old update flag, while current PCM flow merely reads the shared bank.
No generic polling wrapper was added. Next establish host access to the private
completion fields and retained notification ownership. The independent static
review and exact spans are pinned in the existing reset/first-bank evidence
index. This continuation adds no execution cases, firmware changes or TV work.

The subsequent host-shadow review provides a smaller preferred route: after full
producer/lifecycle exclusion, next-producer==(cached-completed+1)%3 identifies
empty under at most two posts unacknowledged by the host shadow and ordered,
nonregressing updates. The exact notification callbacks read the shared bank
through the cache-invalidating helper and update that shadow. Actual notification
handling must remain runnable while draining and transfer afterward. This avoids
requiring a private DSP descriptor alias; it does not create a cooperative lease.

The host address audit grounds shared-word and PCM formulas separately. PCM
geometry word zero is relative to the actual component anchor. The existing
dynamic owner RAM API explicitly rejects fixed resources and cannot bind an
inherited pool. Earlier evidence records the historical 0x1047c00-byte audio
allocation outside captured System RAM; neither its old base nor the cold
profile's 32 MiB policy is a current runtime binding. The FBM getter can initialize
state and is not a read-only collector. Next implement only from an explicit
retained allocation contract and real feeder/notification ownership; no guessed
descriptor reader or cold-arena clear is appropriate for adoption.

## November 30 continuation: separate retained-memory implementation

The [fixed retained-memory API](mg186-retained-audio-memory.md) now implements
boot identity capture, explicit claim, mutex-protected access and guarded release
without clearing or initializing DSP contents. It uses a distinct compatible,
registration and claim table; cold APIs cannot consume a retained claim. Runtime
properties, the actual reserved-memory descriptor and caller expected base/raw
extent must match the boot record. Raw size remains distinct from the page-cover
resource and WC mapping; rounded padding is outside the caller's access bounds.

The new standalone DTB editor emits fixed no-map and matching reserve-map records
while keeping the consumer disabled. It accepts backing outside System RAM and
rejects overlap with existing reservations, static reserved regions, initrd or
supplied package spans, including padding-only overlap. Review found that u64 FDT
reservation fields could truncate when passed to this target's 32-bit physical
parameters. Final admission checks both scalar widths and the end bound; 13 test
groups pass in normal and optimized Python. Earlier 12-test logs are preserved.

Native bodies pass 90 host cases under ASan/UBSan, O2 and TSan with kernel services
modeled. The opt-in installer passes 46 cases in both Python modes; the unchanged
cold suites pass 88 native and 15 installer cases. Four old-Image instruction
cases cover fixed reservation/no-map/PFN behavior, not the new code or full boot.
The strict configured GCC 4.8.5 object build passes on its first attempt. All ten
cold functions pass the scoped compiled comparison, with six API exports, separate
registrations and 18 ABI/schema values checked. Eleven prior input identities
are unchanged; the six prepared-versus-stock config differences remain explicit.
New ARM objects were not executed, and no final Image was linked or deployed.

A separate provenance correction narrows the earlier audio-base claim. Archived
static query execution grounds size0x1047c00 and page cover0x1048000, but the cited
board-input model assigns base0x65000000 literally. That chain establishes
candidate exclusion against a captured RAM map, not a captured FBM allocation
base. No retained profile may use that address as a live fallback.

The real feeder/lifecycle/notification lease, current allocation binding, ordered
PCM/shared IO, output setup and recoverable whole handoff remain unfinished.
No current backing, physical cache visibility, speaker playback or overall
completion percentage is inferred from this implementation. No TV access occurred;
all changes and evidence remain local.

## November 30 continuation: fixed metadata observation and worker retirement

The [metadata reader](mg186-audio-metadata-capture.md) now implements genuine
stock module pinning, selected compatibility verification and eight bounded
reads of four fixed BSS ranges. It retains two raw 84-byte snapshots and compares
them without following captured pointers or calling initializing getters.
Failure preserves the published output; success does not imply valid geometry,
atomicity, allocation lifetime or a retained producer lease.

Thirteen generator/CLI groups passed in normal and optimized Python. The first
native compile found an include-macro/enum name collision missed by source review.
Renaming the enum preserved numeric indices and generated bytes; both affected
groups pass again in both modes. The corrected strict GCC 4.8.5 build passes for
two components, an ABI probe and relocatable composite, with 47 layout values and
11 actual stock export records checked. The prepared configuration has six
recorded differences from stock. Actual-object execution remains in progress;
no module wrapper, final Image or live capture was produced.

The separate [worker-retirement trace](mg186-audio-feeder-retirement.md) identifies
why global stopped flags are too early: the worker clears them before its final
registered client notification. A real task reference plus prior positive XOS
registry admission and later complete absence under the same registry lock can
establish ordered retirement of that old callback path. The native bridge is not
implemented, and this result would not exclude replacement workers. Initialization
and play paths bypass the stream semaphore, so a genuine lifecycle/rearm fence
remains necessary. No TV access or audio test occurred in this continuation.

## November 30 continuation: one-observation audio metadata diagnostic

The [diagnostic wrapper](../tools/owner-audio/AUDIO-METADATA-DIAGNOSTIC.md) now
connects the unchanged reader components to one init-time attempt, exact reference
cleanup and an immutable root-readable receipt. All successful pins are released
before publication, including downstream failures. Both raw snapshots are
retained only in the receipt; pointer-bearing scratch and temporary buffers are
cleared. PASS includes equal, unequal and zero observations and always reports
readiness0. A load-time receipt value cannot replace init's result.

The full module built on its first attempt. Static validation passes 18 stock
export records, 60 ABI values, four parameter permissions/bounds and init/exit
bindings. Both reader components retain executable/read-only byte and symbolic
relocation parity with the preceding native build. The receipt decoder passes
six synthetic groups in normal and optimized Python, checking raw little-endian
field boundaries, stale/partial/contradictory data and bounded saved-file input.
Core and full-wrapper instruction execution remain separate work in progress.

The bounded lifecycle review found a narrower initialized AUD_Init semaphore,
but FBM initialization precedes it and ordinary playback can bypass it. This
refines the takeover prerequisites without implementing a full control boundary.
No TV access, live preflight, current allocation result, module load, handoff or
speaker playback occurred. All source, packages and documentation remain local.

## November 30 continuation: diagnostic execution and checked PCM submission

The metadata reader's actual ARM objects pass 47 cases plus four focused checks
of output preservation at the actual supplied aliased address. The full linked
diagnostic passes 13 cases running its real wrapper and both components. Kernel
services, including reference lifetime and receipt formatting, remain modeled;
factory code/data are fixture input, never executed. All 13 saved model receipts
agree with the public decoder, including two correctly rejected invalid-run
cases. Independent review found no remaining concrete defect. The private
archives disclose an accidental duplicate and interrupted rerun; neither adds
unique passing cases or changes the original proof.

The [checked mailbox](mg186-checked-audio-mailbox.md) now reports failed reads,
writes and ordering operations instead of hiding them behind void callbacks.
It records callback attempts/completions and distinguishes untouched, partially
written and possibly posted states. PCM flow uses the checked interface directly:
failure after a write attempt preserves its pending bank and accepted-byte count,
latches a specific fault, and prevents later IO or automatic retries. Only
successful posting plus the final ordering callback advances the bank. The
legacy mailbox API remains unchanged; checked PCM callback clients must rebuild.

The new mailbox passes 60 scenarios/5,645 checks, and flow passes 45 streaming
plus 78 checked-failure scenarios, in sanitizer and optimized host builds.
The same harnesses link the actual configured GCC 4.8.5 kernel objects and pass
under ARM Linux-user emulation with unchanged counts. The checked mailbox,
changed flow and unchanged PCM stager match their linked executable/constant
bytes after verified relocations. The unchanged legacy mailbox passes 14,756
host cases once. No additional test reruns were needed after these passes.

This closes command-error propagation in the portable playback flow. Next
implement the retained WC copy/backend and the real completion-notification
protocol under established ownership. The live allocation, first-bank authority,
handoff, output setup and speaker result remain unfinished. No TV, register,
module/Image launch or audio operation occurred in this continuation.
