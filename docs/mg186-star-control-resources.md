# Separate resources for Ethernet clock and power observations

The [control-resource wrapper](../tools/owner-handoff/star_control_mapping_linux.c)
adds explicit CKGEN and PDWNC resource descriptions around the existing
[Star mapping observer](mg186-star-mapping.md). It checks metadata only. The
original Star windows remain unchanged, and no controller register is read.

This addresses a concrete extent mismatch: Star's clock mapping describes
`0x140` bytes, while proposed external predicates use offsets `0x164` and
`0x1c0`. A larger permanent mapping cannot silently replace a device's resource
contract. The matching device-tree family has separate resource nodes:

| Compatible node, index 0 | Expected physical start | Exact extent |
| --- | --- | --- |
| `Mediatek, CKGEN` | `0xf000d000` | `0x1000` |
| `Mediatek, PDWNC` | `0xf0028000` | `0x1000` |

These are conservative source-family admission values. The wrapper requires
the current OF metadata to match; no live observation is claimed here.

## Composition with the retained binding

The actual original mapper runs first, checking the genuine HELD Star binding,
current PM/device/RTNL owners, private pointers, base-address backlink, five
original resources and permanent-map metadata. The wrapper then looks up each
separate compatible node, refuses ambiguous inventory, and requires a memory
resource with the exact start and inclusive extent above.

Each control base must match the corresponding held Star private pointer. The
whole larger window must fit the already checked permanent mapping with the
same physical translation. The original `0x140` descriptions remain in the
nested Star result; the two new control descriptions provide separate evidence.

Before publishing, the wrapper runs the original mapper again and compares its
complete initialized result. Any refusal or changed observation leaves the
caller's output untouched. The binding itself is never changed or released.
Static OF is required, so these lookups create no dynamic node reference; the
component allocates no map, reference or other resource needing an unwind.

The input must be a genuine continuously retained binding, with exclusive valid
output storage. This check is not authentication of a forged state object.
Repeated observations do not prove general snapshot coherence, and ordinary
kernel helper integrity and latency remain assumptions.

## Why the wrapper avoids shared global names

Archived platform initialization maps CKGEN and PDWNC at `0x1000` extents. Later
GPIO initialization uses their separate compatible nodes and updates the shared
platform pointers. These initialization bodies are discarded memory: they are
archived evidence, never live code-read targets or callable helpers here.

The stock symbol map contains both platform-global and UART-local definitions
named `pCkgenIoMap` and `pPdwncIoMap`. A bare name lookup would be ambiguous.
The wrapper uses neither name: it binds current OF resources and matches the
held Star pointer observations instead. These are shared control windows, not
Ethernet-exclusive register ownership.

## What a later four-read observer could establish

Archived Star instructions and matching headers support this scoped sequence:

| Read order | Register | Reported prerequisite predicate |
| --- | --- | --- |
| 1 | PDWNC `+0x90` | `(value & 0x0f) == 0x0f` |
| 2 | PDWNC `+0x94` | `(value & 0x1f7) == 1` |
| 3 | CKGEN `+0x164` | `(value & 2) == 0` |
| 4 | CKGEN `+0x1c0` | `(value & 0x06000000) == 0x06000000` |

A future observer should stop at the first mismatch, so CKGEN is not sampled
after a nonmatching external power prerequisite. It should retain raw values,
valid bits and attempts; use one consume-once pass and one monotonic deadline;
and perform no repair, write, polling, retry, acknowledgement or MAC access.
For this chip path, PDWNC `+0x94` bit 3 is intentionally excluded. No exhaustive
clock-ready predicate is inferred from these four fields.

The reported fields describe power-chain requests/ACKs, selected isolation/reset
controls and AFE power-down state. Matching all four would not establish full
initialization, settling delays, actual clock delivery, PHY success, DMA drain
or safe RAM reuse. Factory waits can expire without propagating a useful failure.
The factory power-on routine also accesses MAC `+0x31c`, beyond the original
Star MAC extent; it must not be invoked or copied as a read-only observer.

The factory shutdown path polls the external PDWNC controls during chain shutdown.
That supports a scoped software-access inference for those controls, not a
guarantee against electrical faults or a stalled bus. Deadline checks cannot
interrupt a stuck MMIO instruction. No register backend or physical test is
added by this metadata checkpoint.

## Build and evidence

The wrapper and ABI probe compile under the prepared GCC 4.8.5 configuration.
A relocatable two-component object links the wrapper with the exact previously
checked mapper object. Eight actual import target/name pairs match stock.
The ABI probe emits 41 constants: 20 prior grounded comparisons and three
new output-layout checks pass. The six prepared configuration differences from
stock remain explicit. No new kernel module is linked or loaded.

The actual two-component object passes 46 focused ARM composition cases. Both
original mapper calls execute, with kernel services and held-binding input
modeled explicitly. Cases cover separate node/resource failures, changed final
observations and propagation of original-mapper failures; every refusal keeps
caller output unchanged. Maximum observed execution is 4,107 instructions and
776 bytes of native stack, excluding modeled service frames. This is not a
whole-kernel stack bound or evidence of live concurrency or hardware access.
Independent source and model reviews found no concrete defect. The sole passing
composition proof was promoted byte-for-byte without an additional run.

Use the existing mapper build procedure with the new C/header and unchanged
Star dependency headers. Preserve the original mapper object identity when
forming the composite, and record both object and combined-object hashes.
There is no generated factory include for these metadata-only components.

The [checkpoint evidence](evidence/mg186-star-control-resources-2026-11-30.json)
records source, build, static grounding, reviews and execution-model scope.
The sealed diagnostic, generated loader and owner Image remain unchanged.
All work stays local and offline.

The subsequent [portable external observer](mg186-star-external-observer.md) now
implements the fixed four-read/deadline policy with synthetic callbacks and
actual-kernel-object tests. That component does not itself provide native Linux
context, ordered hardware reads, atomic state or a physical readiness result.
