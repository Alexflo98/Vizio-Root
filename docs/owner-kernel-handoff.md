# Owner-kernel checkpoint — November 30, 2026

> **Active direction:** See [mg186-resume-here.md](mg186-resume-here.md). The
> APROC/PCM audio track below is **frozen/paused**; do not resume the
> unvalidated `3b81a34` retained-PCM-copy draft unless explicitly requested.
> Cold-boot persistence (`B1`/`B2`) is closed. Next work focuses on turning the
> proven Nov 28 warm-handoff flow into a single repeatable command and choosing
> the next interactive or packaging milestone.

**Paused at the owner's request to conserve usage.** Last validated checkpoint:
`4a9771e` (checked mailbox/PCM faults and completed metadata model validation).
Four retained-copy files are saved in this paused draft checkpoint:
`pcm_retained_io_linux.c/.h`, `tests/pcm_retained_io_platform.h`, and
`test_pcm_retained_io_linux.c` under `tools/owner-audio/`. The helper source review
passed; its test is a work-in-progress draft, with no completed host/native test
result recorded at this stop. Resume by checking those files and finishing their
validation, not by assuming the copy backend is ready.

The bounded completion-event trace also found a candidate exact producer tail
at APROC `0x1bde8` to `0x105bc`, with type 23 decimal, command 8, argument1 13
decimal and argument2 zero. Its relationship to bank publication still needs
verification; this is not yet an event-ordering proof. Preliminary extracts are
in `private/audio-completion-publication-2026-11-30/`. No TV operations occurred.

**Current playback work:** the [checked audio mailbox](mg186-checked-audio-mailbox.md)
now connects fallible command callbacks to PCM flow. Payload/trigger uncertainty
latches a fault, preserves pending samples and cannot advance or automatically
resend a bank. Host sanitizer/optimized and actual GCC kernel-object ARM runs
pass: 60 mailbox scenarios and 45 streaming plus 78 submission-failure scenarios.
Linked executable/constant bytes match the original objects after checked
relocations. Hardware callbacks remain modeled; no native device backend or
Image changed. Next connect ordered retained-memory copies and the real
completion protocol under justified ownership.

**Metadata checkpoint:** the [fixed audio metadata reader](mg186-audio-metadata-capture.md)
pins and profiles the stock module before copying four fixed BSS ranges twice.
It avoids factory getters and never follows captured pointers. Generator tests
pass; native compilation found an include-macro/enum collision, now corrected.
The strict GCC ARM build passes with 47 layout checks and 11 actual stock export
records. Its actual objects pass 47 ARM cases plus four focused alias checks. A separate
[diagnostic wrapper and receipt decoder](../tools/owner-audio/AUDIO-METADATA-DIAGNOSTIC.md)
now provide one-attempt orchestration and offline raw-data interpretation. Its
full module has compiled and passed package checks: 18 actual stock export
records, 60 ABI values, four parameter records, init/exit targets and unchanged
reader-component parity. Thirteen joined ARM cases execute the actual wrapper
and both components; kernel services and formatting remain modeled. Six decoder
groups pass in both Python modes, and all 13 emitted model receipts agree with
the decoder, including two rejected invalid-run receipts. Independent model
review found no remaining concrete defect. No current allocation result or
TV test follows from this work.

The [feeder-retirement trace](mg186-audio-feeder-retirement.md) establishes that
the global stop acknowledgment precedes final client callbacks. A positively
identified, pinned task's later absence under the XOS registry lock can establish
ordered retirement of that old worker's callback path. This is static evidence;
the binder/requester and genuine lifecycle/rearm fence remain unimplemented.
The stream semaphore alone is insufficient, and task retirement is not DSP drain.
The narrower initialized `AUD_Init` semaphore covers normal worker creation but
not FBM initialization or bypassing playback paths. User/control admissions,
parallel PM work, registered callbacks and separate producers still need an
implemented terminal coordinator boundary; no common factory gate was found.

**Latest implementation checkpoint:** a [separate fixed retained-memory API](mg186-retained-audio-memory.md)
now supplies the bookkeeping needed to preserve and map an explicitly bound stock
audio allocation. The DTB editor keeps its consumer disabled, adds fixed no-map
and reserve-map records, and rejects conflicting or truncating ranges. Native
setup freezes boot identity; claim/access/guarded release distinguish raw extent
from mapped page cover and cannot invoke cold staging. Default cold installation
and APIs remain unchanged. This is not a current allocation binding or feeder/
notification lease, and no TV operation or owner Image launch occurred.

Validation passes 13 DTB groups, 90 native host cases and 46 opt-in installer
cases, plus unchanged cold regressions. The strict configured GCC ARM object
build passes; ten cold functions, six exports, separate registrations and 18
ABI/schema values are checked. New ARM bodies have not run on hardware or in an
instruction model. The old Image's four fixed-reservation fragment cases remain
distinct from a full boot. Source reviews found no remaining concrete defect.

**Latest direct-audio evidence:** the [actual mixer reset and consumer trace](mg186-mixer-reset-and-first-bank.md)
confirms conditional bank order 1 → 2 → 0. Seven reset cases establish a
73,728-byte clear, overlapping nominal 18,432-byte PCM regions; old shared
notifications survive and no unique reset acknowledgment is published. Four
consumer cases execute the actual copies and report the copied bank. Independent
reviews found no concrete defect within the models. This does not supply warm
ownership, a PCM backend or an audible test. The subsequent static trace grounds
a worker-context disable/reset/status path and a smaller conditional no-reset
adoption boundary. Prefer the latter if exclusive complete feeder transactions,
valid no-overrun history, retired commands and fresh selected/completed/posted
cursor convergence can be established. Matching cursor values alone are not a
certificate. The smaller host-shadow alternative uses the factory's next-producer
and cached-completed fields, with at most two posts unacknowledged by that shadow,
ordered completions and complete feeder/lifecycle exclusion. It avoids private
DSP descriptor reads. A retained feeder/notification lease and binding the actual
stock allocation remain the next concrete gaps. Existing PCM flow does not retire
the update flag; the cold dynamic RAM helper rejects fixed inherited pools, while
the new retained API still requires independently established backing provenance.
The old model's audio candidate was outside captured System RAM; provenance
review grounds its static size but not a captured allocation base. The factory
FBM getter can initialize state and cannot serve as a read-only refresh.
Public reproduction scripts now pass the same 7 + 4 cases with unchanged model
semantics; 14 file/CLI guard groups pass in normal and optimized Python.
No TV access, production firmware change or owner Image build occurred.

**Audio-test priority correction:** the owner expected audible proof and has
clarified that the earlier nighttime quiet-only preference no longer applies.
There is still no launch-ready owner-audio image. Production-source inspection
finds no caller of `owner_aproc_boot_run` or `owner_pcm_flow_push` outside their
definitions and tests. The staging Image explicitly has no audio initializer
and retains diagnostic boot metadata that must never be deployed. Passing
handoff/observer tests must not be presented as imminent speaker playback.

Prioritize the missing audio integration directly. The new Ethernet inventory
decoder is deferred at design only: it would support the current RAM-reusing
handoff route but would not connect an audio stream. The focused cooperative
stock-kernel route review found no supported lease in the inspected factory
APIs: playback starts the vendor feeder, and stop returns with its semaphore
released. Continue retained host feeder/notification ownership and stock-memory binding
for a possible warm owner-kernel attachment. This is not an
implemented attach mode or permission to skip handoff memory protection.
Ordinary ALSA playback remains a separate factory speaker/routing baseline.
No alternative has a prepared live test yet, and no new TV access or sound has
occurred. See the [audio-test critical path](mg186-audio-test-critical-path.md).

Full owner startup still needs a justified processor transition, actual startup
and PCM IO backends, initial bank ownership, routing/gain/unmute and recovery
integration. Inherited-DSP attachment and a fully isolated owner-RAM boot arena
are also unimplemented alternatives, not flags that bypass these obligations.

**Latest attended result:** after the owner's home confirmation, the reversible
[xHCI binding diagnostic and read-only audio baseline](mg186-attended-checks-2026-11-30.md)
completed on the TV. xHCI preparation/release passed, normal unload and file
removal were confirmed, and boot/CPU/driver/log-tail comparisons were unchanged.
Three audio baseline samples agreed; both mute-pin states match the earlier
stock baseline. The stored meter count is not a new frequency measurement.
No owner handoff, controller halt, setting change or sound test occurred.

**Latest stop-request checkpoint:** the [portable Ethernet request core](mg186-star-stop-request.md)
now implements the seven grounded IO steps with one absolute deadline, raw
samples and attempted/successful write masks. Conservative START/RESUME and
all-ones refusals prevent the corresponding later write but preserve earlier
attempts. Both strict sanitizer and optimized host builds pass 119 scenarios /
11,758 checks; the actual GCC kernel object passes the same unchanged harness
under ARM emulation, with its complete text and two relocations checked.
Source/test review found no concrete defect. Success means REQUESTS_ISSUED only, never DMA drain or
safe RAM reuse. No MAC backend, loader integration or physical test was added.

The associated static review establishes no reliable initialization token:
`opened` can survive a failed resume, and factory first-MAC reads rely on platform
accessibility. Netdev/device references do not retain packet buffers against
completion/NAPI replacement. Continue actual access and terminal DMA-memory
coverage work; these requests cannot authorize a handoff on their own.

**Latest native observer checkpoint:** the [Linux external-observer backend](mg186-star-external-io.md)
now implements actual retained-context checks, owned mapping preparation and
the four ordered reads through the portable core. Its five-component ARM build
passes, with ten archived export target/name matches, 142 layout constants and
35 grounded comparisons. All four unchanged dependencies retain executable and
symbolic-relocation parity. Independent source review found no concrete defect;
the compiled read is followed immediately by DSB SY. The actual five-component
ARM model now passes 102 cases, including both original-mapper calls, native
guards, partial data, frozen clock readers and shared deadlines. The archived
division helper executes; kernel services, CPU observations and hardware are
modeled. The 808-byte maximum stack excludes modeled service frames.
No diagnostic, loader or owner Image changed, and no new TV test occurred.

**Previous portable observer checkpoint:** the [bounded external-prerequisite core](mg186-star-external-observer.md)
now implements the fixed four-read sequence with one absolute deadline, immediate
mismatch/refusal and complete partial evidence. Native sanitizer/optimized tests
and the exact GCC kernel object each pass 209 scenarios / 12,501 checks. The ARM
harness executes the original compiled body; its text/table and three relocations
match. These are synthetic callbacks, not live register or kernel-service calls.
No backend, loader, owner Image or physical-test result is supplied by this core.

Next continue justified MAC access and terminal DMA-memory coverage before
considering loader integration. Matching external bits remains distinct
from MAC readiness, successful initialization and DMA protection. Keep work
local/offline; no TV access or audio test occurred in this checkpoint.

**Previous control-resource checkpoint:** the [separate CKGEN/PDWNC wrapper](mg186-star-control-resources.md)
now validates the broader current OF resources around the unchanged Star mapper.
The real mapper runs before and after; original Star extents stay intact and
failure preserves output. The two-component ARM object passes 46 focused cases
with kernel services and retained input modeled. Eight actual stock imports
match. This is metadata only: no register read, live test or loader integration.

The [frozen-event policy review](mg186-cpu-offline-policy.md) keeps the exact
CPU-offline helper without adding global freezing. Selected configured handlers
change deadline/cpuset policy but establish no hard task-freezing precondition.
Precommit returns retain those effects along with changed CPU/hotplug state;
full runtime notifier inventory and normal-workload rollback are not proved.
This resolves the scoped decision without changing the existing loader.

The bounded external-prerequisite core above now implements the portable policy.
Continue its native integration and actual access/DMA/handoff requirements.
Four matching fields would not establish complete initialization or DMA drain.
No TV work is authorized by these models; keep this block offline/local and give
the owner a heads-up before any later physical test.

**Previous mapping checkpoint:** the [Star mapping observer](mg186-star-mapping.md)
now validates the retained net-device's five saved mapping words against the
probe's actual global OF lookup, exact resource extents and permanent-map
metadata. It compiles with its ABI probe; eight actual stock exports match. The exact
mapping object passes 110 ARM cases with kernel services and held input modeled.
It makes no controller-register accesses, changes no binding ownership and
publishes output only after final pointer/owner checks. It is not linked into
the sealed diagnostic or owner loader/Image and has not run on the TV.

