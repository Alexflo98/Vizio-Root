# A resident terminal stop operation

This November 29, 2026 continuation turns the preceding
[lane-request core](mg186-owner-read-host-and-stop.md) into a separately linked
APROC program. It enters from command3, establishes its own stack, runs the
bounded operation, publishes a terminal result and permanently parks. This is
offline implementation and instruction-level evidence. It does not establish
physical audio drain, the first transition from factory firmware, or playback.
The resident implementation and checks used no TV access. A separate mute-only
trial preparation woke the TV but stopped before handoff when no supported
logging buffer was allocated. The TV was returned to sleep, temporary helpers
were removed, and no mute GPIO, PLL or APROC write occurred.

The [resident sources and build instructions](../tools/owner-audio/resident/README.md)
describe the exact ABI. The [evidence summary](evidence/mg186-terminal-resident-2026-11-29.json)
binds the compiled artifacts, tests and limitations. Proprietary base firmware
and complete binaries remain owner-held.

## Enter with an owned stack and keep execution excluded

The command3 callback at `0xd760` has one instruction available. The owner
patch replaces its return with a branch to `0x01800000`, leaving its neighbor
and the existing read callback unchanged. The dispatcher places the callback
address in r0; it does not supply an argument pointer.

The assembly entry uses registers only while masking IRQ/FIQ and checking
actual CPSR mode and endianness. It accepts little-endian ARM IRQ entry, installs
the private stack at `0x01820000`, then calls C. Rejected entry states park
without accessing the inherited stack, command record or lane registers. User
mode cannot be assumed to permit interrupt masking; this is not a recovery
mechanism for arbitrary entry or processor faults.

The C wrapper explicitly initializes its 48-byte context and separate 668-byte
report, then snapshots `{type, command, polls, cookie}` from the pinned command
record. Valid input is `{1,3,1..1024,nonzero}`. A zero cookie parks without
mailbox or lane operations. Other malformed requests with a nonzero cookie
publish the invalid-request status without lane IO.

Immutable callbacks constrain access to the identified mask and lane words.
Each core guard reads actual CPSR/SP, validates its context and enforces the
derived callback-work budget. This creates a bounded software path; it does
not supply elapsed-time measurement or interrupt a stalled peripheral access.
Direct volatile reads/writes cannot catch a physical bus abort and convert it
into a normal error return.

The core still performs only the three-bank, six-lane request prefix. On return,
the wrapper checks execution state **before** reasserting interrupt masks. An
early candidate masked first, which could hide observed exclusion loss behind
a successful result. The corrected candidate reports a guard failure instead.
All paths end in a local branch loop. There is no restored CPSR/SPSR, factory
return, scheduling call, IRQ source acknowledgement or watchdog feed.

## Link the whole program, not just its function text

The new allocation is 128 KiB. The final code/rodata occupies 2,868 bytes; the
rest includes separately placed context/report, an unused reserved gap and an
8 KiB stack. The complete staging binary initializes all mutable, unused and
stack bytes to zero. Local EABI memory helpers handle exact byte counts,
including the 668-byte report, without libc or transitive imports.

The build uses ARMv6-compatible, software-float ARM instructions and fixed
link addresses. The linker and checker reject unexpected sections, unresolved
symbols/relocations, overflow, invalid permissions, mismatched load mappings
and nonzero initial data. ELF permissions describe the artifact; they do not
establish a new hardware page-protection configuration.

The proposed host-arena span is `[0x01841000,0x01861000)`, outside the known
factory pool and inside the 32 MiB reservation. Actual SoC address decode,
executable visibility and exclusion of other allocators/DMA remain separate
requirements. The prepared base must not be lengthened through existing
dataport/shared regions; the extension needs its own checked staging operation.

## Publish a terminal result

The wrapper preserves the original mailbox helper and its unexplained
pre-store read. It invalidates reply word3, performs the operation, writes the
signed result to word4 and commits the nonzero cookie to word3. The two
synchronization instructions use zero operands. Words5/6 and ordinary source
notifications remain untouched.

