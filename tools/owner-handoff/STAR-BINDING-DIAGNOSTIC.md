# Reversible Star Ethernet metadata diagnostic

`owner_star_binding_check.ko` performs one PM-held Ethernet metadata preparation
and immediate release. It checks the retained Star profile, device identity,
resume-worker completion and net-device lifetime using the actual Linux adapters.
It does not call the driver, access controller registers, stop networking,
change CPUs, launch the owner kernel or play sound.

**Status: built and checked offline; not loaded on the TV.** The earlier attended
[xHCI/audio-baseline checks](../../docs/mg186-attended-checks-2026-11-30.md)
are separate. No new TV access occurred while preparing this diagnostic.

## Build and compatibility

The module is 440,648 bytes with SHA-256
`2a96ff4eb3df6d7e478c05ccad04f849f1232fb29c9eb145fd6deeed063038de`
and vermagic `3.18.25 SMP preempt mod_unload ARMv7 `. All 29 imports match the
archived stock export target/name records. All four reused components retain
the executable bytes and symbolic relocations of their previously checked
objects. These checks establish selected compatibility, not live loadability.

Use a fresh private build directory, the prepared MG186 kernel tree and GCC
4.8.5 toolchain described in the [Linux binding guide](../../docs/mg186-star-linux-binding.md).
Generate the private profile include from the pinned archived Image and symbol
map with `generate_star_profile.py`. Place the include, these sources and their
headers together:

- `owner_star_binding_diag.c`
- `star_binding_linux.c`
- `star_profile_linux.c` and `star_profile_data.h`
- `star_worker_linux.c`
- `star_worker_gate.c`

Use a composite Kbuild target:

```make
obj-m := owner_star_binding_check.o
owner_star_binding_check-y := owner_star_binding_diag.o star_binding_linux.o star_profile_linux.o star_worker_linux.o star_worker_gate.o
ccflags-y += -mlong-calls -Werror -Wframe-larger-than=1024
ccflags-y += -DOWNER_STAR_PROFILE_DATA=\"/absolute/build/path/profile.inc\"
```

Build using the prepared tree's `make ... M=/absolute/build/path modules`
procedure. Record source/profile/compiler/configuration identities, compile
commands, object and module hashes, exports and logs. The prepared configuration
has six documented differences from stock, and GCC 4.8.5 differs from stock's
4.8.2 compiler. Neither vermagic nor a successful build removes these limitations.
Generated factory profile bytes and compiled artifacts remain private.

## One observation and one deadline

Required load parameters are `arm=1`, `profile=mg186-star-binding-diag-v1` and a
fresh 32-character lowercase hexadecimal `run`. A root-readable `receipt`
parameter exposes the result. Init replaces a supplied receipt; subsequent init
entry preserves the first result. Cross-load run uniqueness is the coordinator's
responsibility. Module init returns zero for an inspectable FAIL, so successful
loading alone is not diagnostic success.

The wrapper verifies stock service addresses and scheduling context, tries the
actual PM mutex once and confirms its owner. One monotonic start establishes
the absolute deadline at start + 250,000,000 ns. The binder and worker share it,
with limits of 4,096 scan steps, 16 retained matches and 4,096 exit polls. It is
never renewed. Known cleanup continues after expiration; a final clock check
after binding cleanup rejects late or backward time. Kernel scheduling, service
execution and mandatory cleanup may overrun: 250 ms is not a hard wall-time bound.

The binder releases net-device, RTNL and device resources before the wrapper
releases its known PM ownership. PASS requires released phase 3, complete stage
8, zero preparation/release errors, complete worker observation, balanced task
references/locks/RCU and a valid final time sample. The one-line receipt contains
37 fields; key successful values are:

```text
format=MG186-STAR-BINDING-DIAG-1 profile=mg186-star-binding-diag-v1
status=PASS step=complete errno=0
prepare_called=1 prepare_rc=0 release_called=1 release_rc=0
binding_phase=3 binding_stage=8 binding_result=0 cleanup_error=0
worker_called=1 worker_rc=0 worker_backend=0 worker_core_ran=1 worker_scan_complete=1
cleanup=confirmed pm=released self_pin=none deadline_check=passed
budget_ns=250000000 snapshot=1 binding_retained=0 mmio=none
```

The full receipt also includes the exact run and worker/reference counters.
`worker_called` means the adapter consumed/admitted the request, not merely that
C entered the function. A pre-admission rejection may leave it zero. An empty
complete scan is valid; task names or the last saved task pointer cannot replace
the actual scan. One failed nonblocking task-lock attempt is not an acquired
lock. A capacity failure may acquire and release a seventeenth pending reference
before refusing the sixteenth-entry retained set's overflow.

Unknown ownership, accounting or cleanup produces an unconfirmed FAIL and one
self-reference, preserving code/state residency. Unknown PM ownership is never
unlocked. This is **not recovered state or permission for a lock-owning init task
to exit safely**. Do not force unload or repeat the load when the outcome is
uncertain. Normal module exit performs no second cleanup.

## Offline validation and future collection

The complete compiled module passes 49 ARM model cases: five PASS fixtures,
39 clean FAIL fixtures and five unconfirmed/self-pin fixtures. All five real
components execute, with kernel services modeled. Each case also re-enters init
and calls exit without additional resource actions or receipt changes. Maximum
observed execution is 50,115 instructions and 584 bytes of native stack; this
excludes modeled kernel-service frames and does not bound all possible paths.

Development corrected an expected binding-stage enum and a late-time injection
that had targeted an inlined helper. Independent review then tightened task-read
width and native stack bounds before rerunning the same 49 cases. Earlier
results are preserved; the final proof identifies the final checker. These
harness corrections did not change the compiled production module.

These checks cover identity, profile, reference/lock sequencing, worker waits,
deadline failures and receipt publication. They do not execute a real module
loader, sysfs, scheduler or concurrent kernel task list. Four uncertain cases
inject out-of-contract owner/context changes; the fifth models a failed safe
read of PM ownership. None establishes recovery from those conditions.

The private coordinator passes 23 mocked test groups in normal and optimized
Python. Its final proof-digest update reran only the affected receipt integration
group in both modes; all 49 receipt texts remained unchanged. It accepts five
PASS and 37 clean FAIL receipts, preserving five uncertain outcomes and two
otherwise clean admission failures with `run=invalid`. Those two cannot be
attributed to a valid fresh attempt. Future collection
needs a fresh, short-lived preflight, same-boot identity, selected `star-eth`
driver binding, helper absence and verified tmpfs. It consumes the attempt
before transport, uploads to a unique no-clobber path, verifies exact received
bytes and invokes `insmod` only once. A timeout permits inspection, never a load
retry. Only a recognized clean receipt for this run, unchanged receipt, same boot,
live module and zero module references permit normal unload. Unknown outcomes
remain preserved for inspection. Postflight compares boot, CPUs, driver link
and the captured 80-line kernel-log tail; this is not a full system-health proof.

No live preflight or result is created by preparation. A future diagnostic PASS
would establish a historical metadata preparation/release snapshot. Ethernet
register accessibility, DMA protection, CPU-offline integration, watchdog
recovery and owner-kernel speaker playback remain separate unfinished work.

Exact local archive identities are in the
[checkpoint evidence](../../docs/evidence/mg186-star-binding-diagnostic-2026-11-30.json).
