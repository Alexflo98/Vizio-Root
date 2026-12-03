# Reversible xHCI preparation diagnostic

`owner_xhci_binding_check.ko` performs one PM-held preparation and immediate
release of the built-in `xhci-mtk` device, its primary/shared HCD references and
the device lock. It checks the retained driver profile, current device OF
resource and permanent mapping metadata. It does not access controller registers,
request runtime PM, halt USB, change CPUs or launch another kernel.

The November 30 package subsequently [passed one attended TV run](../../docs/mg186-attended-checks-2026-11-30.md),
including verified normal unload, temporary-file removal and unchanged scoped
postflight observations. This is a preparation/release result, not a halt test.
Its module SHA-256 is
`6ad2df5b7a53f6b9a112d0212a09022e5d1809f7779cc57b385a2ba7f4a0a21e`
(234,272 bytes), with vermagic `3.18.25 SMP preempt mod_unload ARMv7 `.
All 21 imports match archived stock export records. The exact full module passes
24 modeled cases: 23 normal paths and one out-of-contract defensive case.
Kernel services are modeled; these checks do not establish live compatibility.

## Build inputs

Use a fresh private build directory and the isolated prepared stock kernel tree,
GCC 4.8.5 toolchain and generated private include described in the
[xHCI preparation guide](../../docs/mg186-xhci-binding.md). Copy these sources
and their headers into that build directory:

- `owner_xhci_binding_diag.c`
- `xhci_binding_linux.c`
- `xhci_profile_linux.c` and `xhci_profile_data.h`
- `xhci_static_mapping_linux.c`

Use the following composite Kbuild entries, with the generated include beside
the source files:

```make
obj-m := owner_xhci_binding_check.o
owner_xhci_binding_check-y := owner_xhci_binding_diag.o xhci_binding_linux.o xhci_profile_linux.o xhci_static_mapping_linux.o
ccflags-y += -mlong-calls -Werror -Wframe-larger-than=1024
ccflags-y += -DOWNER_XHCI_PROFILE_DATA=\"xhci_profile_data.inc\"
```

Build with the prepared tree's normal `make ... M=/absolute/build/path modules`
procedure. Preserve the generated include, source hashes, complete `.ko` hash,
compiler/configuration identity and logs privately. Six prepared configuration
differences from stock remain documented; do not describe this as an exact
stock-configuration build. Never substitute an owner-kernel module for this
stock-kernel diagnostic.

## Admission and receipt

The diagnostic requires `arm=1`, `profile=mg186-xhci-binding-diag-v1` and a fresh
32-character lowercase hexadecimal `run`. It exposes a root-readable `receipt`
parameter after init returns. Init replaces any supplied receipt, preserves its
first result and does not support a retry trigger. Successful module loading
alone is not a passing diagnostic.

A matching successful receipt contains:

```text
format=MG186-XHCI-BINDING-DIAG-1
profile=mg186-xhci-binding-diag-v1
status=PASS step=complete errno=0
prepare_called=1 prepare_rc=0 release_called=1 release_rc=0
binding_phase=3 binding_stage=8 binding_errno=0
cleanup=confirmed pm=released self_pin=none
snapshot=1 binding_retained=0 mmio=none
```

The actual receipt is one line and also contains the exact requested run.
Fields whose `*_called` flag is zero are not evidence that the operation
succeeded. There is no MUSB controller mask or candidate module reference in
this diagnostic: the xHCI driver is built in.

The wrapper checks the PM resolver/lock service addresses, acquires the actual
stock PM mutex once, prepares the binding and immediately releases it. PASS
requires successful preparation/release, the released state and no owned
device/HCD reference or lock. PM is unlocked before historical observations are
cleared and the receipt is published. Static mapping numbers are borrowed
observations, not an allocated mapping to unmap.

An unexpected residual resource or failed release reports
`cleanup=unconfirmed self_pin=held binding_retained=unconfirmed`. It retains its
state and an extra self-reference to prevent normal unload, but releases its
known PM mutex. This is code-lifetime preservation, not corruption recovery.
Do not force unload, retry or claim cleanup in that case.

## Fresh single-run collection

Verify current stock identity, boot identity, the selected bound platform device
and helper absence. Transfer the exact module to a unique file on verified
tmpfs and verify the received bytes. Load once, read the fresh receipt after
init returns, and remove only the helper belonging to that attempt when its
receipt confirms no retained binding or self-pin. On a timeout, inspect state
and identity; do not blindly repeat the load.

Confirm helper/file absence and compare boot identity, online CPUs, the bound
device and a captured kernel-log tail. No power/wake command, physical cable
change, controller register test or sound test is needed for this metadata
diagnostic. Its eventual PASS would establish a historical preparation snapshot,
not runtime-PM exclusion, powered hardware, DMA inactivity or terminal readiness.
