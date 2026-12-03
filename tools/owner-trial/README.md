# Mute diagnostic preparation

[`assemble_mute.py`](assemble_mute.py) joins independently reviewed build
artifacts with captured RAM, USB and display metadata. It produces a new
`zImage-mute` and `package.json` in an exclusive output directory. It makes no
device connection, compiles nothing and never launches a kernel. Every result
has `launch_ready=false`, incomplete protected-inventory status and pending
live ownership checks.

This is a mute-only diagnostic profile: the archive contains one static PID1
and `owner_mute_diag.ko`. It does not authorize drawing, PLL configuration,
APROC startup or speaker playback. See the [audio handoff](../../docs/owner-kernel-handoff.md)
and [new RAM logger profile](../../docs/mg186-ram-log-allocation.md).

The [joined capture and lifetime walkthrough](../../docs/mg186-mute-capture-lifetime.md)
documents the subsequent coordinator and stock module keeper. The coordinator
runs both observation collectors in one 54-command, 60-second session and
publishes the assembler-compatible `capture.json` last. Existing separate
observations remain useful components, but are not a continuous ownership claim.

The generated low-memory loader now has a separately reviewed
[strict terminal-entry guard](../../docs/mg186-terminal-entry.md): required PM
mutex/preferred CPU-offline API, checked CPU0 affinity and online state, saved
mask restoration only on precommit rejection, and a raw ARM park after an
ordinary jump return. The legacy input remains hash-pinned and unchanged.
Older generated module hashes remain historical; the current source/module
identities are in the [terminal-entry evidence](../../docs/evidence/mg186-terminal-entry-2026-11-30.json).
This does not add USB shutdown or a launcher. CPU/offline failure is not a full
stock-state rollback, and the sleeping offlining API is not time-bounded.

## What is checked

The assembler reads actual bytes, not approval booleans. It compares the
embedded gzip initramfs against the deterministic fixed-entry archive, checks
the ARM ELF structures and exact reviewed mute-module hash, and joins PID1's
run/USB identifiers to the capture. It checks the linked kernel output/BSS
geometry and fixed MMC/BT-disabled configuration policy.

The zImage payload is **LZO**; the initramfs is gzip. Lzop framing, checksums,
block sizes and the kernel's final little-endian size word are checked. Stored
blocks are compared directly with the Image. Compressed decoding belongs to a
separately pinned actual-ARM replay record that binds the exact zImage,
compressed payload, Image and verifier. This assembler does not execute that
replay or infer success from a `PASS` field.

The new decompressor profile is `mg186-mute-atag-off-v1`. It requires ATAG
compatibility disabled, no linked `atags_to_fdt`, complete nonpayload byte
digests and independently reviewed typed logger/output/size/FNV sites. The old
ATAG-compatible head could read address zero and fall back to physical `0x100`,
replacing boot arguments, memory and initrd information in an appended DT.
Passing `dtb_phys=0` alone did not prevent that path.

Actual opcode/literal checks do not replace the independent build review.
The assembler does not verify the 156-case mute/backend behavior, absence of
linked initializers, or that the supplied config and symbols were generated
from this Image. The independently approved exact build pin must establish
those relationships. A digest computed from unreviewed caller content does
not create that approval.

## Inputs and their boundaries

The [JSON schema](mute-package.schema.json) describes the three input shapes.
The Python implementation additionally enforces byte and cross-record rules;
passing a generic JSON-schema validator is insufficient.

| Record | Required information |
| --- | --- |
| Build | `schema=mg186-mute-build-v1`; boot/run/USB IDs; artifact records; decompressor profile, code spans and typed sites |
| Capture | `schema=mg186-mute-capture-v1`; boot/run/USB/tag IDs; kind and times; raw RAM snapshots, register snapshots and artifact records; supplemental spans |
| Replay | `schema=mg186-decompress-replay-v1`; exact zImage/payload/Image hashes, Image size and actual-ARM verifier identity |

Each artifact record contains `path`, `bytes` and `sha256`. Paths are relative
to the corresponding build/capture JSON directory. Parent traversal, symlink
components and nonregular files are refused. Reads use bounded descriptor
operations; outputs are never opened over an existing directory or symlink.

