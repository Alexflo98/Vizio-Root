# Native Star external-prerequisite backend

This separate backend connects the [bounded four-read policy](mg186-star-external-observer.md)
to the retained stock Linux context. Source review and the five-component ARM
build have passed. The actual five-component ARM model passes 102 cases. It is not linked
into a loadable diagnostic, the handoff loader or the owner Image, and has not
run on the TV.

## Preparation and ownership

[`star_external_io_linux.c`](../tools/owner-handoff/star_external_io_linux.c)
and its [API contract](../tools/owner-handoff/star_external_io_linux.h) borrow a
genuine HELD Star binding and a fresh READY terminal clock. The caller keeps
the PM mutex, device mutex, RTNL lock, net-device reference and required code
lifetimes. The adapter acquires no additional reference, lock or mapping.

Prepare only after the reviewed CPU-offline operation and a native witness of
CPU0 with exactly CPU0 online, while scheduling and interrupts are still
available. The same task must remain RUNNING with zero preemption and RCU nesting.
The adapter checks real mutex owners, the current thread and task, CPU identity,
the online mask and clock identity. A numerical CPU witness cannot authenticate
the preceding offlining sequence or establish peripheral DMA drain.

Preparation invokes the actual [control-resource mapper](mg186-star-control-resources.md)
into adapter-owned storage. It does not accept a caller's old mapping result.
Native witnesses bracket that call. The resulting CKGEN and PDWNC addresses,
task/thread identity, CPU hardware ID, online-mask address, physical counter
reader and rate are retained. Preparation performs no hardware register read
or counter sample. State, binding, clock and eventual report storage must be
exclusive and nonoverlapping; fresh state is zeroed once, never reset for retry.

## Terminal observation

The caller must complete watchdog commitment, one preemption disable, IRQ/FIQ
masking and the Star binding's TERMINAL transition before entry. This component
does not perform those operations or implement a failure park.

Every register and counter attempt has native checks before and after it. They
require the same CPU0, thread and task; ARM little-endian supervisor mode; IRQ
and FIQ masked; preemption depth one; CPU0 alone online; RUNNING/RCU-zero task
state; unchanged clock and relevant cached mapping fields; and the actual
PM/device/RTNL owners. No terminal symbol lookup, OF traversal, probing,
reference operation, allocation, lock acquisition or driver callback occurs.

The register whitelist and order are fixed:

| Step | Register | Required masked value |
| --- | --- | --- |
| 1 | PDWNC + `0x90` | `(value & 0x0f) == 0x0f` |
| 2 | PDWNC + `0x94` | `(value & 0x1f7) == 0x01` |
| 3 | CKGEN + `0x164` | `(value & 0x02) == 0` |
| 4 | CKGEN + `0x1c0` | `(value & 0x06000000) == 0x06000000` |

The first mismatch stops the observation. There are no MAC accesses, writes,
polls or delays. The compiled `readl` is a 32-bit load followed immediately by
`DSB SY`; this depends on the strict supported configuration, including
`CONFIG_ARM_DMA_MEM_BUFFERABLE` and exclusion of alternate outer-cache/barrier
implementations. A barrier does not make an inaccessible register safe.

The caller's absolute nanosecond deadline passes unchanged to the portable
observer. The same frozen terminal clock may be READY on entry or already
ACTIVE with a shared epoch. The backend does not renew a time allowance or
resolve a new reader. Hardware read/counter traps and stalls are not caught by
this API; the deadline is checked between returning operations.

## Failures and partial evidence

Admission consumes the operation before native checks or callbacks. Invalid or
spent calls preserve the state and report. Admitted outcomes publish the
result, first backend error, portable observer result, clock result, access
counts and partial samples. A read that completes before its post-check fails
remains in the backend's raw evidence, even though the portable observer must
reject that callback's output. Raw validity is not a passed prerequisite.

The first backend error latches. Later callbacks stop before additional
hardware/counter access. The counter's post-check runs even if conversion fails;
the report retains the original clock result separately from any context or
ownership failure. This distinction makes a backwards/overflowing counter and
an accompanying ownership failure separately inspectable.

Zero means only that the four external predicates matched within the policy.
Positive one means a prerequisite mismatch. Negative values identify adapter
or observer failures. Every terminal outcome retains all resources. Neither
zero nor a recoverable-looking error permits cleanup, retry, MAC access, RAM
reuse or continuation into the new kernel by itself.

## Current validation and next integration

The prepared GCC 4.8.5 ARM build compiles the backend, portable observer, both
mapping components and terminal clock, plus a typed layout probe. The composite
has ten actual stock export target/name matches, including the real `__do_div64`
import. The probe records 142 constants with 35 grounded comparisons. All four
reused dependencies preserve executable and read-only bytes, function shapes
and symbolic relocations. The state is 288 bytes and the report is 144 bytes.

The prepared kernel configuration still has the six documented differences from
stock. This is a relocatable component build, not a loaded module or rebuilt
owner Image. Independent source review found no concrete defect.

The actual five-component ARM model passes 102 cases. Preparation executes both
real original-mapper calls through the broader control mapper. Terminal
observation executes the native adapter, portable core and clock conversion;
the archived `__do_div64` arithmetic body also runs. Native CPU witness values,
counter leaves, MMIO and kernel/static-map services are explicit models. The
retained binding and prepared clock are synthetic prerequisites; no actual
binder, CPU-offline sequence, watchdog commitment or driver callback executes.

Coverage includes both supported readers selected before actual preparation,
READY and already-ACTIVE clock epochs, every read/counter guard position,
partial raw evidence, clock backward/overflow with simultaneous context loss,
absolute deadlines, and direct callback reuse after the first-error latch.
The model checks the actual LDR-to-DSB ordering and prohibits terminal lookup,
unapproved access and MMIO writes. Maximum observed execution is 15,387 visited
steps and 808 bytes of actual stack, excluding modeled service frames. Neither
figure bounds physical bus/service latency or proves access safety.

The preliminary 101-case model and its development failure remain archived.
The failure was an expected-result fixture that overlooked earlier ownership
refusal after a changed current task. Review moved the alternate clock reader
into the fixture before real preparation, rather than changing the cached reader
afterwards, and tightened memory-service destination and arithmetic execution
checks. The resulting 102-case candidate passed. A final focused refinement
asserts and records the frozen counter leaf actually invoked; the same 102
cases passed again. Production code did not change during this model work.
Independent final model review found no concrete defect and checked all 28
recorded input identities.

The [checkpoint evidence](evidence/mg186-star-external-io-2026-11-30.json)
records exact source, review, build, layout, dependency-parity and instruction
identities. All 69 files in the sealed build manifest were independently
rehashed before recording this checkpoint.

Integration still requires actual Ethernet
access/DMA protection and a justified loader failure path. Matching external
power/clock bits proves neither full initialization nor electrical clock
delivery, packet-engine inactivity, protected RAM or working audio. No TV
connection, register operation, setting change or sound was performed for this
checkpoint. All work remains local.