Result zero means the selected request bits were observed clear and the core's
guards passed. It is not proof of request acceptance, stable idle, cache/bus
drain, safe hold or audio readiness. The RAM report is retained diagnostically;
it is not cleaned for coherent host consumption. The mailbox barriers alone
do not make that report visible to the host.

Since the parked IRQ never reaches its enclosing source ACK, a terminal cookie
cannot mean ordinary read retirement or permission to send another request.
Success, failure and timeout all retain the request streams, reply words,
firmware/extension, report/stack, mute and backing memory. A separate deliberate
hold/reset/recovery transition must justify any change of lifetime. The terminal
host API and physical staging/ownership backend are not implemented here.

## Bind both firmware pieces

The [compound packager](../tools/owner-audio/patch_aproc_terminal_v1.py) accepts
one exact owner-read-v1 base and one exact reviewed 128 KiB extension. It changes
only four base bytes, preserves the read callback, and emits two separate
binaries plus a deterministic compound profile. The profile identifies both
digests, the address spans and terminal protocol/lifetime rules. Hashing only
the base cannot identify separately staged extension code.

Both inputs are validated before creating output. Input descriptor checks
reject symlinks and nonregular files without blocking on a substituted FIFO.
All output creation is exclusive. Binary writes finish before the complete
profile is atomically linked to its final name. An interrupted directory is
retained for diagnosis; it is not retried or overwritten. A valid profile and
matching binary hashes are required to identify a completed package.

The combined base has a different digest from the old reader's required image.
The existing host reader therefore rejects it. Reusing its old pin, accepting
an arbitrary digest or checking only the unchanged read callback would bypass
the intended binding. A future combined host profile must validate the actual
staged/running base, extension, retained arena and shared cookie history.

Builds made with another compiler may produce different bytes. Such an artifact
requires its own review and explicit profile version; the strict packager must
not silently accept it because compilation succeeded.

The subsequent [prepared-image staging implementation](mg186-initial-audio-staging.md)
adds a Linux transfer entry for these exact two artifacts. It verifies both
fixed digests in private scratch before arena access, clears first, transfers
the base and extension without a second permutation, then publishes the shared
words. It is not wired into a physical startup backend. The combined host
profile, actual visibility and first-installation conditions remain open.

## First installation is a separate problem

The terminal command is available only after its code is running. It cannot
establish the prerequisite for its own first installation into running factory
firmware. The existing boot controller calls mute, hold, prepare, arm and start;
its hold/preparation contracts already require physical writer/IRQ quiescence.
Neither a run-bit readback nor the new offline package supplies that condition.

The first physical path therefore needs an explicitly established initial
state: either all affected agents held from reset before staging, or a verified
transition using facilities available in the running factory system. Live
patching has its own exclusion/cache/visibility requirements and is not implied
by the four-byte branch encoding. No existing preparation routine automatically
installs this package.

An inherited-audio experiment would instead need a complete retained-buffer,
mapping, IRQ, initialized-mixer and mute/routing contract across handoff. That
backend has not been implemented or validated. It is a research option, not an
available shortcut. Resolving the first-start route and its required physical
observations is the next architecture decision alongside the mute-only test.

The first quiet owner-kernel tone can precede complete cold boot, HDMI support
and finished UI. It still requires actual PCM output through the speakers;
instruction checks and a terminal cookie do not prove audible playback.

## Reproduce the offline checks

The supported combined base is SHA-256
`d1e95ed00fef67a265a5ffda8b5b29b32695c5c369501dcd86d0adde6ecf69de`;
the extension is
`7d6a730b0bb7af41255a51e1892dd89fcc9cf09b5b2d928b11a7b97031be5e9d`.
The deterministic profile digest is
`fb033fdc0f1ed1fdcd279788be21309fc42c57f50f292718efac0549d28edd59`.
These identify reviewed artifacts; they are not signatures or permission to
deploy them. The separate host-kernel Image remains the preceding 23-component
build, unchanged by this APROC-only continuation.

