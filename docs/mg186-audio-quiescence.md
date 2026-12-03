# MG186 audio quiescence findings — November 29, 2026

**Input/clock controls, firmware close acknowledgements and an address-driven audio-port mechanism have been identified; a complete physical audio-quiescence guard remains unresolved.** Here, quiescence means preventing new work and establishing that outstanding audio bus transfers and affected clock consumers have finished before clocks or memory change.

The original host-side investigation below is **source and binary inspection, not execution testing or hardware validation**. It checked 114 named factory-function bodies byte for byte against the existing compatible module copy, examined two additional unnamed instruction ranges, and read the pinned MT5886 kernel's ALSA implementation. That count describes inspected inputs, not 114 behavior tests. The later [firmware-side investigation](#firmware-side-close-and-transfer-investigation) adds 22 modeled instruction cases for specifically listed fragments. Neither is exhaustive firmware coverage. No physical stop operation occurred in either investigation. Proprietary binaries and raw disassembly remain in owner-held archives.

See the [tutorial](owner-firmware-tutorial.md) for the overall method, the [current handoff](owner-kernel-handoff.md) for implementation status, and the [audio progress log](mg186-owner-audio-progress.md) for chronological findings.

The following are observed software operations on **physical register addresses**, not documented idle indicators:

| Control | Observed factory behavior | Unresolved meaning |
| --- | --- | --- |
| `0xf0005018`, bit 0 | `AUD_AinEnable` sets or clears it for source IDs 3, 4, 5 and 12. | Whether clearing it blocks new requests, and how an existing transfer completes. Source names were not inferred from these numbers. |
| `0xf000501c` and `0xf0005060`, bit 0 | The same accessor handles source IDs 10 and 11 respectively. | The corresponding request-stop and completion contract. |
| All three input registers, bit 31 | A separate helper sets or clears the selected register's bit; input-disable callers request a clear. | Exact bit semantics and any independent acknowledgment. The helper only performs a read/modify/write. |
| `0xf000d1c4` and `0xf000d1cc`, bit 4 | Audio suspend clears these bits; resume sets them. | Exact clock/domain identities and whether either operation drains or merely interrupts transfers. |
| `0xf000d214` and `0xf000d218`, bit 7 | `AudPllPowerDown` changes the selected bit for the requested PLL operation. | These writes do not establish that consumers were idle beforehand. |

`0xf000d1cc` is shared: `vDrvMIBSuspend` independently clears its bit 3. A whole-register value therefore cannot be treated as audio-only state, and whole-register replacement would affect another user. Another inspected helper, identified by its log string as `_AudClkSrcSel`, reroutes several input/output clocks and calls `AudPllSrcSel`; it contains no hardware idle poll. Stable readback of these controls establishes the observed register value, not completion of outstanding work.

The factory suspend sequence does not supply the missing ordering proof. `AUD_pm_str_suspend` requests asynchronous decoder stops, waits, changes software flags and invokes firmware/output-disable paths. It then calls `AudPllPowerDown(0,1)` and `(1,1)` **before** clearing the two bit-4 controls and calling `vAprocMain_Close`. Its top-level code has no hardware idle/status poll. Consequently, this sequence does not demonstrate that every consumer or DMA engine has drained before PLL manipulation. A called firmware acknowledgment could supply such a guarantee only if its protocol semantics establish it.

Several promising names describe software state instead of MMIO status. `vAprocReg_Write` stores a word in the APROC shared-memory map and performs cache maintenance. Upload, RISC-post and encoder disables use that memory and firmware commands; they do not read a hardware DMA-idle register. APROC close paths dispatch a close command under a semaphore and wait for completion. `DSP_RealStop` reads a software byte, `AUD_WaitDspFlush` polls that byte, and `AUD_IsDecoderStop` checks software audio states. None of those observations alone proves that bus transactions have finished. Similarly, `DMARC_TCM_suspend` saves eight registers to RAM; the inspected routine does not stop DMA.

The pinned ALSA source has the same distinction. Playback `STOP` calls a timer helper using `del_timer`; the callback can re-add its timer. This does not establish that a producer callback is no longer running. Playback close conditionally uses `del_timer_sync`, then vendor deinitialization waits on software state and clears shared memory. Capture `STOP` returns success without a stop operation. Compressed `STOP` resets software counters and invokes vendor deinitialization. These paths provide no inspected hardware-idle acknowledgment.

The precise open question is:

> After the active inputs' bit 0 and bit 31 controls and APROC run have been cleared, which documented status proves that every audio-originated bus transaction and affected APLL consumer has reached idle, and what ordering and acknowledgment are required before changing the PLL?

This is a research question, not a validated stop recipe. A physical guard needs exclusive ownership that prevents software or firmware from restarting work, documented request disables, bounded completion checks, and confirmation that the clocks needed to drain transfers remain available. IRQ draining can then address interrupt delivery; cleared IRQs cannot substitute for producer/DMA completion. The existing [hold primitive](../tools/owner-audio/aproc_registers.h), [IRQ drain contract](../tools/owner-audio/aproc_drain_linux.h), and [combined clock contract](../tools/owner-audio/aproc_pll2.h) preserve this boundary.

The next useful evidence at this stage was a matching audio/input/DMARC/ABIM register specification or the APROC firmware's close/stop implementation defining those completion guarantees. Targeted configured-family header searches did not locate them; that limited result does not establish their absence from all vendor sources. The follow-up below investigates the firmware directly.

## Firmware-side close and transfer investigation

