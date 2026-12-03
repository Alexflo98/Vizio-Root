# Disposition of the frozen CPU-notifier flag

Keep the exact existing `disable_nonboot_cpus()` route. This bounded audit does
not justify adding a new global task-freezing transaction. The helper supplies
the frozen-event modifier but does not itself freeze ordinary tasks. In the
selected compiled handlers, that modifier changes scheduler policy; it is not a
runtime check that all tasks have stopped.

This refines the earlier [Star ordering audit](mg186-star-mapping.md#planned-placement-relative-to-cpu-offlining).
The proposed placement remains after successful CPU offlining and the unmasked
CPU0-only witness, with PM held and scheduling available, before trace setup and
terminal masking. No loader source, helper selection or failure path changes in
this checkpoint.

## What the selected archived paths establish

| Path | Effect of the frozen event |
| --- | --- |
| Scheduler CPU-inactive callback | Bypasses the ordinary SCHED_DEADLINE bandwidth refusal for reduced active CPU capacity. |
| Cpuset CPU-inactive callback | Increments suspend bookkeeping and builds a single scheduling domain instead of performing the ordinary cpuset update. It does not remove every task-affinity constraint. |
| Cpuset CPU-active callback | Corresponding frozen online/down-failed notifications decrement the bookkeeping and restore cpuset-aware policy at the final event. |
| Selected workqueue callbacks | Remove the modifier and follow the same ordinary/frozen path; work still needs to run. |
| Selected RCU callback | Dispatches paired ordinary/frozen events; the source-only distinction involving boost affinity is inactive under the actual `CONFIG_RCU_BOOST=n`. |
| Selected Trusty IRQ callback | Removes the modifier. Archived instructions contain additional queued work absent from the local source-family excerpt. |

None of these inspected paths establishes a hard ordinary-task-freezing
precondition. They also do not prove the complete runtime notifier inventory:
symbol presence does not identify all callbacks registered by running modules.
The decision retains that explicit compatibility assumption instead of adding
global state changes solely because inventory is incomplete.

## One-way handoff and precommit return are different outcomes

The intended non-returning handoff can leave the old kernel's suspend-style
scheduler policy in place while completing its short scheduling-allowed
preparation. CPU0 tasks, IRQ/softirq activity and workers may still run until the
separate terminal exclusion. Successful hotplug is not network drain, worker
completion, clock readiness or DMA protection.

If preparation returns after successfully removing CPUs, controller/reference
cleanup does not restore CPU online state, the hotplug-disabled gate, cpuset
suspend bookkeeping or ordinary deadline admission guarantees. Returning allows
ordinary work to continue in that changed state. No inevitable corruption or
deadlock is asserted, but this is not a normal-workload-preserving rollback.
Restoring that behavior would require a separate supported policy. Freezing and
thawing tasks would not restore the CPU/cpuset state by itself.

## Why adding a freezer would be a separate lifecycle change

Stock suspend freezes userspace and then freezable kernel work before device
suspend and CPU offlining. Those routines alter global freezer, usermode-helper
and OOM state, can sleep, and have stage-specific cleanup. A second-stage failure
does not itself undo the successful userspace-freeze stage. A 250 ms observation
deadline cannot make the native freezer a hard-bounded operation.

Freezer success excludes the caller and nonfreezable tasks and does not stop
IRQs or DMA. It would not replace the Star worker gate. If another concrete
requirement later warrants freezing, the transaction must be reviewed separately
and placed before controller locks that tasks might need in order to freeze.
It must not be inserted casually after the current USB preparation sequence.

## Scope and evidence

Static inspection covers seven selected notifier callbacks and eight
freezer/suspend functions: 15 archived spans, 6,556 bytes and 26 selected
instruction/literal checks, with ten source files as supporting evidence.
No instruction execution, build, VM/device command or freezer operation occurred.
The earlier CPU-order archive and current generated loader remained unchanged.

Exact archive identities are included in the
[control-resource checkpoint evidence](evidence/mg186-star-control-resources-2026-11-30.json).
This disposition closes the question of whether this audit warrants a new
freezer phase; it does not establish full notifier coverage or handoff readiness.
