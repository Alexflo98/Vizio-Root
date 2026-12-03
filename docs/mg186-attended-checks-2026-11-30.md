# November 30 attended checks: xHCI binding and stored audio state

After the owner confirmed being home, the reversible xHCI diagnostic passed
on the TV. A separate read-only audio baseline captured three matching GPIO
and stored clock-meter samples. Neither operation rebooted the TV, launched the
owner kernel, changed settings or played sound.

## Reversible xHCI diagnostic

The exact [packaged diagnostic](../tools/owner-handoff/XHCI-BINDING-DIAGNOSTIC.md)
was uploaded once to a unique tmpfs file, verified byte for byte by digest and
loaded once. Its unique-run receipt reported successful preparation and release,
no retained binding, no self-pin, released PM ownership and no controller MMIO.
Normal unload succeeded, and both helper and temporary-file absence were checked.

All 27 recorded transport steps returned successfully, without a timeout.
Postflight checks found the same boot identity, four online CPUs, selected driver
binding and captured 80-line kernel-log tail. These are scoped observations,
not proof that every aspect of the running system was unchanged.

This establishes one physical **metadata/reference preparation and release**
result for the built-in xHCI path. It does not establish controller power/access,
hardware halt, DMA inactivity, retained terminal ownership or kernel-launch
readiness. The earlier MUSB binding result and this xHCI result are separate
historical snapshots; no simultaneous retained USB binding was tested.

## Read-only audio baseline

The existing pinned reader opens `/dev/mem` read-only and maps pages with
`PROT_READ`. Its upload was verified before execution. Three ordered batches
read chip identity, the five GPIO words and meter control/count/control. The
duplicate control reads remain separate observations in the private record.

All three batches agreed:

| Observation | Stored value |
| --- | --- |
| GPIO 205 | GPIO route, output direction, latch high, input sample high |
| GPIO 211 | GPIO route, output direction, latch low, input sample low |
| Meter control before/after | `0x80000200` / `0x80000200` |
| Stored meter count | `0x6c00` |

The GPIO states match the earlier stock baseline. No mute assertion, direction
change, meter reset/start or frequency measurement occurred. A stable stored
count is not a fresh measurement, and GPIO readback is not acoustic mute proof.
The temporary reader was removed; boot identity, CPU state and selected xHCI
driver remained the same at the end of this separate capture.

## What remains

Owner-kernel mute and playback still require the scoped RAM-handoff prerequisites,
including remaining Ethernet/other-DMA coverage and fresh launch/recovery bindings.
The first audible test also needs verified output control. No screen observation
or physical action was required from the owner during these two checks.

The [sanitized evidence](evidence/mg186-attended-checks-2026-11-30.json) identifies
the exact private receipts and scripts without publishing owner connection or
boot/run identifiers. All records and repository changes remain local.
