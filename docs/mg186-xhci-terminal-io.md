# Connecting xHCI halt to the stock register mapping

The owner now has a Linux IO backend joining the retained xHCI binding, frozen
terminal clock and bounded halt core. It compiles with those components against
the prepared MG186 kernel headers. This is offline development; no xHCI register
operation or halt has run on the TV.

## Preparation and terminal use

Preparation accepts the already-held binding and ready clock. It freezes the
actual task/thread, physical CPU0 identity, online-bitmap address, operational
register base and counter reader/rate. It checks actual PM/device mutex owner
fields as an additional witness; it acquires no lock, reference or mapping.
The caller still must have followed the real acquisition APIs and retain their
lifetimes. Matching metadata is not arbitrary-caller authentication.

After the integration caller has successfully completed CPU offlining, disabled
preemption once, masked IRQ/FIQ and armed the watchdog, it retains the binding
for terminal use. The backend then checks:

- Same task/thread on physical and logical CPU0, with only CPU0 online.
- ARM SVC mode, little-endian execution, IRQ/FIQ masks and preemption depth one.
- Unchanged retained binding, actual PM/device mutex ownership and frozen clock.
- The [reviewed device/HCD access predicates](mg186-xhci-access.md).

A CPU mask cannot prove that offlining completed. That history remains an
obligation of the real caller's control flow. The backend does not duplicate
CPU offlining or manufacture an ownership boolean.

Only operational COMMAND and STATUS are read. Only COMMAND can be written,
once, with run/interrupt/reset/save/restore actions cleared. Actual compiled
accesses use a 32-bit load followed by `DSB SY`, and `DSB ST` before the 32-bit
store. The existing core handles register consistency, one shared absolute
clock deadline, the local post-write 16 ms allowance and the poll cap. The MUSB
5 ms limit remains unchanged.

Guards surround each counter/register operation. The first backend error is
latched, so a later callback cannot resume access if metadata happens to recover.
A completed raw read is retained in the backend report even when its subsequent
guard rejects it. A failed post-write guard cannot imply the write had no effect.
There is no terminal lookup, locking, allocation, driver callback or cleanup.
Every admitted outcome retains resources; the caller must park on failure.

## Verification boundaries

The actual backend, halt and clock instructions run in an ARM model with
synthetic kernel metadata, CPU identity, counter samples and device registers.
The final suite passes **50 focused cases** (maximum 12,199 modeled instructions).
Tests cover refusal before IO, command/status ordering, timeout and readback
failures, changed guards after reads/writes, and restored metadata after an
error has already latched. Kernel memory-service models cannot touch MMIO or
write retained metadata. Stock division instructions execute from the pinned
archived Image. This does not execute the scheduler or CPU-offline operation.

The [evidence record](evidence/mg186-xhci-terminal-io-2026-11-30.json) records
final source/object identities, exact model results, import bindings and the
separate source/access reviews. An initial successful build before the error-
latching refinement remains separately archived; final evidence uses the later
immutable build.

The subsequent [opt-in generated loader](mg186-xhci-loader-integration.md) links
the components and passes 70 scoped actual ARM control-flow cases. Its default
output remains unchanged, and this is not a complete runnable recovery package. No owner
Image, firmware storage, TV setting or device state changed in this checkpoint.

Remaining work includes complete launch integration, the other USB controller paths,
other DMA producers, recovery and physical testing. A successful modeled xHCI
halt does not establish whole-system memory safety, reliable register access
on faulty hardware, owner audio or cold boot readiness.