Build artifact names are `image`, `kernel_symbols`, `config`, `initramfs`,
`init`, `module`, `zimage`, `compressed_symbols`, `base_dtb` and `replay`.
The two symbol files are ordinary ARM `nm` listings. Compressed layout must
include `LC0`, `_end`, `_edata`, `_kernel_bss_size`, `input_data`,
`input_data_end`, `zreladdr` and the decoder entries. Two code-span hashes cover
all zImage bytes outside the payload. Recompilation requires a newly reviewed
binding; offsets from an older binary are not reusable.

Capture artifact names are `ram_cached`, `ram_uncached`, `memory_reg`,
`usb_marker`, `osd_metadata_before`, `osd_metadata_after`, `osd_table_before`
and `osd_table_after`. The RAM files each contain the entire 64 KiB tag pattern;
raw snapshots use the [allocator's decimal sysfs fields](../owner-modules/ram_log_probe.md).
The USB marker is the exact 32-character identifier plus newline.

OSD metadata is exactly `0x280` bytes and each table is all `120*48` bytes.
The assembler derives the MMU/plane/table pointers and region indices from
those bytes, inspects all five planes, and checks stable registers apart from
the understood control status bit24. Register maps use canonical hexadecimal
address strings and unsigned integer values. They include MMIO PGD entry
`0x7c00`, both translation-control words, each plane's control/header/bitmap,
and PGD entries covering the table VA. Translation must be disabled before
bitmap addresses are treated as physical. An inactive plane is not a writable
surface. Metadata/table capture provenance and current physical ownership
remain the collector's responsibility.

## Final DT and protected ranges

The baseline DT is a separately pinned template, not a memory observation.
Its single `/memory@0` receives the exact captured memory-reg bytes. The
builder removes known legacy initrd/clock/display/mute chosen properties and
sets only the current mute profile and inherited OSD table address. Unknown
owner profiles and APROC/display consumers are refused. Changes are listed
in `DT_changes`.

Final bootargs contain one `maxcpus=1`, `vmalloc=384M`, `rdinit=/init`, the
actual logger address, the five Trusty exclusions and the audited USB arrays.
Missing fixed USB inputs may be inserted; conflicting values or duplicate
arguments are rejected. Final serialization is reparsed and compared against
the intended complete semantics, including bootargs and reservations.

The generic repository `stock.dtb` is not automatically a valid board
template: the private actual-binary rehearsal correctly rejected its
conflicting USB power GPIO argument. A live package needs the independently
bound correct template; do not silently change a conflicting GPIO value to
make an input pass.

The complete logger, kernel output, OSD table and supported bitmap extents are
checked against each other and the supplied exclusions. Legitimate nested DT
reservations are preserved. Supplemental `audio`, `module` and `other` spans
must have unique labels and whole-page bounds; they are also reserved in the
final DT. Their sorted union, retaining every source label, must fit at most
16 loader ranges. This preserves the supplied inventory for later owner
allocation. It neither establishes its completeness nor stops a bus agent.

The new loader profile is `mg186-mute-lowlog-v1`, with `dtb_phys=0` and exactly
4 MiB of owned staging. Its allocation cannot be predicted from an `arm=0`
dry run, which frees that allocation. The final loader must check its own
actual allocation before any copy. The assembler requires both these ends to
fit 4 MiB:

```text
runtime = align8(_end) + 4096 + align8(final_DTB_bytes) + 65536
shim    = align4096(zImage_bytes + final_DTB_bytes) + 128
```

The stack/heap constants and `LC0+28` are checked. Kernel output BSS is bound
separately and is not added again to staging. No loader binary is implicitly
approved by the package report.

## Generate the separate guarded loader

[`generate_lowlog_loader.py`](generate_lowlog_loader.py) accepts only the
pinned legacy [owner source](../owner-handoff/owner_handoff.c), preserves it,
and writes a new `owner_handoff_lowlog.c` exclusively. Keep
[`lowlog_layout.h`](lowlog_layout.h) beside the generated source and build it
as a separate `owner_handoff_lowlog.ko` against the independently checked stock
ABI. Generation is not a module build or deployment.

```sh
LOADER_BUILD=$(mktemp -d)
python3 tools/owner-trial/generate_lowlog_loader.py \
  --source tools/owner-handoff/owner_handoff.c \
  --output "$LOADER_BUILD/owner_handoff_lowlog.c"
cp tools/owner-trial/lowlog_layout.h "$LOADER_BUILD/lowlog_layout.h"
```

An explicit `--xhci-halt` mode now adds retained controller preparation and
terminal halt. It requires `--xhci-budget-ns` and `--xhci-max-polls`, and must be
built as a composite module with the binding, clock and IO components. See the
[xHCI integration guide](../../docs/mg186-xhci-loader-integration.md) for the
exact offline fixture, failure behavior and remaining launch requirements.
The default generated source above remains byte-identical.

The separate `--usb-stop` mode joins that xHC with registered MUSB slot 1.
It requires `--usb-budget-ns`, `--xhci-max-polls` and `--musb-max-polls`;
both backends use one clock and absolute deadline. The
[joined integration guide](../../docs/mg186-usb-loader-integration.md) lists the
17-component build, reverse cleanup, retained failure and terminal parking.
Default and xHCI-only output remain unchanged. This is an offline source
generator, not a complete DMA shutdown or launch package.

The loader makes **one `GFP_KERNEL`, order10 allocation attempt**. Unlike the
bounded logger search, this is not a nonblocking allocation policy and has no
hard latency guarantee. It checks the complete current 4 MiB allocation,
including all 1,024 pages' physical/direct-map identity and the runtime
`high_memory` boundary, before copying or writing its shim. The actual range
must fit the new low window and avoid the complete logger and supplied
protected union. Failed admission releases that allocation. An earlier
dry-run allocation cannot satisfy this check.

The public arithmetic and generator checks need no kernel archive:

```sh
CHECK_DIR=$(mktemp -d)
cc -std=c11 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
  -fno-omit-frame-pointer tools/owner-trial/test_lowlog_layout.c \
  -o "$CHECK_DIR/layout-sanitized"
"$CHECK_DIR/layout-sanitized"
cc -std=c11 -Wall -Wextra -Werror -O2 \
  tools/owner-trial/test_lowlog_layout.c -o "$CHECK_DIR/layout-optimized"
"$CHECK_DIR/layout-optimized"
python3 tools/owner-trial/test_generate_lowlog_loader.py
python3 -O tools/owner-trial/test_generate_lowlog_loader.py
python3 tools/owner-trial/test_generate_xhci_loader.py
python3 -O tools/owner-trial/test_generate_xhci_loader.py
python3 tools/owner-trial/test_generate_usb_loader.py
python3 -O tools/owner-trial/test_generate_usb_loader.py
```

The default and two opt-in generator suites have 22 tests in each Python mode. Arithmetic tests check
bounds and overlap decisions; they do not model physical allocator pressure.
A separate private check executes 19 cases of the actual compiled module up to
the guarded copy boundary with modeled services. Neither result establishes
physical allocation success, retention or a successful handoff.

## Collect an existing RAM logger allocation

[`collect_ram_log.py`](collect_ram_log.py) is the first device-reading collection
component. Unlike the assembler, its CLI performs SSH reads when invoked. It
requires an already loaded, independently verified `ram_log_probe`, two already
installed and independently reviewed memory readers, explicit expected boot/tag
identities, an owner SSH key and a matching known-hosts file. It does not install
readers, load/unload modules, allocate memory, write RAM, change settings or launch.

Each reader accepts one hexadecimal physical address and returns exactly 65,536
raw bytes. One must implement the reviewed cached read and the other the reviewed
uncached read. Their independently supplied SHA256 pins identify files; they do
not verify behavior, loaded helper identity or protection against replacement.
The required allocation/module/reader ownership remains a separate prerequisite.

The collector executes eight bounded commands, in this order:

1. Check both reader-file hashes.
2. Read boot identity, module `initstate` and all six allocation parameters,
   bracketing each snapshot with another boot-ID and `initstate` read. Refuse
   invalid identities or addresses before running either memory reader.
3. Read the entire cached and uncached block.
4. Recheck both reader-file hashes, then collect the final allocation snapshot.
5. Use the existing receipt validator to check both snapshots and every tag byte.

The local process runner bounds stdout, stderr and per-command time. The whole
observation has a 60-second budget; no failure is retried. Terminating local SSH
does not prove a remote reader exited. The final wall/monotonic comparison rejects
clock jumps; the validity interval is not an allocation lease.

An exclusive output directory retains all eight raw results. `observation.json`
is atomically linked only after successful checks; the identical hidden pending
file is retained so no fallible cleanup follows that commit. Failures retain the
partial files and attempt to write `failure.json`. Existing output directories
are never reused. A failed disk write cannot promise a diagnostic record.

The observation supplies the assembler's `ram_before`, `ram_after`, `ram_cached`
and `ram_uncached` inputs, **not a complete capture manifest**. Display/memory
inventory, USB/run identity, continuous ownership and launch/recovery integration
remain open. All retention/lifetime/launch claims remain false. Matching captures
cannot detect every unload/reload or replacement between observations.

The tests need no TV or SSH connection:

```sh
python3 tools/owner-trial/test_collect_ram_log.py
python3 -O tools/owner-trial/test_collect_ram_log.py
python3 tools/owner-trial/collect_ram_log.py --help
```

There are 18 groups per mode, including synthetic integration with the existing
assembler, CLI execution with an injected rehearsal transport, and real local
child-process output/deadline checks. No deployed reader binary or TV transport
was tested. The synthetic assembler case substitutes only its existing test
fixture's module pin, and retains `kind=rehearsal` and `launch_ready=false`.

During a separately authorized device window, the CLI requires `--host`,
`--identity`, `--known-hosts`, `--boot-id`, `--tag`, `--cached-reader`,
`--cached-reader-sha256`, `--uncached-reader`, `--uncached-reader-sha256` and
`--output`. It uses explicit SSH settings, strict host-key checking, no password
prompt and no user SSH configuration. Reader paths must be canonical `/tmp/`
paths. Do not reuse an expired observation or infer a deployable trial from it.
See the [collector evidence](../../docs/evidence/mg186-ram-log-collector-2026-11-30.json).

## Collect display, memory and USB context

[`collect_tv_context.py`](collect_tv_context.py) supplies the other six captured
artifacts and both register maps expected by the assembler. Its CLI performs
reads through the existing bounded SSH transport when invoked; this checkpoint
tested it offline only. It loads no modules, installs no helpers, mounts no
volumes and performs no RAM/MMIO write or handoff.

The caller supplies the exact archived factory module, explicit expected boot
and USB identities, a selected USB mount/device, and already installed metadata
and register readers with independently reviewed hashes. The metadata reader
accepts `VIRTUAL_HEX SIZE` and returns exact raw bytes. The register reader accepts
a bounded list of addresses and returns one hexadecimal address/value line for
each. The collector does not execute factory code.

The fixed factory hash identifies the observed MG186 version. The collector
derives current `.text` and `.bss` addresses from module sysfs, bracketed by boot
ID and live-state reads. Before using the metadata layout, it compares all 12
selected getters against the supplied module after applying their checked
ABS32 relocations to those current section addresses. It accepts no caller
metadata address or arbitrary layout offset. Selected function matches are not
an attestation of the entire loaded driver or its continuous lifetime.

The remaining reads collect and check:

- The binary device-tree memory map twice, with identical complete bytes.
- The 640-byte OSD metadata and full 5,760-byte descriptor table twice. Pointer
  ranges, RAM containment and page-directory mappings are checked before
  following the table pointer or reading the fixed MMIO registers. Both OSD
  translation controls and all five planes are checked by the existing assembler
  validator, including enabled-plane header/bitmap agreement and bit24 handling.
- The selected vfat mount, block-device sysfs path, USB ancestor/subsystem/vendor
  attribute and exact `MG186.ID` twice. Nested mounts, changed relevant mount
  options, different device paths or different markers are refused. Unrelated
  mount changes do not invalidate the selected volume. These observations do not
  prove marker uniqueness, writeability, available space or recovery.

Both reader-file hashes are checked before and after those operations. A final
boot/module/section snapshot is last. There are 38 bounded read commands, with
the existing 60-second total budget, output caps and no retries. All raw results
are saved under an exclusive output directory; success is published last.
Keep captures in an ignored private directory: getter bytes are vendor code.
Reader and module ownership between observations remain external requirements.

```sh
python3 tools/owner-trial/test_collect_tv_context.py
python3 -O tools/owner-trial/test_collect_tv_context.py
python3 tools/owner-trial/collect_tv_context.py --help
```

Twenty groups pass per mode, including an active surface whose table crosses a
1 MiB section boundary, failures at every command, changed identities/content,
invalid mapping before pointer use, USB mismatches and synthetic assembler/CLI
integration. The synthetic factory fixture substitutes only the fixed factory
hash; assembler integration additionally uses its existing synthetic module pin.
Separate offline comparisons against the real factory module match all 12
getters at two supplied section layouts: 24 byte comparisons, not ARM execution
or new hardware observations. See the [context evidence](../../docs/evidence/mg186-tv-context-collector-2026-11-30.json).

This output is a context subrecord. [`capture_mute.py`](capture_mute.py) now
joins it with logger reads and explicit run/tag identities in one bounded
session. The separate [`held_reader.py`](held_reader.py) transport and
[`prepare_held.py`](prepare_held.py) API retain the same keeper session through
capture and actual package assembly. Read the [lifetime workflow](../../docs/mg186-mute-capture-lifetime.md)
for the contracts and test commands. Independent observations or hashes alone
still do not establish complete protected memory, launch readiness or recovery.

Use a reviewed metadata helper that supports the full 5,760-byte table. The
historical private `read-kmeta` rejects reads over 4,096 bytes. The new public
[`read_kmeta.c`](read_kmeta.c) supports bounded 8,192-byte reads and preserves
inherited descriptors. Its host/ARM syscall models pass; its production device
path has not run. The public RAM/register builds and optional sealed-copy worker
are now described in the [sealed-reader workflow](../../docs/mg186-sealed-readers.md).
Its copy bindings must be explicitly supplied; legacy mode retains pathname
semantics. `prepared.json` is an observation bound to the still-open session,
not a reusable launch authorization.

## Run the assembler offline

The public tests use synthetic binary formats and captured fields. They mock
only the trusted mute-module hash for successful synthetic cases, leaving all
byte validators active. They contain no proprietary firmware or live IDs.

```sh
python3 tools/owner-trial/test_assemble_mute.py
python3 -O tools/owner-trial/test_assemble_mute.py
```

There are 30 groups, including first/last serialization faults, supplied DT
reservations, descriptor replacement/FIFO refusal, partial output failures and
real module-pin rejection. Stored LZO fixtures exercise framing, not compressed
decoding. The separate private rehearsal uses the actual ATAG-off Image and
zImage plus an independently executed ARM decoder and deliberately synthetic
capture/DT. That package is **never deployable**.

For externally reviewed local inputs, supply explicit pins and identities:

```sh
python3 tools/owner-trial/assemble_mute.py \
  --build "$BUILD_JSON" --build-sha256 "$REVIEWED_BUILD_SHA256" \
  --capture "$CAPTURE_JSON" --capture-sha256 "$REVIEWED_CAPTURE_SHA256" \
  --run "$EXPECTED_RUN" --boot-id "$EXPECTED_BOOT_ID" --tag "$EXPECTED_TAG" \
  --output "$NEW_OUTPUT_DIRECTORY"
```

Captured validity intervals are at most 300 seconds and must include the
assembly time. Rehearsal records require both `kind=rehearsal` and the explicit
`--rehearsal` flag; their timestamps do not become fresh hardware observations.
Output creation is exclusive. A failed partial publication is retained for
inspection and cannot be overwritten by a retry.

No output is launch-ready. A future owner window must establish current
identity, allocation lifetime and protected inventory, confirm exact uploads
and the actual loader allocation, and arm and verify the recovery path. Saved
metadata and a successful offline assembly cannot replace those steps.

## Verify already captured mute results

[`verify_mute_result.py`](verify_mute_result.py) checks pinned local package and
recovery records plus matching RAM/USB logs. It performs no device IO. A module
can load successfully despite a failed assertion, so the verifier checks the
complete digital report instead of treating `module_loaded=1` as a pass.
Rehearsal results remain explicit; changed boot IDs and stock observations do
not prove watchdog causality. See the [result workflow](../../docs/mg186-mute-result-verification.md)
for the recovery-record schema, CLI, exit statuses and reproducible checks.

The separate [`collect_recovery_status.py`](collect_recovery_status.py) now
implements five bounded status reads using the same observation parser. It
produces a status subrecord, not a complete recovery record, and performs no
launch, retry, RAM-log read or USB-log read. Its CLI would contact the TV and
must remain unused until a new device window. Only synthetic transports are
used in the [public offline checks](../../docs/mg186-mute-result-verification.md#subsequent-recovery-status-acquisition-component).
