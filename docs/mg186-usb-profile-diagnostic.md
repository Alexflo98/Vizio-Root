# Read-only USB profile and mapping diagnostic

The private `owner_usb_profile_check.ko` diagnostic **passed on the tested TV on
November 30, 2026**. Its receipt reported `status=PASS stage=complete errno=0
reference=released`: the current selected driver profile and permanent-static
mapping metadata matched. The temporary diagnostic was then unloaded and its
uploaded file removed. This was a read-only snapshot with no owner-kernel launch,
audio, reboot or USB register operation.

The module is 119,644 bytes, SHA-256
`03c4587211b831bc5de90dbd8674a3e415cb56388df43ba8daae75ee78f9f641`.
Its actual module name is `owner_usb_profile_check` and vermagic is
`3.18.25 SMP preempt mod_unload ARMv7 `. All 17 undefined imports were bound to
export records and names in the archived stock Image. The prepared configuration
still has six explicitly recorded differences from the archived stock config.
The live receipt supplies a separate observed result for this exact package on
the tested TV; the build facts alone would not establish successful loading.

## Observed live result and cleanup

The owner-authorized run preserved the boot identity and online CPU set
(`0-3`). The stock `mtk_hcd` module remained live, with its reference count at
zero before and after the observation. The diagnostic module and temporary
file were confirmed absent after cleanup, and the captured kernel-log tail
(last 80 lines before/after) was unchanged, with no new lines in that comparison. The receipt's reference was released before publication; no ongoing
binding was retained.

A separate read-only device-tree/platform follow-up found only platform slot
**1**, bound to `MtkUsbHcd` / `mtk_hcd`; slots 0 and 2 were absent. The next
preparation must therefore request mask **`2` (`1 << 1`)** for the observed
device, subject to a fresh check when it runs. Missing platform slots do not
prove their physical hardware idle or absent. The current device-tree `reg`
index 1 matched the reviewed MAC aperture and extent. That property observation
did not itself perform the binder's actual OF conversion and HCD/device checks.
Those were exercised in the later, separate binding diagnostic below.

The public [evidence summary](evidence/mg186-usb-profile-diagnostic-2026-11-30.json)
records sanitized facts. Per-run identifiers, private addresses, raw device logs
and the private module are not published.

## What it observes

The [static mapping checker](../tools/owner-handoff/usb_static_mapping_linux.c)
requires a real held module reference and the successful retained-profile result.
It binds all 80 bytes of the retained `find_static_vm_vaddr` observer, reads the
actual `pUSBmacIoMap` variable through the kernel safe-read API, and invokes that
read-only observer. It then checks the returned 32-byte `vm_struct`: the expected
permanent device-map flags, virtual/physical bases, extent and MAC aperture
relationship. It rereads the MAC variable before publishing its result.

The expected mapping is virtual/physical `0xf0000000`, size `0x200000`, flags
`0x40000001`; the expected MAC aperture is `0xf0050000/0x4000`. These are profile
expectations. The diagnostic does not inspect current OF resources or physical
page tables. Missing or mismatched static mappings fail without a dynamic-map
fallback. No ioremap/iounmap operation, driver callback or register access occurs.

The exact observer assumes the ordinary initialized permanent-list contract.
Code matching does not protect against corrupt-list loops, forged device-memory
pointers or bus stalls, and this preparation step has no hard runtime bound.
The mapping output is borrowed metadata, not an allocated map or ownership token.

## Diagnostic lifetime and receipt

The [wrapper](../tools/owner-handoff/owner_usb_profile_diag.c) requires explicit
`arm=1`, the exact profile and a fresh 32-character lowercase hexadecimal run ID.
It pins the target, verifies the module and mapping, and drops exactly that
reference on every post-pin outcome. It clears its 1,500-byte workspace and
borrowed observations before publishing a root-readable receipt. It retains no
target binding. Its exit routine performs no target operation.

A successful module load can intentionally leave a FAIL receipt available for
collection. PASS requires the exact requested run, `stage=complete`, `errno=0`
and `reference=released`; a loaded module alone is not a result. Invalid inputs
are not echoed into the receipt. The first receipt is preserved against an
in-instance retry, and any load-time receipt value is overwritten during init.
The [build and collection guide](../tools/owner-handoff/USB-PROFILE-DIAGNOSTIC.md)
documents the single load/read/remove procedure used for this scoped diagnostic.
A later attempt requires a new run and its own result; this receipt is historical.

## Actual linked-module model

The full linked `.ko` passed **169 cases**: 138 direct mapping checks and
31 joined wrapper paths. The tests execute the actual compiled init, pin,
profile and mapping functions. They also execute the exact 80-byte stock
observer on synthetic permanent lists. Kernel safe-read, mutex/refcount,
symbol lookup and memory/string/format services remain explicit models.

Coverage includes corruption of every helper byte before observer entry,
missing or mismatched mapping metadata, changed MAC values, read faults,
invalid admission, each failed wrapper stage and one-reference cleanup after
pinning. Joined failures return module-init success while publishing FAIL,
with scratch already cleared and no target reference held. The previous
2,241-case profile suite was not repeated because its production source did
not change; focused joined checks exercise it in this linked module.

No candidate instruction or MMIO access executes. Across the matrix, 521 stock
observer instructions execute. The longest joined case takes 64,408 adapter/
observer instructions; maximum observed stack use is 256 bytes and excludes
modeled service frames. Emulator instruction limits are not physical deadlines.
The [evidence summary](evidence/mg186-usb-profile-diagnostic-2026-11-30.json)
binds source, binary, model and private package manifests.

## Next step and remaining scope

The subsequent [PM-held binding diagnostic](mg186-usb-linux-binding.md) **passed
on the TV** for slot 1, mask `2`. It exercised real PM ownership, selected-device/
HCD references and locks, controller backlinks, kernel OF conversion and static
mapping checks, then completed reverse release. The receipt reported successful
prepare/release, `cleanup=confirmed pm=released self_pin=none`, and no retained
binding. Its helper and temporary file were removed; boot/CPU/reference state
and the captured 80-line kernel-log tail were unchanged.

That is a separate result from this earlier profile-only snapshot. It establishes
reversible selected-slot preparation, not loader integration or complete
physical-controller coverage. Next continue coverage of physical controllers
and other peripheral DMA, together with terminal integration, offline.

Complete controller coverage, other peripheral DMA protection and the supervised
mute/watchdog/audio work remain separate. Neither live diagnostic proves DMA
idle nor owner-kernel audio. It does not authorize a handoff or sound test. New
changes and the private package stay local.
