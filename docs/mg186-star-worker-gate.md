# Bounded observation of Ethernet resume workers

The portable [worker gate](../tools/owner-handoff/star_worker_gate.c) now
implements the completion policy identified by the
[Ethernet ownership review](mg186-ethernet-stop-access.md). It is a preterminal
coordinator with synthetic callback tests. The real Linux binding and task
operations are not implemented by this component. The subsequent
[Linux binding and worker adapter](mg186-star-linux-binding.md) now supply those
operations separately; controller access and DMA protection remain open.

## Behavior

An admitted request is consumed once. The core traverses the entire supplied
process list to its exact sentinel and retains every matching task before it
begins waiting. Truncation, unreadable state, unknown callback results, malformed
references and capacity overflow refuse completion. There is no shortcut using
the last saved worker pointer or its name.

Waiting begins only after leaving the scan's RCU section. The core observes
each retained task until its exit state is `0x10` or `0x20`; zero remains pending
and other values refuse. One absolute deadline and one exit-poll allowance cover
the whole operation. Backward time and expiry fail closed. All task references
are released outside RCU on every admitted outcome, including references returned
alongside errors. Success is checked against the deadline again after cleanup.
No worker is cancelled, stopped, signalled or woken.

Policy caps are 4,096 traversal steps including the final sentinel step, 16
retained matches and 4,096 total exit observations. Callers may lower them.
These are conservative software limits, not hardware-derived capacity facts.
A stalled callback cannot be interrupted by these time checks.

The [header contract](../tools/owner-handoff/star_worker_gate.h) requires the
future adapter to hold genuine PM and device ownership continuously, bind the
actual device/net-device lifetimes, and establish the worker publication fence.
The adapter must perform real RCU traversal, task trylocking, checked live stack
reads and reference operations. A boolean, report or old successful result is
not a substitute for those conditions.

Success means only the completely covered worker bodies have exited. It does
not establish successful hardware initialization, completed task teardown,
exclusion of other writers, controller access, DMA inactivity or reusable RAM.

## Verification

The [focused tests](../tools/owner-handoff/test_star_worker_gate.c) pass **68
cases / 2,482 checks** in both sanitizer and optimized host builds. The same
suite passes with the actual GCC 4.8.5 MG186 kernel object linked into a QEMU
Linux-user harness. That executes the core's compiled instructions with modeled
callbacks; it does not execute real kernel locks, tasks or hardware.

From the repository root, a reproducible host check is:

```sh
cc -std=gnu99 -Wall -Wextra -Werror -pedantic -O1 -g \
  -fsanitize=address,undefined tools/owner-handoff/star_worker_gate.c \
  tools/owner-handoff/test_star_worker_gate.c -o /tmp/star-worker-gate-sanitized
/tmp/star-worker-gate-sanitized
```

An optimized build replaces the sanitizer/debug flags with `-O2`. Exact kernel
compile/link commands, configuration differences, source hashes and model scope
are retained in the [evidence](evidence/mg186-star-worker-gate-2026-11-30.json).
The prepared kernel configuration still has six documented differences from
stock. Independent source review found no concrete defect at the recorded pins.

## Grounding the next Linux adapter

Additional archived instruction checks independently ground task-list offset
`0x298`, stack-pointer offset `0x04`, the 8 KiB stack span/alignment and the
kthread data word at `vfork_done - 20`. Checked bounds can establish that word's
memory span only when the task reference and lock are genuinely held; they do
not authenticate arbitrary pointers or establish worker identity.

The lock-order review supports borrowing the loader's PM ownership, taking the
actual device lock, completing the worker gate, then trying RTNL and revalidating
net-device state. Waiting before RTNL avoids unnecessarily blocking unknown PHY
hooks on that lock. Normal `rtnl_unlock()` can drain a global work list and wait
for references, so it must not be described as bounded cleanup. Any alternate
release would need its own exact service binding and must preserve unrelated
queued work. The subsequent Linux adapter implements the reviewed read-only
ordering and separately bound non-draining release without processing that work.

No loader or owner Image includes this core yet. The separately completed
[attended diagnostics](mg186-attended-checks-2026-11-30.md) did not run it.
