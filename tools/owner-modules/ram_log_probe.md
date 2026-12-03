# Bounded stock RAM logger allocation

[`ram_log_probe.c`](ram_log_probe.c) prepares one owned 64 KiB allocation for
the explicit `mg186-stock-low-log-v1` profile. Its entire physical block must
fit `[0x10000000,0x1f000000)`. This is a new profile; it does not change the
bounds or bindings of an archived trial.

The module is built and tested offline. It has not been loaded on the TV, and
retention of a block in this new window across a handoff or watchdog reset is
unverified. It performs no MMIO or kernel handoff. See the
[memory-layout rationale and remaining gates](../../docs/mg186-ram-log-allocation.md).

## Fixed allocation policy

The inspected stock ARM32 MT5886 configuration uses 4 KiB pages, physical
offset zero, and a DMA/low-memory boundary at `0x1f000000`. The helper requests
order 4 with the exact mask `0x411201`:

```c
GFP_NOWAIT | GFP_DMA | __GFP_NORETRY | __GFP_NOWARN |
__GFP_NOMEMALLOC | __GFP_NO_KSWAPD
```

This excludes direct reclaim/compaction, kswapd wakeup and the
`ALLOC_NO_WATERMARKS` reserve bypass in the inspected allocator. Use ordinary
non-real-time module-load context: its separate RT branch can still grant
`ALLOC_HARDER`. These flags and finite attempts do not impose a hard latency
bound on kernel internals.

At most 32 candidates are allocated: 2 MiB peak. Rejected blocks remain owned
until the search finishes, preventing immediate reuse of the same rejected
page. The first allocator failure stops the search. Before writing, the helper
checks all 16 pages for low-memory status, consecutive physical and virtual
addresses, direct-map agreement and the runtime `high_memory` limit.

After selection it frees rejects, writes the repeated 32-byte ASCII tag to the
entire selected block, flushes every page and publishes `retained=Y` last.
Fresh buddy pages have no mapping in the inspected allocator, so the inspected
`flush_dcache_page` takes its actual flush path. Checkpoints reject elapsed
time of 100 ms before/after allocation and around each page fill/flush; they
cannot interrupt a stalled allocator or cache call. Any failed initialization
frees every allocation. Success retains exactly one block until module exit.
The bounded search can legitimately find no suitable block.

## Parameters and captured receipt

| Field | Input or output | Representation |
| --- | --- | --- |
| `arm` | Load-time input; default false; not exposed in sysfs | Boolean |
| `profile` | Required input, then read-only | `mg186-stock-low-log-v1` |
| `tag` | Required fresh input, then read-only | Exactly 32 lowercase hexadecimal characters |
| `physical` | Read-only output | Unsigned decimal physical address |
| `length` | Read-only output | Decimal `65536` on success |
| `retained` | Read-only output | `Y` only after initialization completes |
| `attempts` | Read-only output | Decimal allocation-call count, 1–32 on success |

Sysfs outputs are under `/sys/module/ram_log_probe/parameters/`. The human log
prints the physical address in hexadecimal; the receipt parser deliberately
accepts the decimal sysfs representation. Boot identity and module presence
come from the collector, not from module parameters.

[`ram_log_receipt.py`](ram_log_receipt.py) validates two captured snapshots and
complete cached/uncached tag readbacks. Its caller must independently prevent
module unload/reload, prove current memory and protected-region nonoverlap,
and bind the final DT, staging allocation, Image and decompressor. Unloading
invalidates every prior receipt. A saved receipt is never a fresh allocation
or permission to launch.

## Reproduce the public host checks

From the repository root, with Python 3 and a host C compiler:

```sh
python3 tools/owner-modules/test_ram_log_probe.py
python3 tools/owner-modules/test_ram_log_probe.py --mode optimized
python3 tools/owner-modules/test_ram_log_receipt.py
python3 -O tools/owner-modules/test_ram_log_receipt.py
```

The actual-source C harness has 47 scenarios, passing under ASan/UBSan and
optimized compilation. Kernel allocation, time, mapping and cache services are
modeled. The harness verifies policy and cleanup; it does not reproduce memory
pressure or demonstrate physical cache/retention behavior.

## Build against a separately verified stock-compatible tree

The public source does not include the proprietary kernel archive, a prepared
kernel build, stock export captures or the resulting module. Supply a fresh,
isolated ARM32 kernel build tree and matching cross compiler. Verify the
stock configuration and ABI before using that tree; an owner kernel prepared
with a relocated physical base is not interchangeable.

For an already prepared and independently checked tree:

```sh
: "${KERNEL_BUILD:?Set an isolated, verified kernel build directory}"
: "${CROSS_COMPILE:?Set the matching ARM cross-compiler prefix}"
MODULE_BUILD=$(mktemp -d)
cp tools/owner-modules/ram_log_probe.c "$MODULE_BUILD/ram_log_probe.c"
cat > "$MODULE_BUILD/Makefile" <<'EOF'
obj-m += ram_log_probe.o
ccflags-y += -mlong-calls
EOF
make -C "$KERNEL_BUILD" ARCH=arm CROSS_COMPILE="$CROSS_COMPILE" \
    M="$MODULE_BUILD" modules
"${CROSS_COMPILE}readelf" -p .modinfo "$MODULE_BUILD/ram_log_probe.ko"
"${CROSS_COMPILE}nm" -u "$MODULE_BUILD/ram_log_probe.ko"
```

This compiles only; it neither loads nor approves the module. The recorded
offline build uses GCC 4.8.5, ARM EABI long calls and vermagic
`3.18.25 SMP preempt mod_unload ARMv7`. Configuration preparation preserved the
allocator/module ABI settings but was **not identical to the archived stock
configuration**: two crypto options disappeared and four FIQ options became
enabled. The private evidence records all 27 configuration namespace changes,
including those six active changes, and the separate dependency/ABI review.
None of the six active switches occurs in either actual module compilation's
configuration dependencies. The emitted 344-byte module and 32-byte page
layouts, inspected fields and vermagic match the previously loaded high-user
probe. This comparison does not erase the configuration differences.

All 16 imports in the built module match actual export records in the archived
stock kernel Image: the checks decode each name and target address from its
ordinary or GPL export table. This is stronger than using the inherited owner
`Module.symvers`, which is only build input. Export availability remains
distinct from structure/call ABI compatibility and from a successful load.
The current target kernel must match that evidence, and all live preparation
gates still apply before any future load.