The mapping review keeps Star's small clock resource distinct from the enclosing
permanent map. Proposed clock predicates beyond that resource need their own
runtime CKGEN contract. A separate static audit recommends acquiring eventual
Star ownership after successful CPU offlining while scheduling remains enabled;
it does not prove network drain or resolve all frozen-notifier assumptions.
No loader integration occurred. Continue local/offline access and DMA work;
give the owner a heads-up before any later TV work.

**Previous diagnostic checkpoint:** the [reversible Star Ethernet diagnostic](../tools/owner-handoff/STAR-BINDING-DIAGNOSTIC.md)
now packages the actual metadata binding and worker adapter as a stock-kernel
module. Its 29 archived exports and all four reused executable components match.
The complete five-component module passes 49 ARM model cases with kernel services
modeled; the transport coordinator passes 23 mocked test groups in normal and
optimized Python. This diagnostic checks preparation/release only, with one
250 ms observation deadline, confirmed cleanup and an exact per-attempt receipt.
It has not been loaded on the TV; no fresh live preflight/result exists. Following
the owner's latest check-in, this block remains entirely offline, with a heads-up
required before any further TV work. All changes remain local.

**Previous binding checkpoint:** the [real Ethernet metadata binding and worker adapter](mg186-star-linux-binding.md)
connect the portable gate to actual PM/device ownership, RCU/task references,
monotonic timing and retained net-device/RTNL lifetimes. Separate actual ARM
checks pass 132 profile cases, 62 worker/core cases and 122 binder cases, the last
with modeled profile/worker calls. The new diagnostic above now exercises those
components together in a model. Neither is integrated into the owner Image or
loader. Exact controller mapping/access, DMA protection and loader/recovery
integration, including CPU-offline lock ordering, remain open.

**Previous offline checkpoint:** the [Ethernet worker-completion core](mg186-star-worker-gate.md)
now implements complete capped traversal, retained matches, one deadline/poll
budget and cleanup outside RCU through callbacks. Native sanitizer/optimized
builds and the actual GCC kernel object each pass 68 cases / 2,482 checks.
The subsequent adapter above supplies real Linux device/task operations; no
hardware access or loader integration is supplied by this core. Additional instruction
evidence grounds the required task-list/stack geometry. RTNL cleanup requires
care: ordinary unlock can process unrelated work and wait.

**Latest loader checkpoint:** the [joined USB loader](mg186-usb-loader-integration.md)
now prepares both xHCI and MUSB slot1 under one PM owner, retains both before
terminal access and applies one clock/deadline. Its 17-component module builds;
54 stock exports and all 16 dependency executable bodies/relocations match.
Actual loader fragments pass 146 cases / 73 groups, with component/kernel APIs
modeled and execution stopped before the MMU/cache jump. The public generator
and 22 normal/optimized source tests preserve both prior output modes.
Exceptional self-pinning preserves residency only; it is not recovered device
state. No TV access or audio result occurred. All changes remain local.

**Previous component checkpoint:** the [MUSB terminal IO path](mg186-musb-terminal-io.md)
now captures the retained slot-1 controller, validates its ordinary DMA/QMU
mapping and internally derives the bounded operation plan. Capture, decoding
and execution share the local 5 ms limit and caller's absolute clock deadline.
The decoder passes 506 cases / 3,544 checks in sanitizer/optimized host builds
and with its actual GCC 4.8 kernel object. The joined actual ARM backend path
passes 49 focused model cases. Empty captures remain observation-only, failures
retain partial evidence and resources, and no driver callback or cleanup runs
after terminal admission. See the [evidence](evidence/mg186-musb-terminal-io-2026-11-30.json).
The subsequent joined loader above now integrates this component offline;
physical stop tests have not occurred.

**Previous loader checkpoint:** the [optional xHCI loader path](mg186-xhci-loader-integration.md)
now prepares the binding/clock/backend under the existing PM owner, before CPU
offlining, and invokes halt after watchdog commitment. Its actual compiled
loader fragments pass 70 modeled cases covering ordinary cleanup, retained
failure and terminal parking. The eight-component module builds; 48 exports
match stock, and all seven component executable sections/relocations match the
backend build. The public generator exposes this explicit opt-in while its
default output remains byte-identical. Earlier init admission and the MMU/cache
jump are outside this fragment model; it is not a successful emulated or live boot.

Next complete remaining controller/peripheral DMA coverage and launch/recovery
integration. Ethernet is the next scoped investigation; neither descriptor CPU
ownership nor a NIC power-ready flag is assumed to prove transaction drain. These scoped paths do not authorize overwriting RAM. Physical access/halt,
watchdog recovery and owner audio remain unproved. Stay offline and local under
the active goal; no TV operation occurred in this checkpoint.

The separate [Ethernet stop/access review](mg186-ethernet-stop-access.md) now
grounds that gap: factory STOP helpers set descriptor ownership in software,
and asynchronous resume needs its own completion/access gate. This is static
research only; its subsequent portable worker core is recorded above. The joined
USB loader remains the latest loader implementation checkpoint.

A focused Ethernet ABI probe now compiles two actual ARM objects: 47 grounded
layout comparisons match, 64 additional constants remain observations, and all
11 service imports match stock export records. No probe executed. This removes
some layout uncertainty; it does not implement the worker gate or authorize
hardware access. See the same Ethernet review for scope and archive identities.

**Previous backend checkpoint:** the [terminal xHCI IO backend](mg186-xhci-terminal-io.md)
now joins the retained binding, terminal clock and bounded halt core. All seven
components compile together; the actual backend/clock/halt instructions pass
50 focused ARM model cases, including guard failures after reads/writes and
error latching. Seventeen linked imports and actual load/store barriers are
verified. This remains offline: no xHCI register access, halt or owner audio has
run on the TV. The subsequent opt-in loader checkpoint above now validates its scoped
failure/control-flow paths. The owner Image remains unchanged.

The [access review](mg186-xhci-access.md) confirms runtime PM is disabled in this
exact stock build. Real PM/device ownership, device suspend state and both HCD
states remain required; the hardware-accessible flag alone is insufficient.
Stock resume ignores a clock-ready timeout, so no software predicate certifies
physical access. Preserve resources on every terminal outcome. Continue the remaining USB/other-DMA contracts after the scoped loader checks
above; keep all changes local. The separately authorized attended checks are
recorded at the top of this handoff.

**Current offline work:** the [built-in xHCI adapter](mg186-xhci-binding.md) now
compiles as three linked ARM components: retained stock profile, direct
device/primary-and-shared-HCD binding and permanent-map verification. The joined
code passes 191 modeled cases plus a positive baseline. Its private-layout assumptions are restricted
to the prefix independently confirmed in archived instructions; the available
vendor header's full structure differs. The reversible xHCI diagnostic has now
passed the attended check recorded above; physical halt remains untested.
The backend and scoped opt-in loader paths are checked offline. The diagnostic
keeps hardware halt and power operations out of it.

**Previously identified coverage gap:** a read-only [USB inventory](mg186-usb-controller-coverage.md)
confirms a separate bound `xhci-mtk` host with two root hubs. It is built into
stock Linux and was absent from a module-only inventory. Its adapter and scoped
terminal path now exist; the passing slot-1 MUSB diagnostic still does not
establish complete USB DMA protection. MUSB terminal capture/IO now passes
offline component and joined-loader checks; physical coverage remains open.

**Earlier live result:** the [PM-held USB binding diagnostic](mg186-usb-linux-binding.md)
passed for selected slot 1 (mask `2`), then released its references and locks.
The helper and temporary file were removed; boot/CPU/reference state and the
captured 80-line kernel-log tail were unchanged. This follows the separate
[driver/static-map profile PASS](mg186-usb-profile-diagnostic.md). PM-held
selected-slot preparation is now observed; loader integration, complete
physical-controller/DMA coverage and owner-kernel audio remain open. Continue
coverage and terminal integration offline; no DMA-stop or handoff test occurred.

The owner explicitly resumed the full autonomous goal after the two collector
checkpoints. Continue offline across checkpoints without asking for another
prompt. Keep new changes local under the resumed goal; do not publish them.
The [joined capture, module keeper and persistent read worker](mg186-mute-capture-lifetime.md)
are now implemented and checked offline. Package assembly now completes under
that same held session. The earlier metadata reader's 4 KiB limit was confirmed
in its source/binary and replaced with a bounded 8 KiB owner reader. The
[sealed-reader continuation](mg186-sealed-readers.md) now completes the public
RAM/register builds and retains independently verified immutable reader copies
through capture/preparation. The subsequent
[offline result verifier](mg186-mute-result-verification.md) interprets saved
digital outcomes and recovery observations without confusing successful
module loading with a successful assertion. The latest
[DMA review and bounded USB queue stop](mg186-handoff-dma-and-qmu.md) identifies
ordinary-RAM DMA beyond the FBM inventory and a candidate USB stop callback that
only logs. A separate bounded QMU core passes host/kernel-object models and
candidate instruction-trace comparisons. It has no live backend and is not
linked into the loader. Next establish ordinary USB DMA and controller ownership,
then the other peripheral stop/drain or retention contracts needed for complete
memory protection. Recovery acquisition/launch integration remains open. That
component checkpoint was offline; the later limited live diagnostic is recorded
below and does not open a handoff or audio-testing window.

