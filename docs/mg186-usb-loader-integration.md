# Joining the selected xHCI and MUSB paths in the loader

The generated loader has an explicit joined mode for the bound xHC and
registered MUSB slot 1. It prepares both resource bindings before CPU offlining,
then uses one terminal clock and shared deadline after watchdog commitment.
The existing default and xHCI-only generated outputs remain byte-identical.

**Current checkpoint:** source generation, independent source review, the
17-unit composite build and component executable parity have passed. The actual
joined loader fragments pass **146 cases / 73 groups**. The exact generator is
now in the public source tree, with all changes still local. No physical stop,
watchdog recovery or handoff was performed by this checkpoint.

This joins the [xHCI terminal backend](mg186-xhci-terminal-io.md) and
[MUSB capture/decoder/backend](mg186-musb-terminal-io.md). It does not establish
that omitted MUSB controllers or other bus masters are idle.

## Preparation and precommit cleanup

The loader acquires the existing stock PM mutex once and checks CPU0 affinity.
While scheduling is still allowed, preparation runs in this order:

1. Prepare the xHCI binding, retaining its device lock and primary/shared HCDs.
2. Prepare the MUSB Linux binding with fixed mask `2`, retaining the selected
   module, slot-1 device lock and HCD. A missing requested device is refusal.
3. Prepare one terminal clock.
4. Prepare the xHCI IO backend, then the MUSB IO backend, using that same clock.

Neither backend preparation reads the counter or controller registers, so both
receive the same fresh READY clock. Bindings, backend workspaces and reports
occupy static module storage. The larger MUSB snapshot and aggregate report are
not copied onto the kernel stack. Only successful preparation proceeds to the
existing preferred CPU-offlining path.

On a precommit error, cleanup attempts MUSB first and xHCI second while PM is
still held. It releases only HELD bindings; a failed preparation already unwinds
its partial acquisitions. Both cleanup results and residual owned handles are
checked independently, even if the first cleanup is unconfirmed. Historical
profile and mapping observations are not mistaken for owned references.

If either cleanup is unconfirmed, the loader takes one self-reference and keeps
its code, residual state, staging and mappings. It releases only its known PM
ownership and returns module-init success to preserve residency. This is
**retained failure**, not successful handoff. Unexpected positive precommit
statuses are normalized before assigning that explicit retained-failure result.
This exceptional fallback proves residency only: residual device locks may still
belong to the init task. It does not establish safe task-exit recovery or restored
device state. Normal HELD cleanup is infallible under the supported API contract;
the residual-state cases are explicitly out-of-contract fault injections.

A failed final CPU witness restores this invocation's saved IRQ/FIQ masks and
preemption increment before cleanup. Partial CPU offlining, affinity, hotplug
gate and trace-map changes are deliberately not presented as a full rollback.
Precommit operations can still block before the watchdog is armed.

