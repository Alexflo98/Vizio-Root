# Bounded Ethernet stop requests, without a drain claim

The portable [stop-request component](../tools/owner-handoff/star_stop_request.c)
implements the register subsequence established by the
[factory stop review](mg186-ethernet-stop-access.md). It records whether each
operation was attempted and whether its callback succeeded. It does not modify
descriptors, reclaim buffers or implement a live register backend.

## Exact sequence and refusal policy

The seven IO operations are fixed; offsets are relative to a separately bound
MAC register window:

| Step | Operation | Value |
| --- | --- | --- |
| 1 | Write interrupt mask `+0x54` | `0x1ff` |
| 2 | Read TX control `+0x34` | Retain raw sample |
| 3 | Write TX control `+0x34` | Sample OR STOP bit 1 |
| 4 | Read RX control `+0x38` | Retain raw sample |
| 5 | Write RX control `+0x38` | Sample OR STOP bit 1 |
| 6 | Read interrupt status `+0x50` | Retain raw sample |
| 7 | Write interrupt status `+0x50` | Echo that sample |

The archived TX/RX helpers perform a raw-preserving OR with bit 1, followed by
descriptor ownership stores. This component deliberately omits those stores:
software setting COWN cannot prove hardware stopped. The interrupt-mask literal
matches the factory but does not prove that every source is masked.

Matching headers name START bit 0 and RESUME bit 2, with START macros explicitly
resetting descriptors. The factory STOP write can replay those sampled bits;
the inspected evidence supplies no command self-clear or priority semantics.
The owner policy therefore refuses either bit before that channel's write.
It preserves all other sampled bits, including an already-set STOP. It also
refuses an all-ones read rather than echoing it. Both refusals are conservative
new admission rules, not factory behavior or proof that all ones is a bus error.

These refusals can occur after earlier writes. In particular, TX refusal follows
the mask write, and RX refusal can follow both mask and TX writes. The result
always retains their evidence; there is no rollback, retry or cleanup.

## Timing and partial writes

One caller-supplied absolute deadline surrounds every IO operation with pre/post
clock checks, followed by a final success check: at most seven IO callbacks and
15 clock callbacks. Equal samples pass. Backward/wrapped time, any clock error
or a sample at/after the deadline stops the sequence. There is no local deadline
renewal, delay or polling. A callback that traps or stalls cannot be interrupted
by this pure component.

Every admitted call consumes its request before callbacks and publishes one
complete or partial report. Invalid/spent requests preserve caller storage and
perform no callbacks. The [header](../tools/owner-handoff/star_stop_request.h)
defines exclusive storage and callback contracts.

The report distinguishes attempted writes from successful callback returns. A
failed write may already have changed hardware; the proposed value and attempt
remain recorded. Successful raw reads and write-success flags survive later
time failures. A post-IO time failure takes precedence over an IO error, while
both raw error codes remain available. Failed read/clock output is ignored.

`REQUESTS_ISSUED` means only that all callbacks and time checks succeeded. It
does not mean HALTED, DRAINED, all interrupts cleared, RAM protected or audio
ready. Every admitted outcome requires retaining resources. No result supplies
permission to release buffers or jump to the owner kernel.

## Reproduce the portable checks

From the repository root, create a fresh temporary build directory:

```sh
star_stop_build=$(mktemp -d)
clang -std=c99 -Wall -Wextra -Werror -Wconversion -Wshadow -pedantic \
  -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/star_stop_request.c \
  tools/owner-handoff/test_star_stop_request.c -o "$star_stop_build/test"
"$star_stop_build/test"
```

Expected: `PASS: 119 scenarios / 11758 checks`. The optimized build replaces
the sanitizer/debug flags with `-O2`. Both recorded modes pass. Tests use
synthetic callbacks, including writes deliberately applied before returning
an error. They cover every IO/clock failure position, time expiry/backward/wrap,
partial evidence, action-bit/all-ones refusal and consume-once admission.

The preliminary harness passed 119 scenarios / 11,143 checks. The final harness
adds 615 assertions for callback-success masks, raw retention and clock-failure
stage/phase; both full final modes passed. Production source did not change
between these runs. Independent final source/test review found no concrete
defect and rechecked the three archived function spans against the factory Image.
The actual GCC 4.8.5 kernel object also passes the same unchanged harness under
Linux-user ARM emulation: 119 scenarios / 11,758 checks. Its full 832-byte text
matches the linked executable after two expected absolute relocations for
`memset` and `memcpy`; the core was not recompiled for that executable. Three
imports match archived stock export target/name pairs. Memory/unwind services
come from the userspace harness/libraries, not executed stock kernel services.
The prepared kernel configuration retains six differences from stock; this is
not an exact stock-kernel rebuild or owner Image. The 60-second process timeout
bounds the test process, not hardware callback latency.
The [evidence index](evidence/mg186-star-stop-request-2026-11-30.json) binds
the source, final tests, reviews and static access findings to their exact hashes.

## Remaining integration

No MAC access backend or loader wiring is supplied here. The caller must
establish actual register accessibility and complete terminal writer exclusion.
The four external clock/power observations alone do not establish those facts.
Likewise, a held net-device reference retains the object, not every DMA packet
buffer: completion/NAPI can unmap, free or replace those buffers while references
and RTNL remain held. Any later inventory needs complete terminal exclusion and
its own coverage proof. Stop requests supply no independent DMA completion or
old-RAM non-reuse guarantee. All current work is local/offline; no TV operation
or sound test occurred.
