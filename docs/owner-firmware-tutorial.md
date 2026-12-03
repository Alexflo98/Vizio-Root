# From root access to an owner-built TV kernel

**Current offline work:** the [checked mailbox path](mg186-checked-audio-mailbox.md)
now prevents uncertain command writes from advancing or automatically retrying
a PCM bank. Host tests and actual compiled ARM-object checks pass with modeled
hardware callbacks. The
[fixed audio metadata reader](mg186-audio-metadata-capture.md)
has passed native compilation and 47 instruction-model cases. It is designed to
inspect allocation metadata without calling the factory's initializing getters.
The [worker-retirement trace](mg186-audio-feeder-retirement.md) also identifies
why the global stopped flag is too early and how the real task registry can
provide a stronger completion check. No current allocation capture, implemented
takeover or new TV test follows from these steps yet.

A separate [metadata diagnostic](../tools/owner-audio/AUDIO-METADATA-DIAGNOSTIC.md)
now packages the reader with one-attempt reference cleanup and a raw receipt.
Its native build and static package checks pass, along with 13 joined ARM
instruction cases. The offline receipt decoder passes six synthetic test groups
in both Python modes and agrees with the saved model receipts. Kernel services
and raw data are modeled; physical observation remains unfinished.

**Audio-test status:** speaker playback has not been proved under the owner
kernel. The owner now allows audible tests, but the startup initializer and
runtime PCM backend remain unconnected. A focused review found no ready
cooperative factory lease for the owner's transport. The [actual reset and
first-bank trace](mg186-mixer-reset-and-first-bank.md) confirms conditional bank
order 1 → 2 → 0, but exposes an overlapping 73,728-byte reset and stale
notifications. The worker trace supports a conditional adoption boundary without
reset. A smaller host-shadow boundary avoids private DSP descriptor reads;
retained feeder/notification ownership and stock-allocation binding remain missing.
Ordinary stock ALSA
playback would establish a different, narrower
result. The new Ethernet inventory decoder remains design-only while this
direct audio path is assessed. See the [critical-path audit](mg186-audio-test-critical-path.md)
and [current handoff](owner-kernel-handoff.md).

The [retained-memory implementation](mg186-retained-audio-memory.md) now adds a
separate fixed profile and native claim/access/release APIs for inherited audio
backing. It preserves raw allocation bounds, records the mapped page cover and
keeps cold initialization separate. Current allocation provenance and the real
feeder/notification takeover remain unfinished; no new TV test follows from this
offline implementation.

**Latest physical checkpoint:** the November 30 attended
[xHCI preparation/release diagnostic passed](mg186-attended-checks-2026-11-30.md)
and its helper unloaded cleanly. A separate read-only audio capture produced
three matching baseline samples. These results add physical evidence without
changing settings, halting USB, launching the owner kernel or playing sound.

The latest [controller inventory](mg186-usb-controller-coverage.md) identifies
a separate built-in xHCI host alongside the MUSB slot whose reversible binding
test passed. Both require coverage before terminal USB DMA protection can be
claimed. The inventory and the passing diagnostic involved no audio or kernel
handoff.

The [xHCI preparation work](mg186-xhci-binding.md) now has compiled ARM adapters.
It also documents a concrete source-family layout mismatch and how the code
avoids relying on the mismatched private structure. This is offline development;
the later attended diagnostic above establishes its scoped preparation/release
result, while controller-register access and halt remain untested.

Its [reversible diagnostic](../tools/owner-handoff/XHCI-BINDING-DIAGNOSTIC.md) is
packaged and tested as a complete module. Separately, the
[bounded halt implementation](mg186-xhci-halt.md) follows the archived register
sequence with transition checks, deadlines and final readback. These are distinct
offline milestones; neither is a successful xHCI hardware halt or audio test.

The [terminal IO backend](mg186-xhci-terminal-io.md) now connects that halt core
to the retained mapping and clock. Its actual ARM instructions pass 50 focused
model cases. The [power/access audit](mg186-xhci-access.md) explains why runtime-
PM references do nothing in this stock build and why the accessible flag alone
cannot establish safe access. The [opt-in generated loader](mg186-xhci-loader-integration.md) now links the
new path and passes 70 scoped ARM control-flow cases. Earlier boot admission and
the MMU/cache jump remain outside that model. No physical xHCI halt or owner
speaker playback is established by these models.

The [MUSB snapshot decoder and Linux backend](mg186-musb-terminal-io.md) now
capture the retained slot-1 controller, reject inconsistent mappings and derive
the QMU/ordinary DMA operations internally. Discovery and execution share one
bounded interval and the caller's absolute clock deadline. The decoder passes
506 cases / 3,544 checks in both native modes and as an actual kernel object;
the joined ARM backend passes 49 focused model cases. Empty plans remain
observation-only, and all outcomes retain resources. The subsequent
[joined USB loader](mg186-usb-loader-integration.md) now connects both backends
under one PM owner and shared clock/deadline. Its actual loader fragments pass
146 cases / 73 groups; 54 stock imports and 16 component instruction/relocation
identities match. The model stops before the MMU/cache jump and supplies modeled
component/kernel APIs. Complete peripheral DMA coverage and physical stop/recovery
testing remain open. These offline milestones add no new live TV or audio result.

The next [Ethernet stop/access review](mg186-ethernet-stop-access.md) inspects
the matching Star driver without implementing or running it. Its factory STOP
helpers set descriptor CPU ownership themselves, so those bits cannot prove
DMA completion. NIC power-ready is a separate handshake, and a resume worker
can outlive the PM callback. Resolving that access/lifetime gap precedes real
Ethernet register operations; the current joined USB milestone is unchanged.
Its subsequent compile-only ABI probe confirms 47 grounded layout values and
11 archived service exports. Another 64 emitted constants remain ungrounded
observations. Compiled structure layouts are prerequisites, not evidence that
task discovery, controller access or speaker playback works on the TV.
The subsequent [portable worker gate](mg186-star-worker-gate.md) passes 68
cases / 2,482 checks in native builds and with its actual compiled ARM object.
It implements bounded completion and cleanup policy. The subsequent
[Linux binding and task adapter](mg186-star-linux-binding.md) connect that policy
to actual device references, kernel locks and worker observations. Four compiled
components link, and 23 actual stock exports match. Ethernet hardware access,
DMA protection and physical validation remain separate unfinished work.

