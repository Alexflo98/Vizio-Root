# USB resource binding before terminal handoff

This page records the offline preparation lifecycle coordinator. It does not
acquire Linux resources on the TV, read USB registers, or run a handoff. The
subsequent [Linux adapter](mg186-usb-linux-binding.md) has passed its compiled
ARM build/models and a live PM-held diagnostic for selected slot 1, mask `2`.
Its references and locks were released, cleanup was confirmed and the helper
removed. A separate earlier [read-only diagnostic](mg186-usb-profile-diagnostic.md)
passed its selected driver/static-map checks on the TV and completed cleanup.
Only platform slot 1 was observed. Any later preparation still needs fresh
admission; absent slots do not prove omitted hardware idle. Complete coverage
and terminal integration remain offline work.

## Why preparation needs separate lifetime checks

The archived candidate module is named `mtk_hcd`; its platform devices use
`MtkUsbHcd`. The candidate exposes three controller slots, but its init routine
always skips slot 2. Slots 0 and 1 can also be excluded by configuration.
A slot count therefore does not establish registered device presence or complete
physical-controller coverage. Missing devices must not be treated as idle.

The candidate platform device objects reside inside the module allocation. Its
release callback only logs. A device reference alone cannot retain that module
storage. Preparation must pin the module before looking up devices, then hold
each device mutex to prevent normal unbind, and retain each HCD allocation.
These holds have separate roles; none preserves a coherent transfer snapshot or
stops DMA, timers, submissions or interrupts.

The candidate also puts a **virtual** controller base in `hcd->rsrc_start`.
It must not be treated as a physical address for a new mapping. The mapping
route uses the actual OF node and resource index 1, checked against the admitted
profile. The source-family MAC aperture is `0xf0050000`, size `0x4000`; this is
an expected range in this original checkpoint. A later read-only follow-up
confirmed that the current device-tree resource description matches; the binder's
kernel OF conversion subsequently passed in the separate PM-held diagnostic.
The subsequent [mapping review](mg186-usb-module-profile.md) corrects the
initial allocation assumption: stock ioremap can reuse a permanent static mapping
that covers this aperture. The returned handle may represent an owned dynamic
alias or a verified static mapping; cleanup must match its actual provenance.
Neither kind establishes exclusive hardware ownership.

## Implemented lifecycle

[`usb_binding_prepare.c`](../tools/owner-handoff/usb_binding_prepare.c) accepts
an expected mask selecting slot 0, slot 1, or both. It derives ascending IDs,
checks all required operations before consuming the attempt, and copies the
callback table into caller-owned state. The sequence is module pin/profile,
device lookup/trylock/HCD binding for each expected slot, then resource validation
and an owner mapping. Missing or busy devices fail the attempt.

The core checks nonnull transferred handles, distinct device/HCD/controller/
register bindings across slots, candidate endpoint/channel counts, and aligned,
overflow-free aperture geometry. The callbacks must supply the actual module,
structure/backlink and OF-resource checks; these are not implemented by a
success flag in the coordinator. No private structure offset is dereferenced.

A callback that returns a nonnull acquisition handle transfers one owned
reference even if it also returns an error. This explicit contract allows
partial acquisitions to be unwound. A duplicate pointer can still represent two
acquired references, so rejection releases both references rather than silently
deduplicating them. Device locks are acquired only once per accepted device.

Failure releases the owner mapping, HCD references, device locks/references in
reverse order, then the module reference last. The exact failure stage, ID and
callback error remain recorded. Success retains everything until an explicit
preterminal release or one-way terminal retention transition. Terminal retention
refuses all subsequent cleanup through this API; it does not establish CPU
exclusion, perform a controller operation or certify launch readiness.

The callback table, context and state must remain valid and exclusively owned;
callbacks cannot reenter these APIs. Preparation can schedule, but the later
terminal executor cannot. No timeout guarantee is asserted for Linux preparation.

## Planned runtime profile check

