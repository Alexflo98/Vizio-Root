# Assemble a mute diagnostic without trusting stale boot state

The [offline assembler and guarded loader](../tools/owner-trial/README.md)
connect the mute-only Image, captured memory layout, retained logger and final
device tree. This checkpoint produced a complete **synthetic rehearsal** from
the actual compiled kernel and decompressor. Its identifiers, logger address
and capture are deliberately fake. It must never be launched on a TV.

No TV connection, wake, setting change, sound or handoff occurred. The latest
physical preparation still ended before the mute test, with the TV returned
to standby. The earlier **36%** estimate was withdrawn on November 30; report
concrete implemented and physically verified milestones instead. This package
rehearsal does not contain an audible playback path.

## Two faults that an offline package check needed to address

The legacy loader's `arm=0` invocation frees its staging allocation. A successful
dry run therefore cannot establish where the later armed invocation allocates
memory. The new generator preserves the old source and produces a separate
loader. It checks the **actual allocation in that invocation** before the first
image copy, shim write or cache publication.

The allocation is one order-10, 4 MiB attempt using the inherited `GFP_KERNEL`
policy. It must fit wholly within `[0x10000000,0x1f000000)` and the running
kernel's low-memory extent, avoid the entire 64 KiB logger and every supplied
protected span, and pass all 1,024 per-page direct-map checks. Refusal frees
the candidate and image. This allocation can fail and is not a nonblocking or
hard-deadline operation. The check cannot establish an omitted region's ownership.

A separate fault lay in `CONFIG_ARM_ATAG_DTB_COMPAT`. Even with the loader's
boot-argument pointer set to zero, the old decompressor tried tags at physical
zero and then `0x100`. Three executions of the actual old ARM code demonstrate
that modeled inherited tags can replace bootargs, memory banks or external
initrd settings in the freshly appended DT. These were controlled test inputs;
they do not show what tags were present on the physical TV.

The new `mg186-mute-atag-off-v1` diagnostic build disables that compatibility
path. Two executions of the new head reach decompression setup without reading
the low tag addresses or changing the appended DT, even with conflicting tags
modeled there. The mute/audio objects remain byte-identical to the prior mute
build. This diagnostic variant has 22 components; the separate development
kernel with the host reader has 23. Neither is a persistent replacement boot.

## Bind bytes and derive the memory exclusions

The assembler requires independently pinned build and capture JSON, explicit
run/boot/tag expectations and bounded regular input files. It rejects duplicate
JSON keys, ambiguous required symbols, stale identities and conflicting critical
boot arguments. Expired captures are usable only as explicitly labeled rehearsals.
Matching a caller-authored hash does not independently approve the caller's code.

Its checks include:

- Exact Image, module, PID 1, symbol/config and decompressor input hashes;
  deterministic mute-only cpio reconstruction and its embedded gzip member.
- Actual LZO framing/checksums and a separately pinned decoder-replay identity
  tuple for compressed blocks. The assembler itself does not run that decoder.
- Two stable 640-byte OSD metadata captures, both complete 5,760-byte tables,
  all five plane controls, MMU state and the relevant PGD mappings. Descriptor
  and bitmap exclusions are derived from these bytes, not caller descriptions.
- Both full cached/uncached 64 KiB logger patterns, before/after allocation
  fields, memory banks and USB marker, tied to the expected capture identities.
- Final DT memory, mute profile, canonical bootargs, required low-memory/OSD/
  logger reservations and all supplied supplemental reservations.

The source DT is a template. The assembler explicitly reports removal of old
external-initrd, clock and display properties and replacement of captured memory
metadata. It may insert the audited fixed USB arguments when absent; conflicting
values or duplicates are rejected. The generic repository `stock.dtb` has
conflicting USB-power arguments and was rejected in the real-binary rehearsal.
A synthetic DT was used for the successful offline case. A future physical
package still needs the correct independently bound board/live template.

Validated supplemental ranges, including supplied audio memory, are reserved
in the final DT as well as excluded from staging and output. Otherwise the owner
kernel could reuse them later. That protects the supplied spans from its normal
allocator; it does not prove inventory completeness, stop DMA or exclude other
firmware actors. The emitted DT is reparsed and its complete structure,
bootargs, memory/profile and reservations are checked again.

The staging footprint uses the final DT size, linked decompressor BSS end,
4 KiB stack, 64 KiB heap and page-aligned shim. Protected ranges are merged
across overlaps and adjacency into at most 16 page-aligned spans, with their
source labels retained in the report. Kernel output, logger, OSD and supplied
exclusions must remain compatible. A previous dry-run staging address is never
used as proof for the new allocation.

## What ran and what remains open

| Check | Scope |
| --- | --- |
| Public assembler tests | 30 groups in normal and optimized Python; actual byte validation, filesystem/CLI failures and final serialization checks. |
| Public loader tests | Arithmetic checks under ASan/UBSan and optimized compilation; five generator tests in normal and optimized Python. |
| Compiled loader | 19 actual ARM pre-copy guard cases; successful cases check all 1,024 pages and stop before the first copy. Imported services, relocation and allocation metadata are modeled. |
| Decompressor head | Three old-path and two new-path actual ARM cases; complete nonpayload code hashes and 15 typed binding sites reviewed. |
| LZO decoder | One actual ARM execution reproduces the exact 6,116,480-byte new Image. |
| Mute diagnostic | 156 cases against the new Image execute the actual kernel relocator, module init, adapter and mute code, with explicit Linux/MMIO models. |

The separately compiled stock loader's 35 imports match actual archived stock
export records. Its prepared configuration is not identical to stock; the six
active differences are retained from the [logger build](mg186-ram-log-allocation.md).
Export matching alone is not a complete ABI or real module-load proof.

The [sanitized evidence](evidence/mg186-mute-workflow-2026-11-29.json) records
exact artifact and private-manifest hashes. Public tests need no proprietary
payload; the exact compiled checks require separately retained matching inputs.
Read the [tool instructions](../tools/owner-trial/README.md) for commands and
the distinction between byte consistency and independently reviewed behavior.

Every package report leaves `launch_ready=false`,
`protected_inventory_complete=false` and physical retention/lifetime unverified.
There is no new live collector or launcher. A later authorized test still needs
fresh capture, continuing allocation ownership, a complete active-memory
inventory, exact upload/loader binding and recovery preparation. Physical mute
and quiet PCM playback remain separate milestones. Meanwhile the main audio
backend still needs an independently justified initial processor transition;
the [new terminal command](mg186-terminal-resident.md) cannot establish the
conditions for its own first installation.
