# Reversible USB binding diagnostic

`owner_usb_binding_check.ko` checks the real preparation adapter while holding
the stock PM mutex. It selects only platform slot 1 (mask 2), acquires and checks
the module/device/HCD references and device lock, then immediately releases
them. It does not invoke terminal retention, stop transfers, access USB registers,
change CPUs or launch another kernel.

This is distinct from `owner_usb_profile_check.ko`, whose successful live result
only covered the retained module profile and permanent static mapping metadata.
See the [binder contract](../../docs/mg186-usb-linux-binding.md) before use.

The exact package below **passed one live attempt on November 30, 2026**.
Preparation, release and cleanup were confirmed; PM was released and no self-pin
remained. The helper and uploaded file were removed. Boot identity, CPUs, stock
USB state/reference count and the captured 80-line kernel-log tail were unchanged.
The result is historical, with no binding retained for a later handoff.

## Build

Use the same isolated prepared stock kernel tree, GCC 4.8.5 toolchain, pinned
candidate and generated private include described in the
[profile diagnostic guide](USB-PROFILE-DIAGNOSTIC.md). Copy these sources and
their headers into a fresh private build directory:

- `owner_usb_binding_diag.c`
- `usb_binding_linux.c`
- `usb_binding_prepare.c`
- `usb_module_profile_linux.c`
- `usb_static_mapping_linux.c`

Keep the generated profile include private. The composite Kbuild entries are:

```make
obj-m := owner_usb_binding_check.o
owner_usb_binding_check-y := owner_usb_binding_diag.o usb_binding_linux.o usb_binding_prepare.o usb_module_profile_linux.o usb_static_mapping_linux.o
ccflags-y += -mlong-calls -Werror -Wframe-larger-than=1024
ccflags-y += -DOWNER_USB_MODULE_PROFILE_DATA=\"usb_module_profile_data.inc\"
```

The November 30 build is 243,372 bytes, SHA-256
`feedf58e415d0604de1642971761b7314a63804a554e63556d03cce4e3abcf51`,
with vermagic `3.18.25 SMP preempt mod_unload ARMv7 `. All 25 undefined symbols
match export records in the archived stock Image. The prepared configuration
still has the six documented differences from stock. Before the separate live
run, the exact full module passed 23 focused ARM model cases, including all
normal cleanup paths and one out-of-contract defensive self-pin case. Kernel
services in those models are simulated; the live receipt is separate evidence.

## Single-attempt admission and result

The diagnostic requires `arm=1`, `profile=mg186-usb-binding-diag-v1` and a fresh
32-character lowercase hexadecimal `run`. It has no runtime trigger or retry
entry. Its root-readable `receipt` parameter is overwritten during init even
if a load-time value was supplied. Successful `insmod` alone is not PASS.

A successful receipt must match this exact module/profile and fresh run, and
include all of the following:

```text
status=PASS step=complete errno=0
prepare_called=1 prepare_rc=0 release_called=1 release_rc=0
binding_phase=3 binding_stage=7 id=2 callback_errno=0
cleanup=confirmed pm=released self_pin=none expected_mask=2
snapshot=1 binding_retained=0 mmio=none
```

Here `id=2` is the coordinator's post-device sentinel, not a claim that platform
slot 2 exists. The expected mask still selects only slot 1. Result fields with
`*_called=0` are not evidence that the corresponding operation succeeded.

The wrapper checks the resolver and mutex entry addresses, resolves the exact
stock `pm_mutex`, then attempts it once without waiting. A busy PM or device
mutex produces a failed observation. Normal preparation failures already
unwind acquired resources. Successful preparation is immediately released;
the wrapper confirms the released phase and empty ownership state, unlocks PM,
then clears historical borrowed pointers before reporting PASS.

An unexpected cleanup failure produces `cleanup=unconfirmed self_pin=held`
and `binding_retained=unconfirmed`. The diagnostic preserves its state and an
extra self-reference to prevent normal unload, while releasing its known PM
ownership. This is not recovery from arbitrary corruption. **Do not force
unload, retry or claim cleanup in that case.** Preserve the receipt for review.

## Collection boundary

Before a separately authorized run, verify the current stock identity, target
module, observed platform slot, boot identity and temporary helper absence.
Use a unique file on verified tmpfs, check its exact bytes after transfer, and
perform one load. Read the receipt after init returns. Unload only the helper
belonging to that attempt and only when its receipt confirms no retained binding
or self-pin. Confirm helper/file absence afterward and compare boot identity,
online CPUs, stock-module state/reference count and a captured kernel-log tail.
On timeout, inspect identity and state; never blindly repeat the load.

Passing this diagnostic establishes one reversible preparation observation.
It does not establish full controller coverage, DMA inactivity, terminal
handoff readiness, watchdog recovery or owner-kernel speaker audio.
