# A stock counter adapter for the terminal USB deadline

November 30, 2026. The [clock core](../tools/owner-handoff/terminal_clock.c)
converts an explicitly bound stock counter into the nanosecond callback used
by the [USB sequence executor](mg186-usb-terminal-sequence.md). The separate
[Linux resolver](../tools/owner-handoff/terminal_clock_linux.c) checks the
archived MG186 symbol addresses and function bytes before preparing that core.
Neither component is wired into the loader yet, and no counter was read on the TV.

## Bind instructions and rate, not a function name

In the exact archived stock Image, both `arch_counter_get_cntpct` and
`arch_counter_get_cntvct` consist of `isb; mrrc p15,0,r0,r1,c14; bx lr`.
Both therefore use the physical-counter encoding. The second function's name
does not establish a virtual-counter read. Their bodies contain no retry loop,
lock, scheduler call or timer-interrupt dependency.

The actual selected-reader slot can instead point to an MMIO implementation
that retries until two high-word observations match. The adapter excludes that
reader and all unknown selections. It also avoids `sched_clock()`, whose stock
implementation has a sequence-counter retry path that can wait on a parked writer.

`arch_timer_get_rate` loads a cached 32-bit rate. Initialization can prefer a DT
`clock-frequency` value over CNTFRQ. A source-family DTS says 24 MHz, but that
does not identify the exact stock DT or the current rate. The adapter therefore
uses the actual nonzero cached value and does not impose a hardcoded frequency
or an unjustified equality check against CNTFRQ.

The Linux resolver requires CPU0, resolves the two supported leaves, the actual
selected-reader slot and the cached-rate getter, then checks their archived
addresses and the 12/12/16 bytes of the three functions. Caller-held PM exclusion,
checked CPU0 affinity and retained kernel/code/data lifetime remain prerequisites.
The CPU observation does not itself establish affinity or ownership. Matching
these selected bytes does not authenticate the whole running kernel.

## Preparation and sampling have separate responsibilities

Preflight errors in the Linux resolver leave fresh state unchanged. Successful
preflight delegates to the clock core, which consumes fresh state before loading
the actual selector. An unsupported/null selection fails before calling the rate
getter; zero rate also fails. Successful preparation freezes the selected
function and its rate. It performs no counter read and permits no reprepare.

The first `now_ns` sample establishes an epoch. Later samples call only the frozen
stock function; they do not reread the selector or rate getter. Conversion is
exact integer floor division of `(ticks - epoch) * 1,000,000,000 / rate_hz`.
Backward motion, visible wrap/reset and multiplication overflow latch a failure
without replacing the output or last valid sample fields. Subsequent calls to
that failed state do not read the counter again. Equal ticks remain allowed.

The stock leaf returns a raw value, not a recoverable access-error code. This
adapter cannot catch a counter trap, interrupt a stalled read, establish actual
frequency accuracy or exclude secure/hypervisor changes. A complete hidden wrap
between samples cannot be detected from two values. No timer programming or
frequency change is performed. Physical counter access and continuity remain
requirements for a later device test.

## Division and offline checks

The kernel build uses `div_u64` and the existing ARM `__do_div64` helper. That
helper has a special calling convention: dividend in r0/r1, divisor in r4,
quotient in r2/r3 and remainder in r1. Replacing it with an ordinary C function
of the same name would produce an invalid test.

The prepared kernel's actual division object is reused in the ARM harness.
All 232 bytes covering its nonzero-divisor paths match the archived stock helper.
Those paths use bounded register arithmetic/branches and no scheduler or IRQ
progress. The zero-only tail calls `__div0`; the adapter rejects zero frequency
before conversion, and the harness aborts if that tail is unexpectedly reached.

From the repository root, the public host tests can be reproduced with:

```sh
clock_test_dir=$(mktemp -d)
clang -std=gnu99 -Wall -Wextra -Werror -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/terminal_clock.c \
  tools/owner-handoff/usb_terminal_sequence.c \
  tools/owner-handoff/usb_qmu_stop.c \
  tools/owner-handoff/usb_dma_abort.c \
  tools/owner-handoff/test_terminal_clock.c \
  -o "$clock_test_dir/sanitized"
"$clock_test_dir/sanitized"
clang -std=gnu99 -Wall -Wextra -Werror -O2 -DNDEBUG \
  tools/owner-handoff/terminal_clock.c \
  tools/owner-handoff/usb_terminal_sequence.c \
  tools/owner-handoff/usb_qmu_stop.c \
  tools/owner-handoff/usb_dma_abort.c \
  tools/owner-handoff/test_terminal_clock.c \
  -o "$clock_test_dir/optimized"
"$clock_test_dir/optimized"
```

Each host build passes **154 cases / 3,216 checks**. The same matrix passes under
QEMU with the actual GCC 4.8 clock object, real special-ABI division object and
unchanged aggregate/QMU/DMA kernel objects. Raw counter values, rate getters and
peripheral IO are modeled; no physical counter instruction runs in that harness.
The tests include frequency extremes, conversion boundaries, poisoned-state
behavior and real converter integration across two controller slots, including
transition/final deadline failures and retained partial-write evidence.

The Linux resolver and core preparation pass a separate **64-case** Unicorn
check using their actual compiled instructions. The archived cached-rate getter's
LDR/LDR/BX instructions execute against synthetic RAM; symbol lookup and memory
comparison are modeled. Missing/wrong symbols, altered function bytes, unsupported
selectors, zero rate, wrong CPU and spent state are exercised. Execution into
physical-counter leaves is forbidden in this model; their bytes are data only.
The prepared build configuration retains the six previously documented differences
from the factory configuration.
The [evidence summary](evidence/mg186-terminal-clock-2026-11-30.json) binds source,
objects, selected stock instructions and test scopes. Private archives and
proprietary inputs are separately held; hashes do not publish those artifacts.

The next integration must bind actual USB devices, controller mappings and
lifetimes, then acquire the terminal hardware operation plan. The clock and
sequence components do not complete peripheral drain, memory-reuse protection,
recovery or owner-kernel audio. All work remains local and offline.
