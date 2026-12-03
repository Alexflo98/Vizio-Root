# One stock audio metadata observation

`owner_audio_metadata_check.ko` combines the fixed module profile/capture
components with [`owner_audio_metadata_diag.c`](owner_audio_metadata_diag.c).
It performs one observation during module initialization and publishes a
root-readable receipt. It never calls factory audio getters, follows captured
pointer values, accesses pool contents or MMIO, changes playback or hands off the
kernel. Source review and package compilation/static checks have passed;
13 joined instruction-model cases also pass. No TV run is recorded. The
[evidence index](../../docs/evidence/mg186-audio-metadata-diagnostic-2026-11-30.json)
pins the exact package and its validation scope.

The [reader contract](../../docs/mg186-audio-metadata-capture.md) explains why
module lifetime, allocation lifetime and producer ownership are separate. This
diagnostic supplies raw observations only. In particular, `PASS` includes two
unequal snapshots or all-zero data. It does not establish backing or readiness.

## Build privately and offline

Use a new private module directory and an isolated prepared stock-compatible
Linux 3.18 build tree. The generated include and resulting module contain
owner-supplied vendor material and must stay private. Preserve the exact source,
configuration, compiler, build log and output hashes with the package.

Copy these public files into the new module directory:

- `owner_audio_metadata_diag.c`
- `audio_metadata_profile.c`, `audio_metadata_profile.h`
- `audio_metadata_profile_data.h`
- `audio_metadata_capture.c`, `audio_metadata_capture.h`

Generate `profile_data.inc` there using the public generator with the exact
factory module and stock symbol map, as described in the reader contract. Use
this module Makefile:

```make
obj-m := owner_audio_metadata_check.o
owner_audio_metadata_check-y := owner_audio_metadata_diag.o audio_metadata_profile.o audio_metadata_capture.o
ccflags-y += -mlong-calls -Werror -Wframe-larger-than=1024
ccflags-y += -DOWNER_AUDIO_METADATA_PROFILE_DATA=\"profile_data.inc\"
```

Build with the reviewed GCC 4.8.5 ARM toolchain and prepared tree:

```sh
make -C "$DIAG_STOCK_BUILD" M="$DIAG_BUILD" ARCH=arm \
  CROSS_COMPILE="$DIAG_CROSS" modules
```

All three variables must name the actual isolated offline paths. A module built
for the relocated owner kernel is not interchangeable with this stock diagnostic.
Compilation does not establish a passing observation. Confirm actual stock
exports, vermagic, parameter metadata, init/exit targets and exact executed
component identities before preparing a physical test.

The first package build passed. Its 114,512-byte module has SHA-256
`3aa574b2672a9c40c3792aabbc6c9e0f1112b04b618434a1bb0d5964bb876b86`.
Static checks verify 18 actual stock export records, 60 ABI values, four parameter
records and init/exit bindings. The two unchanged reader components preserve
their previous executable/read-only bytes and symbolic relocations. Vermagic is
`3.18.25 SMP preempt mod_unload ARMv7 `, including the final space. The prepared
configuration retains six documented differences from archived stock. This
package identity is not proof of module loading, init execution or TV behavior.

The separate instruction model now executes the actual wrapper init/exit and
both reader components in 13 cases. It covers equal/unequal/zero results,
pin/profile/read failures, admission refusals, load-time receipt replacement,
repeat-init preservation and reference/scratch cleanup. Kernel services,
reference lifetimes and `scnprintf` formatting are modeled. The real ARM hex
encoder executes, but the stock formatter and module-loader/sysfs code do not.
The underlying reader separately passes 47 cases and four focused alias checks.
Independent model review found no remaining concrete defect within this scope.

## Receipt and cleanup contract

The load-time parameters are `arm=1`,
`profile=mg186-audio-metadata-diag-v1` and `run=<32 lowercase hex characters>`.
Choose a fresh run identity and require the diagnostic to be absent before a
future test. The wrapper has no retry operation. A repeated invocation in the
same instance preserves its first receipt rather than taking another sample.

Wait for module insertion to return before reading its `parameters/receipt`
sysfs file. A successful insertion can contain a diagnostic `FAIL`: keeping the
instance loaded makes that failure observable. Conversely, a loader or parameter
parsing error may occur before init and leave no receipt. Neither condition
justifies reusing a previous instance's result or automatically retrying.

Every successful pin is released exactly once after profile/capture, including
failures. The wrapper clears its pointer-bearing workspace and raw temporary
storage before returning. The receipt intentionally retains the copied raw
values and is root-readable with no runtime write permission (`0400`). Init
unconditionally replaces a caller-supplied load-time `receipt` value.

| Field | Required meaning |
| --- | --- |
| `format`, `profile`, `run` | Exact schema/profile and this attempt's identity |
| `status=PASS stage=complete errno=0` | All fixed reads completed |
| `reference=released` | Required for every successful pin, even subsequent failure |
| `captured=1` | Both complete snapshots are present |
| `first`, `second` | Each exactly 168 lowercase hex digits: original 84 little-endian bytes |
| `different=0` or `1` | Byte comparison of the two snapshots, not a stability token |
| `readiness=0 mmio=none` | No allocation/ownership readiness or register access |

Failure stages are `admission`, `pin`, `profile` and `capture`. Admission/pin
failure has `reference=none`; profile/capture failure has `reference=released`.
All failures have a negative errno, `captured=0 different=-1 first=none
second=none`. An invalid run is printed as `invalid`, not echoed. Save malformed
or failed receipts verbatim as evidence rather than treating them as captures.

After a future observation, save the raw receipt and the exact loaded module
hash, then unload and verify the diagnostic's removal. It retains no target
reference, timer, worker or mapping after init. Unload/removal failures require
inspection of that instance, not another observation. This document does not
record a completed unload, authorize a current live attempt or run a transport.

## Decode a saved receipt without contacting the TV

```sh
python3 tools/owner-audio/audio_metadata_receipt.py saved-receipt.txt \
  --run "$EXPECTED_RUN"
```

The decoder requires a bounded saved regular file and the exact expected run.
It rejects partial, stale, duplicate-field and contradictory results, including
a comparison flag that disagrees with the bytes. It prints JSON to stdout and
creates no files. A well-formed diagnostic failure is decoded with
`acquisition_succeeded=false`; a malformed receipt exits with status 2.

Successful output preserves raw hex and decodes only the 21 little-endian words:
ten FBM row words, three cached audio words, seven APROC map words and one
component anchor. It performs no address translation or geometry admission.
Matching the run string does not authenticate the receipt's origin or module
hash. Even a valid receipt leaves `readiness`, `allocation_binding_proved` and
`origin_authenticated` false.

Run the synthetic protocol tests locally:

```sh
python3 tools/owner-audio/test_audio_metadata_receipt.py
python3 -O tools/owner-audio/test_audio_metadata_receipt.py
```

These tests cover parsing and byte layout only, not the kernel reader, module
loader, real reference counts, allocation state or sound. All six groups pass in
both modes; their source copies and logs are retained in
`private/audio-metadata-receipt-2026-11-30/`.

The decoder was also checked against all 13 saved instruction-model receipts:
eleven decode consistently and the two invalid-run cases are correctly rejected.
That bridge is retained in `private/audio-metadata-receipt-bridge-2026-11-30/`;
its inputs remain synthetic model observations, not TV captures.
