# APROC address, stop and diagnostic protocol findings

This November 29, 2026 checkpoint narrows the missing audio-backend contracts.
It reconstructs CPU address setup, follows worker close requests through their
acknowledgements, identifies an existing memory-read proxy and maps all four
host interrupt channels. **All new work here is offline.** There is no new TV
test, physical stop guarantee, usable proxy reader or speaker-playback result.

The [tutorial](owner-firmware-tutorial.md) explains the project sequence;
the [handoff](owner-kernel-handoff.md) records the next steps. Earlier
[quiescence findings](mg186-audio-quiescence.md) remain scoped to their named
experiments. The [evidence summary](evidence/mg186-aproc-protocol-2026-11-29.json)
pins this checkpoint's inputs, proofs and limitations. Proprietary payloads,
disassembly and per-run archives are retained locally.

## Keep CPU translation separate from the SoC bus

The prepared firmware is the previously verified 578,048-byte ARM/Thumb
payload, SHA-256
`b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598`.
Actual reset/runtime execution reaches main `0x25c48`, then CPU setup at
`0x3aec`. It programs `0xf000000b` through `MCR p15,0,r0,c15,c2,4` and builds
a 4,096-entry section table at APROC address `0x00928000` before enabling it.
All section-address bits preserve their virtual section index. In particular,
the audio-port addresses `0xf0000c00`, `0xf0000e00` and `0xf0001000` are not
changed into another numerical range by this table.

