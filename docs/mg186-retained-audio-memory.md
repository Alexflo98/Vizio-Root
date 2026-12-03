# Bind an inherited audio allocation without cold initialization

The owner kernel now has a separate fixed retained-memory API, an opt-in source
installer and an offline DTB editor. This supplies the memory-bookkeeping part
needed by the [conditional host-shadow takeover](mg186-mixer-reset-and-first-bank.md).
It does not supply the feeder/notification lease, current allocation provenance,
audio startup or a launch-ready image. No TV operation or sound test is part of
this checkpoint.

The cold path allocates a new 32 MiB arena and can clear it before loading DSP
firmware. An inherited stream needs its existing allocation preserved. The new
API has a different compatible, registration and claim table; cold staging
cannot operate on its retained claim. Claiming it reads no DSP contents and
performs no clear, copy, reset, clock or playback operation.

## Keep raw allocation size separate from mapped pages

The fixed profile records a supplied physical base and raw allocation size.
The base must be 4 KiB aligned, and the word-aligned raw size must cover the
archived `0x1047c00`-byte layout. The page cover rounds that size up, so this
minimum requires `0x1048000` bytes. The complete page cover must lie between
`0x01000000` and `0x80000000`, end exclusive. There is no 16 MiB alignment or
32 MiB size requirement for this profile.

The resource claim and WC mapping cover whole pages. The returned view's `bytes`
is only the raw extent: callers have no permission to access rounded padding.
This is a software bounds contract, not subpage hardware protection. Backing,
mapping attributes, alias exclusion and the retained producer/consumer lifetime
must be established separately for the mapping's complete page cover.

No historical address is a default. A provenance correction matters here: the
archived static FBM size query establishes `0x1047c00`, but the cited earlier
model assigns base `0x65000000` literally. Its comparison against captured System
RAM does not establish a captured FBM base. The fixed profile requires actual
allocation provenance. `FBM_GetPoolInfo` can initialize state, and
`u4GetDspWorkBuf` can clear memory, so neither is a read-only refresh operation.

## Describe a fixed reservation without activating a device

[`retain_dtb.py`](../tools/owner-audio/retain_dtb.py) creates a separate standalone
DTB. It adds:

- A fixed `/reserved-memory/owner-aproc-retained@...` node with compatible
  `owner,mg186-aproc-retained-ram-v1`, `reg`, empty `no-map`, raw-byte count and
  phandle. Dynamic allocation properties are absent.
- A matching FDT reserve-map entry for the entire page cover.
- A `/owner-aproc-retained` consumer with compatible
  `owner,mg186-aproc-retained-v1` and one memory-region reference. It stays disabled.

The separate reserve-map entry is intentional. In the pinned kernel, reserve-map
entries are reserved before fixed no-map regions are removed from ordinary RAM.
Static no-map removal alone does not supply the reservation created by the cold
dynamic allocator. Native setup independently checks complete reservation
coverage and absence of valid ordinary-RAM PFNs; a successful edit is not proof
that boot performed those operations.

Backing outside `/memory` is allowed. The editor rejects overlap with existing
reserve-map entries, static reserved-memory ranges, `/chosen` initrd bounds and
caller-supplied package footprints, including collisions only in rounded padding.
It rejects nested reserved-memory nodes whose geometry it does not support, and
preserves the exact 16-entry scanner limit. Existing nodes, property bytes,
reservations and boot CPU are preserved.

FDT reserve-map fields are 64-bit, but this target passes them to 32-bit physical
address parameters. The editor rejects existing values that cannot be represented
without truncation, including a 4 GiB size. It does not silently compare a high
address in a different domain from the kernel.

The editor cannot discover all package footprints. The decompressor, kernel,
staging, DTB, initramfs, logger and inherited display ranges must still be checked
by assembly/admission before a boot. Its report explicitly leaves backing,
boot exclusion and complete package coverage unverified. Input reads are bounded
regular-file reads; existing output paths are never replaced.

With independently established values and a new output path:

```sh
python3 tools/owner-audio/retain_dtb.py input.dtb retained.dtb \
  --base "$CAPTURED_PHYSICAL_BASE" --raw-bytes "$CAPTURED_RAW_BYTES"
```

