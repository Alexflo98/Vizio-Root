# Bounded observation of four Ethernet power prerequisites

The [portable observer](../tools/owner-handoff/star_external_observer.c) now
implements the four-read policy grounded by the
[separate control-resource review](mg186-star-control-resources.md). It uses
supplied callbacks; this checkpoint adds no live hardware backend or loader
integration and performs no register access on the TV.

Its result is deliberately narrow: `EXTERNAL_BITS_MATCHED` means four sampled
fields matched their predicates within the observed deadline. It is not MAC
readiness, complete initialization, actual clock delivery, DMA drain or safe RAM
reuse. A mismatch is a distinct positive result, not a successful readiness check.

## Fixed sequence and partial observations

Read PDWNC `+0x90`, then `+0x94`; only after both predicates match, read CKGEN
`+0x164`, then `+0x1c0`. The masks and expected values match the archived
instruction/header contract. In particular, PDWNC `+0x94` bit 3 is intentionally
outside the predicate. Unmasked bits remain in the raw report but do not affect
the comparison. The observer stops at the first mismatch or failure.

There is no MAC access, write, polling, repair, acknowledgement, delay, retry,
allocation or resource acquisition. The caller must separately supply genuine
retained lifetimes, validated control resources, correct ordered reads and the
required access/PM/device/worker/terminal context. Neither an argument nor a
successful result establishes those requirements.

A request is consumed before its first callback. Invalid or already-consumed
calls invoke no callbacks and leave request/report storage unchanged. Every
admitted return publishes one complete or partial report. The request, operations
and report objects must be separate; callback context may reference them but may
not mutate them or reenter the operation. Callbacks may update their own context.

The report includes stage and phase, all successful raw samples and a valid mask,
read attempts/completions, clock attempts, first raw IO/clock error, mismatch
index, deadline and accepted time observations. A failed callback's output is
ignored. A successful read remains valid even if its following clock check fails.
When an IO callback and its following time check both fail, the time failure
determines the returned result while both raw errors remain recorded.

## One absolute deadline

The caller supplies one nonzero absolute deadline in the same unsigned 64-bit
monotonic epoch as the clock callback. Every read has a pre-check and post-check;
matching all four predicates also requires a final time sample. There are at
most four reads and nine clock calls. No local allowance is created or renewed.

Equal timestamps are permitted. Callback error, backward/wrapped time, or
`now >= deadline` refuses success. The time fields retain successful
nondecreasing samples, including an expired sample; a backward sample cannot
replace them. These checks bound callback count and detect observed expiration.
They cannot interrupt a stalled callback, bus fault or hardware access and do
not establish a hard wall-time guarantee or atomic four-register snapshot.

## Reproduction and validation

The standalone [test](../tools/owner-handoff/test_star_external_observer.c) needs
no firmware or device. From the repository root, build into a fresh directory:

```sh
observer_build_dir=$(mktemp -d)
cc -std=c99 -O1 -g -Wall -Wextra -Werror \
  -fsanitize=address,undefined -fno-omit-frame-pointer \
  tools/owner-handoff/star_external_observer.c \
  tools/owner-handoff/test_star_external_observer.c \
  -o "$observer_build_dir/test-observer"
"$observer_build_dir/test-observer"
```

Both the sanitizer build and the optimized host build pass 209 scenarios /
12,501 checks. Cases exercise every predicate bit, ignored bits, exact read and
clock ordering, each callback failure position with either return-code sign,
deadline boundaries, backward/wrapped time, partial evidence, simultaneous
failures, one-shot behavior and untouched output on invalid/spent calls.

The actual GCC 4.8.5 kernel object passes the same unchanged test under QEMU ARM,
also 209 scenarios / 12,501 checks, with a 60-second process limit. Its 620-byte
executable section and 64-byte predicate table match the linked test image after
the three expected relocations. The test does not substitute a separately
recompiled core. Callback state and memory helpers are a Linux userspace harness,
not actual stock kernel services or hardware. The prepared kernel configuration
retains its six documented differences from stock.

The preliminary host pass had the same 209 scenarios and 12,433 checks. The
final test added 68 stage/phase assertions before both full final host runs.
A subsequent header-only context clarification preserved preprocessed source
identity; it changed no runtime behavior. Those earlier results remain separately
recorded. Independent source review found no behavioral defect.

Exact sources, build identities, test outputs and review records are in the
[checkpoint evidence](evidence/mg186-star-external-observer-2026-11-30.json).
The next integration must provide actual retained Linux context and ordered
register/counter callbacks before this policy can participate in a physical
test. It still cannot authorize later MAC access or establish audio playback.
All work remains local and offline.