The [ARM1176JZ-S reference, section 3.2.49](https://documentation-service.arm.com/static/5e8e358afd977155116a8b47)
describes that CP15 encoding as a peripheral-port attribute override; size 11
selects 1 MiB. This is an architecture cross-check, not identification of the
exact audio CPU or MediaTek's wiring. An identity CPU translation can still
reach a separate local bus, so it does not prove a same-numbered host address.

The matching host investigation found no established alias. Its generic
`u4AprocReadBIM`/`vAprocWriteBIM` helpers add the host BIM base to a supplied
offset; they do not establish a mapping for arbitrary APROC-local port
registers. The factory host writes `0xf0007000` and `0xf007a000` into BIM
configuration words during startup, but the same sequence occurs in both
memory-protection enable and disable paths. That observation does not identify
a port-remapping aperture. Host “DataPort” and “RegMap” helpers instead resolve
to shared RAM offsets `+0x491400` and `+0x493400` relative to their memory-map
base. Their names do not make them peripheral-register windows.

The CPU-map proof has **22 cases**, including execution from reset through
ARM/Thumb runtime setup, all 4,096 table entries, alignment refusal and exact
CP15 operands. CP15/cache/TLB effects and RAM placement are models. It stops
before platform MMIO and scheduler initialization; this is not a firmware boot.

## Worker close acknowledgements still allow port rearming

Earlier tests covered only command callbacks. The new tests also execute the
actual request dispatch and selected worker stop-point-to-cleanup-to-acknowledgement
paths for types 6, 7, 8, `0x16` and 9. They reach the next-open-command checkpoint.
Those exercised cleanup paths do not invoke the identified port-stop helper,
IRQ-mask helper or a final all-cache helper.

After all five acknowledgements, the actual audio IRQ subhandler `0xf994` can
still program three address pairs and enable control bits in each modeled
port bank. This is stronger evidence than the previous callback-only test.
It uses valid suspended-worker contexts and supplied pending/mask values;
it does not recreate the workers' entire prior decoder/in-flight history or
prove that such an interrupt physically arrives at that moment.

A separate firmware helper at `0xf08` clears a lane-enable bit, sets a request
bit and conditionally waits for that request to clear. Some branches clear
the request in software; the polling branch has no timeout. Its callers and
raw operations are concrete leads, but the request/status meaning and bus-drain
guarantee remain unverified. The older `0x2b34` pointer helper likewise cannot
be treated as a successful drain merely because it returned.

The inspected remaining command-table entries do not define a global stop:
second-table type 2/3/4 command-4 callbacks update descriptor RAM; commands
`0xb` update RAM metadata; commands `0xc` publish a word through a RAM pointer
and execute CPU synchronization. These inspected callbacks do not perform the
identified lane-stop or IRQ-mask operation. A command number such as “4” has
meaning only together with its message type, channel and actual callback.

## An existing read proxy, with an unresolved completion contract

The firmware's type-1 command-1 callback reads four consecutive words from its
argument address and writes outgoing mailbox words 3–6. The matching host
`vReadProc` sends this request on the ordinary channel:

| Host operation | Observed value/address |
| --- | --- |
| Header | `0x00000101` at `0xf0008880` |
| Argument 1 | APROC-visible address at `0xf0008884` |
| Argument 2 | Zero at `0xf0008888` |
| Trigger | Value 1 at `0xf0008920` |
| Four reply words | `0xf000880c`, `0xf0008810`, `0xf0008814`, `0xf0008818` |

This grounds an access route through the audio CPU's own address space. It
does **not** make the factory wrapper a validated reader:

- The host requests a 1 ms scheduling delay and then copies mailbox words, with no response
  sequence, address echo or completion check. Delayed and partly updated
  replies produce stale or mixed output in execution tests.
- The caller's count is not clamped to four; count five reads another mailbox
  word. Count zero still submits a request, and alignment is not validated.
- After 201 busy-delay iterations the underlying sender still submits and sets
  its rescue flag. A bounded loop therefore does not mean refusal on timeout.
- The access semaphore used by this wrapper differs from the command semaphore
  used by other writers to the same ordinary channel. Holding only the access
  semaphore does not establish exclusive request ownership.

Firmware response loads and stores are interleaved. The callback adds no
sequence/echo or response notification. Its enclosing IRQ path later clears
the recorded pending sources, but the hardware relationship between that clear
and the host trigger's pending bit is not established by instruction execution.
Both incoming command channels can write the same reply words. When both are
pending in the tested IRQ path, channel 1 publishes first and channel 0 replaces
all four words before the single source-clear operation. Ownership must cover
both streams; ordinary-channel serialization alone is insufficient.
The inspected ordinary-ack, source-2 and log mailbox producers use disjoint
word ranges; this is bounded producer coverage, not global proof that every
possible writer leaves the reply words alone.

Type-1 command-2 performs a direct target-memory write; it is not a defined
stop operation. No production or physical diagnostic is implemented by calling
these raw commands. The useful next contract is a bounded four-word read with
complete request/reply ownership, aligned target windows whose read effects
are understood, and a justified fresh-completion relation. Four sequential
target reads are not an atomic register snapshot.

## All four host interrupt channels have distinct roles

The pinned factory and kernel code establish the following mapping. Addresses
in this table are **host physical register addresses**; the earlier firmware
port addresses belong to a different analysis boundary.

| Source | Linux IRQ | Source acknowledgement at `0xf00081b8` | Observed consumer |
| --- | --- | --- | --- |
| 0 | 194 | `0x80` | Command/notification dispatch using `0xf0008800` onward. |
| 1 | 195 | `0x100` | Firmware log forwarding using words in `0xf000886c..0xf000887c`. |
| 2 | 196 | `0x200` | The same 37-row dispatch table, with header/arguments at `0xf0008868/64/60`. |
| 3 | 197 | `0x400` | A log marker followed by source acknowledgement; producer meaning remains unresolved. |

Some dispatched callbacks read shared memory, and several directly read source-0
argument word `0xf0008808` even when selected by the source-2 handler. A future
adapter must preserve source identity and callback semantics instead of
assuming the channels are interchangeable.

The factory registers with `IRQF_SHARED`, not exclusive ownership. Its main
close routine leaves registrations/callbacks in place while deleting semaphore
handles. An injected post-close source-2 delivery reaches a deleted handle in
the model. That is a lifecycle requirement for a replacement backend, not
proof that a physical late interrupt occurred or that a real use-after-free
was observed.

The factory `BIM_ClearIrq` and `BIM_IsIrqPending` helpers are stubs that return
true without MMIO in this module. The actual pinned kernel masks the GIC and
uses aggregate bits 26–29 at BIM. With its `bim_default_on=1`, masking does not
clear the aggregate-enable word. These are different layers: source ack,
aggregate cleanup, GIC delivery and callback lifetime each need their own
ordering. None establishes producer or port-transfer completion by itself.

The compiled kernel tests execute real locks, IRQ state and GIC/BIM operations.
BIM indexing uses the Linux IRQ field; GIC indexing uses the descriptor's
hardware-IRQ field. Deliberately different modeled values check that distinction
and do not substitute for a live domain-map observation.

## What this enables next

| Evidence layer | Passing cases | Important model boundary |
| --- | --- | --- |
| Firmware CPU map | 22 | CP15/cache/TLB effects and RAM placement. |
| Firmware close, remaining commands and proxy order | 57 | Suspended-worker contexts, scheduler, peripheral values and peer acknowledgement. |
| Factory host map and proxy | 35 | OS semaphore/time/cache services and peer replies. |
| Factory IRQ consumers/lifecycle | 102 | Named service/callback effects and deliberately injected delivery. |
| Exact linked-kernel IRQ operations | 512 | Register values and IRQ descriptors; no physical delivery or bus-completion model. |

The factory function extracts used for execution were checked against the
original module. The compiled-kernel cases use the unchanged 22-component
mute Image. These recorded comparisons require matching owner-held inputs;
the public evidence hashes identify those archives without distributing them.

The evidence summary also records archive corrections. A reused loader wrote
a mutable validation sidecar; an isolated replay reproduces the host proof
while preserving the frozen files. Separately, an IRQ prose-audit dependency
referenced an earlier disassembly text that was not retained. That historical
binding remains unresolved. An additive audit verifies the finalized text's
120 instruction encodings and five log senders against the pinned payload;
the 102/512 executable IRQ cases do not depend on that text. Original archives
remain intact, and these corrections are not counted as new hardware results.

The CPU-map checker itself is now public:
[`check_aproc_cpu_map.py`](../tools/owner-audio/check_aproc_cpu_map.py).
It requires Python 3 and Unicorn (tested with Python 3.9.6 / Unicorn 2.1.4).
From the repository root:

```sh
# Eight CLI rejection/output-preservation tests; no firmware needed.
python3 tools/owner-audio/test_aproc_cpu_map.py

# Twenty-two instruction cases; supply your own matching prepared payload.
python3 tools/owner-audio/check_aproc_cpu_map.py \
  --payload /path/to/aproc-prepared.bin \
  --output /tmp/aproc-cpu-map-new-proof.json
```

The payload path is a placeholder. The tool pins the exact size/hash above,
rejects unsupported inputs and optimized Python execution, and exclusively
creates a new JSON proof. It never overwrites an existing proof or accesses a
TV; the vendor payload is not included. Its final public run matches every reference proof field
except the checker identity and added runtime-version metadata. The other
factory/kernel comparison harnesses still require the separate private archives.

The remaining questions are now specific: establish the existing read proxy's
fresh-completion relation and ownership, resolve the lane request/completion
semantics, and exclude IRQ-driven rearming before holding the processor or
replacing its memory. Use the finite identified port/worker/channel inventory;
do not keep searching for an unspecified DMA engine or repeat already traced
software close flags.

The mute-only module and its exact kernel remain unchanged and untested on
the TV. A later physical experiment still needs fresh bindings, owner
availability, independent mute/recovery and a precisely stated question.
Overall replacement-firmware completion remains **approximately 36%**.