The next [reversible Star diagnostic](../tools/owner-handoff/STAR-BINDING-DIAGNOSTIC.md)
packages those four components and a receipt/cleanup wrapper into one stock-kernel
module. All five execute together in 49 offline ARM cases, with kernel services
modeled. A single-attempt coordinator passes 23 mocked test groups in normal and
optimized Python; it does not create a live preflight or authorize a test.
The module has not been loaded on the TV. Preparation/release, hardware access,
DMA protection and audible playback remain distinct milestones. The runbook
records build inputs, receipt semantics, deadline limits, uncertain-cleanup
behavior and the future collection procedure. Work stays local and offline.

The subsequent [Star mapping observer](mg186-star-mapping.md) checks all five
saved mapping pointers against current OF resource metadata and the exact
permanent-map contract. It compiles with eight matched stock exports and an ABI
probe; its exact compiled object passes 110 focused ARM cases with kernel
services and held input modeled. Resource extent stays distinct from mapping
extent; a large map does not
authorize reads beyond a small declared device window. The separate CPU-order
audit supports preparing eventual Star ownership after successful offlining,
before masking IRQs/preemption, without claiming a complete notifier audit or
packet drain. The observer is not integrated into the loader or diagnostic and
adds no physical TV or audio result.

The [separate control-resource wrapper](mg186-star-control-resources.md) now
binds the larger CKGEN/PDWNC resources explicitly while preserving Star's original
limits. Its two actual compiled components pass 46 focused ARM cases with kernel
services modeled. It still performs no hardware reads. A bounded static
[frozen-event review](mg186-cpu-offline-policy.md) keeps the existing CPU helper:
the inspected policy differences do not justify adding global task freezing.
Precommit failure is still changed CPU/scheduler state, not restored operation.
No additional TV, audio or owner-kernel launch result follows from this work.

The [bounded external observer](mg186-star-external-observer.md) now supplies the
four-read policy: stop at the first mismatch/error, preserve partial raw data and
use one absolute deadline without renewal. Sanitizer/optimized host tests and
the actual kernel-compiled ARM object each pass 209 scenarios / 12,501 checks.
The linked instruction/table identity confirms the tested core is the original
object. Its callbacks remain synthetic; native register access, hardware state,
DMA protection and speaker audio are not established by this milestone.

The separate [native backend](mg186-star-external-io.md) now implements retained
task/CPU/lock checks and ordered reads, with actual control-map preparation and
the shared terminal clock. Its five-component ARM build and source review pass;
ten stock export bindings and four reused dependency bodies match. Its actual
five-component ARM model now passes 102 cases, including partial-read failures,
both frozen clock readers and shared deadlines. Kernel services and hardware
observations are modeled. These failure-path checks do not establish that the
registers are accessible on the board or that DMA has drained.
The component remains outside the loader and has not run on the TV.

The [bounded Ethernet stop-request core](mg186-star-stop-request.md) implements
the factory mask/TX/RX/status register subsequence while retaining all partial
write evidence. It refuses sampled START/RESUME action bits before the associated
STOP write; the factory does not establish that replaying those commands is
harmless. Sanitizer and optimized host builds each pass 119 scenarios / 11,758
checks, as does the actual kernel-compiled ARM object with synthetic callbacks.
Its full text and two relocations match the linked test executable. A successful
result says only REQUESTS_ISSUED, with all buffers retained.
Actual register accessibility, complete buffer coverage and DMA drain remain
separate integration requirements. There is no live MAC backend or TV result.

This walkthrough explains the Vizio V505-G9 / MG186 work through **November 30, 2026**: what ran on the TV, how the software was checked offline, and what still prevents a dependable replacement firmware. The tested stock firmware is **2.600.596.0-10**. Results from this board and version do not establish compatibility with other TVs.

The project has working owner-key root access, TV-local customization, temporary boots of an owner-built Linux kernel, visible inherited-framebuffer output, and a growing audio implementation. **Owner-kernel speaker playback and independent cold boot are not yet established.** The earlier 36% estimate was withdrawn on November 30 because it was not derived from a fixed acceptance checklist. Progress is now reported as concrete milestones with separate implementation and physical-verification status; there is no reliable percentage of remaining work.

The intended operating system is **custom Linux-based TV firmware**, built
around the vendor-compatible Linux 3.18 kernel work in this repository. The
replacement prototype currently boots diagnostic userspace and displays owner
graphics. A usable TV interface, reliable audio/playback and independent startup
are later acceptance milestones. Android TV and Android app compatibility are
not implemented by this Linux port; they would require a separate platform port.
The existing TV-local Home on stock firmware and the replacement-kernel prototype
are distinct results.

Use the [main README](../README.md) for the project scope and the [current handoff](owner-kernel-handoff.md) for the latest checkpoint. Detailed progress documents retain earlier experiments; their historical sections can describe limitations that later sections resolved.

The latest local [capture/lifetime checkpoint](mg186-mute-capture-lifetime.md)
joins all 54 mute-preparation reads under one deadline and builds a separate
stock module that can retain the logger and factory driver while an ordinary
device FD remains open. Its source, ARM exports and scoped ABI are checked
offline. It has not been loaded on the TV; driver/DMA state and physical
retention remain separate questions. The resumed goal keeps new work local.

The next [held-preparation result](evidence/mg186-held-preparation-2026-11-30.json)
now carries that same session through actual package assembly and final file
verification. It also fixes an observed preparation incompatibility: the old
metadata helper capped reads at 4 KiB, below the full 5,760-byte table. A public
8 KiB reader passes host and ARM syscall models; its production device path
remains untested.

The subsequent [sealed-reader checkpoint](mg186-sealed-readers.md) completes
the RAM/register builds and holds immutable copies of all four reviewed
readers across capture and package preparation. Linux tests execute benign
fixtures; ARM checks inspect the real reader copies without executing them.
The records distinguish copy digests from source-path observations. Complete
memory inventory and recovery integration remain open, and all new work stays
local under the resumed goal.

The following [result verifier](mg186-mute-result-verification.md) interprets
saved RAM/USB mute reports and recovery observations. It distinguishes a
loaded module from passing digital checks: the module deliberately remains
loaded after a failed assertion to preserve retained ownership. The verifier
binds saved evidence to the package and run, while leaving acoustic mute,
watchdog causality and authenticated kernel identity unproved.

