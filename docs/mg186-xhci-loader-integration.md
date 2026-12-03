# Preparing and halting xHCI in the generated loader

The guarded loader now has an explicit xHCI integration option. It prepares the
verified controller binding and clock before CPU offlining, then invokes the
[terminal backend](mg186-xhci-terminal-io.md) after watchdog commitment. The
normal generator output remains byte-identical. This option is an offline
integration milestone, not a complete recovery or launch package.

## Control flow and lifetime

The existing PM mutex is acquired once. After checked CPU0 affinity, the loader
prepares the binding, then the clock, then the IO backend while scheduling is
still allowed. Only successful preparation reaches `disable_nonboot_cpus()`.
The opt-in path also checks the exact stock addresses of the CPU/PM, affinity,
mutex and exceptional module-retention services before this preparation.

On an ordinary precommit failure, the loader releases a held xHCI binding before
unlocking PM. A failed final CPU witness first restores this invocation's saved
IRQ/FIQ masks and preemption increment. CPU affinity, partial offlining, the
hotplug gate and trace-map changes are not presented as a full rollback.

If cleanup unexpectedly leaves a reference or device lock, the loader pins its
own module and retains the image, staging and mappings. It returns module-init
success only to keep that code and state resident. This is **retained failure**,
not a successful handoff. It does not park before the watchdog is armed or
pretend cleanup completed. Normal unload is required and forced unload excluded
by the build profile.

After the checked masked entry arms the watchdog, the loader makes the binding
terminal, obtains the first sample of the frozen clock, checks deadline addition
for overflow, and calls the bounded xHCI backend. Retention, clock or backend
failure goes directly to the data-free terminal park. No postcommit branch
releases PM, restores masks or frees memory. Successful xHCI halt reaches the
existing jump boundary; other DMA and protected-memory requirements remain
unresolved prerequisites for a real launch.

## Generate the opt-in source

Generation does not contact the TV. It requires both an explicit time budget and
poll limit; supplying either without `--xhci-halt` is rejected. The policy range
is 1–100,000,000 ns and 1–1,000,000 polls. The separate local 16 ms post-write
allowance remains unchanged, and a smaller shared deadline or poll cap may end
the attempt earlier. No hard hardware-time guarantee follows.

The compiled validation fixture used 20 ms and 1,000,000 polls:

```sh
xhci_build_dir=$(mktemp -d)
python3 tools/owner-trial/generate_lowlog_loader.py \
  --source tools/owner-handoff/owner_handoff.c \
  --output "$xhci_build_dir/owner_handoff_lowlog_xhci.c" \
  --xhci-halt --xhci-budget-ns 20000000 --xhci-max-polls 1000000
```

The generated file is not a standalone module. Its composite build contains
`owner_handoff_lowlog_xhci`, `xhci_io_linux`, `xhci_halt`, `terminal_clock`,
`terminal_clock_linux`, `xhci_binding_linux`, `xhci_profile_linux` and
`xhci_static_mapping_linux` objects, plus their headers and `lowlog_layout.h`.
Generate the matching private profile include using the documented
[xHCI profile generator](mg186-xhci-binding.md#retained-stock-profile).
`OWNER_XHCI_PROFILE_DATA` must identify that include. The retained build uses
`-mlong-calls -Werror -Wframe-larger-than=1024` and the reviewed prepared kernel
configuration; generic desktop or unrelated vendor headers are not substitutes.
The proprietary stock inputs are not distributed in this repository.

## What was verified

The explicit mode produces the exact source compiled into the separate
`owner_handoff_xhci_trial.ko`. Forty-eight imports match the archived stock export
records. Executable section bytes and relocation targets of all seven linked
components match the separate backend build, tying its instruction-level results
to this composite artifact. This does not establish execution of every combined
path.

The actual generated loader fragments pass **70 cases in 35 groups**, with a
maximum of 526 modeled instructions. They are checked with modeled kernel and
component APIs, from the call to `park_secondaries()` through cleanup, raw park
or the jump boundary. The model seeds earlier image/allocation/profile admission;
it does not execute those earlier phases or the MMU/cache-changing jump. It
covers both initial FIQ states, preparation failures, partial-offline and masked
witness errors, exceptional retained failure, clock overflow and terminal halt
failure. Separate backend tests execute its actual register/clock instructions.

The [evidence record](evidence/mg186-xhci-loader-integration-2026-11-30.json)
separates source review, generation tests, composite build, executable parity
and actual loader-fragment models. No xHCI hardware halt, watchdog recovery,
whole-system DMA protection, owner speaker audio or independent boot was tested.
MUSB and other bus masters still need coverage before this becomes a complete
owner-kernel handoff.