The following [USB ownership audit](evidence/mg186-usb-dma-ownership-2026-11-30.json)
binds normal disconnect/flush/dequeue routing and supports the ordinary channel
release's synchronous-abort software contract. A logging-only final stop does
not prove normal removal leaves DMA active. This supplied the basis for the
ordinary release implementation below, preserving its actual 32-bit register
accesses. QMU callback ordering, PM/submission/IRQ exclusion and whole-transition
integration remain separate. The new
[recovery-status collector](mg186-mute-result-verification.md#subsequent-recovery-status-acquisition-component)
passes 20 groups per Python mode and captures only five status observations.
Its boot bracketing excludes separately acquired RAM/USB logs; a joined recovery
capture and actual launch binding are still required. All changes remain local.

The subsequent [ordinary DMA abort core](mg186-handoff-dma-and-qmu.md#ordinary-dma-abort-implementation)
now implements that register sequence with retained resources, a consumed
request and bounded clock checks. Host builds and the exact GCC 4.8 kernel
object each pass 2,168 modeled cases. It has no live backend; it does not mark
vendor channels free or give back buffers. Next integrate controller admission,
PM/IRQ/callback exclusion and queue/channel ownership before any device use.
The earlier release-implementation next step is now complete at this component
level; whole-handoff memory protection and physical proof remain open.

The [controller-wide review](mg186-usb-controller-ownership.md) now rules out
direct platform unbind and a simple endpoint-lock/admission-flag wrapper. The
candidate configures endpoints before the core admission check; two driver
timers and PM can reconfigure the controller, and platform removal frees QMU
rings before core teardown. Next implement terminal controller operations after
the existing whole-CPU stop, IRQ/FIQ mask and watchdog arm, using prebound lifetime/
MMIO mappings and terminal hardware observations. Do not take locks, sleep,
give back buffers or resume stock after attempted writes. The current
late-armed watchdog cannot simply be moved before a sleeping teardown: compiled
factory feeders keep reloading counters while stock scheduling continues.
Eight selected watchdog functions now have a public static identity checker.
No live backend, teardown, timer cancellation or early watchdog guard is added.
The snapshot decoder remains a possible validation component, not a substitute
for exclusion. Early feeder suspension is needed only if a sleeping teardown
is pursued; it is not a prerequisite for this selected terminal route.
The subsequent [checked terminal entry](mg186-terminal-entry.md) now implements
those prerequisites in the generated low-memory loader: required PM mutex and
preferred CPU-offline API, checked CPU0 affinity, repeated CPU0-only witnesses,
preemption/IRQ/FIQ exclusion and late watchdog arming. An ordinary jump return
enters a data-free ARM park instead of freeing memory or resuming stock. The
legacy source and older generated modules remain unchanged. Precommit rejection
is not a full rollback: CPU affinity, partial offlining, the hotplug gate and
prepared mappings can remain changed; CPU offlining can block before arming.
The new module is built and checked offline only. Next compose the bounded USB
primitives under one shared transition budget, with prebound mappings/lifetimes
and terminal hardware observations. Other DMA producers and the physical
watchdog/mute/launch requirements remain unresolved.

The [aggregate USB executor](mg186-usb-terminal-sequence.md) now composes the
unchanged bounded QMU/DMA primitives under one shared deadline. It validates
supplied plan conflicts, consumes once, retains exact partial child reports and
stops at the first failure. Host sanitizer/optimized builds and the actual
GCC 4.8 aggregate plus prior child objects each pass 201 cases / 10,252 checks.
This is not hardware plan discovery or whole-controller shutdown. Next bind a
clock that remains usable with scheduling/IRQs unavailable, then terminal
hardware observations and controller identity/mappings/lifetimes. Do not use
`ktime`/`sched_clock` merely by name without checking parked-writer dependencies.
The generated loader does not call the USB executor yet; the owner Image is
unchanged; that aggregate checkpoint involved no TV access.

The [terminal clock adapter](mg186-terminal-clock.md) now adds an exact stock
resolver and a frozen raw-reader/rate binding. Both named stock counter leaves
actually use the physical-counter opcode; the adapter excludes the retrying
MMIO reader and `sched_clock`. It uses the cached nonzero rate, checked tick
conversion and the actual kernel division helper. Host and compiled ARM models
pass 154 cases / 3,216 checks; compiled resolver/preparation models pass 64 cases
without executing physical-counter instructions. Runtime counter access, rate
accuracy and continuity remain unproved. Next bind actual USB devices, driver/
module lifetimes and MMIO mappings, then build the hardware operation plan.
The clock and USB sequence are still not called by the generated loader.


The [USB preparation coordinator](mg186-usb-binding.md) now implements consumed
acquisition, reverse preterminal cleanup and permanent terminal retention with
explicit resource-transfer callbacks. Host sanitizer/optimized builds and the
actual GCC 4.8 kernel object each pass 150 cases / 9,740 checks. The accompanying
candidate review corrects two assumptions: slot 2 is skipped by registration,
and the HCD resource-start field contains a virtual address. A bounded retained
module profile is specified. At that portable-component checkpoint, Linux acquisition/profile callbacks and
PM-held loader integration were unimplemented; no TV resource was acquired
and no hardware operation occurred. This completes the portable
lifetime component, not device binding or complete controller coverage. Next
implement the retained module/profile adapter, then actual held device/mapping
acquisition and terminal hardware-plan observation. All new work remains local.


The [retained USB module checker](mg186-usb-module-profile.md) now implements
real Linux pin/profile entry points: completed-init module retention, bounded
section/note reads, exact symbol binding, selected relocated code and platform
fields, with output published only after full success. The public generator
passes 14 cases / 65 checks; the actual GCC 4.8 adapter passes 2,241 modeled ARM
cases, including individual corruption of all 1,852 selected bytes. Kernel
services remain modeled and no TV state was inspected. A mapping review also
corrects the assumption that ioremap always allocates an independent alias:
the archived static IO mapping covers the MAC aperture and can be reused.
That offline component led to the static-mapping checker and the live
read-only diagnostic described below. Actual device locks/HCD references,
kernel OF conversion and PM-held loader integration remain separate. Complete
peripheral/DMA coverage, physical mute/watchdog results and speaker playback
remain open; the profile checker alone does not establish launch readiness.


The [read-only USB diagnostic](mg186-usb-profile-diagnostic.md) subsequently
**passed on the tested TV**. The exact package previously passed 169 linked-module
model cases (138 mapping, 31 wrapper); its separate live receipt now confirms
the selected retained driver profile and permanent-static mapping metadata.
The target reference was released before receipt publication. The diagnostic
and temporary upload were removed; boot identity, CPUs `0-3`, stock-module live
state/reference count and the captured kernel-log tail were unchanged. No USB
register operation, reboot, owner-kernel launch or audio occurred.

A read-only follow-up found only platform slot **1**, with slots 0 and 2 absent,
and confirmed that current device-tree `reg` index 1 matches the expected MAC
aperture. The subsequent [PM-held binding diagnostic](mg186-usb-linux-binding.md)
then **passed on the TV** using expected mask **`2` (`1 << 1`)**. This separate
run exercised actual PM ownership, selected-device/HCD references and locks,
controller backlinks, kernel OF conversion and static-mapping checks, followed
by reverse cleanup. Its receipt reported successful preparation and release,
`cleanup=confirmed pm=released self_pin=none`, with no binding retained.

The binding diagnostic and temporary upload were removed. Boot identity, CPUs
`0-3`, stock USB live state/reference count and the captured 80-line kernel-log
tail were unchanged. It performed no register operation, DMA stop, audio, wake,
reboot, flash write or handoff. This establishes reversible PM-held preparation
for selected slot 1, not loader integration or complete physical-controller
coverage. Missing platform slots still do not prove omitted hardware idle.
Next continue physical-controller/peripheral-DMA coverage and terminal
integration offline. Handoff/mute/watchdog validation and owner-kernel speaker
playback remain unproved. All changes remain local.

The earlier audio-testing window ended with verified standby and all four
temporary helpers removed. The subsequently authorized profile and PM-held binding diagnostics
above also completed cleanup. Continue coverage and terminal integration offline;
those snapshots are not authorization for a disruptive handoff or audio test.
Give a short cue in a new owner testing window before any visible test, and keep
any eventual audio test very quiet.
The current kernel includes a **one-shot Linux mute diagnostic adapter**,
verified offline and retained in the new 23-component kernel. The mute build's
mutex, BIM spinlock, IRQ masking and MMIO instructions passed modeled execution.
A separate read-only stock snapshot confirmed both target pins are already
GPIO outputs. No owner-kernel mute write, electrical/acoustic mute, physical
PLL startup backend or owner-kernel speaker playback is established.

The preceding continuation was an **offline APROC protocol investigation**, with
the kernel and mute diagnostic unchanged. New evidence executes CPU-map setup,
worker close/ack ordering, the existing target-memory read proxy and all four
host IRQ channels. It identifies a concrete read route but demonstrates that
the factory's timed wrapper does not establish a fresh response. Selected
complete worker-close acknowledgements still permit modeled port rearming.
See the [protocol findings](mg186-aproc-stop-protocol.md). No TV connection,
new RAM handoff, sound or setting change occurred in this continuation.

The preceding offline continuation implements the
[owner read callback](mg186-owner-read-protocol.md): a pinned 64-byte replacement
returns one data word and commits a unique request ID last, preserving all
three actual mailbox-helper calls. Normal boot preparation remains unchanged. Its
ownership and lane-stop evidence identifies the two cooperating producer
gates and a concrete IRQ-driven false-completion/rearm race on lane 3.

The preceding [host-reader and lane-core checkpoint](mg186-owner-read-host-and-stop.md)
adds the matching bounded host transaction and a separate APROC lane-request
core. The reader distinguishes reply completion from retirement, consumes
cookies before possible writes and poisons uncertain sessions. It is linked
into the 23-component Image. The lane core covers three banks and six lanes
per bank. It has no physical read/stop backend.

The preceding [terminal-resident checkpoint](mg186-terminal-resident.md) adds an
APROC entry with its own stack, IRQ/FIQ checks, bounded lane operation, terminal
mailbox publication and permanent park. The exact 128 KiB extension passes
30 actual-ARM modeled cases; its strict compound packager binds both pieces.
The old host reader deliberately rejects the changed base. Combined host
transactions, physical visibility and initial installation remain open;
the later checkpoint below implements separate byte staging. The new command
cannot establish quiescence for its own first
installation into running factory firmware.

A fresh mute-only diagnostic build passed 156 compiled modeled cases, but the
physical preparation stopped before handoff: all 32 high-memory logger
allocations were outside the supported range. The helper released them and
unloaded. No mute write, PLL/APROC write, audio, reclaim or reboot occurred.
The final DT and bound decompressor were not built; this trial is not
launch-ready. Preserve `private/audio-mute-trial-2026-11-29/` and its independent
review. The subsequent [logger allocation profile](mg186-ram-log-allocation.md)
implements a bounded stock DMA allocation in `[0x10000000,0x1f000000)` and
checks every page before filling it. It retains one 64 KiB block, frees rejects
and all failed attempts, and requires fresh captured identities/readbacks.
The new window fits the different stock and owner direct maps; kernel-entry
and logger checks support it offline. It is not physical retention proof or a
launch-ready trial. Existing archived runners remain unchanged. A later trial
must bind a fresh candidate, DT, decompressor, USB/run and recovery checks.

The current [offline package workflow](mg186-mute-package-workflow.md) connects
those artifacts and captures in a strictly nonlaunching assembler. Its new
22-component diagnostic build disables ATAG compatibility: actual old ARM code
could replace the appended DT from tags at zero/0x100 even with r2=0. The new
head ignores those locations in two modeled cases. The exact LZO decoder
reproduces the new Image, and its mute replay passes 156 cases.

The generated `owner_handoff_lowlog` module independently validates its own
actual 4 MiB allocation before the first copy; a freed arm=0 allocation cannot
approve a later arm=1 allocation. Nineteen actual ARM guard cases pass. The
assembler derives display exclusions, reserves all supplied supplemental spans,
rechecks the serialized DT and leaves launch readiness/inventory completeness
false. Its actual-binary package uses synthetic captures and must never be
deployed. Thirty public assembly/CLI groups pass normal and optimized Python.
The generic stock DT was rejected for conflicting USB-power arguments; a
future live package requires the independently bound correct board template.
At that checkpoint, no complete fresh capture collector or launcher existed.
The later held-capture/preparation and sealed-reader components below implement
collection; launch/recovery orchestration remains open. No TV access occurred.

The latest [initial audio-staging checkpoint](mg186-initial-audio-staging.md)
adds the pinned prepared compound-image transfer and a selected legacy-DSP
control-hold helper. Both are linked into the broader 23-component owner kernel.
Host tests cover 39 synthetic and three exact-artifact terminal cases, 27 stock
transfer regressions, and 653 register cases. Thirteen actual compiled ARM cases
check the new transfer/hash and legacy-control paths with explicit service and
hardware models. Nineteen factory ARM cases clarify initial ordering and show
why control bits alone cannot establish fresh reset or drain. The saved runs
completed before the usage limit; evidence closure and publication followed on
November 30 without another TV test. See the linked checkpoint for exact counts,
models, unchanged-object review and remaining first-installation work.

The subsequent [RAM logger collector](../tools/owner-trial/README.md#collect-an-existing-ram-logger-allocation)
implements eight read commands with full cached/uncached buffer checks, reader
hashes and bracketing boot/allocation snapshots. Eighteen groups pass in normal
and optimized Python, using a synthetic transport plus real local subprocess
deadline/output tests. It has not connected to the TV. Its subrecord is not a
complete capture or allocation lease. The following block implements the
matching memory/display/USB collection component; continuous ownership and
launch/recovery orchestration still need integration. Preserve the collector's
explicit expected identities and no-retry/failure behavior. Local evidence is
`private/audio-ram-log-collector-2026-11-30/`.

The latest [TV context collector](../tools/owner-trial/README.md#collect-display-memory-and-usb-context)
derives current driver section addresses and compares 12 relocated factory
getters before using their metadata layout. It collects complete memory/OSD
snapshots and verifies the selected mounted USB partition, ancestry and marker
before and after. All 38 commands are reads under the separately reviewed reader
contracts. Twenty groups pass in normal and optimized Python, including active
display and section-boundary fixtures, command failures and assembler/CLI
integration. An independent offline comparison matches 12 actual factory getter
bodies at two supplied layouts (24 comparisons; 796 bytes per layout), without
ARM execution or TV access. Evidence is in
`private/audio-tv-context-collector-2026-11-30/`.
The subsequent local [capture/lifetime checkpoint](mg186-mute-capture-lifetime.md)
joins both collectors with explicit run/tag/boot/USB bindings, four allocation
snapshots and one 60-second budget. Fourteen groups pass in normal/optimized
Python. The separate keeper has 23 host-model cases in each build mode; its new
ARM module passes all 16 actual stock export checks, full module/file/fops
layout comparison and independent stock misc-field instruction review. It has
never been loaded on the TV. See the linked document for exact archive pins and
the prepared configuration differences. The persistent worker now retains its
ordinary FD across commands and post-capture heartbeats. Seventeen real local
process groups pass in both C build modes; eleven host-adapter groups pass in
normal/optimized Python. Static ARM builds complete, and six Linux-user QEMU
rehearsal groups pass. Production device acquisition has not run. Complete
memory inventory and fresh launch/recovery preparation remain open. Evidence:
`private/audio-held-reader-2026-11-30/` and the
[combined summary](evidence/mg186-capture-lifetime-2026-11-30.json).

The subsequent [held-preparation/metadata summary](evidence/mg186-held-preparation-2026-11-30.json)
binds 17 normal/optimized integration groups for package preparation and 66
metadata syscall-model cases each on sanitized host, optimized host and ARM.
`prepare_held.py` keeps the same reader open on success and invalidates it on
failure. The metadata reader now accepts the full 5,760-byte table in one read;
its static production binary has never executed. Preserve the two new frozen
archives `private/audio-held-preparation-2026-11-30/` and
`private/audio-metadata-reader-2026-11-30/`. Remaining historical reader sources:
`private/handoff-2026-11-28/read-ram{,-uncached}.c` and
`private/display-2026-11-28/read-registers.c`. Do not execute their old trial
scripts: those scripts connect to the TV. Original reader binaries and trial
archives must remain unchanged. Rebuild and check public owner sources rather
than inferring full provenance from nearby source files.

The newest offline block supplies strict RAM/register readers with 144 syscall
model cases in each host mode and ARM, plus sealed-copy support corroborated
against archived stock instructions. Linux component and worker suites pass;
ARM checks inspect the actual four binaries without running their device paths.
Capture/adapter/preparation now pass 17/16/19 groups per Python mode. Preserve
the three frozen archives and exact pins in the
[sealed-reader evidence](evidence/mg186-sealed-readers-2026-11-30.json).
Original source paths remain mutable; worker/BusyBox bootstrap, inventory,
recovery and physical runtime checks remain separate premises. No new keeper
module ABI or owner-kernel build was needed. See the new walkthrough for the
required sealed handshake and digest-scope interpretation.

The following result-verification block adds a pure RAM/USB parser and pinned
package/recovery consumer. They pass 32 and 21 groups respectively in normal
and optimized Python 3.9.6. Successful module load cannot promote a failed
assertion to passing digital checks. Matching recovery observations do not
prove watchdog causality. A format-only check against older clock text/USB
records found and covered the vendor ANSI-reset format; it is not new mute
evidence. Preserve `private/audio-mute-result-2026-11-30/` and the
[source-bound summary](evidence/mg186-mute-result-2026-11-30.json). No kernel or
module was changed. Acquisition of fresh recovery records, complete protected
inventory and actual staging/launch integration remain open.

The latest physical milestone remains the bounded clock diagnostic: 53 polls,
raw APLL1 count 12,583, bit 31 set again at completion, release refused with
ownership retained, and automatic stock recovery in 93.829 seconds. Matching
RAM/USB logs establish that sequence, not validated clock readiness.

The November 28 checkpoint is preserved at commit `a3d2813`. On November 29 the
owner requested that subsequent findings and handoffs be documented on GitHub
as a tutorial. This authorizes publication of reviewed source, tests and
sanitized documentation; retain proprietary artifacts and device secrets
locally. The [tutorial](owner-firmware-tutorial.md) is the reader entry point;
[chronological findings](mg186-owner-audio-progress.md) and the
[latest context evidence summary](evidence/mg186-tv-context-collector-2026-11-30.json)
provide detail. Repository visibility remains private unless separately changed;
sharing its link requires repository access.
The earlier November 30 request for one block at a time was subsequently
superseded by the explicit request to resume the autonomous goal and continue
until a genuine blocker. The owner also asked for an accurate percentage;
review established that the earlier 36% was not calculated from a fixed
acceptance checklist, so that estimate was withdrawn. Preserve historical entries
as history, but do not repeat 36% as the current status or substitute a new
unsupported number. Report completed milestones, their verification level,
remaining work and the next stopping point. Independent startup and speaker
playback remain unproved; no reliable remaining-effort percentage is available.

## Established state

- The owner kernel reached PID 1, wrote USB boot logs and drew three 1080p
  framebuffer surfaces. The owner physically confirmed color bars and
  `OWNER KERNEL` text. Display currently inherits stock hardware setup;
  independent cold initialization remains open.
- The zero-base kernel reserves the low 16 MiB and keeps physical entry at
  `0x01008000`. Kernel-image SHA-256:
  `f558d39aa9f77fea8c0022f63353b91bf362539faeb774a93d37f0c6815c6c27`.
  Local successful archive: `private/driver-compat-2026-11-28/trial3-success/`.
- Six missing kernel interfaces were implemented and exercised. Full
  `dtv_driver` loading still lacks `boolEmmcResumeFinished`, `msdc_partread`
  and `msdc_partwrite`; MMC is disabled. Full factory TV-driver loading on the
  owner kernel is unverified.
- The original signed ALSA module registered on stock and unloaded cleanly;
  no PCM stream was opened. The transformed owner module passed offline
  relocation/ABI checks. **Owner-kernel speaker playback is not established.**
- PCM packing, bounded mailbox submission and integrated producer flow have
  host/ARM tests and actual compiled ARM comparisons recorded in the
  [audio progress document](mg186-owner-audio-progress.md).
- Controls passed 185 host sanitizer and ARM32 QEMU cases, plus owner-kernel
  compilation. Factory-versus-owner ARM comparisons now also pass: 10 gain,
  36 descriptor, four disable and 72 boot-notification cases, plus confirmation
  of the factory mix-volume no-op.
- New container/image components select and prepare the existing archived
  578,048-byte DSP payload. The result matches the factory ARM loader byte for
  byte. Host/ARM tests passed 404 image and 524 container cases. The combined
  kernel-built path also selected and prepared the real payload in emulation.
- Memory planning and integrated image staging are now implemented offline.
  The planner passed 48,161 host/ARM checks and matched the factory's seven map
  entries across 48 modeled mappings. Staging passed 10 host/ARM cases plus
  the complete archived payload. The combined kernel-built path preserved
  every byte outside the image and rejected eight invalid preflight cases
  without arena/result writes. No actual DSP reservation is established yet.
- Bounded boot orchestration is implemented through explicit backend callbacks.
  It passed 2,148 host/ARM scenarios and 93 kernel-built ARM-emulation cases,
  including real image staging. A preparation error prevents arm/start; events
  tagged for another attempt are rejected. The backend must still establish
  actual IRQ freshness. Failure cleanup attempts mute, hold
  and IRQ disarm independently and reports each failure. The actual hardware
  backend is still absent; no DSP boot or speaker output is claimed.
- Full primary-layout CPU preparation now includes the image and all 3,040
  shared words, with the eight startup values checked against factory ARM code.
  The archived FBM pool is **0x1047c00 bytes**, requiring a page-rounded
  reservation of at least **0x1048000**. The earlier 16 MiB staging window was
  only a partial fixture and is rejected by this newer preparation API.
- Register primitives for hold/release, DRAM agent/bank/image binding and IRQ0
  capture are implemented with explicit IO callbacks. Host/ARM tests and
  factory instruction comparisons pass. They do not establish physical mute,
  DMA quiescence, IRQ registration or cache coherence by themselves.
- The board mute primitive is implemented and tested offline. It drives
  GPIO205 low and GPIO211 high, verifies routing/direction/latch/input, attempts
  both pins independently and has no unmute operation. All 169 host/ARM cases
  pass, along with factory/compiled-kernel comparisons and boot fault gating.
  Its dedicated Linux diagnostic now supplies cooperative mapping/ownership,
  exact profile admission, shared BIM exclusion and bounded callbacks. It is
  not a production guard: target-pin/alias authority and electrical/acoustic
  verification remain open. No TV GPIO has been driven by this implementation.
- Bounded event capture now has provisional release state, sticky capture/
  overflow faults, strictly increasing epochs and a fixed eight-entry queue.
  Host/ARM and exact kernel-built tests pass. Combined tests execute actual
  mute, full image/shared preparation, IRQ snapshot/ack, release and boot code;
  MMIO, interrupt delivery and resource ownership are still simulated.
- The Linux IRQ0 adapter is implemented and compiled against the owner kernel.
  It supplies real mutex/spinlock calls, exclusive registration, early-delivery
  handling, balanced disable/enable and synchronized teardown. 182 host/ARM
  cases pass, including ThreadSanitizer and controlled concurrent shutdown.
  Exact kernel-built tests also include full preparation and the actual handler.
  It has no automatic initializer. The source/aggregate drain is now supplied by
  a separate component, but a physical producer/DMA quiescence guard remains
  mandatory and absent. It is not ready for a live DSP release.
- Kernel-side hardware masking, GIC pending cleanup and Linux replay
  cancellation are now implemented as explicit additions to the pinned 3.18
  sources. 4,280 host/ARM model cases and 88 kernel-built ARM cases pass.
  The trace exposed lazy `irq_disable`: the adapter's `mask_held` records a
  logical disable, not proof of hardware masking. `owner_irq_drain` explicitly
  calls genirq `mask_irq` before its hardware callback. It never clears active
  interrupts or waits for a running resend tasklet.
- Source/aggregate drain is implemented in `aproc_drain_linux`, with a required
  real quiescence guard, ordered source ack, common BIM locking and status
  rechecks. 67 host/ARM cases and 32 compiled integration cases pass. The
  integration executes the IRQ adapter, new kernel helpers, actual disable/
  synchronize paths, capture and release. MMIO/guard/delivery remain modeled.
- The first complete offline `vmlinux`/`Image` linked 15 audio sources (45 global
  audio functions) and both exported IRQ helpers. The same 32 integration
  cases pass executing directly from the linked Image. The audio object has no
  initcalls. This is a link-validation artifact with OLD diagnostic boot
  metadata, **not a new hardware trial**; never deploy/reuse it as one.
- A separate DTB builder now requests fresh dynamic 32 MiB/16 MiB-aligned
  no-map RAM while preserving all original properties/reservations and leaving
  the consumer disabled. The exact kernel's allocation path is tested offline.
  A reproduced no-map removal bug was fixed: failed allocation is unwound and
  never advertised as a usable pool. Nine reservation, five direct allocator,
  five bitmap and 32 audio integration cases pass on the rebuilt Image.
  This is not yet a physical mapping/cache/ownership backend.
- Explicit owner RAM claim/release is now implemented in the pinned kernel.
  It claims an exclusive iomem region, requests a WC IO mapping, pins the device
  and returns a generation-tagged view. Failed stop retains all ownership;
  release never returns the physical arena to ordinary RAM. The owner-only DTB
  pool remains disabled at its consumer. 88 host/ARM cases and 19 actual-Image
  ownership cases pass, together with 19 prior allocation and 32 audio cases.
  Actual mapping results, cache behavior and the physical stop check are not
  hardware-verified. Access now also validates the claim and holds its mutex
  through a callback, excluding release until that operation finishes.
- Ordered IO preparation now clears the whole 32 MiB arena, transfers the
  archived image and shared words, and verifies every written word. Chunks are
  bounded to 64 KiB with barriers and scheduling points. 27 synthetic plus
  full-archive host/ARM cases and 15 exact-Image cases pass. Failures preserve
  the result and retain all ownership. That Image linked 16 components,
  46 audio functions and five exported IRQ/RAM helpers. Board stop, mapping
  attributes and DSP visibility remain modeled, not hardware-verified.
- A bounded audio PLL observer is implemented and linked. It requires a fresh
  busy-to-idle meter transition, validates configuration around the count and
  returns errors for timeout, cancellation, drift, overflow, calibration failure
  or a set reset-control bit. 314 host/ARM, 68 factory-trace and 241 exact-Image
  cases pass. This observes APLL1/APLL2,
  not APROC core-clock readiness. That checkpoint Image has 17 components and
  47 audio functions. Later physical status/diagnostic trials are recorded below;
  a validated physical frequency measurement remains open.

## Constraints to carry forward

- The owner confirmed being home and available. The reversible xHCI preparation
  diagnostic and fresh read-only GPIO/meter baseline have now completed; see
  the latest attended result above. Owner-kernel mute/playback still require
  their scoped handoff gates. Give a cue before any test needing screen observation.
  Current private preparation is `private/audio-home-window-plan-2026-11-30/`.
  No live preflight or test occurred during preparation; later actual records
  are now present in the live directories below.
  The private single-attempt coordinator is now prepared at
  `private/audio-xhci-binding-live-2026-11-30/`: 18 mocked tests pass in normal
  and optimized Python, with independent review. Its README defines the fresh
  preflight schema. Its `preflight.json` and `result.json` now record a consumed
  successful run. Do not rerun that directory or delete its attempt marker.
  Audio baseline records are in `private/audio-home-readonly-live-2026-11-30/`.
  Keep receipt PASS separate from verified cleanup and bracketed postflight
  identity/log comparisons. A load timeout permits inspection, never a retry.
- No eMMC/bootloader/fuse writes. Existing boots are RAM diagnostics with
  watchdog recovery. Never reuse an image's old RAM-log allocation, display
  metadata, nonce or USB test identifier for another live run.
- No cables or physical work requested from the owner. Nighttime testing is
  allowed only if soft and quiet; output control is not yet verified. The latest
  physical test requested no audio playback and changed no audio controls.
- Backlight was set to **25** and confirmed by API readback. Preserve it.
  Black-level Brightness remains 45. These are last verified settings, not a
  fresh observation at this pause.
- Do not use a software reboot: it previously hung. The latest RAM handoff used
  the proven 45-second watchdog route and recovered stock SSH automatically.
- Preserve all private evidence locally; do not publish dumps, credentials or
  proprietary modules. Per-run diagnostic zImages are excluded from Git.

## Resume here

1. Continue the remaining implementation after the completed attended checks
   described above. The [package assembler and guarded
   loader](../tools/owner-trial/README.md) are implemented and checked; do not
   recreate them or run old physical scripts. Fresh collection, module lifetime
   retention, sealed readers and held assembly are now implemented offline.
   A complete active-memory/DMA inventory, continuous device ownership and
   launch/recovery orchestration remain open. The new
   [QMU component](mg186-handoff-dma-and-qmu.md) bounds one queue operation; next
   integrate the implemented ordinary USB abort and bounded QMU primitives
   under a complete controller ownership contract. The generated loader's
   [strict terminal entry](mg186-terminal-entry.md) is now implemented; do not
   recreate it or mistake it for peripheral shutdown. The [aggregate executor](mg186-usb-terminal-sequence.md)
   now supplies the shared budget for a declared plan, and the [stock clock
   adapter](mg186-terminal-clock.md) supplies the checked software clock path.
   The [MUSB binding and capture backend](mg186-musb-terminal-io.md) now derives
   that plan internally and passes its offline checks. The [joined loader](mg186-usb-loader-integration.md)
   now connects both scoped USB paths. Next complete remaining peripheral
   coverage; preserve every resource after terminal commitment. Live counter access and
   continuity still need physical verification. The follow-up audit supplies a synchronous
   ordinary-abort framework contract plus concrete controller-wide
   submission/IRQ/PM ownership requirements. Normal teardown is not absent,
   but includes unbounded waits and QMU giveback before its later stop.
   FBM snapshots or module references alone do not stop peripheral DMA into
   reused RAM. Preserve the ATAG-off requirement, exact
   board USB arguments, final supplemental reservations and actual-allocation
   check. Advance those missing integration pieces or the initial audio-processor
   transition using archived evidence only. A new owner window is required for
   any device connection. Finish a separately bound mute-only trial before
   any owner-kernel GPIO operation. The new adapter is already implemented;
   do not recreate it or treat its model as physical proof. Preserve BSS owner
   identity and the module after successful claim, including assertion errors.
   Any attempted write retains all resources until recovery. Independently
   establish electrical/acoustic mute before promoting it to a startup guard.
2. Continue from the [new protocol evidence](mg186-aproc-stop-protocol.md), not
   another repeat of host software-close flags. A real four-word APROC read
   route exists: type1/command1 and host `vReadProc`. The existing wrapper requests
   a 1 ms scheduling delay, accepts stale/mixed output, fails to clamp count and submits after busy
   exhaustion. Different semaphores protect writers to the same channel, and
   both incoming firmware channels share response words3–6. A replacement
   reader needs complete request/reply ownership, validated aligned read windows
   and a bounded fresh-completion relation. Firmware IRQ source-clear happens
   after response publication in the executed path; its relationship to host
   pending-clear/visibility is not established. Do not use a fixed sleep or
   raw diagnostic values as a successful production read.
   The new [owner callback](mg186-owner-read-protocol.md) provides a defined
   cookie/data reply in the exact payload, with an offline patcher and execution
   checks. The matching transaction is now implemented in `aproc_read.c`;
   do not recreate it. Supply the missing physical ownership, exact deployed
   image, bounded callbacks/deadline, target approval, ordering and independent
   admission contracts. A successful reply leaves `REPLIED` until explicit
   retirement; submitted errors poison the session and never authorize retry.
   No live adapter or target window is approved by the offline result.
3. Resolve the finite identified port/worker inventory. The CPU table preserves
   APROC section-address bits and selects a separate peripheral-port region;
   this does not establish a host alias or justify adding `0x8000`. Firmware
   helper `0xf08` performs a per-lane request/wait but has an unbounded branch
   and unverified completion semantics. Selected complete close/ack cleanup
   still allows `0xf994` to rearm the port. Establish lane disable/completion,
   IRQ exclusion and final worker/cache ordering before changing clocks/RAM.
   Host IRQ194–197 now have scoped payload/ack/mask evidence; their action-chain
   ownership and callback lifetimes must all be established. Source3's producer
   remains unidentified. Source ack, BIM aggregate cleanup and GIC masking are
   distinct operations; neither factory close nor the BIM helper names supply
   physical quiescence.
   The masked six-lane prefix is implemented in `aproc_lane_stop.c`; its
   [terminal resident](mg186-terminal-resident.md) now has a separate stack,
   IRQ/FIQ checks, terminal publication and permanent park. Do not recreate it.
   Its next dependency is a defensible initial installation and complete
   physical ownership/visibility path. The new command cannot quiesce factory
   firmware before its own first installation. `0xf994` can software-clear lane3's
   bit31 via `0x2b34`, satisfy the poll and reenable lanes0–2; this is not a
   hardware completion. Do not reuse the full reconfiguration routine or its
   dirty flag, which is cleared before the first request. The proposed 128 KiB
   extension at APROC VA `0x01800000` is a deliberate new suballocation, not a
   code cave; physical decode/visibility and allocator/DMA exclusion are open.
   Stage it separately after the whole-arena clear, within validated ownership,
   mute and hold. A command3 branch changes the full payload digest, requiring
   an explicit host image-binding update and revalidation. The terminal IRQ
   path will not return through source ACK, so its host transition cannot
   reuse ordinary read retirement or assume another request becomes admissible.
4. Resolve a defensible physical meter-status/completion policy. Bit 31 remains
   unexplained; the strict observer still refuses it. Raw diagnostic `rc=0`
   cannot supply either PLL's validated-frequency callback. Primary-source
   searches and whole-package byte scans did not establish the matching bit
   semantics. Default Fs5 APLL2 has the same nominal frequency as APLL1;
   selector changes alone do not promise different counts. See the preserved
   additive correction in `private/audio-clock-validity-erratum-2026-11-29/`.
5. Integrate the existing startup components only with real backend contracts.
   Default Fs5 APLL1/APLL2/routing is now implemented and tested; do not rebuild
   these abstractions. Standalone Mclk5 skips divider setup; combined startup
   rejects it before any write. Alternate Fs4/7 frequency paths, runtime PCM
   integration and IRQ195–197 sources remain open.

The preceding 23-component development Image is
`43631357ed1323ff65a9b879354d9296f7a305f554e453561f582509a15175e9`, with 23
components, 61 global audio functions, 12 exported helpers and no audio
initializers. It retains an old initramfs: **never deploy it**. Evidence and
isolated build are `private/audio-read-host-kernel-2026-11-29/` and
`/var/tmp/mg-audio-read-host-2026-11-29/tree`. Its read core adds three functions;
the APROC lane core is not a host-kernel component. The preceding mute adapter
build in `private/audio-mute-linux-2026-11-29/` passes 153
ASan/UBSan and 153 separate TSan cases, plus 196 exact-Image cases. Actual
mutex/spinlock/IRQ instructions execute; services, registers, time and pad
behavior are modeled. All 62 MMIO deadline boundaries are covered. Prior
APLL2/APLL1/clock/IO/reservation objects and completed physical trials are preserved.

The latest broader development Image is
`f867a5bd02e7560a15121b4abbc18ced8238a2fac006e802f81d11614fef783a`,
6,263,936 bytes, with 23 components, 63 global audio functions, 12 existing
exports and no audio initializers. It also retains the old initramfs and ATAG
compatibility: **never deploy it**. It is distinct from the ATAG-off mute build.
The prepared-image stager and selected legacy hold helper passed 13 compiled
ARM checks; physical first-start integration remains unimplemented. Eleven of
the 21 unaffected component objects are byte-identical; all 21 preserve allocated
section bytes and resolved relocation/symbol semantics. Other differences are
debug information and compiler-local names. Do not claim all 21 raw objects match.
Frozen evidence: `private/audio-initial-start-kernel-2026-11-29/`,
`audio-initial-start-arm-2026-11-29/`, `audio-initial-start-object-review-2026-11-29/`,
`audio-initial-start-trace-2026-11-29/`, `audio-initial-start-review-2026-11-29/`
and `audio-initial-start-tests-2026-11-29/compound-io/final/`, all under `private/`.
The isolated build is `/var/tmp/mg-audio-initial-start-2026-11-29/tree`.
Preserve these archives; the ARM archive's additive trace-review correction
supersedes an unavailable development draft without changing the older review.
Do not recreate these helpers. Next work must supply concrete physical backend
contracts or the still-missing combined read/terminal host transaction and
shared cookie lifetime; neither is established by this staging checkpoint.

The separate current 22-component mute-only rehearsal Image is
`75764ed849ec6a522275d0bc0502946f68feb3dafec9feb434a715efdbffa009`, with ATAG
compatibility disabled. Its bound zImage is
`aece033986dbea3985fbc1d4c231ef063e6ead7857eec35be5c41c9a00284575`.
Both contain synthetic identities/address bindings and are **never-deploy**
fixtures. Evidence is in `private/audio-mute-atag-off-2026-11-29/`, its sibling
review, `private/audio-mute-workflow-assembler-2026-11-29/`, workflow tests/review
and `private/audio-lowlog-loader-2026-11-29/` with its independent review.
`private/audio-mute-workflow-checkpoint-2026-11-29/` records aggregate validation
and publication. These complement, not replace, the completed older archives.

The dedicated module is built and checked in
`private/audio-mute-module-2026-11-29/`: 156 cases execute actual module init,
backend, core and lock/IRQ/MMIO instructions; actual `apply_relocate` applies
22 relocations with seven real exports and no synthetic imports. Its sole
parameter is `arm` (default false), owner/lease are BSS, and module exit is null.
The surrounding loader lifecycle is modeled. PID 1 and fixed packer are tested
in `private/audio-mute-init-2026-11-29/`: 17 sanitizer scenarios, eight packaging
groups and static ARM compilation. The private executable uses explicit
nondeployable placeholder IDs. No fresh complete trial Image or live bindings
were created. Public sources/tests are in `tools/owner-modules/mute_diag_*`,
`pack_mute_diag.py`, `test_mute_diag_init.c` and `test_pack_mute_diag.py`.

The exact profile checks all 20 USB-array cells and one online CPU. The audited
other-pin users are power GPIO213 and overcurrent GPIO404. Normal GPIO setters
share `mt53xx_bim_lock`; the unlocked output-query and vendor pinmux paths must
remain excluded. The pinned platform object has no delayed backlight timer.
An iomem claim cannot revoke its existing static PDWNC alias or unknown MCU
access. Claim itself makes no MMIO access; preflight requires both target mux
fields zero and both direction bits already output before any write.

Read-only stock evidence: three same-boot snapshots, chip `0x58860002`, GPIO205
route0/direction1/latch1/input1, GPIO211 route0/direction1/latch0/input0. The
reader was removed. These values are historical observations, not a reusable
live ownership check. No audio setting or GPIO was written.

New firmware evidence: `private/audio-firmware-stop-2026-11-29/` records 22
fragment instruction cases; `private/audio-firmware-transfer-2026-11-29/`
records 29 follow-up port/CPU-copy instruction cases. IRQ rearming after the
callbacks is observed in modeled fixtures, not after a complete worker-close
lifecycle. Firmware-visible addresses
must not be used as host physical addresses without a proven mapping.
`private/audio-clock-validity-next-2026-11-29/` records the two-package search;
its immutable report must be read with the additive Fs-dependent APLL2 erratum.

Newer evidence extends those frozen checkpoints:

- `private/audio-firmware-runtime-map-2026-11-29/`: 22 cases, including actual
  reset/runtime-to-CPU-setup execution and all 4,096 first-level descriptors.
  CP15/cache/TLB effects are modeled; no full firmware boot.
- `private/audio-firmware-quiesce-next-2026-11-29/`: 57 cases covering selected
  complete worker-close/ack paths, post-ack IRQ rearming, lane requests,
  remaining command rows and generic-memory response ordering. Prior worker
  history and peripherals are modeled, not physically verified.
- `private/audio-port-host-map-2026-11-29/`: 35 host cases and 53 byte-identical
  extracted functions; real proxy framing, stale/mixed/overread/busy-overwrite
  failures and the split-semaphore ownership gap.
- `private/audio-irq-channels-2026-11-29/`: 102 factory and 512 exact-Image
  cases. Factory registrations are shared; close leaves consumers installed.
  Injected later IRQ2 delivery reaches the deleted semaphore handle in the
  model, not a demonstrated physical late interrupt. Kernel tests execute real
  lock/IRQ/GIC/BIM instructions with modeled descriptors/registers.

These checkpoints have no production stop/read backend or fresh TV bindings.
Archive hygiene: the IRQ and host reviews' reused loader initially rewrote its mutable
historical root validation sidecar; the exact prior sidecar bytes were not
recoverable from a same-path manifest. Its private `evidence-hygiene.md` records
the scope. Compatible module bytes and frozen trial3 artifacts verify unchanged.
The IRQ loader now writes only inside its new archive. Corrected host replay is
`private/audio-port-host-map-replay-2026-11-29/replay.py`: all 35 cases produce
the identical proof, and 80 file snapshots verify the prior archive/root sidecar
unchanged. Read its additive erratum; do not rerun the original host harness
that invokes the historical side-effecting loader. Use frozen per-run proofs,
not the mutable root sidecar, as evidence.

The IRQ manifest also pins an earlier version of a supporting log disassembly
whose original bytes were initially not retained. The additive
`private/audio-irq-provenance-2026-11-29/`
snapshots the finalized text and independently verifies its 120 instructions,
five senders and 15 outgoing writes against the pinned payload. All 87 frozen
IRQ files remain unchanged; the 102/512 executable cases do not read this text.
The next checkpoint recovered the exact historical text by restoring its
known header to the unchanged instruction body: all 4,586 bytes reproduce the
originally pinned `80dc7c25...` hash. See the additive recovery record in
`private/audio-owner-read-2026-11-29/`; both earlier manifests remain untouched.

Public CPU-map replay is `tools/owner-audio/check_aproc_cpu_map.py`, requiring
the exact owner-supplied prepared payload and a new JSON output path. It passes
the same 22 cases plus eight public CLI rejection/preservation tests, refuses
optimized execution and never overwrites an existing proof. The recorded run
uses Python 3.9.6/Unicorn 2.1.4; CP15 effects remain modeled. Publication and
combined checkpoint evidence are in `private/audio-protocol-checkpoint-2026-11-29/`.

The following owner-read checkpoint is `private/audio-owner-read-2026-11-29/`.
Its authoritative payload is `aproc-owner-read-v1-helper.bin`, SHA-256
`48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f`.
The `superseded/` artifacts are earlier unpublished development variants;
do not use them. The final source-only patcher, assembly and verifier are under
`tools/owner-audio/`. Eleven patcher/assembly checks and eight verifier CLI/API
checks pass; 18 instruction cases execute the patched callback through actual
helpers/dispatchers/IRQ return. No normal prepare/boot path installs it.

Supporting immutable archives are
`private/audio-owner-read-verification-2026-11-29/` (18 cases),
`private/audio-mailbox-ownership-2026-11-29/` (33 cases),
`private/audio-lane-stop-contract-2026-11-29/` (48 cases), and
`private/audio-mailbox-completion-2026-11-29/` (source inspection, no new execution
cases). The ownership report retains an earlier four-field reply proposal;
the final owner-v1 format is only word3=cookie, word4=data. Its writer/lifetime
findings still apply. Read the current protocol document for the final format.

The new host/lane checkpoint's immutable component archives are
`private/audio-read-host-review-2026-11-29/` (9 groups, 50 callback faults and
53 reentry boundaries per sanitizer/optimized run),
`private/audio-read-host-kernel-2026-11-29/` (23-component exact link and ABI probe),
`private/audio-lane-stop-owner-2026-11-29/` (967 sanitizer cases and 62 factory
trace comparisons), and `private/audio-aproc-extension-layout-2026-11-29/`
(two actual reset/runtime prefix cases plus placement analysis).
The lane compile needs 736 bytes of core stack before callbacks/helpers,
a 668-byte report, a constant table and two EABI helpers. The complete resident
extension is not linked or staged yet. Request-clear remains distinct from
physical drain, including after a terminal cookie.

`private/audio-read-paired-2026-11-29/` adds 16 instruction-level integration
cases: 40 actual host API calls and 12 actual APROC IRQ executions. Actual
linked `memcpy`/`memset` run; only the host ops and shared-mailbox scheduling,
visibility, time and independent admission are modeled. Source ACK never
automatically admits another request. The proof exercises delayed/partial and
foreign replies, late completion after poison, uncertain writes, deadline/final
guard failures and cookie exhaustion. Its initial `__memzero` coverage assumption
was corrected to the exact compiler's `memset` path, without core changes.
The aggregate archive is `private/audio-read-stop-checkpoint-2026-11-29/`.

The next implementation contract is frozen in
`private/audio-terminal-entry-plan-2026-11-29/`. This is static planning with
zero new execution cases, not an extension binary. It pins the command3 table
row and sole branch word. The dispatcher passes the callback address in r0,
not an argument pointer; the wrapper must snapshot the pinned command record
after masking IRQ/FIQ and installing its private stack. The proposed 8 KiB
stack is an allocation, not yet a measured linked bound. Include the lane
core's exact-size memory helpers and rodata, explicitly initialize mutable
state, publish only a terminal status/cookie and permanently park. This plan
also records the full-image binding conflict and separate extension-identity
requirements; use it as the next offline implementation unit.

The build VM exhausted its 9-GiB disk during linking. It was stopped normally,
expanded to 16 GiB through its existing VM manager and restarted. All six
overlay mounts were restored, and all 20 protected baseline/reference/trial
artifact hashes matched before and after. The final build passed. Preserve
this larger VM configuration and the archived mount topology; no TV reboot
or TV setting change was involved.

Latest physical trial: `private/audio-clock-diag-2026-11-29/`. Image SHA-256:
`6395bdb90d3299f25193bcaf486eb5ab65c8ba37693b0e136cd9b6850a42c8d9`.
Bound image SHA-256:
`943071d4de835e62b0c921761706258966d7d135a8c7b0d9c83f8de30f07cc0b`.
All bindings have expired. A future physical test requires a new trial folder,
boot/display/RAM-log/USB identity, watchdog and cue. No permanent replacement
firmware has been installed. Do not repeat old trials without a new question
that their observations can answer.

### Historical implementation and reference details

The following sections preserve earlier build evidence and explain contracts.
Their component counts and Images describe their named checkpoints, not the
latest build above. `private/` paths refer to local archives unavailable in a
GitHub clone; public source-only checks are described in the tutorial.

Reference clock/full-kernel evidence: `private/audio-clock-status-2026-11-29/`.
Image SHA-256:
`4780229e67fc5b6247835e66cbcd91d16e62234a1040846cf47836f203369405`.
The VM overlay now includes 17 audio components and five exported IRQ/RAM
helpers. Use this archive's `build-link.py` for the reference build. The original
16 sources and RAM code are unchanged. This Image retains OLD diagnostic
metadata: a physical trial needs a separately prepared fresh artifact.

`owner_aproc_measure_audio_clock` only accepts APLL1=3 and APLL2=5. It reproduces
the factory's five masked writes to meter control `0xd0c0`, observes busy then
idle within a bounded budget, waits 10 us, checks configuration/idle around the
count read at `0xd0cc`, and publishes a checked 24-MHz/2,048-cycle conversion.
Immediate idle is UNOBSERVED, including possible preemption-hidden completion;
it cannot justify accepting a stale count. All errors preserve result. The
meter can remain active after failure; retain ownership, with no guessed reset,
restore or automatic retry. Success is a sample, not a lock/readiness guarantee.

The actual owner configuration is MT5886, not MT5891. Both configured CKGEN
headers agree on audio selectors 3/5 and identify `CALI_FAIL` bit 31 and
`SOFT_RST_CAL` bit 30. Every control read rejects these fields with FAILED/-9
or RESET_SET/-10, including setup readbacks and after reading the count.
Failure takes precedence when both bits are set. Initial rejection writes
nothing. Reset polarity, clearing and timing are not inferred from the names;
this is conservative refusal, not a reset/recovery implementation. The earlier
observer incorrectly treated these fields as unrelated retained bits.

Factory `_CalGetPLLCounter` polls indefinitely with IRQs disabled; 68 instruction
cases demonstrate that behavior and its 32-bit conversion wrap. The owner uses
bounded process-context waits and checked 64-bit arithmetic. The exact Image's
241 cases include 34 normal factory sequence/conversion comparisons, 20
rejected flagged factory samples, ignored start, no observed transition,
configuration drift, post-completion busy and failure/reset at each control read.
IO, completion and timing are modeled. The real shared-meter ownership, actual
reference clock, acceptable frequency range and physical verification remain.
`vAprocSysClockSelection` is a literal no-op in this archived factory build;
do not call it as a clock-readiness check. Audio PLL setup lives in `AudPllInit`
and `_AudPllInitial`; neither is implemented as an owner physical backend yet.

Kernel platform code already maps CKGEN at physical `0xf000d000`, with several
aliases used by GPIO/UART/NAND code; CPU frequency scaling is disabled. A private
mutex or an iomem reservation alone cannot exclude uncooperative alias users.
The adapter must establish its exact boot/driver ownership assumptions before
use. Header/platform source evidence is archived with the latest checkpoint.

### Read-only physical baseline and reset-path evidence

On November 29 at approximately 17:43 Pacific, owner-key SSH verified the stock
3.18.25 kernel, MT5886 CPU identity, unchanged boot ID and all four CPUs online.
Three bounded snapshots read control `0x80000200`, counter `27648`, then the
same control again. The bit labeled CALI_FAIL is set, reset-control and busy are
clear, and selector 2 is SYSPLL_D2. No calibration was started. These are stored,
non-atomic stock readings, not fresh audio frequencies or evidence of the cause
of the frozen firmware. No register writes, reboot, sound or settings change
occurred. The reader was staged in verified `/tmp` tmpfs, hash-checked and
removed. Evidence: `private/audio-clock-live-2026-11-29/`.

The archived `GetPLLCounter` path writes divider/window/source, sets reset bit
30, waits 20 us, then starts and polls without a deadline. Its critical sections
cover each masked write only; polling occurs with IRQs enabled. Twenty-four
actual factory-instruction cases show it returns the raw count even if modeled
failure/reset bits stay set or start is ignored. A model where reset clears
those fields also passes, but neither case establishes real hardware clearing
semantics. `BSP_CkgenInit` only clears the two measurement-window bits; it is not
a reset/recovery operation. Evidence: `private/audio-clock-reset-2026-11-29/`.
Do not copy this unbounded helper or treat its successful return as recovery.

The new read-only module maps only `0xf000d0c0..0xf000d0cf`, takes three ordered
control/count/control snapshots and unmaps. Ten actual compiled-module cases
pass after relocation by the current Image: no unresolved imports, no MMIO
writes, nine reads on success, no reads on mapping/context failure, and no
retained work on unload. Its four imports are `__arm_ioremap`, `__arm_iounmap`,
`printk` and the unwind personality. It builds with long calls, so no branch
veneer transform is needed. These ten cases model mapping/MMIO/logging; the
subsequent physical trial below establishes an actual read-only snapshot.
Neither makes a claim to meter ownership or a fresh measurement.

### Physical read-only owner-kernel trial

The new kernel reached its unique PID 1 marker at 0.678 seconds. USB logging
initialized, `owner_clock_status.ko` loaded with rc=0, and all three snapshots
completed at 3.284 seconds. Each recorded `80000200 / 27648 / 80000200`, matching
the earlier stock baseline. The bit labeled CALI_FAIL remains set after owner
handoff; reset and busy are clear. This remains stored SYSPLL_D2 state, not an
audio-clock frequency or a demonstrated fault cause.

The 55,619-byte retained log has no wraps, and cached/uncached reads agree.
The 56,863-byte USB log independently includes all three samples and the unique
final-run marker. Stock SSH returned automatically after 94.323 seconds; all
four CPUs were online and no diagnostic modules remained. No display rendering,
audio start, clock calibration/reset, eMMC, bootloader or fuse write was issued
by the diagnostic. Panel appearance and speaker output were not evaluated.

The initial dry run could not allocate a contiguous 4 MiB staging block. Clean
page-cache/slab reclamation allowed the second dry run to pass; no stock reboot
or process termination was needed for staging. Plane 0 was disabled with a zero
hardware bitmap; the clock-only DTB builder preserves its descriptor table
without requiring it to scan a framebuffer. Active planes retain the original
strict bitmap checks. The archive contains both initial failures and successful
verification. All per-boot bindings are now expired following recovery.

### Bounded reset diagnostic and Linux ownership (offline)

`aproc_clock_diag.{c,h}` records the factory's five-write sequence and raw status
without interpreting reset/flag semantics. It requires a busy-to-idle transition,
checks known configuration bits and publishes partial evidence on failure.
Its completion is not clock readiness. Full-word factory RMW can write bit 31
back before the reset step, so a cleared flag cannot be attributed to reset alone.
No synthetic reset-clear write was added. The strict observer is unchanged.

`aproc_clock_linux.{c,h}` adds claim/measure/trace/release APIs with a mutex,
exclusive cooperative resource reservation, module pin, generation token,
process-context checks and 5-ms callback-checked monotonic deadline. Failures
after attempted writes poison the lease and retain all ownership until reboot;
failed post-write release checks do the same. A never-written lease releases
without MMIO. Explicit diagnostic completion with flags still set is raw evidence
only, and release refuses. A module retaining its lease must not fail init or
unload; a physical trial still needs the pre-armed watchdog.

The `/chosen` profile property is an explicit prerequisite, not proof that all
hardware actors are excluded. The source/configuration audit found static IO
aliases, raw-memory access and suspend callbacks still present. Preserve the
audited one-PID1/module/CPU/Trusty-blacklist profile with no suspend, rebinding or
other memory users. Unknown firmware actors remain unproven. Existing boot
images lack the enabling property; the new code has no automatic initializer.

The isolated `/var/tmp/mg-clock-linux-2026-11-29/tree` links 19 components,
52 audio functions and nine exported helpers. The prior clock, IO and reserved
memory objects remain byte-identical. Configuration, baseline and working
reference Image are preserved. New offline Image SHA-256:
`27486c67c1ff16597d1761015239f87cfceb6106253766fee066bc37ce6a692c`.
It embeds the old initramfs and **must never be deployed**. Evidence and build
scripts: `private/audio-clock-linux-2026-11-29/`. Prepare a fresh diagnostic
module/initramfs, watchdog and all per-boot bindings before any next RAM trial.
Validation includes 258 host sanitizer/ARM32 diagnostic cases, 169 Linux host
ASan/UBSan and TSan cases, and 179 diagnostic, 210 Linux adapter and 241 strict
observer cases against the new linked Image. The adapter harness executes
actual context checks, inline IO and core calls; Linux services and the meter
remain models. The ownership review found no actionable adapter defects.

The preceding kernel/IO evidence is `private/audio-io-2026-11-29/`.
Image SHA-256:
`b68500510837b164c7b6732302c76b16df5b549552e7c55d315085476d97e565`.
It has OLD boot diagnostics, not fresh trial metadata. That build introduced
all three dedicated RAM APIs, their separate registration source and the IO
component. Its `build-link.py` reproduces that earlier 16-component build.
Baseline and previous host Images are preserved. All 15 original audio sources
remain unchanged; the new combined object has 16 components. No TV contact or
physical boot occurred. Prior RAM header/implementation bytes are preserved in
`prior-ram-source/` after checking their previous build hashes.

`check-io-arm.py` seeds a real claim through the current Image's FDT, memblock
and resource-tree code, then executes the actual firmware preparation, claim
validation and 32-bit IO/barrier instructions. Fifteen cases cover both chip
branches, malformed input, stale claim, allocation failure, IRQ-disabled entry,
guard failure before/during/after transfer and corrupted readback. All 522
chunks and the final guard are checked on success. The complete arena matches
the archived factory-prepared image, eight startup words and zeros elsewhere.
Lock implementations, allocation, scheduling and physical stop remain modeled;
CPU-visible readback does not establish DSP/cache/interconnect behavior.

The final Image also removes the preceding RAM implementation's section
mismatch. Its shared property reader previously retained a runtime-text
reference to boot-only `of_get_flat_dt_prop`. Boot parsing now uses a dedicated
`__init` callback, while runtime claim uses only the live-node reader. The
object verifier requires flat-DTB references to stay in `.init.text`; detailed
modpost reports no section mismatch. The earlier IO Image and warning are
preserved under `pre-section-fix/` for evidence only.

Use `tools/owner-audio/kernel/install_ram.py` for the combined RAM/no-map-fix
installation, and `reserve_dtb.py --owner-arena input.dtb output.dtb` for the
dedicated `owner,mg186-aproc-ram` pool. Generic `shared-dma-pool` is rejected by
the new claim API; the default builder mode remains an allocator-study fixture.
The owner consumer remains disabled. The dedicated arena retains the tested
32 MiB geometry without using the generic bitmap or its IRQ-disabled clear.

`owner_aproc_ram_claim` requires an enabled exact owner node and one phandle,
checks the complete boot reservation and every page's absence from ordinary
RAM, rejects an occupied device/arena, obtains an exclusive iomem resource,
requests a WC IO mapping, pins the device and publishes a generation-tagged
view. No bytes are initialized and no DSP register is touched. Release requires
the same device/owner and complete view plus a real stop callback. On failure
all ownership stays held; on success the mapping/resource/device pin are
released but RAM stays reserved. Stale generations cannot affect a new claim.

`owner_aproc_ram_access` validates the same identity/view, copies the live view,
and holds the claim mutex through the callback. It may yield in process context
with IRQs enabled. Neither the access callback nor its stop guard may reenter
RAM APIs. Release waits for access to finish; the callback's failure itself
does not release anything. External lifecycle/IRQ/DMA serialization is still
required. The expanded 88-case RAM suite includes controlled concurrent release.

The mapping must be accessed through IO helpers and appropriate barriers,
not ordinary cached C dereferences. The existing CPU stager's arena contract
cannot be bypassed by pretending a temporary buffer is that physical mapping.
Preflight the archive/layout, prepare temporary image/shared contents, then
clear/copy through `owner_aproc_prepare_io_linux` only while the real stop
condition remains enforced. This function checks the distinct process-context
`owner_aproc_io_guard` before each <=64-KiB chunk and before result publication.
Each chunk uses 32-bit relaxed IO, `dsb st`, complete readback, `dsb sy` and a
scheduling point. The IRQ-drain guard has a different IRQ-disabled contract.
Any failure retains ownership and preserves result; the arena may already be
partially written and must remain held/muted. Keep CPU/IRQ users and lifecycle
externally serialized through teardown. Resource claims do not exclude an
uncooperative direct mapper or firmware DMA; board ownership is still required.

Keep `RESERVEDMEM_OF_DECLARE` in `owner_aproc_ram_init.c`, separate from the
table walker. The failed first placement caused a local ELF section relocation
to hide the generic handler. The corrected object has an undefined external
`__reservedmem_of_table` reference, and exact Image execution verifies both
registrations. Failed-candidate evidence is under
`private/audio-ram-2026-11-29/registration-collision/`.

Fresh boot allocation now has an offline implementation; do not fall back to
an old FBM address or an impossible buddy allocation. `tools/owner-audio/reserve_dtb.py`
adds a 32 MiB dynamic shared pool with 16 MiB alignment and `no-map`, below
`0x80000000`, with its owner consumer disabled. The minimum workspace remains
`0x1048000`; 32 MiB is required by the generic pool's order13 bitmap allocation.
CMA is disabled and `MAX_ORDER=11` in the exact config. Input properties and
reservations stay unchanged; the output is a separate offline DTB only.

The combined RAM installer includes the earlier
`tools/owner-audio/kernel/reserve_memory_fix.py` change. The old helper publishes
its base before no-map removal, allowing a failed split to become an apparently
usable pool. Actual kernel execution reproduced this with 128 RAM regions.
The fix keeps the base zero, returns the error and frees the failed allocation.
Never infer exclusive no-map ownership from a descriptor alone.

The preceding no-map-only linked Image SHA is
`3bca5975253c4494e805c5a29d69dec02303fd9c5602b9b38850a0763a69c652`,
archived in `private/audio-reservation-link-2026-11-29/`. It retains OLD boot
metadata and is not a trial. Reproduction starts with the earlier link overlay,
then `private/audio-reservation-2026-11-29/build-fixed-link.py`. The VM overlay
now contains this no-map fix; the old host link archive remains intact.
`check-reservation-arm.py` accepts the new linked archive as an argument;
without it, it reproduces the old failure against the previous linked Image.
Do not rerun that fix-only build script over the current RAM-augmented source;
use the newest combined RAM installer/build script, or reconstruct the earlier
overlay when reproducing the historical checkpoint.

The preceding investigation motivating the new private arena established:
The existing shared-pool implementation uses `ioremap`, performs a large clear
under its IRQ-disabling bitmap lock, caches `rmem->priv` across release, and
ignores `dma_assign_coherent_memory` failure. Decide and verify the mapping
and lifecycle contract before connecting it to the normal-memory stager.
No physical mapping, CPU cache behavior, DMA idle or real memory allocation has
been established by these emulation tests. New evidence lives in
`private/audio-reservation-2026-11-29/` and the new link archive above.

The full kernel build still uses a local VM overlay at
`/var/tmp/mg-owner-audio-link-2026-11-29/tree`; the baseline source and its
vmlinux remain untouched. The overlay is still mounted, with no build running.
`private/audio-kernel-link-2026-11-29/build-link.py` creates the initial audio
link; the older reservation script applies its fix-only checkpoint, and the
new IO build script installs the current combined ownership implementation
and the sixteenth audio component.
The host evidence contains Image-layout, layout.nm, exact config, source hashes,
logs, object initializer checks and actual linked-Image execution proof. This
artifact retains old boot diagnostics; no zImage/trial package was made.
Do not load older layout-patched modules into this different Image.

`owner_irq_drain(irq, dev_id, callback, context)` validates exclusive nonthreaded
ownership, one logical disable and idle state. Under the descriptor lock it
tries the existing resend tasklet RUN lock; a busy tasklet returns `-EBUSY`
without waiting. This excludes replay already dequeued but not yet dispatched.
It explicitly masks via genirq, calls the non-sleeping hardware callback, and
only on callback success clears this IRQ's software pending/replay and bitmap.
The scheduled tasklet bit and other IRQs are preserved. Local IRQ exclusion
also covers UP; no `local_bh_enable` runs unrelated softirqs in this path.

The implemented callback first invokes the required quiescence guard and reads
held APROC control, acknowledges the DSP source, clears and verifies the BIM
aggregate, then calls `owner_gic_drain_pending(data)`. This
helper uses the driver's actual GIC instance/domain and `irq_data.hwirq`,
checks a masked/inactive SPI, clears only its pending bit and verifies readback.
It never writes enable or active registers. Genirq's separate mask operation
does write the GIC enable-clear register. Do not copy private GIC structures.

The source/aggregate implementation uses IRQ0 DSP ack `0x81b8 = 0x80`,
and aggregate clear is `0x8088 = 1<<26`. The exact kernel platform header names
`REG_RW_M2INTST = 0x80` (relative to BIM at `0x8000`), so `0x8080` is a
source-backed aggregate-status register, not an inferred adjacent register.
Both aggregate clear/readback and the final status recheck use the kernel's
exported `mt53xx_bim_lock`. It rechecks guard and run state after GIC cleanup;
there are no retries or enables. Runtime MMIO behavior, source deassertion
latency and all producer/DMA hold still require physical verification.

Factory stop research now has 298 instruction cases. `fgADSPIsIdle` reads only
software flags. `vAprocMain_Close` clears run and deletes three semaphores, with
no stop/DMA readback. `vAprocReset` clears then reasserts run. `HdStpDsp` is a
tail call to `vResetAndHoldDSP`, which changes LEGACY DSP bits at `0x5080`, not
APROC control `0x8908`; `vDspPowerOff` uses that legacy path. None supplies the
APROC/DMA quiescence proof needed by the new guard. Do not infer a no-op from
a four-byte function: it can be a tail branch. Evidence:
`private/audio-source-drain-2026-11-29/factory-stop-proof.json`.

The helpers are NOT in the old pinned owner Image. `kernel/install.py` checks exact
source hashes and installs into a supplied tree; tests used a separate overlay
under `/var/tmp/mg-audio-build/irq-drain/tree`, leaving the baseline untouched.
Both production and ABI-probe copies compile; their helper instruction bytes
match. They now also link in the separate offline Image described above, where
the source/adapter integration is tested directly. No hardware boot occurred.
The ABI probe now records `irq_data.irq` explicitly (offset4; hwirq is offset8),
and its replay/GIC proof was rerun after correcting the harness's IRQ-field
assignment. Do not write a Linux IRQ into the initial irq_data mask field.

The adapter already handles auto-enable during registration and adopts an
existing NOAUTOEN depth of one after exclusive registration. It never mutates
descriptor flags or disables/frees an IRQ after request failure. Keep sync/free
outside its IRQ-shared spinlock; retain these invariants in subsequent work.
Evidence: `private/audio-irq-linux-2026-11-29/`, especially
`kernel-pending-resend-source.txt` and `irq-linux-arm-proof.json`.

The factory registration/dispatch wrappers have now been executed offline:
raw DSP vectors **90–93** become Linux IRQs **194–197** (offset 104), matching
the owner kernel's MT5886/GIC configuration. The factory wrapper leaves its
callback table populated when IRQ registration fails; the owner backend must
not inherit this behavior. No actual IRQ was registered. Evidence:
`private/audio-mute-2026-11-29/irq-map-proof.json`.

New source-drain evidence: the factory `BIM_IsIrqPending` and `BIM_ClearIrq`
functions always return 1 and access no hardware. The pinned owner Image has
`bim_default_on=1`; its mask callback calls GIC masking without clearing BIM
enable. Its mask/ack clears the BIM aggregate before device-handler dispatch,
so checking that aggregate inside the handler is insufficient source proof.
DSP source ack (`0x81b8`, IRQ0 bit `0x80`), BIM aggregate ack (`0x8088`, IRQ0
bit `1<<26`) and GIC delivery are distinct. Do not invent readability/semantics
for a nearby ABIM register. Evidence: `private/audio-events-2026-11-29/`.

Mute research is complete at the primitive level. The exact kernel getter
`mtk_gpio_get_value` switches direction to input; do not use it for mute checks.
`mtk_gpio_status` does not populate its mux output. The new `aproc_mute` helper
uses independently verified register fields and always reasserts both pins.
It preloads/verifies latch and direction before selecting GPIO, intentionally
differing from the factory's mux-first ordering. No physical mute is proven.

1. Provide a real owned DSP window, its CPU mapping and cache synchronization
   for `owner_aproc_prepare`. Use the archived primary layout's minimum
   0x1048000-byte reservation, not the earlier 16 MiB image-only fixture.
   Reconfirm the active firmware/layout and allocation before hardware use.
   Do not hard-code an old live allocation or treat preparation as a boot.
2. Implement real backends for the verified `owner_aproc_boot_run` controller:
   board mute, hold/quiesce, clocks, cache sync,
   fresh IRQ capture/release and cleanup. Its bounded poll/cancellation logic
   is complete offline; callback execution itself must also be bounded. Trace
   board-specific amplifier/codec mute and routing before opening a PCM stream.
   The factory's unbounded wait/reset behavior was confirmed in ARM emulation
   and is deliberately not repeated by the owner controller.
   `aproc_prepare` supplies the observed shared boot parameters;
   `aproc_registers` and `aproc_mute` supply tested register operations, not full
   callbacks. Keep them disconnected until their physical prerequisites are
   established. The current attended-testing status is recorded under
   "Constraints to carry forward" above; do not infer presence from older notes.
3. Connect the existing PCM flow only after initial bank ownership, coherent
   mappings, acknowledgement and cleanup are established. A later hardware
   test needs its own fresh artifact and the owner's applicable testing window.

The full end goal also needs HDMI/input switching, remote/UI/power/network,
startup without a Mac and reliability checks. The current sources are a
checkpoint, not a complete replacement firmware installer.

## Local continuation resources

- Workspace: the root of this repository checkout.
- New source: `tools/owner-audio/aproc_container.{c,h}`, `aproc_image.{c,h}`,
  `aproc_memory.{c,h}`, `aproc_stage.{c,h}` and their tests. All audio contracts
  are documented alongside them.
- Boot source: `tools/owner-audio/aproc_boot.{c,h}` and `test_aproc_boot.c`.
- Preparation/IRQ source: `tools/owner-audio/aproc_prepare.{c,h}`,
  `aproc_registers.{c,h}`, `aproc_mute.{c,h}`, `aproc_events.{c,h}`,
  `aproc_irq_linux.{c,h}` and their tests. Evidence is under
  `private/audio-prepare-2026-11-29/`, `private/audio-registers-2026-11-29/`,
  `private/audio-mute-2026-11-29/`, `private/audio-events-2026-11-29/`
  and `private/audio-irq-linux-2026-11-29/`.
  New genirq/GIC additions and tests are in `tools/owner-audio/kernel/` and
  `test_irq_drain.c`; evidence/build scripts are in
  `private/audio-irq-drain-2026-11-29/`.
  Source drain is `aproc_drain_linux.{c,h}` with evidence under
  `private/audio-source-drain-2026-11-29/`. That combined relocatable
  object is `owner_audio_source_drain.o`; it is not a loadable/deployed module.
  Earlier complete link evidence is under `private/audio-kernel-link-2026-11-29/`.
- RAM/IO source: `kernel/owner_aproc_ram.h`, `aproc_ram_owner.inc`,
  `owner_aproc_ram_init.c`, `install_ram.py`, `aproc_io_linux.{c,h}` and their
  tests, all under `tools/owner-audio/`. Prior full Image, source snapshot,
  hashes and reproduction scripts: `private/audio-io-2026-11-29/`.
- Current clock source: `tools/owner-audio/aproc_clock.{c,h}`,
  `aproc_clock_diag.{c,h}`, `aproc_clock_linux.{c,h}` and their tests. Latest
  clock-adapter reference Image and checks: `private/audio-clock-linux-2026-11-29/`.
  The strict observer reference remains in `private/audio-clock-status-2026-11-29/`;
  earlier observer evidence remains in
  `private/audio-clock-2026-11-29/`.
- Physical clock trial: `private/audio-clock-trial-2026-11-29/`, including
  `proof.json`, `verify-trial.py`, both retained RAM copies and the USB log.
  Public diagnostic sources: `tools/owner-modules/clock_status_probe.c`,
  `clock_status_init.c` and `pack_clock_status.py`. The successful image is
  bound to a completed boot; all next trials require new bindings.
- Latest physical clock diagnostic: `private/audio-clock-diag-2026-11-29/`,
  with `proof.json`, matching RAM/USB logs, `probe-proof.json`, source snapshot,
  module-lifetime/package reviews, and reproduction scripts. Public sources:
  `tools/owner-modules/clock_diag_probe.c`, `clock_diag_init.c`,
  `pack_clock_diag.py`. Image `6395bdb9...a42c8d9` performed the five-write trace;
  raw counter 12,583, bit 31 set at completion, release `-EBUSY`, stock recovery
  93.829 seconds. Per-boot bindings are expired. Never rerun its launch script
  or recycle its DTB/log identity; prepare a new trial directory.
  `status-interpretation-review.md` records the active factory APLL1 acceptance
  band (147.156–147.756 MHz): count 12,583 maps to 147.457 MHz under the factory
  arithmetic. This supports numerical plausibility, not hardware readiness.
  The doubled legacy CLI target is inactive for selectors 3/5. Inspected factory
  paths do not interpret bit 31; retain the strict refusal while researching its
  semantics and advancing the remaining clock/processor startup implementation.
- Boot evidence: `private/audio-boot-2026-11-29/`, including controller tests,
  factory instruction checks, combined `owner_audio_startup.o` and
  `boot-arm-proof.json`. Memory/staging evidence:
  `private/audio-memory-2026-11-29/`, including host/ARM logs,
  combined `owner_aproc_stage.o`, `memory-arm-proof.json` and
  `stage-arm-proof.json`. Image-transform comparisons and the private prepared
  payload are under `private/audio-image-2026-11-29/`. Control comparisons and
  startup disassemblies remain under `private/audio-startup-2026-11-28/`.
- Earlier evidence: `private/audio-2026-11-28/`, `audio-engine-2026-11-28/`,
  `audio-mailbox-2026-11-28/` and `audio-flow-2026-11-28/`.
- APLL1 reference source: `tools/owner-audio/aproc_pll.{c,h}` and
  `test_aproc_pll.c`. Local evidence: `private/audio-pll-2026-11-29/`, including
  `factory-pll-proof.json`, `owner-pll-differential-proof.json`,
  `host-review/manifest.json`, `chip-id.json`, `link-verification.json`,
  `validation.json` and `manifest.json`. The APLL1 API does not configure APLL2
  or shared routing. No physical PLL backend is installed.
- Latest default-clock source: `tools/owner-audio/aproc_pll2.{c,h}` and
  `test_aproc_pll2.c`, using the unchanged APLL1 core. Local evidence:
  `private/audio-pll2-2026-11-29/`, especially `factory-pll2-proof.json`,
  `owner-pll2-arm-proof.json`, `host-review/manifest.json`, `arm-validation.json`,
  `link-verification.json`, `validation.json` and `vm-resize/`. The combined
  API gates routing on both current-call results and retains all partial reports.
- Additional stop research: `private/audio-stop-next-2026-11-29/`, including
  114 byte-identical factory function inspections, pinned kernel excerpts and
  a manifest. No hardware drain/idle acknowledgment was established.
- Baseline VM source: `/var/tmp/mg-compat-build/linux-3.18`. Current offline overlay:
  `/var/tmp/mg-audio-pll2-2026-11-29/tree`; build evidence is archived locally.
  The APLL1 reference remains `/var/tmp/mg-audio-pll-2026-11-29/tree`.
  The prior clock adapter overlay is `/var/tmp/mg-clock-linux-2026-11-29/tree`.
  Preserved reference overlay: `/var/tmp/mg-owner-audio-link-2026-11-29/tree`;
  reference evidence: `/var/tmp/mg-audio-build/clock-status/`. Dependency directories include
  `/var/tmp/mg-audio-build/events/`, `/var/tmp/mg-audio-build/mute/`,
  `/var/tmp/mg-audio-build/registers/` and `/var/tmp/mg-audio-build/prepare/`.
  Build with GCC 4.8.5 and `-mlong-calls`.
  The completed physical diagnostic uses `/var/tmp/mg-clock-diag-2026-11-29/tree`;
  its flattened lower layers preserve both older overlays. Further builds must
  preserve the completed trial and reference artifacts.
- VM transport and Unicorn/Capstone environment paths are local setup details.
  Consult the ignored reproduction scripts for this workspace; they are not
  prerequisites for the public host-only examples.

## Checkpoint publication procedure

After each working session, record the new finding, source/test changes, exact
validation and its limits, failed approaches worth preserving, and the next
concrete step. Update this current handoff, append the chronological audio log,
revise the tutorial when a lesson or reproducible step changes, and refresh the
shareable evidence summary. Preserve completed private artifacts and their
hashes instead of overwriting them with newer interpretations.

Review the exact publish set for credentials, personal device identifiers,
proprietary binaries and per-boot bindings. Publish only reviewed source/tests
and sanitized findings to the working branch, then verify the remote commit.
Give the owner the tutorial link and the completed milestone, its validation
limits and the next concrete step. Do not imply a GitHub CI or
physical test occurred merely because a source checkpoint was published.
