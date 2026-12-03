# Verify saved mute results without confusing load success with mute success

The mute diagnostic deliberately returns successful module initialization after
it acquires its lease, including when the assertion fails. This keeps retained
owner storage alive until reboot. Consequently `module_loaded=1` establishes
that loading completed, not that the GPIO observations matched.

[`verify_mute_result.py`](../tools/owner-trial/verify_mute_result.py) is a pure
offline consumer of an independently pinned package report, its package bytes,
a pinned recovery record and the recorded artifacts. It executes no device
commands. [`mute_result_log.py`](../tools/owner-trial/mute_result_log.py) parses
the messages actually emitted by the current diagnostic and PID 1.

## Digital evidence and its limits

The two complete 64 KiB RAM reads must match. The RAM log must have its expected
magic, stage 2, bounded used length and no wrap. USB must begin with the exact
run/trial header. Both logs must contain the same complete ordered diagnostic
and PID-1 events. Missing, repeated, reordered, malformed or divergent events
cannot establish a completed result. The USB close message is required only
in RAM: PID 1 emits it after the USB file has closed.

A digital pass requires a successful claim and assertion, all five preflight
valid bits, already selected GPIO routes/output directions, all four valid
readbacks for each pin, no mismatch, six attempted writes and no deadline
expiration. GPIO205 must read low and GPIO211 high. The written lease must
remain retained with release returning `-EBUSY`; END must agree with the
earlier return codes. A complete supported failed assertion produces a failed
result even when module initialization succeeded. Incomplete or inconsistent
records are refused rather than promoted to a pass.

The supported complete failures occur after a successful claim. Claim refusal,
USB setup/snapshot/close failure or an unfinished transaction is refused as
incomplete/unsupported evidence, with the original inputs preserved.

These checks establish consistency of saved **digital observations**. They
cannot establish electrical/acoustic mute, functioning speakers, current TV
state, absence of other register writers or launch readiness.

## Package and recovery bindings

The package report must be an independently reviewed `mg186-mute-package-v1`
output. The verifier checks its run, stock boot ID, USB trial, logger tag/range,
profile and actual package bytes. It does not reassemble the kernel or replace
the earlier build review. Recovery artifacts must identify that same package,
run, USB trial and logger address, with exactly one recorded launch.

The new `mg186-mute-recovery-v1` record has these exact fields:

| Field | Contract |
| --- | --- |
| `schema` | `mg186-mute-recovery-v1` |
| `kind` | `captured` or explicitly selected `rehearsal` |
| `run`, `usb_trial` | Expected 32-character lowercase hex identities |
| `boot_id_before` | Expected original stock boot UUID |
| `package_sha256` | Complete assembled package digest |
| `logger_physical` | Integer address from the pinned package logger receipt |
| `launch_count` | Integer 1; this is a recorded observation |
| `started_at_ms`, `recovered_at_ms`, `captured_at_ms` | Integer timestamps, ordered start < recovery <= capture |
| `artifacts` | Exactly the eight records below; each has relative `path`, `bytes`, `sha256` |

| Artifact | Recorded contents |
| --- | --- |
| `ram_cached`, `ram_uncached` | Complete 65,536-byte recovered log buffers |
| `usb_log` | Original USB log bytes, including its run/trial header |
| `boot_id_first`, `boot_id_last` | New stock boot UUID lines bracketing recovery capture |
| `kernel_release` | Exact release line matching the independently expected release |
| `cpu_online` | `0-3` followed by newline |
| `modules` | Complete module-list text; `mtk_mod` must be Live and trial modules absent |

The two new boot IDs must agree and differ from the original. The module list
rejects duplicate/malformed records and leftover logger, keeper, handoff, mute
or clock diagnostic modules. File lengths/digests and per-artifact bounds are
checked before interpreting the contents.

The acquisition process must supply and preserve the actual order and origins
of these observations; this verifier does not acquire them. A matching release
and driver list do not authenticate the running kernel's bytes. A changed boot
ID does not establish watchdog causality or exclude a manual power cycle.
Both limitations remain explicit false fields in every result. Elapsed time is
labeled **recorded recovery elapsed time**, not a measured watchdog guarantee.

## Run entirely offline

After separately acquiring and reviewing the inputs, run from the repository
root, using local paths and independently recorded digests:

```sh
python3 tools/owner-trial/verify_mute_result.py \
  --package-report "$PACKAGE_REPORT" --package "$PACKAGE_BYTES" \
  --package-report-sha256 "$REVIEWED_PACKAGE_REPORT_SHA256" \
  --recovery "$RECOVERY_RECORD" --recovery-sha256 "$REVIEWED_RECOVERY_SHA256" \
  --run "$EXPECTED_RUN" --boot-id "$EXPECTED_ORIGINAL_BOOT_ID" \
  --usb-trial "$EXPECTED_USB_TRIAL" --stock-release "$EXPECTED_STOCK_RELEASE" \
  --output "$NEW_RESULT_DIRECTORY"
```

