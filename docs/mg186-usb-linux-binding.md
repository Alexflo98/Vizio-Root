# Holding the stock USB resources during handoff preparation

The Linux adapter in `tools/owner-handoff/usb_binding_linux.c` connects the
consume-once preparation coordinator to real stock module, device and HCD
reference operations. It is specific to the reviewed MG186 ARM32 kernel and
USB driver profile. It prepares retained resources; it does not stop USB DMA,
touch controller registers or launch the owner kernel.

**Live milestone, November 30:** the separate reversible diagnostic successfully
prepared and released the selected slot-1 binding on the TV while holding the
actual stock PM mutex. Its receipt confirmed cleanup and PM release, with no
self-pin or retained binding. The temporary helper and upload were removed.
Boot identity, online CPUs, stock USB reference count and the captured 80-line
kernel-log tail were unchanged. This is a selected-device preparation result;
it does not prove DMA idle or terminal handoff readiness.

## Caller contract

The caller must already hold the stock PM mutex while scheduling is still
allowed, before CPU offlining. Zero-initialize the state once and keep its
storage and code alive for as long as it owns any resource. No concurrent calls,
manual state changes or retry with the same consumed state are permitted.

`owner_usb_binding_prepare_stock(state, expected_mask)` admits nonempty subsets
of controller IDs 0 and 1. It requires every selected device to exist and match.
The ordinary live sysfs observation on November 30 found only ID 1, so its
corresponding mask is **2**. This observation is not a lifetime guarantee and
does not establish that other physical controllers are idle. The adapter checks
the selected device again when called.

## Acquisition sequence

1. Pin the fully initialized stock module and verify the retained module profile.
2. Look up each selected platform device in ascending ID order and keep the
   lookup reference. Require its address to match the profiled embedded device.
3. Try its device mutex without waiting. Under that lock, verify the generic
   device, driver owner and HCD links before taking an extra HCD reference.
4. Only then inspect the profiled private controller fields, DMA owner and
   channel count, endpoint counts, QMU flag and controller-table backlinks.
5. Translate index 1 of the current compatible OF node and require the expected
   memory resource. Check the permanent static mapping independently and require
   each selected controller's register pointer to agree with that mapping.
6. Return with the module/device/HCD references and device locks held, plus a
   state-owned descriptor of the verified permanent map.

The static OF tree has `CONFIG_OF_DYNAMIC` disabled. The source pairs
`of_find_compatible_node` with `of_node_put`, whose implementation is a no-op in
this configuration. No invented node reference or dynamic mapping allocation
is claimed. Releasing the mapping descriptor clears only owner bookkeeping;
it never unmaps the stock permanent mapping.

## Failure and terminal use

Any acquired reference transfers to the coordinator even if a later check in
that callback fails. Failure releases resources in reverse order, drops HCD
references while device locks are still held, and releases the module last.
After successful preparation, `owner_usb_binding_release_preterminal_stock`
performs the same cleanup. The caller can instead mark terminal retention with
`owner_usb_binding_retain_for_terminal_stock`; subsequent normal cleanup is then
refused. Terminal retention must only occur as part of the separately checked
irreversible handoff.

Device mutexes exclude normal driver unbind, not active submissions, interrupts
or timers. Module references protect lifetime, not controller inactivity. The
PM mutex and later terminal CPU guard remain separate obligations. Safe reads
also do not contain arbitrary corrupt kernel pointers, broken kernel helpers
or hardware bus stalls. This adapter has no hard wall-time bound.

## Validation checkpoint

All four real components compile and link into one ARM relocatable object using
the prepared kernel headers, GCC 4.8.5, `-Werror` and a 1 KiB frame warning limit.
The typed compile-time checks for device, platform-device, HCD, resource and
driver layouts pass. A separate compiler-derived layout object supplies the
test fixture offsets. The prepared configuration retains its six previously
recorded differences from stock; this is not an exact stock-config claim.

The joined object's SHA-256 is
`5b61339b4756573ec355511f2129ec423c8f6409bdc8e2b02321517d6c022327`.
The joined ARM code passes **149 modeled cases plus one positive baseline**.
The focused matrix covers all three admitted masks, both QMU count modes,
missing requested devices, inconsistent generic/private links, resource and
mapping mismatches, all 12 adapter service-address gates and all 48 new callback
safe-read positions. It checks exact reverse cleanup and refusal of normal
cleanup after terminal retention. The largest modeled execution is 66,368
instructions and the observed stack use is 328 bytes, excluding modeled kernel
service frames. Neither figure is a hardware deadline or complete stack bound.

The real compiled coordinator, adapter, retained-profile checker and static-map
checker execute together. Kernel locks, references, OF conversion and safe reads
are modeled; the permanent-map observer runs archived stock instructions on a
synthetic list. Candidate driver code and controller MMIO do not execute. The
previous exhaustive retained-profile matrix was not repeated for unchanged code.
The [evidence summary](evidence/mg186-usb-linux-binding-2026-11-30.json) records
the source and object hashes, model scope and prepared configuration differences.

The adapter subsequently ran through the separate
[reversible binding diagnostic](../tools/owner-handoff/USB-BINDING-DIAGNOSTIC.md).
That exact full module passes 23 focused modeled cases: 22 normal-contract
paths and one explicitly out-of-contract phase-corruption check of defensive
self-pinning. All normal modeled paths release their resources. Its maximum
observed stack is 464 bytes, excluding modeled services. The exact module then
passed one live attempt, including real OF conversion, private-controller
backlinks and reverse cleanup under PM ownership.

The earlier [live profile diagnostic](mg186-usb-profile-diagnostic.md) remains a
separate snapshot; it did not acquire device/HCD bindings. Neither diagnostic
retains a binding after its successful receipt. This adapter is still not linked
into a kernel launch path.

The remaining integration work includes retaining the prepared resources within
the real loader, complete physical-controller coverage, active-transfer and
DMA-stop contracts, and recovery before the irreversible handoff. Audio playback
remains unproved.
