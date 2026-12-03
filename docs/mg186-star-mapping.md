# Checking the retained Ethernet mappings without accessing registers

The [Star mapping observer](../tools/owner-handoff/star_mapping_linux.c) connects
the retained Ethernet binding to its saved mapping pointers, current device-tree
resources and permanent-map metadata. It observes normal kernel data only. It
does not allocate a mapping, read a controller register, change power or stop DMA.

The [reversible metadata diagnostic](../tools/owner-handoff/STAR-BINDING-DIAGNOSTIC.md)
remains a separately sealed package. This new observer is not included in it or
in the loader/owner Image, and has not run on the TV.

## Match the actual probe's resource source

The archived stock probe calls the global
`of_find_compatible_node(NULL, NULL, "Mediatek, MAC")`, then maps indices zero
through four. It does not obtain these resources through the dynamically
registered platform device's `dev.of_node`. The observer repeats that metadata
lookup and refuses a second compatible node rather than guessing which one is
intended. This uniqueness requirement is a conservative policy beyond the
factory probe's first-match behavior.

The expected resource tuples come from the matching source-family device tree.
They are admission policy, **not an observed runtime device tree**. Every current
resource must have memory type, ordered start/end and exactly the expected
inclusive extent. The archived probe stores independently ground the private
offsets below; `netdev_priv` starts at `netdev + 0x480`.

| OF index | Window | Saved private offset | Expected start | Bytes |
| --- | --- | --- | --- | --- |
| 0 | MAC | `0x04` | `0xf0032000` | `0x140` |
| 1 | Pinmux | `0x08` | `0xf000d400` | `0x140` |
| 2 | IPLL1 / clock generator | `0x18` | `0xf000d000` | `0x140` |
| 3 | PDWNC | `0x0c` | `0xf0028000` | `0x140` |
| 4 | BIM | `0x00` | `0xf0008000` | `0x1000` |

The net-device's `base_addr` at offset `0x24` must also equal its saved MAC
pointer. The code uses the grounded prefix offsets, not a cast to an assumed
complete vendor private structure.

## Keep resource extent separate from mapping extent

The exact retained 80-byte `find_static_vm_vaddr` observer is checked before
use. For each saved pointer, the returned metadata must describe the reviewed
permanent identity map: virtual and physical base `0xf0000000`, extent
`0x200000`, flags `0x40000001`. The entire declared device window must fit, and
the physical translation must match its current resource. Saved pointers are
numeric observations; they are never dereferenced as IO here.

A permanent mapping does not authorize every register in that mapping. The
factory MAC stop-request offsets through `+0x54` fit its `0x140` resource.
Proposed external clock predicates at IPLL `+0x164` and `+0x1c0` do **not** fit
Star's declared clock resource. Page rounding and the surrounding map cannot
silently broaden that contract. The matching source-family tree has a separate
`Mediatek, CKGEN` node with a larger `0x1000` resource; a future clock observer
would need to bind and validate that separate runtime resource explicitly.
Neither existence nor size alone proves clock delivery or a safe MAC access.

## Ownership and output lifetime

The caller supplies a genuine successful HELD Star binding and exclusive output
storage separate from it and kernel metadata. The observer requires the same
current task, scheduling-allowed ARM context, real PM/device/RTNL mutex owners,
and retained device/net-device references. These fences remain the caller's
responsibility. This function neither releases them nor changes binding phase.

Dynamic OF is excluded at compile time. In the checked stock configuration,
node get is inline identity and node put is a no-op; the lookup does not transfer
a dynamic reference requiring cleanup. The static mapping likewise remains
borrowed. The inspected removal path unregisters the net-device before unmapping
four saved windows and freeing its allocations. Its omission of a BIM unmap
does not transfer BIM ownership to this observer.

After all five windows pass, the observer rereads the saved pointers/base address
and rechecks actual owners/context before publishing. Output remains unchanged
on failure. These repeated observations detect the covered changes; they do not
establish general snapshot coherence, arbitrary-corruption recovery or hardware
stability. Copied observations cease to justify driver-state access when the
original binding fences are dropped.

OF and permanent-list walks are ordinary kernel services. Normal list integrity
is assumed; there is no hard service deadline or fault-containment claim.
Successful metadata checks do not exclude transmit, IRQ, NAPI or proc-register
writers and do not establish initialization, power/reset state, DMA drain, safe
RAM reuse or speaker playback.

## Reproducible evidence

The adapter and an ABI probe compile with the prepared GCC 4.8.5 configuration.
All eight actual import target/name pairs match the archived stock export records.
The ABI probe emits 38 constants, of which 20 checked generic layout/type values
agree with their independently grounded contracts. The prepared configuration
retains its six documented differences from stock. The prior diagnostic binary
and prepared kernel inputs remain unchanged.

Compile this as a separate object with `star_mapping_linux.h` and the existing
Star binding/profile/worker headers beside it. Use the prepared tree's external
object build recipe with `-mlong-calls -Werror -Wframe-larger-than=1024`; no
generated profile include is needed by this observer. Preserve the command,
source pins, configuration identity, object, disassembly, imports and ABI probe
in a fresh private directory. This checkpoint does not add a module-load target.

The exact compiled mapping object passes 110 focused ARM model cases, including
all 24 safe-read failure positions, each resource/lookup failure, malformed
window extents/types, missing/duplicate OF nodes, saved-pointer changes and
final ownership/context changes. Failure cases preserve the caller's output.
Maximum observed execution is 1,932 instructions and 416 bytes of native stack,
excluding modeled kernel-service frames. The binder itself does not execute in
this model: a synthetic genuine HELD binding supplies its documented input
contract. Kernel services and the static lookup body are modeled; archived
lookup bytes are read only as comparison data. No MMIO is executed.

Independent source and model reviews found no concrete defect. An initial
harness-only bytearray/bytes API mismatch was corrected before the passing run;
its failed log remains preserved. The reviewed completed proof was promoted
byte-for-byte without another run. This evidence does not establish live kernel
concurrency, a current TV mapping, power state, or DMA protection.

The mapping/source review, build identities and instruction-model scope are
recorded in the [checkpoint evidence](evidence/mg186-star-mapping-2026-11-30.json).
All work remains local and offline.

## Planned placement relative to CPU offlining

A separate static audit recommends preparing the eventual Star binding **after**
`disable_nonboot_cpus()` returns zero and the loader confirms current CPU0 with
exactly CPU0 online, while PM is still held and scheduling/IRQs remain enabled.
The existing binder can then observe workers before taking RTNL. Trace setup,
preemption/IRQ/FIQ masking and watchdog commitment follow later. This ordering
avoids adding Star device/RTNL ownership across CPU-hotplug machinery; it is not
a demonstrated RTNL deadlock fix or an implemented loader change.

The archived hotplug path calls notifier chains, waits for RCU/scheduling grace
periods, parks threads and migrates tasks. Its network callback migrates packet
queues/NAPI work and raises softirqs. Offlining is neither packet drain nor
worker completion, and CPU0 can still run ordinary work before terminal masking.

The initial audit identified a distinction needing review: the helper supplies
the frozen-task notifier modifier without itself freezing ordinary tasks. The
subsequent [policy review](mg186-cpu-offline-policy.md) finds that selected
configured handlers change deadline/cpuset policy but establish no hard ordinary-
task-freezing precondition. Keep the exact helper; this audit does not justify
adding a freezer transaction. Changed scheduler policy is part of the existing
precommit-return limitation. Full runtime notifier inventory, existing USB-lock
dependencies and a normal-workload-preserving rollback remain outside this
bounded decision.