From the repository root, first follow the resident build instructions. With
your own matching owner-read-v1 base, package into a new directory:

```sh
python3 tools/owner-audio/patch_aproc_terminal_v1.py \
  --input-base /path/to/owner-read-v1.bin \
  --extension /tmp/aproc-terminal-build/terminal.bin \
  --output-dir /tmp/aproc-terminal-package
python3 tools/owner-audio/test_patch_aproc_terminal_v1.py
```

The package guard suite needs no proprietary input. It passes **26 tests** in
normal and optimized Python. Filesystem-failure fixtures explicitly mock bundle
validation; those cases test exclusive writes and failure retention, not
acceptance of synthetic firmware. A separate private exact-artifact run passes
**27 checks**, including both CLI modes, all unchanged base bytes, protected
regions, separate extension/profile identity and real-content refusals.

The public [actual-instruction checker](../tools/owner-audio/check_aproc_terminal_v1.py)
requires Python with Unicorn and Capstone plus the matching base, extension and
ELF. It creates a new proof file and never operates the TV:

```sh
python3 tools/owner-audio/check_aproc_terminal_v1.py \
  --base /tmp/aproc-terminal-package/aproc-owner-terminal-v1.bin \
  --extension /tmp/aproc-terminal-package/aproc-terminal-extension-v1.bin \
  --elf /tmp/aproc-terminal-build/terminal.elf \
  --output /tmp/aproc-terminal-proof.json
```

**30 actual-ARM cases** pass, including both terminal IRQ routes, both pending
channels, unusable inherited SP, malformed entry/request, both lane branches,
last-lane timeout, actual guard refusals, post-core exclusion loss, incomplete
publication, memory-helper tails and two command1 read regressions. The measured
stack high-water is **744 bytes**. Static call/stack analysis and access tracing
constrain execution to owned regions plus the declared factory helper and MMIO.
External request clears, memory values and interrupt situations are fixtures;
barrier effects, physical interrupt delivery and abort recovery are not modeled.

The **26 structural build checks** additionally reject malformed ELF layout,
imports, relocations, permissions, section/load mismatches, missing stack extent
and invalid initial data. Build/test success remains separate from the physical
requirements above.

The checker also has **16 payload-free CLI tests** in normal and optimized
Python, covering bounded regular-file input checks and output preservation.
These are separate from the 30 instruction cases:

```sh
python3 tools/owner-audio/test_check_aproc_terminal_v1.py
```

## Mute-only trial preparation stopped before launch

The fresh diagnostic Image and module passed 156 compiled, modeled cases.
Only the initramfs selection changed from the reviewed mute build; the four
audited kernel objects remained byte-identical. That does not make this trial
launch-ready: its final device tree and address-bound decompressor were not
completed.

The stock retention helper allocated 32 blocks using `GFP_HIGHUSER`; every
block was outside the supported logger range `[0x1f000000,0x26000000)`. The
guard refused them and unloaded the helper. This was an unsuitable allocation
location, not evidence of exhausted RAM. No old address was substituted and
no memory reclaim or kernel handoff was attempted. The next preparation needs
an allocation strategy tied to the stock kernel memory layout, while still
validating the complete owned block against the supported range. The stock
and owner kernels have different zone boundaries; selecting a low-memory
flag may exclude the target. Flags alone cannot prove placement or retention.

After the owner ended the physical window, power-state readback confirmed
standby, all four temporary helpers were removed and temporary modules were
absent. Continue offline until a new owner window. Preserve the unlaunched
trial as evidence; any later attempt needs fresh run/USB/RAM bindings.

The subsequent [logger allocation checkpoint](mg186-ram-log-allocation.md)
implements a separate profile for a lower window mapped by both kernels.
It preserves this unlaunched attempt and does not retrospectively validate it.
