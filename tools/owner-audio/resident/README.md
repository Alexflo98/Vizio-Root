# Offline terminal APROC extension

This owner-written ARM unit runs the bounded lane-request core and permanently
parks the APROC. It is an **offline implementation**, not a physical stop or
audio-ready backend. It contains no vendor payload, deployer, flash operation,
watchdog service, reset/hold transition or normal-boot integration.

The separate prepared-image patch and its compound profile must bind this exact
extension, the base image, the retained arena and the original mailbox helper.
Adding command3 changes the base-image hash. The existing read-v1 host pin is
incompatible and must not be bypassed or reused for a combined image.

## Build and inspect

With Python3, clang supporting ARM ELF output and GNU ARM binutils installed:

```sh
python3 tools/owner-audio/resident/build.py --output /tmp/aproc-terminal-build
python3 tools/owner-audio/resident/test_build.py \
  --elf /tmp/aproc-terminal-build/terminal.elf
```

The output directory must be new. `--cc` and `--ld` select executable paths.
Build outputs include ELF, linker map, object/stack-usage files, section/symbol
JSON, source identities and commands, and deterministic `terminal.bin` of
exactly 131072 bytes. This build requires only public owner sources. The
linked code calls a pinned factory helper when executed; building the extension
does not require, stage, boot or redistribute the factory image.

The linker rejects unexpected allocations, nonempty veneers/PLT and overflow.
The packager rejects undefined symbols, residual relocation sections, unknown
sections, invalid entry/layout/ABI, overlapping or writable-executable load
segments, and nonzero initial data/gap/stack. Two compiler memory helpers are
implemented locally, including exact byte-count tails. There are no runtime
constructors, heap, libc, thread, scheduling or delay dependencies.

## Fixed address and callback ABI

| APROC-visible span | Use |
| --- | --- |
| `0x01800000..0x01810000` | Entry, ARM code, read-only ops and constants. |
| `0x01810000..0x01810030` | 48-byte diagnostic context, offsets in `terminal.h`. |
| `0x01810100..0x0181039c` | Separate 668-byte lane report. |
| `0x01811000..0x0181e000` | Unused reserved gap; not an MMU guard page. |
| `0x0181e000..0x01820000` | Private descending 8-KiB stack. |

Ranges have exclusive ends. The full binary initializes every byte outside
code/rodata to zero, including data, gap and stack. Under the proposed
base-relative arena convention this allocation would occupy host arena offsets
`0x01841000..0x01861000`. That arithmetic is **not proof** of actual tail DRAM
decode, executable visibility or a host alias. The host must retain the entire
allocation and keep it unavailable to other allocators.

The intended entry is a single ARM branch from existing type1/command3 callback
`0xd760` to `owner_terminal_entry` at `0x01800000`. The stock dispatcher supplies
the callback address in r0; it does not pass an argument pointer. The entry:

1. Sets CPSR IRQ/FIQ masks using registers only, reads actual CPSR back and
   requires little-endian ARM IRQ mode. Wrong entry state reaches a register-only
   park without stack, literal, request-record or lane access. User mode cannot
   be assumed to permit interrupt masking; this check is not physical recovery.
2. Installs the owned stack before calling C. It never uses or restores the
   inherited stack, LR, SPSR or factory IRQ return state.
3. Initializes its context/report and snapshots four words at APROC `0x9dd9c`:
   `{type,command,polls,cookie}`. The accepted request is `{1,3,1..1024,nonzero}`.
   Cookie0 parks with no mailbox or lane MMIO. Other invalid requests with a
   nonzero cookie publish the invalid-result code without touching lane words.
4. Calls the unchanged fixed three-bank/six-lane core once. Immutable ops use
   exact absolute APROC addresses; no caller address is accepted. Guard checks
   actual CPSR, owned SP, context identity/active state and a finite callback
   limit `103 + 18*polls`. This is a software-work bound, **not elapsed time**.
5. Publishes a terminal result and parks on success and bounded failure. It
   never acknowledges the original IRQ source, yields, reenables lanes or
   returns to the factory dispatcher or its interrupted worker.

`owner_terminal_read/write` accept only APROC words `0xf0008034`, `0xf0000000`,
`0xf0000c00/c0c`, `0xf0000e00/e0c` and `0xf0001000/100c`. Reads require an aligned
output word inside the owned stack. Invalid context/address/output is refused
before IO. Valid accesses are direct volatile word instructions; a real abort
or bus stall is **not caught or translated into an IO error**. The independent
host ownership, physical access ordering and IO lifetime contracts still apply.

## Terminal publication and retained lifetime

The immutable absolute helper symbol `owner_factory_mailbox_write=0x270` uses
`r0=index,r1=value`, reads APROC `0xf0008904` before the mailbox store, and returns
1 on accepted indices. The wrapper checks this return before proceeding past
invalidation or status publication; after the final cookie call it always parks.
Packaging must pin its
36 bytes and literal `0x2b8=0xf0008000`; this source does not replace the helper.

For a nonzero cookie the wrapper writes reply word3=0, executes a zero-operand
CP15 synchronization instruction, performs the request, writes signed result
to word4, executes the second zero-operand synchronization instruction, commits
the cookie to word3 and enters a permanent branch loop. Helper refusal prevents
later publication. No source notification or reply words5/6 are written.
The final state check never turns a failed core result into success.

Result0 means only `OWNER_LANE_REQUESTS_CLEAR`: all selected request bits were
observed clear and the final core guard passed. Negative results preserve the
core's invalid/guard/IO/timeout meanings. They do not trigger cleanup, rollback
or retry. The host must reject stale/baseline matches and never reuse a cookie
within the retained ownership lifetime, including across read and terminal
commands that share reply words.

A terminal cookie is not ordinary read retirement. The surrounding IRQ ACK is
intentionally unreachable, so the host retains both request streams, response
words, firmware, extension, stack/report, physical mute and backing arena after
success, failure or timeout. No next command, READY transition, resource release,
RAM replacement, hold or reset is authorized merely by this response.

The RAM report is diagnostic state only. It is not cleaned for coherent host
consumption; the two barriers do not establish that visibility. Actual mailbox
ordering, tail addressing, physical interrupt behavior, lane request/status
meaning, other bus agents and transaction/cache drain remain unverified. Masking
IRQ/FIQ and parking proves only the inspected local software control-flow
property under its execution assumptions. Abort/debug/reset behavior and a
stalled MMIO can prevent publication. External recovery must be independently
justified; this code never feeds a watchdog.