The prepared `mcd_ms12b_aarm_full.bin` payload is 578,048 bytes with SHA-256
`b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598`.
Its vectors and interworking identify raw little-endian ARM/Thumb code. Embedded
ARMv6 library metadata does not identify the precise CPU subtype. The runtime
RAM and peripheral map still need reconstruction. All offsets below are
**firmware offsets or APROC-visible addresses**, never implied host physical
addresses or offsets into the host reservation.

Command-4 table callbacks for types 6, 7, 8, `0x16`, 9 and `0xe` update RAM
flags; the callbacks themselves contain no MMIO. Inspected worker paths send
packed acknowledgements `0x604`, `0x704`, `0x804`, `0x1604` and `0x904`, then
return to command-3 waits. Type `0xe`'s completion path was not traced.
Sender `0x12644` polls bit 0 at APROC-visible `0xf0008900`, writes three
mailbox words, sets the bit and waits for its peer to clear it. Both factory
waits are unbounded. This is transport acknowledgement, not an identified
audio-port idle test. A preceding read at `0xf0008904` is not tested as a
completion condition. CPU cache/barrier operations likewise do not establish
that every independent port stopped issuing requests.

Twenty-two offline instruction cases execute reset-vector setup, both mailbox
dispatchers and their six close callbacks, software-state exits and sender
success/stuck cases. Runtime RAM and peer acknowledgement are models; stuck
loops terminate at the harness instruction budget. Full startup, scheduling,
decoder paths, cache behavior and hardware completion are not emulated.

The next pass follows the actual transfer primitives:

| Firmware path | Observed mechanism | Consequence for the stop investigation |
| --- | --- | --- |
| `0xc648`, `0xc7f0`, `0xcd90`, `0xce98` | ARM load/store copies into software/shared-memory rings, including memcpy targets `0x64ae0` and `0x64b64`. | These inspected paths are CPU transfers; naming every copy “DMA” would invent an unobserved engine. |
| `0xc328` and IRQ path `0xf994` | RAM-buffer access after cache maintenance, status/pointer reads in APROC-visible banks `0xf0000c00`, `0xf0000e00`, `0xf0001000`; IRQ path programs address pairs at bank `+0x40`/`+0x50` and enables control bits. | An address-driven port agent is a concrete lead. Its direction, disable/drain status and relationship to host input controls remain unresolved. |
| Close callbacks | Software flag stores; no direct disable of those port banks. | Their acknowledgement alone cannot establish that this port is quiescent. |

Another **29 actual-payload instruction cases** test these transfer boundaries
with modeled RAM, scheduler yields, cache operations and peripheral values.
The complete IRQ subhandler executes after each of five worker-linked close
callbacks in all three bank fixtures: it can program three address pairs and
set raw control bits 20–22 again. This proves that those callbacks alone do not
exclude rearming; it does **not** simulate the complete worker-acknowledgement
lifecycle. Close also does not cancel a tested shared-memory handshake or cache
completion wait. CPU copies already in progress finish their tested copy/index
publication sequence before returning.

Helper `0x2b34` is not a verified drain primitive: a pointer mismatch can make
it return, equal pointers can keep it looping, and a software counter limit
can return with control bit 31 still set. The tests exercise those branches
without assigning undocumented busy/idle polarity. The finite remaining
questions are the port map, disable/completion contract, IRQ exclusion and
complete worker/cache ordering.

The numerical similarity of address literals does not prove a shared mapping.
The host module's `0xf0001000` accesses occur in `_GDMA_*` code with a different
observed layout. Host APROC code-base and DRAM-agent setup also do not define
the peripheral translation. No identity mapping or fixed `+0x8000` translation
is assumed. A future stop backend must first bind the actual port registers to
the correct address space, then establish exclusion, request disable and
bounded completion for that identified agent and other affected consumers.

The search is now narrower: resolve this port contract and trace the remaining
worker/decoder paths, rather than repeating software close flags or assuming an
unspecified DMA engine. The [current evidence summary](evidence/mg186-audio-mute-2026-11-29.json)
records input/proof identities and limits. These findings still do not justify
returning success from the physical stop guard.

## Follow-up: close ordering, address setup and all host channels

The [next protocol investigation](mg186-aproc-stop-protocol.md) extends this
checkpoint's callback-only cases through actual selected worker cleanup,
acknowledgement and next-open checkpoints. Its 57 firmware cases still permit
IRQ-driven port rearming after all five acknowledgements under modeled pending
conditions. Prior worker/in-flight history is not simulated. The newly located
per-lane request/wait helper has unbounded waits and unverified status semantics.

Another 22 cases execute CPU-map setup; the generated section-address bits
remain identity in the APROC address space, while CP15 selects a peripheral
port region. Neither proves a main-CPU bus alias. The matching host investigation
instead grounds an existing four-word proxy read command. Its 35 cases expose
stale/mixed response acceptance, request overwrite after busy exhaustion and
incomplete locking. Both firmware incoming channels share the response words.

Finally, 102 factory and 512 exact-kernel IRQ cases cover host channels 0–3,
their different payloads, shared registrations, retained callback lifetime and
separate source/BIM/GIC operations. These results narrow the required stop
contract; none supplies a physical guard by itself. See the linked protocol
document for exact boundaries and the next bounded questions.

## Follow-up: the lane-3 request bit has a software clear path

The [owner read/stop checkpoint](mg186-owner-read-protocol.md) now executes a
specific interference path: while lane3's stop poll waits on raw bit31,
`0xf994` can invoke `0x2b34` to clear that bit in software and then re-enable
lanes0–2 through `0x2dc8`. The wait returns without a modeled hardware-clear
event. A bounded stop adaptation therefore needs local IRQ/rearm exclusion,
not merely a timeout or a later enable-word sample. The full `0x1cf8` routine
is a reconfiguration path; only its masked six-lane prefix is the stop lead.