The later [Star ordering audit](mg186-star-mapping.md#planned-placement-relative-to-cpu-offlining)
recommends acquiring new Ethernet device/RTNL ownership only after the successful
unmasked CPU0-only witness. It also records an inherited limitation: the exact
hotplug helper sends frozen-task notifier events without itself freezing ordinary
tasks, while this loader does not reproduce the stock freezer sequence. The
scoped loader models do not certify that assumption or every notifier dependency.
No Ethernet integration or existing USB ordering change follows from that audit.
The later [policy disposition](mg186-cpu-offline-policy.md) keeps the exact helper
without adding a freezer: selected handlers change deadline/cpuset policy but
do not establish a hard task-freezing requirement. Precommit returns retain
those scheduler effects along with changed CPU/hotplug state; controller cleanup
is not a normal-workload-preserving rollback.

## Terminal execution and the shared deadline

The existing successful masked guard arms the watchdog and retains PM ownership.
Both bindings then become terminal before the first counter or backend access.
A retention failure parks with all resources held; it never releases whichever
binding already transitioned.

One initial sample establishes the frozen clock epoch. Checked addition creates
one absolute deadline, passed unchanged to xHCI first and MUSB second. The clock
is not reset between them. xHCI keeps its separate 16 ms post-write bound, while
MUSB keeps its local maximum of 5 ms beginning before capture. Capture, decoding
and execution consume the remaining shared allowance; neither component receives
a new shared budget. Poll caps provide a finite work bound even when samples are
equal, but cannot interrupt a stalled register or counter instruction.

xHCI must return exact success. MUSB may return either `OWNER_MUSB_IO_OK` or
`OWNER_MUSB_IO_EMPTY`; the latter retains its observation-only report with
`sequence_ran=0`. It is not converted into an aggregate success or a complete
controller-stop claim. Every other terminal result, including an unexpected
positive status, parks without retry, cleanup, mask restoration or stock resume.

Accepted scoped outcomes reach the existing jump boundary. An unexpected
return from that jump reaches the existing data/stack-free park. The chosen
xHCI-first order is an explicit owner composition, not a proven factory
cross-controller stop order. References protect stock lifetimes before the
jump; they do not reserve memory against reuse by a new kernel.

## Generation interface and build dependencies

From the repository root, generation writes a new C source file. This command
performs no device access or deployment:

```sh
usb_build_dir=$(mktemp -d)
python3 tools/owner-trial/generate_lowlog_loader.py \
  --source tools/owner-handoff/owner_handoff.c \
  --output "$usb_build_dir/owner_handoff_lowlog_usb.c" \
  --usb-stop --usb-budget-ns 25000000 \
  --xhci-max-polls 1000000 --musb-max-polls 128
```

`--usb-stop` and `--xhci-halt` are mutually exclusive. Joined mode requires all
three policy values and rejects `--xhci-budget-ns`. The accepted ranges are
1–100,000,000 ns, 1–1,000,000 xHCI polls and 1–128 polls per selected MUSB queue.
The 25 ms fixture is an offline validation policy, not a measured hardware
requirement or sufficient recovery allowance. No option silently enables the
joined path, and the existing `arm=0` staging-only path gains no binding or
terminal operations.

The generated source is one of **17 translation units** in the composite:

| Group | Objects, without the `.o` suffix |
| --- | --- |
| Loader and shared clock | `owner_handoff_lowlog_usb`, `terminal_clock`, `terminal_clock_linux` |
| xHCI | `xhci_binding_linux`, `xhci_profile_linux`, `xhci_static_mapping_linux`, `xhci_io_linux`, `xhci_halt` |
| MUSB | `usb_binding_prepare`, `usb_binding_linux`, `usb_module_profile_linux`, `usb_static_mapping_linux`, `musb_io_linux`, `usb_controller_snapshot`, `usb_terminal_sequence`, `usb_qmu_stop`, `usb_dma_abort` |

Use the matching headers and `lowlog_layout.h`. Separate private profile
includes are selected by `OWNER_XHCI_PROFILE_DATA` and
`OWNER_USB_MODULE_PROFILE_DATA`; neither is interchangeable with the other.
The [xHCI profile](mg186-xhci-binding.md#retained-stock-profile) and
[MUSB module profile](mg186-usb-module-profile.md) require owner-supplied matching
stock inputs, which are not distributed here.

The retained build uses GCC 4.8 and the reviewed prepared ARM32 kernel headers,
with `-mlong-calls -Werror -Wframe-larger-than=1024`. Its six recorded
configuration differences remain explicit; this is not an exact stock-config
claim or a generic desktop build recipe.

## Completed offline checks

Ten focused source-generator test methods pass in both normal and optimized
Python. They check argument policy, old output identities, preparation and
cleanup order, one clock/deadline, and explicit EMPTY handling. Independent
source review found no concrete defect. The public default/xHCI/joined suites
together pass 22 tests in each Python mode and pin the joined output to the
compiled input. These source checks do not execute generated C.

The resulting `owner_handoff_usb_trial.ko` builds successfully. All **54 imports**
match archived stock export records. Every executable section byte and symbolic
relocation target of all **16 dependency components** matches the corresponding
standalone build. This binds the existing component instruction evidence to the
composite, without proving the new loader's combined runtime paths.

The actual joined loader fragments pass **146 cases / 73 groups**, with a
maximum of 563 instructions per case. Cases exercise preparation refusal,
reverse cleanup, one exceptional self-pin, positive-status normalization, both
terminal retains, one shared deadline across 32-bit carry and 64-bit overflow,
and exact MUSB OK/EMPTY dispatch. Independent review found no concrete defect.

This model starts at an already-admitted init fragment and stops before the
MMU/cache jump. Kernel and component APIs are modeled; their separate instruction
checks are bound through the executable parity above. CPU shutdown, actual
register effects, earlier allocation/profile admission and complete boot are
not executed. The final proof preserves the reviewed run without rerunning it.

The [evidence record](evidence/mg186-usb-loader-integration-2026-11-30.json)
identifies these artifacts and their scope. Complete physical
controller coverage, other DMA engines, ordinary bus drain, safe memory reuse,
physical recovery, owner boot and audio remain unresolved requirements.
