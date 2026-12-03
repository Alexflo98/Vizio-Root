# First owner audio-image staging

Work begun November 29 and closed out November 30 adds two explicit operations:
a Linux transfer path for the prepared compound audio image, and a selected
legacy-DSP control-hold helper. Both are linked into the owner kernel and checked
offline. No TV connection, wake, setting change, sound or handoff occurred.
The earlier **36%** estimate was withdrawn on November 30 because it did not
come from a fixed acceptance checklist. Physical speaker playback and a complete
initial-start backend remain open; this staging checkpoint is not an audio-test
image. See the [current handoff](owner-kernel-handoff.md).

## Preserve prepared bytes and stage the extension after clearing

The existing `owner_aproc_prepare_io_linux` decodes an encoded factory `adspbin`
payload. The [terminal packager](mg186-terminal-resident.md) produces an already
prepared base and separate extension. Reusing the stock decoder would transform
the base again. Copying the extension first would also fail: preparation clears
the whole 32 MiB arena.

The new `owner_aproc_prepare_terminal_io_linux` accepts only the reviewed
578,048-byte compound base and 131,072-byte extension. It copies both to private
CPU storage and checks their complete fixed SHA256 digests with the kernel's
`sha256-generic` implementation before RAM claim access or any arena write.
The caller cannot select different accepted digests. No permutation is applied.

Under the existing retained claim and mandatory physical-state guard, it clears
the arena, transfers the base at `+0x41000`, transfers the extension at
`+0x1841000`, and installs the initialized shared words. The extension ends at
`+0x1861000`, beyond the known factory pool and within the reservation. A final
guard precedes result publication while the claim is still locked.

The 524 chunks retain the existing word IO, barriers, complete readback and
scheduling behavior, with 525 guard calls. Failure preserves the result, frees
CPU scratch and retains the claim; partial arena writes are not rolled back.
There is no processor release, register/clock operation, retry or unmute. Inputs
must remain immutable and disjoint throughout the call. Copy success does not
establish physical address decode, executable visibility or running firmware.

## Respect the shared legacy-DSP bank

The exact factory `DSP_SetAudDramBlock` ignores its DSP selector and updates one
shared field, `0xf0005080[26:20]`. Its earlier work-buffer setup selects that
bank and clears the primary pool; the getter used by APROC init only returns
the established pointer. Relocating the owner arena involves those legacy DSP
users as well as APROC.

`owner_aproc_register_legacy_hold(io, dsp)` reproduces the selected-core factory
write: clear bit 4 for DSP0 or bit 7 for DSP1, preserving other sampled bits.
It accepts selectors 0/1 and checks the selected bit afterward. It does not
establish a reset edge, CPU halt or DMA idle, and does not invent an ordering
for holding both processors. Failed writes can already have taken effect;
ownership and mute must remain retained. No boot callback invokes it automatically.

## What the actual factory trace established

Nineteen new bounded ARM cases execute init, memory-map setup, normal code
permutation and 3,048 shared-word writes, with explicit hardware/service models:

- Factory agent setup precedes its APROC hold writes. The owner agent helper
  requires held control first; this is an intentional difference, not proven
  equivalent behavior on silicon.
- Repeating the hold writes does not always produce a bit-0 falling edge.
  Selected control readback is not a fresh-reset or outstanding-transfer proof.
- Zero/63-byte normal loads copy nothing; a 65-byte input copies 64 bytes.
  Init still releases the processor. Owner size/content checks remain stricter.
- Factory release precedes a zero/cache operation at arena `+0xb22cfc`.
  The owner whole-arena clear already covers that word before release. Adding
  an unexplained post-start store would not resolve the lifecycle difference.
- Every fifth unsuccessful factory wait toggles the run bit. The owner keeps
  bounded waits and explicit failure handling, without automatic restart.

Inherited software flags, registered-handler bytes and control-bit reads were
not promoted into physical drain evidence. First installation still requires
an independently established reset-held state or a verified transition from
running factory firmware. The newly installed terminal command cannot establish
the conditions for its own installation.

## Validation and reproduction

| Check | Result and boundary |
| --- | --- |
| Host compound transfer | 39 synthetic cases plus 3 exact-artifact cases, under ASan/UBSan and optimized builds; complete arena comparison and content/failure refusals. |
| Existing stock transfer | 27 cases in both modes after the shared-code refactor. |
| Register primitives | 653 sanitizer cases, including 157 new selected legacy-core cases. |
| Factory instructions | 19 bounded cases with modeled RAM, MMIO, OS services and peer completion. |
| New owner Image | 13 actual ARM cases: 5 transfer/hash/failure cases and 8 legacy-control cases. Actual kernel SHA preparation, wrappers and math execute. Registry lookup, allocations, cooperative claim metadata and device effects are modeled. |

The host terminal tests substitute trusted hashes only for declared synthetic
fixtures. Optional real-artifact cases freshly compute test-local SHA256,
check all arena bytes, and refuse changed base/extension content. Three standard
SHA256 vectors are checked separately. The compiled tests compare actual kernel
digest results with independent hashes and execute the real claim-access code;
they do not establish physical allocation, crypto registry initialization,
cache/interconnect effects, reset/stop or a kernel boot.

From `tools/owner-audio`:

```sh
cc -std=c99 -DOWNER_APROC_IO_TEST -O1 -g \
  -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror \
  aproc_io_linux.c aproc_prepare.c aproc_memory.c aproc_container.c aproc_image.c \
  test_aproc_terminal_io_linux.c -o /tmp/test-owner-terminal-io
/tmp/test-owner-terminal-io
# Optional, with your own exact compound package:
/tmp/test-owner-terminal-io /path/to/aproc-owner-terminal-v1.bin \
  /path/to/aproc-terminal-extension-v1.bin
cc -std=c99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  -Wall -Wextra -Werror aproc_registers.c test_aproc_registers.c \
  -o /tmp/test-owner-registers
/tmp/test-owner-registers
```

The new Image contains 23 audio components, 63 global audio functions and the
same 12 exported helpers, with no audio initializer. Its old diagnostic metadata
makes it **never deployable**. Initial raw-object equality checks failed because
debug metadata and compiler-local names changed. Independent review instead
establishes identical allocated content and relocation semantics for all 21
unmodified components: 133 sections, 373 relocations and 180 global/undefined
symbols. This does not mean every raw object is byte-identical.

The [evidence summary](evidence/mg186-initial-audio-staging-2026-11-30.json)
binds exact artifacts and retained private proofs. Real startup integration
still requires complete writer/IRQ exclusion, shared-bank ownership, physical
addressing/visibility and justified clock readiness. Connecting those facts to
the existing boot operations, then demonstrating quiet PCM, remains ahead.
