# Preparing the built-in xHCI controller

The separate `xhci-mtk` host identified by the
[read-only controller inventory](mg186-usb-controller-coverage.md) now has a
preparation-only Linux adapter. Its three linked ARM objects pass **191 modeled
cases plus one positive baseline**. Its reversible diagnostic subsequently
[passed on the TV](mg186-attended-checks-2026-11-30.md). The later generated
loader integration is checked offline; no physical controller halt or launch
using that new path has occurred.

## Retained stock profile

This driver is built into the stock kernel, so there is no loadable module to
pin. The profile checks 13 exact symbols, 3,045 retained bytes across five ranges,
and 15 selected stable platform/HCD-driver fields. Three code ranges cover the
retained probe, generic setup and driver initialization routine. The remaining
ranges cover the driver name and OF match table. The checker reads these bytes;
it does not execute the driver routines.

The archived Image contains zeros in the HCD-driver table before boot-time
initialization. The offline generator therefore derives its selected expected
runtime fields from the pinned initializer and overrides. Discarded init memory
is never a live read target. Registered mutable driver fields are excluded.
This is a scoped compatibility check, not whole-kernel authentication.

Generate the required private include from the matching owner-supplied inputs:

```sh
python3 tools/owner-handoff/generate_xhci_profile.py \
  /path/to/pinned/kernel-uncompressed.bin \
  /path/to/pinned/factory-kernel.kallsyms \
  /path/to/new-private/xhci_profile_data.inc
```

The generator refuses changed inputs and an existing output. Select that include
with `OWNER_XHCI_PROFILE_DATA` when compiling. Generated vendor bytes remain
private; there is no unchecked or generic-profile fallback.

## A source-family layout difference

The prepared headers compile `sizeof(struct xhci_hcd)` as **0xab8**, while the
archived boot override uses **0xac0**, producing an actual HCD private-size field
of **0xac4**. Archived setup instructions store an additional U3MAC pointer at
xHCI offset `0x1c`; the corresponding field is commented out in the available
family header. Later cached-register offsets also differ.

The adapter does not substitute the header's full structure for the live object.
It uses only the first four independently instruction-confirmed words: main HCD,
shared HCD, capability pointer and operational pointer. The exact archived
private allocation size is checked separately. Generic Linux device/HCD offsets
are verified against compiler-derived layout constants and typed build assertions.
No later private fields or ring structures are decoded.

## Lifetime and resource checks

The caller must genuinely hold the stock system PM mutex in a scheduling-allowed
preparation phase, and exclusively own zero-initialized state and its code.
Preparation is consume-once:

1. Check the built-in profile and stock service addresses.
2. Find the selected platform device and keep its reference; try its device
   mutex once without waiting.
3. Validate the locked device's driver and wrapper, then the primary generic
   HCD before taking its extra reference. The xHCI object is embedded in the
   primary HCD's private area; it is not a primary-private pointer indirection.
4. Validate and retain the shared HCD, including both controller backlinks,
   generic peer links and the shared-private pointer to the same xHCI object.
5. Check the actual device's OF node and resource index 0, the primary HCD's
   register/resource observations and the permanent static mapping metadata.

The source's wrapper device pointer may legitimately be NULL, and the shared
HCD's register/resource fields may remain zero. Neither is used as a false
prerequisite. The cached operational-pointer offset must be aligned and within
the reviewed 8-bit capability-length range; this is a numeric consistency check,
not a read of current hardware.

Failure releases shared and primary references before unlocking and releasing
the device. Successful preparation retains them until explicit preterminal
release or one-way terminal retention. Normal cleanup is refused after terminal
retention; that state change alone does not stop CPUs or DMA. The permanent map
descriptor owns no allocation and is never unmapped.

Device locking protects normal unbind and the driver's managed allocations.
The later [access review](mg186-xhci-access.md) confirms that this exact stock configuration has
`CONFIG_PM_RUNTIME` disabled. Its source-level runtime-PM calls compile to
no-ops; there is no runtime usage reference to acquire or claim. System PM and
normal device removal still require the real mutex ownership described above.

Mapping and lifetime checks do not establish powered hardware or safe register
access. The terminal backend must separately reject system-PM transition state,
suspended/dead/inaccessible HCDs and missing CPU/interrupt exclusion. The stock
resume path can ignore a port-enable error, so software flags alone cannot prove
physical readiness. No register access, power operation or hardware test is part
of this binding component checkpoint.

## Validation and next step

The actual profile, binder and static-map objects compile together with GCC
4.8.5, `-Werror` and a 1 KiB frame warning limit. The prepared kernel configuration
retains its six documented differences from stock. Fourteen linked imports match
the archived kernel's export records. The generator separately passes 12 cases
and 26 checks of its pinned input/output behavior.

The ARM matrix includes 92 focused lifecycle/profile/resource cases, all 87
reached safe-read failure positions and 12 imported-address gates. It checks
reverse cleanup, terminal cleanup refusal, both HCD relationships, valid boundary
operational offsets and mismatches. The actual stock static-map observer executes
against a synthetic list; the xHCI driver functions do not execute. Kernel
reference counts, mutexes, OF services, symbol lookup and safe reads are modeled.
Observed maxima are 33,321 instructions and 204 stack bytes, excluding modeled
kernel-service frames; these are not physical timing or complete stack bounds.
The [checkpoint evidence](evidence/mg186-xhci-binding-2026-11-30.json) records
source/object hashes, configuration differences and the separate evidence scopes.

An initial build rejected an incorrect full `platform_driver` size assertion.
The assertion was corrected to the independently compiled 0x58-byte layout,
without changing the selected field offsets or relaxing warnings. That failed
attempt and the corrected build are retained separately.

The separate [reversible PM-held diagnostic](../tools/owner-handoff/XHCI-BINDING-DIAGNOSTIC.md)
is now packaged and passes 24 focused full-module model cases. It prepares and
immediately releases this binding. Its subsequent attended TV run passed with
confirmed normal cleanup, establishing that scoped preparation/release snapshot
without proving halt.
Its [separate evidence](evidence/mg186-xhci-binding-diagnostic-2026-11-30.json)
records the exact module/package and full-module model boundaries.
The [bounded halt core](mg186-xhci-halt.md) and its subsequent
[Linux IO backend](mg186-xhci-terminal-io.md) are checked offline. Complete launch integration, USB/other-peripheral DMA
coverage, recovery and owner-kernel audio remain open.