The latest [handoff DMA review and USB queue component](mg186-handoff-dma-and-qmu.md)
addresses an ordinary-RAM protection gap: USB, Ethernet and MMC DMA allocations
are not all represented by the framebuffer pool inventory. The candidate USB
driver's stop callback only logs. A new bounded QMU stop core passes 958 host
and ARM kernel-object cases and matches 30 completing factory instruction
traces, while refusing five modeled always-active queues at its configured
limit. It has no live backend and proves neither DMA drain nor handoff readiness.
The next work resolves ordinary USB DMA and controller ownership. All changes
remain local; that component checkpoint had no TV access.

The following review traces normal USB removal through transfer cancellation
before that final stop callback. It supports the ordinary DMA release's
synchronous-abort software contract while exposing QMU callback and unbounded
wait ordering that still needs integration. A separate
[recovery-status collector](mg186-mute-result-verification.md#subsequent-recovery-status-acquisition-component)
passes 20 groups in each Python mode. Its five fixed reads verify only a
consistent return-to-stock status snapshot; they do not recover diagnostic logs
or prove the watchdog caused the reboot.

The [ordinary DMA abort core](mg186-handoff-dma-and-qmu.md#ordinary-dma-abort-implementation)
subsequently adds the exact candidate register ordering with bounded callbacks,
including conflict refusal instead of a factory panic. It retains every resource
on success and failure. Host and exact kernel-object models pass 2,168 cases;
controller ownership and a live handoff adapter remain separate requirements.

The next [controller-wide review](mg186-usb-controller-ownership.md) identifies
why that separation matters: endpoint writes can precede admission rejection,
driver timers can recreate QMU state, and platform unbind frees rings before
core teardown. A static watchdog review also identifies the stock counter
feeders, which prevent simply moving watchdog arming earlier. The selected next
route instead runs bounded raw operations after the loader's existing CPU stop,
interrupt masking and watchdog arm. It needs prebound lifetimes/mappings and
must retain resources and remain terminal on failure; no live backend is added.

The following [terminal-entry implementation](mg186-terminal-entry.md) strengthens
only the generated low-memory loader. It requires PM exclusion and the preferred
CPU-offline API, checks CPU0 affinity and the final masked online state, and
keeps successful entry terminal even if the C jump call returns. The actual
GCC 4.8 module builds; its allocation and entry paths are checked under explicit
ARM service models. Precommit failure can leave affinity/offlining/mapping state
changed, and the offlining API can block before the watchdog is armed. This is
an entry contract for the next USB integration, not a physical DMA-stop result.
See its [pinned evidence](evidence/mg186-terminal-entry-2026-11-30.json).

The subsequent [USB aggregate executor](mg186-usb-terminal-sequence.md) reuses
both bounded primitives and applies one deadline to the supplied sequence,
including transitions between controllers. It rejects contradictory plans and
retains partial results on failure. Its 201-case matrix passes host builds and
the exact aggregate/child kernel objects under QEMU. Those checks supply time
and reporting behavior; a terminal-safe clock, hardware observations, mappings
and complete peripheral coverage still need integration. It is not yet called
by the loader, and no TV operation or deployment occurred.

The following [terminal clock adapter](mg186-terminal-clock.md) addresses the
clock dependency with a resolver tied to the archived stock function bytes and
actual selected-reader slot. It freezes a supported physical reader and cached
rate, then rejects backward ticks and arithmetic overflow. Host and actual ARM
clock/USB models pass 154 cases, including the real kernel division helper;
64 compiled resolver cases pass with a synthetic cached rate and no counter
instruction executed. Runtime access and counter continuity remain open. The
next work is actual device/mapping/lifetime binding and hardware plan acquisition.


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

The [current mute-workflow evidence](evidence/mg186-mute-workflow-2026-11-29.json), [logger-allocation evidence](evidence/mg186-ram-log-allocation-2026-11-29.json), [terminal-resident evidence](evidence/mg186-terminal-resident-2026-11-29.json), [host-reader/lane-core evidence](evidence/mg186-read-stop-2026-11-29.json), [owner callback evidence](evidence/mg186-owner-read-2026-11-29.json), [preceding APROC protocol evidence](evidence/mg186-aproc-protocol-2026-11-29.json), [mute checkpoint](evidence/mg186-audio-mute-2026-11-29.json), [clock-startup evidence](evidence/mg186-audio-pll2-2026-11-29.json) and [preceding physical/APLL1 checkpoint](evidence/mg186-audio-checkpoint-2026-11-29.json) record source and archived-proof hashes, test counts, physical observations and their limits. Hashes identify those artifacts; they do not make the separately held archives available to readers.

## Read the evidence labels first

Throughout this guide:

| Label | Meaning |
| --- | --- |
| **Verified on TV** | An observation from the tested physical TV, with its scope stated. |
| **Verified offline** | Source tests, compilation, or execution of ARM instructions with explicit models for hardware/services. |
| **Open** | A requirement that neither of those observations has established. |

A successful build is not a successful boot. A framebuffer readback is not an observed picture. An ALSA sound card is not audible playback. A clock count is not automatically a valid measurement. These distinctions explain why the project advances in small, separately observable steps.

## 1. Understand the root/bootstrap boundary

**Verified on TV:** the original sequence reached an app-session IPC service, demonstrated a bounded file write, enabled the existing SSH daemon, authenticated as root, and replaced factory-password access with owner-key-only access. An optional SSH package survived full reboots. The native Home dashboard, startup customization, streaming applications and phone casting were also tested on stock firmware. Those stock-firmware playback results are separate from the owner-kernel audio work.

The [verified root sequence](verified-root-sequence.md) explains the service behavior and package persistence. The important dependencies are:

1. The TV's own app environment supplied the application session. A router brand or permanently running computer was not the source of root access.
2. Enabling SSH and authenticating to SSH were separate achievements. The first login used a locally validated factory credential. That credential is intentionally absent from this repository.
3. Each owner needs their own client authorization and server host keys. A prebuilt SSH package containing someone else's private keys is not a distributable installer.
4. The proposed credential-free package bootstrap has not been demonstrated end to end on a stock TV.

Consequently, this repository is **not a public one-command root or firmware installer**. Readers without that initial-access prerequisite can still reproduce the public offline work below. See [TV-local Home](tv-local-home.md) for the customization layer.

**Open:** root does not grant vendor signing authority or establish that a modified complete firmware image will boot. The investigation found multiple verification stages; decrypting an update or recalculating a checksum does not satisfy them. The [full firmware investigation](full-firmware-access.md) describes the observed checks and the unverified recovery paths. No bootloader unlock or general flashing procedure is implied here.

## 2. Get an observation channel before attempting a new kernel

The development route uses a rooted, running stock kernel to hand off to an owner-built image in RAM. The [handoff source and notes](../tools/owner-handoff/README.md) describe the mechanism. This bypasses neither the independent cold-boot problem nor the need to understand the stock kernel's execution environment.

The useful progression was:

1. Confirm that a small owner-written module can load, log and unload on the matching stock kernel.
2. Establish CPU offlining and a controlled reset transition.
3. Add markers that distinguish the loader, the MMU-off shim, decompression, kernel entry and the Linux console.
4. Reserve a real RAM allocation for the log and recover it promptly after a pre-armed watchdog restores stock.
5. Add a minimal PID 1 and a second log destination on an explicitly identified USB volume.

**Verified on TV:** an owner-built kernel reached PID 1, wrote its expected USB completion marker, and returned to stock through the watchdog. Later trials recovered matching RAM and USB logs. The [boot-log history](mg186-boot-log-progress.md) shows how those conclusions were reached.

Early failures were informative. An absent marker did not prove that Linux had crashed: the logger's memory could have been overwritten, the transition might not have reached it, or the decompressor mapping could have been wrong. The work therefore separated reset-only controls from kernel tests and checked decompressed output before trusting a later branch. The decompressor's execution mapping also had to cover the actual staged image rather than an assumed smaller extent.

The later [zero-base layout](mg186-zero-base-layout.md) keeps kernel text above a protected low-memory region while restoring the address arithmetic expected by the factory driver. This fixed a concrete mismatch; it did not make the entire driver compatible automatically.

**Open:** this is a temporary warm handoff from working stock firmware, not an autonomous cold boot. A watchdog recovery in these trials is not proof of recovery from every possible early-boot failure. Completed images contain per-boot memory/log bindings and are evidence artifacts, not reusable launch packages. This tutorial intentionally supplies no copy-and-paste handoff command.

## 3. Bring up an inherited display, then verify the actual panel

The stock framebuffer metadata described a graphics pool, not necessarily the active scanout. The work decoded the live OSD descriptors, validated three distinct surfaces, reserved their descriptor table, and registered a small inherited-framebuffer interface. It did not reprogram panel timing.

**Verified on TV:** three 1920×1080 framebuffers registered and passed **51 pixel checks**. In a separate observed trial, the owner saw color bars and `OWNER KERNEL` text on the physical panel. The zero-base kernel later passed the software display checks and recovered automatically; its panel was not separately observed in that trial. See [display progress](mg186-owner-display-progress.md) and the [display implementation](../tools/owner-display/README.md).

Two failures illustrate the approach. An ARM variadic-syscall argument-size error prevented module loading before drawing. A changing descriptor bit then caused a strict comparison to stop another trial. Only after the exact factory getter identified that bit as interrupt status was it excluded from that comparison; bounds, layout and overlap checks remained.

**Open:** inherited output does not establish cold panel initialization, HDMI input switching, ongoing controls or audio. Descriptor addresses can move between boots, so an earlier successful address is not a current reservation.

## 4. Treat factory-module compatibility as several separate questions

An ARM module may match version metadata yet fail because a call cannot reach relocated kernel text. The [module tools](../tools/owner-modules/README.md) handle that specific branch-range problem with full-address call veneers while preserving module sections and unwind information. Source-built modules can use the matching long-call build option.

**Verified offline:** the work executed the actual owner-kernel relocation code and checked selected binary structure layouts and call behavior. See [factory-driver compatibility](mg186-factory-driver-compatibility.md) and [module progress](mg186-owner-module-progress.md).

Resolving a symbol name is not enough to validate its arguments, memory ownership, lifetime or side effects. Missing factory imports represented by synthetic addresses in an emulator are explicitly test scaffolding; they are not replacement hardware providers and were not installed as success stubs on the TV.

## 5. Build audio from small contracts

The factory ALSA module is a front end. Its backend initializes the audio processor, owns buffers, feeds PCM, maintains caches and communicates through mailboxes. Reproducing card registration alone cannot provide that backend.

**Verified on TV:** the original matching sound module registered on the stock kernel and was inspected through ALSA control devices, then unloaded. That check opened no PCM playback stream and established no owner-kernel audio output.

**Verified offline:** the public implementation now separates the following responsibilities. The [audio README](../tools/owner-audio/README.md) contains the contracts and individual build commands; the [audio progress history](mg186-owner-audio-progress.md) records the evidence.

| Layer | Public source | What the implementation establishes |
| --- | --- | --- |
| PCM packing and producer flow | [mix_transport.c](../tools/owner-audio/mix_transport.c), [pcm_flow.c](../tools/owner-audio/pcm_flow.c) | Stereo S16_LE packing into the observed three-bank layout, bounded producer progress and explicit cache/consumer callbacks. |
| Mailbox and controls | [aproc_mailbox.c](../tools/owner-audio/aproc_mailbox.c), [aproc_controls.c](../tools/owner-audio/aproc_controls.c) | Bounded posting, selected control operations and descriptor/notification validation. A queued command is not an acknowledgement. |
| DSP image and memory | [aproc_container.c](../tools/owner-audio/aproc_container.c), [aproc_image.c](../tools/owner-audio/aproc_image.c), [aproc_memory.c](../tools/owner-audio/aproc_memory.c) | Container validation, the observed block transformation and checked address planning. The proprietary DSP image is owner-supplied. |
| Startup orchestration | [aproc_boot.c](../tools/owner-audio/aproc_boot.c), [aproc_prepare.c](../tools/owner-audio/aproc_prepare.c), [aproc_events.c](../tools/owner-audio/aproc_events.c) | Bounded state transitions and evidence reports, with real mute, hold, release and notification services still required from a backend. |
| Linux ownership and transfer | [RAM owner implementation](../tools/owner-audio/kernel/aproc_ram_owner.inc), [aproc_io_linux.c](../tools/owner-audio/aproc_io_linux.c), [aproc_irq_linux.c](../tools/owner-audio/aproc_irq_linux.c) | Explicit claims, transfer ordering and IRQ lifetimes under documented ownership assumptions. |
| Clocks and APLL1 | [aproc_clock.c](../tools/owner-audio/aproc_clock.c), [aproc_clock_diag.c](../tools/owner-audio/aproc_clock_diag.c), [aproc_clock_linux.c](../tools/owner-audio/aproc_clock_linux.c), [aproc_pll.c](../tools/owner-audio/aproc_pll.c) | Separate strict observation, raw diagnostics, Linux meter ownership and bounded APLL1 programming logic. |

Memory ownership required more than choosing a plausible address. The DSP workspace exceeds the ordinary contiguous allocation available in this kernel. The [DTB builder and reservation work](../tools/owner-audio/README.md#fresh-boot-reservation-and-no-map-failure-handling) request a boot reservation and address a failure path that could otherwise publish a pool still belonging to ordinary RAM. A passing geometric fit check does not prove that a boot allocation succeeded.

Other deliberate changes from factory behavior include refusing a mailbox write after timeout and bounding meter polling that the factory could perform indefinitely with interrupts disabled. Matching the successful instruction sequence does not require copying unsafe failure behavior.

## 6. Separate the physical clock diagnostic from clock readiness

**Verified on TV:** the dedicated one-shot owner-kernel diagnostic completed the observed factory meter sequence for APLL1. It began with control `0x80000200`; divider/window/source writes preserved bit 31. A reset request was followed by `0x00000300`, start produced `0x00008300`, and completion was observed as `0x80000300` after **53 polls**. One counter read returned **12,583**. The surrounding control reads agreed.

The final flagged state made release return `-EBUSY`. The module retained ownership until the watchdog restored stock, with matching RAM/USB logs and recovery in approximately **94 seconds**. No audio startup, PLL programming or unmute occurred in that trial. The public entry points are [clock_diag_probe.c](../tools/owner-modules/clock_diag_probe.c) and [clock_diag_init.c](../tools/owner-modules/clock_diag_init.c); the [physical diagnostic record](mg186-owner-audio-progress.md#november-29-continuation-physical-bounded-clock-diagnostic-completed) explains its scope.

**Verified offline:** factory arithmetic maps that count to **147.457 MHz** using its 24 MHz reference assumption and 2,048-cycle window. This lies within the active APLL1 initialization interval, **147.156–147.756 MHz**, inclusive. The inspected factory meter readers poll bit 15 and use the count without interpreting bit 31. The factory's “Calibration FAIL” message follows a frequency-range comparison, not a test of that status bit.

**Open:** the configured header names bit 31 `CALI_FAIL`, but its name alone does not settle polarity, reset/acknowledgement semantics or sample validity. A plausible count and a clear/reassert transition do not prove freshness or PLL lock. The strict observer therefore remains conservative. Diagnostic completion is not permission to use its result as a validated clock-readiness callback.

The Linux mutex, resource reservation and module pin protect cooperating callers and lifetimes. They do not revoke static register aliases or establish that unknown firmware cannot access the same hardware. The physical diagnostic used a dedicated boot profile and restricted module/CPU configuration; its authorization does not extend to unrelated PLL registers or normal full-system operation.

A subsequent byte search of all regular files in Panasonic's matching-family [EUIDTV19M Linux and U-Boot packages](https://ospo.panasonic.com/oss/tv/EUIDTV19M.html) found declarations but no matching named meter consumer that resolves bit 31. This is a bounded search of those archives, not proof that a specification does not exist. The factory's 32-bit `count * 24000` also wraps above 178,956; that software arithmetic limit must not be confused with the hardware counter width.

**Correction to an earlier private research note:** APLL2 does not have one universal target. Default Fs5 uses the same 147.456 MHz nominal target as APLL1; 135.4752 MHz belongs to alternate Fs4/7 paths. Changing meter selectors from 3 to 5 therefore does not predict different counts. Equal readings alone cannot diagnose stale data. The original archive remains intact with an additive erratum; no physical test was based on the mistaken generic target.

## 7. Default audio-clock startup, offline only

The new [APLL1 contract](../tools/owner-audio/aproc_pll.h) and [implementation](../tools/owner-audio/aproc_pll.c) reproduce the default factory APLL1 setup and divider sequence. They preserve unrelated bits in fresh reads, make at most three programming attempts, request at least a 1 ms settling delay, and accept only a validated source-3 frequency within the inclusive factory band.

**Verified on TV:** two read-only reads during the same boot returned chip-identification word **`0x58860002`**. The temporary helper was removed afterward. The factory's full-word chip check selects the normal APLL1 branch for that value; this identity observation did not program a PLL or demonstrate its readiness.

**Verified offline:** the first APLL1 checkpoint used 69 factory ARM cases and 143 comparisons against its linked Image. The [APLL2 and combined startup implementation](../tools/owner-audio/aproc_pll2.c) extends that work: **124 factory cases** establish the default path, and **414 comparisons** execute the actual code from that checkpoint's kernel Image. That build linked 21 audio components without an automatic audio initializer. Its public suite also passes 3,791 cases under host sanitizers and ARM32 userspace emulation.

The failure policy intentionally differs from the factory wrapper: the factory continues to divider setup even after failed initialization, whereas the owner implementation stops. Only a valid out-of-range observation authorizes another attempt. Errors do not trigger rollback, release, unmute or processor start.

Default APLL2 startup now includes its observed HDMI sigma-delta programming, delays and divider. Factory initialization establishes three digital-bank offsets, but the caller must identify and own the correct bank. The standalone API reports Mclk enum 5 as a skipped divider; the combined startup rejects that configuration before any callback. After both PLL operations succeed in the same call, the combined entry applies the observed shared routing. Errors stop immediately and preserve separate partial reports. The explicit pulse is not automatically cleared after a failed operation.

The shared-routing check deliberately replaces two factory byte reads with one aligned read from an already-readable register word, and refuses unexpected selected fields before downstream writes. These differences are recorded in the comparison contract. APLL2's frequency expectation depends on its parameter: the implemented default Fs5 path uses 147.456 MHz, while alternate Fs4/7 paths use 135.4752 MHz. Those alternate paths and runtime rate changes remain future work.

**Open:** there is no physical PLL backend yet. It must establish real register ownership, independent mute, held/quiescent consumers, bounded callbacks and an overall deadline. Its measurement callback must solve the unresolved status/freshness problem independently. Returning success from a test guard or supplying a favorable integer is useful for software tests, not evidence that these prerequisites hold on the TV.

## 8. Establish a bounded mute-control path

Start with the board configuration and the exact GPIO implementation. The archived factory software requests GPIO205 low for amplifier disable and GPIO211 high for codec mute. These are PDWNC bits 5 and 11; treating their GPIO numbers as register bit numbers would target the wrong fields.

**Verified on TV, read only:** three snapshots in one stock boot showed both pins already routed as GPIO outputs. GPIO205's latch and input sampler read 1; GPIO211's read 0. The chip word was `0x58860002`. The temporary reader was removed. This establishes the stored stock configuration, not exclusive pin ownership or successful mute.

The [Linux mute adapter](../tools/owner-audio/aproc_mute_linux.h) is a deliberately narrow diagnostic. It checks the exact dedicated profile, one online CPU and the audited USB GPIO arrays, claims/maps the five-word register span, and admits at most one attempt per lease. It holds the kernel's common BIM spinlock across all reads and writes. This matters because USB power GPIO213 shares some register words: separate private locks would not prevent lost updates to neighboring pins. Unlocked vendor query/pinmux paths must be excluded by the boot profile.

Before writing, the adapter reads all five words and refuses unfamiliar routing or input direction. It then invokes the existing two-pin mute primitive, checking a 5 ms deadline around each MMIO access and preserving partial reports. A deadline cannot interrupt a stalled bus instruction. Any attempted write retains the mapping, resource claim and module pin until recovery, even when readback succeeds. There is no unmute, PLL programming or audio start operation.

**Verified offline:** 153 source-model cases pass ASan/UBSan and separate TSan; 196 cases execute the actual adapter, mute core, mutex, BIM spinlock, IRQ masking/restoration and MMIO instructions from the mute checkpoint's linked Image. The tests cover all 62 before/after-MMIO deadline boundaries. That build has 22 audio components, 58 global audio functions, 12 exported helpers and no audio initializer. Its old initramfs makes it an offline artifact, **not a deployable trial**.

**Open:** actual owner-kernel pin writes and their electrical/acoustic effect remain untested. The dedicated diagnostic profile and Linux lock do not exclude unknown firmware actors. A successful digital readback would still not make this a production startup guard. The next physical experiment needs fresh boot/USB/RAM-log bindings and the proven recovery path; it must not reuse any earlier trial package.

A later owner-attended preparation produced a fresh diagnostic Image and passed
156 compiled modeled cases, but stopped before handoff. The stock RAM helper's
32 high-memory allocations all fell outside the supported retained-log range;
the guard rejected them and released the memory. No mute or clock write took
place. The TV was returned to verified standby and temporary helpers removed
when the owner ended the test window. The next attempt needs a bounded
allocation policy matched to the stock memory layout, a complete range check
and fresh trial bindings.

The [new allocation profile](mg186-ram-log-allocation.md) resolves the software
layout issue explicitly: stock low memory ends where the old logger window
started. Its separate lower window fits both kernels' direct maps. The helper
searches at most 32 owned candidates without reclaim, retains one valid block
and releases all allocations on failure. Two captured allocation snapshots
and complete cached/uncached tag readbacks bind the receipt to the expected
boot. Compiled kernel checks support this address window; physical retention
and a newly bound mute-only trial remain untested.

The subsequent [package workflow](mg186-mute-package-workflow.md) assembled the
actual new kernel/decompressor with synthetic identities and captures. It checks
complete inputs, derives memory exclusions, reserves supplied audio ranges and
rechecks the emitted DT. Review also found two concrete gaps: a dry run frees
its staging allocation, and old ATAG compatibility can override the appended DT
from inherited RAM tags. A separate loader checks its actual allocation before
copying, and the new diagnostic build disables ATAG conversion. The complete
rehearsal must never be deployed. Fresh live collection, complete ownership and
recovery preparation remain open; no TV operation occurred in this checkpoint.

The [mute-only module, PID 1 and packer](../tools/owner-modules/README.md#one-shot-mute-diagnostic) are prepared offline. Another 156 cases execute the actual module init and backend after the real kernel relocator applies 22 relocations using seven genuine exports. The loader's surrounding lifecycle is modeled. PID 1 passes 17 failure/control-flow cases, the packer passes eight groups, and static ARM compilation succeeds. That earlier package had no fresh full Image. The later preparation above produced one, but never completed its launch bindings or ran it.

## 9. Follow a close acknowledgement to its actual meaning

The selected 578,048-byte prepared audio payload is raw ARM/Thumb code. That lets us inspect the firmware side of the close protocol instead of guessing from host function names. Firmware offsets and APROC-visible addresses must remain distinct from host physical addresses; copying an image into a host reservation does not establish its complete runtime address map.

**Verified offline:** command-4 dispatch callbacks for the inspected types write software state. Worker paths later send close acknowledgements and return to an open-command wait. The sender polls mailbox bit 0, writes three words and waits for the peer to clear the bit. Twenty-two instruction cases verify these bounded fragments with modeled RAM/mailbox behavior; they do not execute the full worker graph or establish hardware idle.

The follow-up [transfer investigation](mg186-audio-quiescence.md#firmware-side-close-and-transfer-investigation) distinguishes ordinary CPU copies into software/shared-memory rings from a separate address-driven audio-port mechanism. Another 29 instruction cases check these transfer boundaries. In modeled bank fixtures, the actual IRQ subhandler can program address pairs and enable control bits after the close callbacks. That demonstrates why the callbacks alone do not exclude rearming; it does not simulate the complete worker-acknowledgement lifecycle. The port's host address mapping, stop condition and outstanding-transfer completion semantics remain unresolved.

This changes the next research step: identify the specific port's mapping and disable/acknowledgement contract. Repeating a host semaphore wait or collecting another software “closed” flag would not answer that question. Proprietary payloads and disassembly stay outside the public repository; the evidence summary identifies the exact inputs and the scope of the findings.

The [next protocol checkpoint](mg186-aproc-stop-protocol.md) follows that lead. It executes CPU-map setup, selected complete close-cleanup/acknowledgement paths and all four host IRQ channels. Even after those five worker acknowledgements, the modeled IRQ path can rearm the ports. That closes the earlier callback-only coverage gap without claiming to recreate the entire prior worker history.

It also identifies an existing firmware four-word read command, which could reach local port registers without guessing a host alias. The factory host wrapper is unsuitable as a fresh reader: it requests a 1 ms scheduling delay, accepts stale/mixed responses, allows a count beyond four and shares its request channel with writers protected by a different semaphore. Both incoming firmware channels share the reply words. The next implementation needs complete ownership, justified read windows and a fresh-completion relation; copying the factory wrapper would preserve its missing checks. Its four sequential reads are not an atomic snapshot.

The [owner read-protocol continuation](mg186-owner-read-protocol.md) now adds
an actual 64-byte owner callback. It reads one word and commits an echoed
request ID after publishing the data, retaining the factory mailbox helper.
This is an offline extension for a matching owner host, incompatible with the
old four-word wrapper. It supplies a defined reply format; it does not by
itself supply physical visibility, request-slot admission or complete ownership.

The same continuation demonstrates why a stop request needs local IRQ
exclusion: an actual interrupt path can clear the lane-3 bit being polled and
then re-enable other lanes. A cleared software
flag or request bit alone remains insufficient evidence of drained hardware.

The [host-reader and lane-core continuation](mg186-owner-read-host-and-stop.md)
implements both bounded operations. The reader consumes each request ID before
possible writes, rejects stale or torn replies, and leaves successful reads in
`REPLIED` until an independent retirement check passes. Submitted errors poison
the session; late replies cannot authorize retry. Its public suite passes nine
behavior groups, 50 callback failures and 53 reentry checks per run. The new
kernel contains 23 audio components and 61 global audio functions, with the same
12 exported helpers and no audio initializer. It remains an offline artifact.

Sixteen paired cases also execute the actual new Image's reader and memory
helpers against the patched APROC IRQ paths, including partial publication,
other-channel overwrites and late completion after timeout. Their shared
mailbox, timing and admission are explicit models, so these tests establish
the software interaction without asserting physical bus visibility.

The lane core covers three banks and six lanes per bank; 967 sanitizer cases
and 62 comparisons to archived factory instruction traces pass. It reports
observed request-clear, not physical drain. The subsequent
[resident wrapper](mg186-terminal-resident.md) masks IRQ/FIQ, switches to an
owned stack and parks after success or failure, preserving exclusion from
the ordinary factory rearm paths. Thirty actual-ARM modeled cases cover entry,
lane operations, publication and terminal park. An early candidate hid loss of
interrupt exclusion by masking again before checking; the corrected version
observes the state first and reports failure.

Placement is part of that work. Two actual startup-prefix tests show why the
end of the loaded payload cannot be treated as free RAM. The proposed extension
uses an explicit suballocation beyond the known factory pool, with separate
staging, bounds and image identity. Actual SoC addressing/cache behavior still
needs proof. A terminal stop also needs a different host transition: a parked
IRQ handler may never reach its source acknowledgement, even after publishing
a result.

The resident is now a complete 128 KiB artifact with its own memory helpers
and a strict compound profile identifying both the patched base and extension.
The current host reader rejects the new base; a combined host profile and
separate physical staging backend remain to be implemented. The stop command
also cannot establish the conditions for its own first installation. That
requires a known state held from reset or a verified transition using code
already present in the running factory system. This first-start dependency is
separate from proving the new command under modeled execution.

The subsequent [prepared audio-image staging checkpoint](mg186-initial-audio-staging.md)
adds the actual Linux byte-transfer path: privately copy and hash both pinned
pieces, clear the arena, copy the already prepared base and separate extension,
then publish the shared words. Reusing the stock transform would corrupt the
prepared base; copying the extension before the clear would erase it. The new
selected legacy-DSP control helper preserves other bits in the shared bank but
does not prove CPU halt or drain. Thirteen modeled executions of the actual new
owner Image and 19 factory instruction cases support the offline checkpoint.
Its [evidence summary](evidence/mg186-initial-audio-staging-2026-11-30.json)
separates those checks from the still-unproved first installation and playback.

The next bounded preparation block adds a [RAM logger collector](../tools/owner-trial/README.md#collect-an-existing-ram-logger-allocation).
It reads an already prepared allocation through separately reviewed cached and
uncached readers, checks full-buffer contents and brackets the operation with
boot/allocation snapshots and reader-file hashes. Eighteen groups pass in both
normal and optimized Python; simulated input stays explicitly labeled rehearsal.
No TV connection occurred. Its result supplies only the logger part of the
capture; matching observations do not establish continuous ownership or recovery.
The [collector evidence](evidence/mg186-ram-log-collector-2026-11-30.json) records
that boundary. The owner now requests one block at a time, with a checkpoint
before further work.

The following [display/memory/USB collector](../tools/owner-trial/README.md#collect-display-memory-and-usb-context)
derives current driver addresses and checks selected relocated getter bytes
before following display metadata. It validates the memory map, entire OSD
table and fixed register set, then confirms the selected USB mount, ancestry
and marker across the observation. Twenty synthetic groups pass per mode;
24 separate byte comparisons use the real factory module. Neither is a new
TV test. The [evidence summary](evidence/mg186-tv-context-collector-2026-11-30.json)
retains that distinction. Joining both collectors into one bounded capture
session is the next preparation block; continuous ownership and launch/recovery
integration remain unfinished.

## 10. Reproduce useful work without private archives

The public tree contains the owner source, fixtures and regression tests. It does not contain vendor executable payloads, the proprietary DSP firmware, credentials, owner keys, raw device dumps or per-boot trial packages. The reported factory/linked-Image comparisons use separately archived matching inputs and evidence scripts; **their counts describe recorded results, not comparisons a fresh public checkout can replay without those inputs**.

The physical diagnostic sources also have additional build prerequisites: their PID 1 requires a generated `usb-log-run.h` containing fresh, locally verified USB-volume and run bindings, alongside the matching kernel/module build and boot profile. That generated header and a ready-to-run trial package are not supplied here. Reading those sources is reproducible; recreating a physical trial requires completing and validating those prerequisites separately.

You can run the portable source tests without a TV or firmware archive. The following examples use a POSIX shell, a C compiler with AddressSanitizer/UndefinedBehaviorSanitizer support, and Python 3. Start at the repository root, then remain in the audio directory for all commands in this subsection:

```sh
cd tools/owner-audio

cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror mix_transport.c test_mix_transport.c -o /tmp/test-mix
/tmp/test-mix

cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror pcm_flow.c mix_transport.c aproc_mailbox.c \
  test_pcm_flow.c -o /tmp/test-pcm-flow
/tmp/test-pcm-flow
```

These exercise CPU-memory packing and modeled mailbox/consumer behavior. They do not open a PCM device or play samples. Next, exercise the clock diagnostic, Linux adapter model and new PLL core:

```sh
clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
  aproc_clock_diag.c test_aproc_clock_diag.c -o /tmp/test-owner-clock-diag
/tmp/test-owner-clock-diag

clang -std=c11 -O1 -g -pthread -fsanitize=address,undefined -Wall -Wextra -Werror \
  aproc_clock.c aproc_clock_diag.c test_aproc_clock_linux.c \
  -o /tmp/test-owner-clock-linux
/tmp/test-owner-clock-linux

clang -std=c99 -O1 -g -pthread -fsanitize=address,undefined \
  -fno-omit-frame-pointer -Wall -Wextra -Werror \
  aproc_pll.c test_aproc_pll.c -o /tmp/test-owner-aproc-pll
/tmp/test-owner-aproc-pll

clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=address,undefined \
  aproc_pll.c aproc_pll2.c test_aproc_pll2.c -o /tmp/test-owner-apll2
/tmp/test-owner-apll2

python3 -m unittest -v test_reserve_dtb.py

clang -std=c11 -O1 -g -pthread -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=address,undefined \
  aproc_mute.c test_aproc_mute_linux.c -o /tmp/test-owner-mute-linux
/tmp/test-owner-mute-linux
```

The Linux-adapter test uses the public test platform, not a live Linux register mapping. The DTB tests construct their own fixtures. Keep assertions enabled. A test failure should be investigated as a source/toolchain/model issue; it is not a reason to try the code on hardware instead.

For an additional architecture check, the existing [audio test instructions](../tools/owner-audio/README.md) describe static ARM32 builds with Zig and execution under `qemu-arm`. Kernel objects need the exact configured kernel headers and matching build assumptions. Neither a host pass nor a QEMU pass substitutes for the physical checks above.

The [module README](../tools/owner-modules/README.md#one-shot-mute-diagnostic) also provides public commands for the mute PID-1 and packaging tests. Those use synthetic ELF inputs and modeled syscalls; no generated live header or TV is needed.

Readers with their own matching prepared APROC payload can now reproduce the
22-case CPU-map experiment using the public
[checker and commands](mg186-aproc-stop-protocol.md#what-this-enables-next).
Eight additional CLI tests need no payload and verify input rejection and
preservation of existing proof files. The checker uses Unicorn, models CP15
effects and records its runtime version; it does not operate the TV.

The new [owner callback patcher and tests](mg186-owner-read-protocol.md#reproduce-the-owner-patch-offline)
are also public. They modify only the pinned callback in a new local copy of
an owner-supplied payload. The assembly check needs Clang's ARM target; neither
the payload nor a TV connection is included or required for the guard tests.

The new [host-reader and lane-request test commands](mg186-owner-read-host-and-stop.md#run-the-public-tests)
need only a C compiler with sanitizer support. Their modeled callbacks make
failure and lifetime checks reproducible without the proprietary payload or
access to a TV.

The [terminal resident build, packager and checker commands](mg186-terminal-resident.md#reproduce-the-offline-checks)
add 26 structural build checks, 26 package guard tests and 16 checker CLI tests.
These suites need no proprietary firmware. The 30 instruction cases and 27
exact-package checks require the separately held matching inputs; the public
checker accepts owner-supplied files and never operates a TV.

The [mute-package and guarded-loader tests](../tools/owner-trial/README.md)
exercise the new offline workflow with synthetic byte fixtures. Thirty assembly/
filesystem groups and five source-generator tests pass in normal and optimized
Python; the C range checks pass sanitized and optimized builds. Actual ARM
decoder/head/loader and new-kernel mute checks are separately archived, with
their specific models listed in the [workflow findings](mg186-mute-package-workflow.md).

Readers with their own matching extracted files can also reproduce the read-only [NFSB header verifier](full-firmware-access.md#reproduce-header-verification-offline). From the repository root:

```sh
python3 tools/verify_nfsb.py --kernel kernel-uncompressed.bin root.bin 3rdp.bin lrfs.bin
```

Those filenames are input placeholders, not files shipped here. The verifier deliberately pins the supported kernel. Passing verifies the inspected header signatures; it does not sign an image, validate the entire boot chain or authorize a flash operation.

## 11. Remaining work and lessons to carry forward

Default APLL1/APLL2 programming, shared routing, a dedicated Linux mute diagnostic, the owner host reader, bounded lane requests and terminal APROC resident are now implemented offline. Physical integration still requires a verified production mute path, complete register ownership and processor/port quiescence, plus a justified measurement policy. The [stop-path investigation](mg186-audio-quiescence.md) identifies specific input controls and firmware port accesses but no complete transaction-drain acknowledgment. ALSA STOP, software flags and cleared enable bits do not supply that missing guarantee. Integration must connect reservation, ordered image transfer, IRQ handling, processor release and fresh boot acknowledgement before PCM can become a physical playback test. The first audible test still needs independently controlled routing and quiet output; small PCM amplitudes alone do not constrain startup transients or amplifier state.

Beyond audio, dependable replacement firmware needs complete device operation, HDMI and user controls, sustained stability, recovery that covers the intended failure cases, and an independent persistent boot strategy. None follows automatically from the successful RAM display demo.

The most reusable lessons are:

- Give each stage its own observable result. Loader markers, decompression output, Linux logs, PID-1 completion, pixel checks and a person's panel observation answer different questions.
- Preserve the first failure and partial evidence. A later favorable read must not erase an uncertain write or an ownership problem.
- Verify actual instructions and layouts when source families differ. Names, exported symbols and matching version strings can conceal incompatible behavior.
- Reserve memory through the real allocator and retain ownership across failure. An address that looks unused is not an allocation.
- Use bounded waits and deliberate failure behavior. The factory's successful sequence is evidence; its indefinite waits and continuation after failure are not requirements to reproduce.
- Keep historical boot bindings as history. Fresh RAM allocations, live descriptors and recovery checks are part of each authorized physical trial.
- Follow both ends of a message protocol. A host wait, a firmware acknowledgement, interrupt cleanup and actual producer completion can be four different events. Record what each proves.

To contribute, begin with a reproducible public source test or a narrowly scoped contract review. State the tested layer, inputs, compiler and assumptions, then link the exact source revision. Report hardware observations separately and omit private payloads, credentials and device-specific identifiers. That makes the project useful to another reader without turning an incomplete research checkpoint into an installation promise.

## 12. Maintain this tutorial at each checkpoint

Follow the [checkpoint publication procedure](owner-kernel-handoff.md#checkpoint-publication-procedure). Update the current state, evidence index and handoff together; label physical results separately from models; record corrections without erasing the earlier evidence; and verify the public commands and links before publishing. Report completed milestones and remaining physical work; passing test counts do not measure overall completion. Keep credentials, proprietary payloads and per-boot bindings out of the publication.
