# A bounded logger allocation for the stock memory layout

The November 29 mute-only preparation stopped because all 32 blocks allocated
by the old `GFP_HIGHUSER` helper were above the logger's supported address
window. It did not run a mute test. The TV was returned to standby and the
temporary helper unloaded. This continuation develops a separate allocation
profile offline; it does not retry that physical trial.
The [evidence summary](evidence/mg186-ram-log-allocation-2026-11-29.json)
records source, build and review identities separately from physical results.

## Why changing only the allocation flags would fail

The stock kernel uses a 512 MiB vmalloc area and places its DMA/low-memory
boundary at physical `0x1f000000`. The owner diagnostic kernel uses 384 MiB
and reaches `0x27000000`. The older orchestration's logger window started at
`0x1f000000`, so a stock DMA-only allocation could never satisfy that lower
bound. The two kernels' memory layouts must be considered together.

The inspected handoff, kernel-entry and early-log guards accept a broader
range than that old script. The new profile, `mg186-stock-low-log-v1`, selects
one complete 64 KiB block in `[0x10000000,0x1f000000)`. This lies in both direct
maps and outside the decompressor's first 256 MiB default RAM mapping. It is
an explicit new profile; old trial artifacts and bounds remain unchanged.
These address checks do not prove that a future allocation will survive reset.

## Allocate owned pages with a fixed limit

[`ram_log_probe.c`](../tools/owner-modules/ram_log_probe.c) uses the stock page
allocator, requests order-4 DMA pages and checks the whole block and every
page's direct mapping before writing any candidate. It does not accept a
caller-selected address, modify allocator lists or reserve unowned memory.

The allocation mask disables waiting for direct reclaim/compaction,
`ALLOC_NO_WATERMARKS` reserve bypass and kswapd wakeups in the inspected 3.18
allocator. Use an ordinary non-real-time loader context: the allocator can
still grant `ALLOC_HARDER` to an RT caller. At most 32 candidates
are retained during the search: 2 MiB peak. Rejected candidates stay allocated
until the search ends so that the allocator cannot repeatedly return the same
freed block. A failed allocation stops immediately. Monotonic checkpoints
also stop after 100 ms; this is not a preemptive deadline around a stalled
kernel call or cache operation.

After finding a candidate, the helper frees rejects, fills the selected block
with the fresh 32-character hexadecimal tag, flushes every page and publishes
the read-only allocation fields. Success keeps exactly one block allocated.
Every unsuccessful initialization releases all candidates, including a block
returned just before a timeout. Unloading releases the retained block and
invalidates any receipt. A suitable allocation is not guaranteed.

The helper requires explicit `arm`, exact profile and fresh tag parameters.
It performs no MMIO, firmware change, kernel handoff, audio or persistent write.
Its presence is only one prerequisite for a future trial.

The [module build notes](../tools/owner-modules/ram_log_probe.md) record the
compiler, configuration and ABI checks. Preparing the available kernel source
changes 27 configuration keys relative to the archived stock configuration;
six change active settings, involving vendor crypto and FIQ. This is not an
identical stock configuration. The build preserves that difference explicitly
and checks this helper's actual dependencies separately. All 16 imported names
match real export records, strings and values in the pinned stock kernel
image. Export availability alone does not prove module ABI or successful load.
Independent ABI review also matches the new module's 344-byte module structure
and 32-byte page structure, including inspected field offsets, to the previously
loaded helper. None of the six active configuration differences appears in
either actual compile dependency record. The new helper has not been loaded.

## Verify the current allocation before binding a trial

The collector must have exclusive ownership of the helper and prevent unload
or reload throughout preparation and handoff. Read the current boot ID, module
presence and all allocation fields twice, around complete cached and uncached
tag readbacks. [`ram_log_receipt.py`](../tools/owner-modules/ram_log_receipt.py)
checks those captured values against the expected boot and fresh tag, exact
profile, fixed bounds and full 64 KiB pattern. It performs no device access.
Its receipt explicitly reports that layout, lifetime, retention and launch
readiness are not established. A saved receipt is not a fresh live check.

The next trial still needs current memory and active-display metadata,
nonoverlap with protected boot/kernel/display/audio regions, retained
allocation ownership, a fresh USB/run identity, final DT reservation and a
decompressor built for that exact address and Image. The loader's temporary
staging allocation must remain distinct and owned. Existing physical trial
scripts still use the old profile; do not edit and rerun an archived attempt.

The subsequent [offline package workflow](mg186-mute-package-workflow.md)
implements byte/capture binding, final reservations and a separate actual-stage
loader gate. Its complete synthetic rehearsal does not supply fresh capture or
a launcher. It also disables the old ATAG compatibility path, which could
otherwise overwrite the appended diagnostic DT from inherited RAM tags.

No physical trial is part of this work. The next owner window should first
establish allocation and retained logging, then run the bounded mute-only
diagnostic with its recovery checks. Speaker playback remains a later proof.

## Run the public checks

The host harness includes the unchanged production C source with modeled
kernel services. It checks allocation, mapping, timeout, fill and cleanup
behavior; it does not execute the real buddy allocator or cache hardware.

```sh
python3 tools/owner-modules/test_ram_log_probe.py
python3 tools/owner-modules/test_ram_log_probe.py --mode optimized
python3 tools/owner-modules/test_ram_log_receipt.py
python3 -O tools/owner-modules/test_ram_log_receipt.py
```

The C host harness passes 47 cases with ASan/UBSan and in the optimized build.
The receipt suite has 10 tests, including changed identity, unsupported and
partially overlapping addresses, malformed sysfs values and incomplete tag
readbacks. Fourteen cases execute the compiled kernel logger guards, four
execute kernel entry at the new window boundaries, and two inspect complete
reference decompressor table builds. Fourteen separate predicate cases check
whole-block bounds and supplied protected-region overlaps. These checks model
external services and do not establish physical retention or validate a future
address-bound decompressor.