The candidate's retained GNU build ID is
`1b78bcfcf569dc0649cea11b05c6408f5603145c`. The offline review identifies
stock module section/note metadata that can supply retained addresses without
opening sysfs files. A future Linux adapter must pin a live module after its
initialization has fully finished: `MODULE_STATE_LIVE` alone is insufficient,
because the kernel publishes that state before disposing of init storage.
Require the init pointer and size to be cleared under the module mutex.

The proposed small compatibility profile covers the retained probe routine,
controller-count/device getters and static HCD driver descriptor: 1,852 bytes
with 46 relocation words. Relocations must be resolved and compared, not
ignored. Section metadata contains addresses, not section lengths; candidate
extents need overflow-safe bounds checks against the retained module allocation.
Discarded init-section addresses must never be dereferenced.

A matching build ID and selected retained code are scoped compatibility checks,
not authentication of the entire module or proof of its discarded init path.
Live mappings and HCD backlinks still need separate validation. None of these
runtime checks is implemented or executed by the portable coordinator.

## Validation and reproduction

The final host sanitizer build, optimized `-DNDEBUG` build and actual GCC 4.8
kernel-object model each pass **150 cases / 9,740 checks**. The matrix injects
an error at every acquisition boundary for all three masks, with positive and
negative errors and partial handle transfers. It also checks malformed/aliased
outputs, reverse cleanup with locks still held at each HCD put, copied callback
lifetime, invalid/spent state preservation, and terminal cleanup refusal.

Run the portable host checks from the repository root:

```sh
cc -std=c99 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
  tools/owner-handoff/usb_binding_prepare.c \
  tools/owner-handoff/test_usb_binding_prepare.c -o /tmp/usb-binding-tests
/tmp/usb-binding-tests
cc -std=c99 -Wall -Wextra -Werror -O2 -DNDEBUG \
  tools/owner-handoff/usb_binding_prepare.c \
  tools/owner-handoff/test_usb_binding_prepare.c -o /tmp/usb-binding-tests-opt
/tmp/usb-binding-tests-opt
```

The ARM check compiles the actual coordinator against the prepared MG186 kernel
headers, with warnings treated as errors and a 1 KiB frame warning limit. That
object runs under Linux-user QEMU with modeled callbacks. Its sole undefined
symbol is the compiler unwind helper. The prepared config differs from the
archived stock config in six explicitly recorded options; this is not a claim
of an exact stock-config build. No Linux lookup, reference operation, lock,
ioremap, private-field read or MMIO access is executed by these models.

The [evidence summary](evidence/mg186-usb-binding-2026-11-30.json) pins the final
sources, model results, build object and retained private research archives.
The earlier ARM run passed 150 cases / 9,540 checks; it is preserved separately
and superseded by the final harness with 200 additional lock-held assertions.
Private archives and proprietary candidate inputs are not included in a clone.

## Integration boundary

The generated loader already acquires the PM mutex. Resource preparation must
run inside that actual held phase before CPU offlining; a separate PM acquisition
would conflict with the existing guard. The coordinator does not take the PM
mutex and does not accept an ownership boolean as evidence of exclusion.

Module identity must be checked before candidate-private HCD offsets are read.
A matching module/device name is insufficient. The separate retained-profile
checker implements the metadata and selected code checks; its profile-only
diagnostic and the later PM-held binding diagnostic each passed on the TV.
Those observations do not replace fresh admission for a later retained binding.

The selected terminal route retains resources after interrupt masking and any
attempted controller operation. It cannot unwind through ordinary driver
callbacks or resume stock operation after partial terminal writes. The shared
USB executor and stock counter adapter remain separate components and are not
called by this coordinator or the loader.

Complete controller coverage, bounded hardware observation, QMU reserved-channel
handling, other peripheral DMA contracts, physical watchdog/mute verification,
and owner-kernel speaker playback remain open. All new work is local.

The later retained-profile checkpoint updates only the coordinator header's
mapping-lifetime comments to admit that verified permanent-static case. Its
executable code and all non-comment declarations remain unchanged; the original
150-case evidence identifies the earlier frozen header copy. The subsequent
[Linux binder](mg186-usb-linux-binding.md) supplies actual runtime classification;
its reversible PM-held slot-1 diagnostic passed separately. That live result
does not change the scope of the original portable-model evidence.
