# Checked terminal entry for the generated low-memory loader

November 30, 2026. The low-memory loader generator now strengthens the transition
into the terminal CPU state needed by future peripheral-stop integration. The
pinned legacy loader and archived modules remain unchanged. Older generated
modules do not acquire these checks retroactively.

## Entry and failure ordering

The generated loader requires both the preferred `disable_nonboot_cpus` API
and the shared stock `pm_mutex`. The latter is resolved by its reviewed kernel
symbol; the exported mutex operations implement acquisition/release. A single
`mutex_trylock` refuses a competing power-management owner before changing CPU
affinity or offlining CPUs. Holding that mutex prevents ordinary suspend/resume
from undoing the shared hotplug gate during entry.

The loader checks the result of selecting CPU0, checks its current CPU, invokes
the preferred offlining API and requires an online mask containing exactly CPU0.
The older `cpu_down` loop fallback is absent from this generated path. After
preparing the existing trace mappings it disables preemption, saves/masks IRQs,
masks FIQ and repeats the CPU0-only witness. Only a passing final witness reaches
the existing watchdog preload/enable writes and ordering barrier.

On success the PM mutex remains held, preemption remains disabled and IRQ/FIQ
remain masked. No printk, sleeping, unlock or allocation cleanup is permitted
after that terminal commit. This is a stock CPU execution-exclusion contract,
not electrical CPU-power-off evidence or a peripheral DMA stop.

Precommit rejection releases this invocation's PM mutex and returns to ordinary
loader-owned allocation cleanup. Rejection after the masked witness restores
the saved IRQ/FIQ state and balances only this invocation's preemption increment.
It does not blindly enable offlined CPUs. CPU affinity, partial offlining,
hotplug-gate state and prepared idmap entries may already have changed; this is
not a complete rollback. The normal CPU-offline API can itself block before the
late watchdog exists. This checkpoint does not promise automatic recovery from
every precommit failure.

## Unexpected jump return

If `do_handoff_jump` returns normally to C, the generated path calls
`owner_lowlog_terminal_park`. Its ARM body only masks IRQ/FIQ and branches to
itself. It does not access the stack, a logger, watchdog registers or virtual
data. The caller no longer restores interrupts or frees staging on this path.
Avoiding a retained-log write here matters because the jump may have changed
the MMU/cache state.

This handler is not a claim about arbitrary misbehavior of the separately
declared `__noreturn owner_reset_finish` assembly tail. The compiler need not
route an impossible return from that symbol through the normal C return path.
The existing hardware-watchdog behavior and actual board mappings remain
separate physical requirements.

## Reproduce the offline checks

From the repository root:

```sh
python3 tools/owner-trial/test_generate_lowlog_loader.py
python3 -O tools/owner-trial/test_generate_lowlog_loader.py
python3 tools/owner-trial/test_lowlog_terminal_entry.py
```

The focused tests compile the actual injected C guard with explicit kernel
service models; the raw park instruction check is separate. These commands do
not load a module or contact a TV. The [evidence summary](evidence/mg186-terminal-entry-2026-11-30.json)
records the final host checks, actual generated-module build, ARM execution
models, source pins and archive identities.

The host suite passes eight groups in normal and optimized Python. Each mode
builds the actual injected C slices with sanitizers and with `-O2 -DNDEBUG`;
each C run passes 35 cases and 1,509 checks. The new GCC 4.8 module builds under
the separately prepared stock-compatible configuration, which retains six
explicit differences from the archived factory configuration.

The exact compiled module passes 34 terminal-guard scenarios, four resolver
fragment cases and eight raw-park CPSR cases under Unicorn. Kernel services,
CPU offlining, cache effects and the stage recorder are modeled. The guard's
inlined mapping preparation executes on constructed memory. The raw park is
eight bytes and performs no data accesses in those cases. The compiled init
success/failure branch ordering is inspected separately, rather than claimed
as a complete emulated boot.

The allocation checks were also rebased onto this exact module's changed
register ABI: 19 cases pass, including two accepted paths that each inspect
all 1,024 staging pages and 17 refusals. Those runs stop before the first copy.
These results establish the scoped software checks, not real CPU shutdown,
MMU/cache coherence, watchdog recovery or peripheral inactivity.

The generated module keeps the low-memory profile's existing allocation checks
and required watchdog/trace settings. It still performs no USB shutdown, obtains
no live controller ownership, and does not complete the protected-memory
inventory or launch/recovery workflow. The next integration must prebind
controller lifetimes/mappings, perform bounded hardware operations after this
terminal boundary, and retain resources on every postcommit failure.

## Subsequent xHCI integration

The [explicit xHCI generator option](mg186-xhci-loader-integration.md) now adds
prebound device/clock preparation and a bounded terminal halt. Seventy actual
ARM control-flow cases cover its new preparation, cleanup and park routing.
The default generator output and pinned legacy source remain unchanged. This
covers one controller path; complete DMA protection and physical recovery are
still separate requirements.
