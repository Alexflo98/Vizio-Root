# Retaining the stock Ethernet device and observing its resume workers

The MG186 Star path now has actual Linux profile, worker-observation and
metadata-binding implementations. They connect the
[portable completion policy](mg186-star-worker-gate.md) to real kernel services.
These components are still separate from controller register access, Ethernet
DMA protection and the generated kernel loader.

## Binding order and lifetime

The [binding](../tools/owner-handoff/star_binding_linux.c) borrows the current
task's actual stock PM mutex ownership. It verifies the retained driver profile,
looks up `star-eth` through the platform bus, takes a device reference and tries
the actual device mutex. It checks bus/driver identity, name and ID, and compares
the referenced platform device with the saved stock pointer. The global pointer
is never used as an unreferenced lookup result.

The worker phase runs while PM and device ownership remain held, **before RTNL**.
Once all matching worker bodies have exited, the binder tries RTNL, checks that
the net-device remains registered, validates its operations table and generic/
private backlinks, and takes a real per-CPU net-device reference. No net-device
reference or private-state read is required before the worker observation.

Normal preterminal cleanup drops that net-device reference, releases RTNL,
unlocks the device and drops its reference. PM remains the outer caller's
responsibility. The untouched RTNL section uses the exact profile-bound
`__rtnl_unlock` helper: ordinary `rtnl_unlock` can process unrelated queued work
and wait for references. This implementation never queues, detaches or processes
network-registration work. Adding network mutations would require revisiting
this release contract.

HELD retains the actual references and locks. A terminal transition verifies
owners and forbids subsequent cleanup; it does not establish native CPU exclusion
or hardware readiness. If preterminal cleanup cannot confirm ownership, the
binder retains remaining resources and reports a distinct failure. Its caller
must preserve code/state residency; this exceptional state is not recovered
device state or permission for a lock-owning task to exit.

## Actual worker operations

The [Linux worker adapter](../tools/owner-handoff/star_worker_linux.c) uses real
RCU, task references, nonblocking task locks and status-preserving kernel reads.
It walks the process-list sentinel, filters kernel threads, and checks each live
kthread data word against the exact retained platform-device pointer. Task names
and the last saved resume-task pointer do not establish identity.

Archived `release_task` instructions establish the delayed RCU put that protects
task/stack lifetime during inspection. Matching tasks gain an additional reference
under RCU and the task lock. All temporary references are released outside RCU;
unknown or unreadable live state refuses completion. Stack geometry and pointer
bounds are checked before reading the data word.

The adapter checks actual current task/thread, scheduling context, RCU nesting
and PM/device owners around observations. Its clock is `ktime_get`. Waiting
sleeps only the observer, through an absolute monotonic timer ending at the
earlier of one millisecond and the shared deadline. A late return fails the
subsequent time checks. This is a bounded request, not a guarantee of kernel
scheduling latency. It never cancels, signals or wakes an observed worker.

Completion says the covered worker bodies will perform no further operations.
It does not mean they initialized hardware successfully, fully stopped scheduling
or excluded packet, interrupt and proc-register writers.

## Retained compatibility profile

The [offline generator](../tools/owner-handoff/generate_star_profile.py) requires
the exact archived Image and symbol-map digests. It emits private compatibility
bytes for 11 symbols, eight retained ranges totaling 3,397 bytes, and nine stable
platform-driver fields. The rows include the selected Star lifecycle functions,
constant net-device operations, driver name and non-draining RTNL unlock helper.
Mutable registration fields and discarded initialization memory are excluded.

The [runtime checker](../tools/owner-handoff/star_profile_linux.c) uses bounded
reads and publishes output only after every comparison passes. Matching this
selected profile is not authentication of the whole kernel or proof of device
ownership. Generated proprietary bytes stay in the private evidence archive.

## Build and validation scope

Four components and an ABI probe compile together under the prepared GCC 4.8.5
MG186 configuration with strict warnings. All 23 linked imports match actual
archived export target/name records. The portable core and profile checker have
identical executable bytes and symbolic relocations to their separately checked
objects. Six documented preparation differences from stock configuration remain.

The exact profile object passes 132 ARM model cases, including every sampled
read failure, changed symbols/fields/ranges, output preservation and stopping at
the first error. Kernel service bodies are modeled. Generator checks cover exact
archived output, changed inputs, output overwrite and input-alias refusal.

The actual worker adapter and portable core together pass 62 ARM model cases.
Those execute the checked pointer/stack geometry, inline task-reference changes,
shared deadline, callback sequencing and cleanup logic. Kernel RCU, locks,
reads, clock and scheduler services use explicit models. The maximum observed
312-byte stack covers the adapter/core instructions only, excluding those
modeled service bodies. No real scheduler, kernel task or Ethernet worker ran.

Failure routing after injected ownership/context drift is not recovery from
arbitrary kernel corruption. In particular, the model does not claim safe
cleanup after an impossible change of the running task's identity or silently
clear foreign RCU nesting.

The separate binder object passes 122 ARM cases. Its native per-CPU reference
instructions and the two-instruction archived raw-RTNL dispatch execute; profile
and worker component calls are modeled explicitly. That model covers acquisition,
identity checks, partial failures, reverse cleanup, retained ownership failures
and terminal release refusal. Its 120-byte observed binder stack excludes the
real component and kernel-service frames; it is not a total launch stack bound.
Eight additional harness checks verify the modeled worker's admission contract
and are not counted as ARM execution cases. Both final models received independent
review without a remaining concrete finding.

The first combined build stopped because a private callback name collided with
Linux's `next_task` macro. Renaming that callback fixed compilation without a
behavior change; the failed inputs and partial build remain separate from the
fresh successful build. Independent source review found no concrete defect.

The first binder harness also needed corrections to model `ktime_get`'s hidden
return pointer and to measure stack depth without counting thread-info metadata.
Subsequent review found that its synthetic platform-device address was below
the real worker adapter's accepted range. A fresh model archive corrected those
kernel-object fixtures, enforced the worker's admission contract and tightened
build/source/object pins. The earlier sealed result is preserved and superseded;
none of these harness corrections changed production code.

No component was loaded on the TV. The separate
[attended xHCI/audio-baseline checks](mg186-attended-checks-2026-11-30.md) did not
exercise this Ethernet code. Actual controller mappings, access/power conditions,
DMA completion or retained-buffer protection, and loader/recovery integration
remain necessary before this path can support an owner-kernel handoff.
The loader must also validate its CPU-offline sequencing with the retained locks;
the standalone binding model does not execute CPU hotplug.

The [sanitized evidence](evidence/mg186-star-linux-binding-2026-11-30.json)
identifies the source, builds, static reviews and separate instruction models.
All changes and generated compatibility data remain local.

## Subsequent complete diagnostic module

The [reversible Star diagnostic](../tools/owner-handoff/STAR-BINDING-DIAGNOSTIC.md)
now links all four components with an actual PM/deadline/receipt wrapper. Its
complete compiled module passes 49 ARM model cases without stubbing the profile
or worker component calls. Kernel services remain modeled. The wrapper only
prepares and immediately releases metadata; no device register is accessed.
Its offline coordinator distinguishes a clean diagnostic failure from unknown
ownership and never retries a timed-out load. No Star module has run on the TV.