Synthetic input requires `kind=rehearsal`, a rehearsal package and the explicit
`--rehearsal` flag. Saved capture provenance remains a caller assertion, not a
device-authentication mechanism. An independently recorded digest is required;
hashing an unreviewed input does not establish its origin or approval.

Exit 0 means a complete consistent record of passing digital checks. Exit 1
means a complete supported failed assertion; its result is still saved. Exit 2
means the supplied evidence was refused. `result.json` is linked into place
only after complete validation and serialized-byte verification in a new
directory. Existing results are never overwritten. A pending file after a
publication error is not a committed result. Original input evidence remains
untouched.

Public tests need Python 3 and no firmware payload or TV:

```sh
python3 tools/owner-trial/test_mute_result_log.py
python3 -O tools/owner-trial/test_mute_result_log.py
python3 tools/owner-trial/test_verify_mute_result.py
python3 -O tools/owner-trial/test_verify_mute_result.py
```

The parser passes 32 groups and the wrapper passes 21 groups in each Python
mode, including Python 3.9.6. The wrapper tests use the actual assembler with its existing explicit synthetic
module-pin substitution, plus generated log/recovery observations. They test
saved-record interpretation, not physical mute or recovery. The final
[evidence summary](evidence/mg186-mute-result-2026-11-30.json) records exact source
pins, tested counts and archive binding. The next preparation work still
includes complete protected-memory inventory and actual recovery acquisition;
no launch path is added by this result verifier.

A format-only check also consumed 56,392 bytes of earlier clock-console text
and 857 contiguous USB records. The console text used a synthetic RAM header;
this did not validate the earlier retained header or produce a mute verdict.
It found two vendor ANSI resets in each log. Only that exact reset is admitted;
fault/target detection removes it so it cannot conceal a message, while exact
diagnostic matching retains it and rejects altered events. An independent
source review checked the final parser, wrapper and this formatting correction.

Frozen local evidence is `private/audio-mute-result-2026-11-30/`, manifest
SHA-256 `143051925f4555b20ec7c1a1a791f04f8153e4a8beb003600e6d122bdc969e95`.
No kernel/module build or new physical observation was needed for this block.

## Subsequent recovery-status acquisition component

[`collect_recovery_status.py`](../tools/owner-trial/collect_recovery_status.py)
implements the status-read portion of a future recovery capture. It does not
launch, reboot, repair or wait for the TV to return. It obtains no RAM or USB
diagnostic logs. Development and validation of this component are offline;
its SSH CLI must not be invoked until a new authorized device window.

The collector issues exactly five fixed `cat` commands, in order: the recovered
boot ID, kernel release, online CPU list, module list, and boot ID again. It
uses the verifier's existing status parser to require a changed stable boot,
the expected stock release, all four CPUs, a live factory driver and absence
of the supported trial-module names. Each response has a fixed size bound.
One 60-second monotonic deadline covers the operation, with at most 10 seconds
per command and no retries. Clock regression, deadline expiry or changed
transport provenance refuses publication.

Bounded returned bytes are saved before subsequent deadline or semantic checks.
On failure, earlier raw files and a failure record remain; a transport exception
may not expose the failing command's partial bytes. Output directories are new
and cannot be reused. After complete parsing and saved-file verification,
`observation.json` is hardlinked into place last. The pending file remains as
the same inode, avoiding a cleanup operation after the success commit.

The schema is `mg186-recovery-status-observation-v1`. It records the caller's
run/original boot/release bindings, command order and bounds, artifact digests,
parsed observations, transport kind and elapsed collection time. It explicitly
leaves complete recovery, watchdog causality, authenticated kernel identity,
physical RAM retention and launch readiness false. Replayed bytes must retain
`kind=rehearsal`; the transport's label is not device authentication.

Its boot-ID pair brackets **only these five status reads**. A future complete
recovery acquisition must bracket RAM/USB logs as well and bind the actual
launch separately. Appending separately acquired logs to this subrecord would
not establish that order or prove a complete recovery transaction.

Public checks use synthetic transports and the real status parser:

```sh
python3 tools/owner-trial/test_collect_recovery_status.py
python3 -O tools/owner-trial/test_collect_recovery_status.py
```

The [status-acquisition evidence](evidence/mg186-recovery-status-2026-11-30.json)
records final source pins, checks and the local archive. No real SSH command
or physical recovery observation is implied by the test results.
