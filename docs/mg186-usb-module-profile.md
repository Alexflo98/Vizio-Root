# Checking the retained USB driver before private-field access

This component is a preparation-only Linux adapter for the archived MG186 stock
kernel and one candidate `mtk_hcd` module. It pins a fully initialized module and
checks retained metadata and selected relocated code before returning addresses
for the later USB device binder. It does not call the candidate driver, access
USB registers or launch a replacement kernel.

## Inputs and generated data

The public generator takes an owner-supplied matching candidate module and the
pinned stock symbol table. It refuses different input hashes. It reads the ELF
and its signature trailer without rewriting the module or claiming signature
verification. Generated vendor bytes remain in the local private build inputs;
the repository contains the generator and typed data format.

The profile covers the retained probe, controller-count and platform-device
getters, and HCD driver descriptor: 1,852 bytes with 46 relocation words. Six
selected platform-driver fields and its name are checked separately. Required
internal symbols are looked up with the `mtk_hcd:` qualifier; kernel targets
must match the archived stock addresses. Every relocation word is recomputed,
including ARM call displacement and absolute pointer addends. Relocated words
are never masked out of the comparison.

The generator uses Python 3.9 or newer and the repository's existing ELF reader:

```sh
python3 tools/owner-handoff/generate_usb_module_profile.py \
  /path/to/matching/mtk-hcd.ko /path/to/matching/stock-kallsyms \
  /path/to/private/usb_module_profile_data.inc
```

The output must not already exist. The optional `--plan` argument cross-checks
the separately retained research plan; it is not required for generation from
the two pinned inputs. The matching include is 16,841 bytes, SHA-256
`f0ebbaf2262890a1cb5bb457ac077455bd872e94cc60046f7662677c3e424099`.
The Linux adapter requires that include through the
`OWNER_USB_MODULE_PROFILE_DATA` compile macro and refuses compilation without it.
There is no generic or unchecked-profile fallback.

## Lifetime and metadata

Pinning uses the real module-list mutex with a nonblocking attempt. The target
must be LIVE and its init allocation must already have been disposed of before
a reference is returned. LIVE alone is insufficient: this kernel publishes that
state before finishing the init-to-retained-symbol-table transition. The module
reference must outlive all addresses and dependent device/HCD resources.

Section and note attributes are private kernel structures. Their local typed
mirrors are tied to the reviewed stock layout with compile-time offset checks.
Bounded metadata reads must establish unique names, the expected section/note
counts, required retained extents and the exact GNU note. The note callback is
checked as an address; it is not executed.

Section attributes contain addresses but no section lengths. Candidate extents
therefore need bounds checks against the retained module allocation and text
range. Stale init/symbol-table attribute addresses are never dereferenced.
The checker publishes its result only after the complete profile matches.

## What a match means

This is a scoped compatibility check under the existing stock-kernel/loader
assumptions. The retained GNU build ID is not cryptographic attestation of the
running module. Selected byte comparisons do not authenticate the whole module
or its discarded init code. They also cannot prove which initialization path
ran or that current virtual mappings refer to the expected physical resources.

The separate [device binder](mg186-usb-linux-binding.md) supplies real device
locks and HCD references, generic/private backlinks, current OF resources and
verified mapping metadata. Its reversible slot-1 diagnostic subsequently passed
under actual PM ownership. Integrating retained resources into the loader's
PM-held preparation phase remains separate, as do complete controller coverage,
terminal hardware observations and DMA protection. The model results below
describe the original offline component checkpoint.

## Build and validation boundary

The generator passes 14 cases / 65 checks, including independent identical CLI
outputs, changed/truncated input rejection, frozen-plan disagreements and
preservation of existing inputs/output. The actual Linux adapter compiles with
the prepared MG186 GCC 4.8 toolchain, `-Werror` and a 1 KiB stack-frame warning
limit. Six prepared-config differences from the archived stock configuration
remain explicitly recorded; this is not an exact stock-config build claim.

Sixteen constants compiled against the same headers establish the output and
workspace layouts. On this ARM build the caller-owned workspace is 1,500 bytes
and the result is 68 bytes. The adapter performs no allocation; callers must
retain valid, distinct storage through preparation. The workspace can change on
failure, while the result remains untouched. A successful pin transfers exactly
one reference; pin failure clears the pointer and transfers none.

The compiled-object checks use modeled stock services and synthetic module
memory. They do not run the real module loader, refcount implementation, mutex,
fault handler or symbol lookup. Matching bytes under that model do not establish
that the candidate is currently loaded on the TV. Device/HCD/DT mapping acquisition
and the PM-held loader integration remain unimplemented at this checkpoint.

The actual compiled adapter passed **2,241 modeled cases**. The independently
constructed fixtures relocate the candidate at two different core addresses.
The matrix checks all 1,852 selected bytes individually, all 46 relocation words,
the 36-byte note, selected platform fields/name, missing/wrong symbol results,
metadata bounds and aliasing, partial safe-read failures, initialization state,
module-pin errors and imported-service address gates. Failure preserves the
separate output; pin/verify retain the specified reference and mutex behavior.
No candidate instruction, note callback or MMIO operation executes.

The longest modeled path executes 62,941 adapter instructions. Observed adapter
stack use reaches 208 bytes, excluding the modeled kernel services' real stack
requirements. These are execution-model observations, not real-time deadlines
or whole-kernel stack guarantees. The initial harness had a case-key naming
error; its log and the subsequent 449-case development run remain separate from
the final full-mutation proof. No production source change was needed for that
harness correction. See the [pinned evidence](evidence/mg186-usb-module-profile-2026-11-30.json).

## Mapping correction for the next binder

The archived kernel contains a static device-map descriptor with virtual and
physical base `0xf0000000` and size `0x200000`, covering the candidate USB MAC
aperture. Its ioremap path can reuse an existing static map, and its unmap path
leaves a matching static map intact. This is archived evidence, not an observation
of current TV page tables or runtime metadata.

Consequently, a requested mapping is not necessarily a new allocation or a
pointer distinct from the stock mapping. The preparation coordinator's comment
contract now permits an owned dynamic alias or a separately verified permanent
static mapping, with release appropriate to the actual kind. Its declarations
and executable logic are unchanged. The real binder must identify and verify
that provenance before using or releasing a handle; it must not invent dynamic
ownership because ioremap returned a pointer. Verification of the permanent
mapping metadata is the next candidate route, subject to current observations.

The subsequent [read-only diagnostic](mg186-usb-profile-diagnostic.md) completed
that mapping checker and passed on the tested TV. Its temporary module and file
were removed, with boot/CPU/reference state and the captured kernel-log tail unchanged. This gives
the selected retained driver/static-map profile a live result, while the model
results above remain separate offline evidence. The device-tree follow-up also
matched the expected MAC resource and found only platform slot 1.

The [Linux device binder](mg186-usb-linux-binding.md) has passed its compiled
ARM build/models and a separate live PM-held diagnostic for slot 1, mask `2`.
That later diagnostic released its references and locks, confirmed cleanup and
was removed. This profile-only snapshot remains a distinct earlier result.
Complete physical-controller/DMA coverage and terminal integration remain the
next offline work; neither snapshot establishes DMA idle, handoff readiness or
speaker playback.