Use repeated `--exclude BASE:BYTES` options for known physical package spans.
These explicit exclusions supplement existing DT metadata; they do not certify
that the list is complete. This command neither enables the consumer nor assembles
or deploys a boot image.

## Freeze boot identity before allowing an explicit claim

The [native header](../tools/owner-audio/kernel/owner_aproc_retained_ram.h)
defines a separate view and three explicit APIs:

| Operation | Result and lifetime |
| --- | --- |
| `owner_aproc_retained_ram_claim` | Match boot/live/expected allocation identity, claim page-cover resource, map WC, pin device and publish a new generation |
| `owner_aproc_retained_ram_access` | Retain the claim mutex and an immutable raw-size view across a bounded caller callback |
| `owner_aproc_retained_ram_release` | Release bookkeeping only after the caller's real stopped-user guard succeeds; keep physical boot reservation |

Reserved-memory setup freezes phandle, base, raw size and page cover in a private
boot record tied to the actual reserved-memory table slot. Setup rejects missing
full reservation coverage or any valid ordinary-RAM PFN. At claim, live DT
properties, the real reserved-memory descriptor and caller-supplied expected
base/raw size must all match that record. Changing live DT values cannot redefine
the boot allocation. Dynamic properties, reusable pools, an unavailable consumer
or pool, existing DMA association, duplicate claims and exhausted generations
are refused.

Failure before publication leaves the output unchanged and unwinds only resources
acquired by that attempt. Stale views cannot access or release a newer claim.
Access and release are serialized; release cannot unmap a running access callback.
A failed stopped-user guard retains the mapping, resource and device reference.
No callback error is treated as permission to clear or recycle the backing.

These checks establish bookkeeping and lifetime within the API. They do not stop
the DSP, exclude an uncooperative writer or make shared data coherent. The actual
takeover must supply the complete feeder/lifecycle lease, notification transfer
and ordered shared/PCM IO described by the audio critical path.

## Install explicitly into a fresh pinned source tree

The opt-in installer writes the fixed retained implementation and its separate
registration translation unit alongside the cold API:

```sh
python3 tools/owner-audio/kernel/install_ram.py /path/to/pinned/kernel --retained
```

Default cold installation remains unchanged. Reapplying the retained installation
is idempotent when every installed file matches. Changed additions or incomplete
source/Makefile installation are refused, and a retained tree cannot be silently
downgraded by omitting the flag. Use a fresh source tree rather than overwriting
earlier frozen build evidence.

The registration unit remains separate from the reserved-memory table walker,
preserving the previously established compiler/linker constraint. Installation
does not add an audio initializer or automatically claim/map a device.

## Validation and remaining integration

The DTB editor passes 13 focused test groups in normal and optimized Python.
The review caught and corrected the 64-bit reserve-map truncation case; the
earlier 12-test logs are retained. The retained native bodies pass 90 cases with
kernel/DT/resource services modeled, including concurrency and failed cleanup.
The opt-in installer passes 46 cases; unchanged cold API and installer checks
also pass. These results do not establish physical memory ownership or playback.

The first strict GCC 4.8.5 build compiled both native implementations, their
separate registration objects and an ABI/schema probe against the configured
owner headers. All ten cold functions passed a scoped compiled-code comparison:
seven are raw-identical, and three differ only in checked branch/string/BSS
addresses. Six GPL exports, both registration targets, the external table-start
reference and 18 ABI/schema values were checked. The combined relocatable object
preserves executable bytes and symbolic relocation targets. The six prepared
configuration differences from stock are recorded; eleven prior input identities
remain unchanged.

Four additional instruction cases exercise the older Image's reservation,
no-map removal and PFN-check paths with modeled memory state. They do not execute
the new native implementation or a full boot. The new ARM objects were compiled
and inspected, not executed. No final Image link or deployment was performed.
The [evidence index](evidence/mg186-retained-audio-memory-2026-11-30.json) binds
sources, test logs, reviews, compiler results and the provenance correction.

The next step remains an actual retained feeder/notification adapter with current
allocation provenance. This fixed-resource API can receive that binding; it
does not fabricate one from DT properties, historical constants or index equality.
The whole owner handoff still needs its other peripheral memory protections.
