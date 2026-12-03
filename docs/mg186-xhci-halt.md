# Bounded xHCI halt core

`xhci_halt.c` implements the raw halt sequence needed after lifetime preparation
and terminal CPU exclusion. It passes native and actual ARM kernel-object models.
It has no live register backend, has not halted the TV's controller and is not
linked into the loader. The separate reversible binding diagnostic performs no
halt operation.

## Register contract

Supplied IO offsets 0 and 4 represent COMMAND and STATUS relative to an externally
verified operational-register base. For admitted states, the core follows the
archived stock order: STATUS, COMMAND, one masked COMMAND write, then STATUS
polling for HC Halted. The IRQ-enable mask is `0x40c`; Run/Stop is bit 0.
The vendor documents completion of current and pipelined xHC transactions before
the halted acknowledgement. This covers that controller under its hardware
contract, not whole-system DMA or safe reclamation of arbitrary buffers.

The owner implementation adds refusals that avoid accidental state transitions:

- All-ones reads indicate removal or inaccessible hardware and cannot pass.
- Initial HC Halted with COMMAND Run set is inconsistent and causes no write.
- COMMAND reset, light-reset, save and restore bits (`0x382`) are refused before
  writing; STATUS not-ready/save/restore bits (`0xb00`) also refuse the operation.
- After a halted acknowledgement, a final COMMAND read must have Run, IRQ-enable
  and action bits clear. A final clock check must pass too.

Other command bits are preserved. There is no status acknowledgement write,
reset, resume, ring giveback/free or vendor software `STOPPED` update. A failed
write callback may already have affected hardware; all failures retain resources
and provide no retry or rollback path.

## Time and finite work

The caller supplies a nonzero absolute deadline in the same epoch as `now_ns`.
That deadline covers preparation, every IO operation and final validation.
A separate 16 ms allowance begins at the valid clock sample after the command
write returns. Earlier shared expiry wins. This preserves the existing MUSB
aggregate's 5 ms limit; integration must budget xHCI separately.

Every IO operation has clock checks before and after it. Backward/reset/wrap or
clock errors fail; equal samples are allowed. The local elapsed calculation uses
subtraction, avoiding an overflowing `start + allowance`. Polling is additionally
limited to a caller-selected count from 1 through 1,000,000. No stock delay helper
is called. Poll exhaustion is reported separately and can occur before 16 ms;
neither the count nor a synthetic clock proves a wall-time guarantee.

Callbacks must be bounded, nonblocking and safe without IRQs, FIQs or scheduling.
They must implement the reviewed register ordering and barriers. The core cannot
interrupt a stalled bus, trapped access or stuck callback. Actual PM/CPU exclusion,
runtime-PM/power/access conditions, retained device/HCD/ring/buffer lifetimes and
the recovery path remain the caller's obligations.

## State and evidence

Zero-initialize the request once. Invalid or spent calls preserve caller storage
and make no supplied callbacks; valid admission consumes the request before the
first callback. Reports retain attempted operations, valid observations, partial
write evidence and the last valid times. A post-operation clock failure takes
precedence over an IO failure while retaining its error information. Success is
only published after halted status, clear final command bits and the final time
sample all pass.

Sanitized and optimized native builds each pass **149 cases / 6,391 checks**.
The same tests linked to the actual GCC 4.8.5 kernel object pass under ARM
Linux-user QEMU. The native tests can be reproduced locally:

```sh
cc -std=c99 -Wall -Wextra -Werror -O2 -DNDEBUG \
  tools/owner-handoff/xhci_halt.c tools/owner-handoff/test_xhci_halt.c \
  -o /tmp/test-owner-xhci-halt
/tmp/test-owner-xhci-halt
```

The tests cover ordering and literal masks, every reached IO/clock failure
position, failed-write side effects, late acknowledgements/readback, transition
guards, timeout versus shared-deadline precedence, clock wrap/backward/frozen
cases, boundary admission and consumed-state behavior. IO and time are modeled;
no controller register is accessed. The prepared kernel's six configuration
differences remain explicit, and the test-only memory/libgcc services are not a
production register backend.
The [evidence summary](evidence/mg186-xhci-halt-2026-11-30.json) binds the source,
kernel object, test results and separate archived-semantics/source reviews.

Next integrate the real retained binding, terminal clock and register-access
backend while preserving resource retention on every terminal failure. Complete
controller/peripheral coverage and a supervised hardware result remain required
before claiming handoff or audio readiness.

## Subsequent IO backend

The [Linux terminal IO backend](mg186-xhci-terminal-io.md) now joins this unchanged
core with the retained mapping and clock. It passes 50 actual ARM model cases,
including native-context and software-access rejection before IO. This resolves
the backend implementation gap at the component level; actual loader control
flow, complete DMA coverage and physical halt remain separate.
