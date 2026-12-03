# One capture session and retained module references

The November 30 autonomous continuation joins the two observation collectors
and adds a separate module keeper. These are offline preparation components.
They have not run on the TV, and they do not establish a launch-ready mute trial
or speaker playback. New work remains local under the resumed goal.

The later [sealed-reader checkpoint](mg186-sealed-readers.md) completes the
remaining reader builds and replaces source-path execution with verified
immutable copies in an explicit new worker mode. Counts and open reader-build
items below describe this document's preceding checkpoints; the linked summary
records the current integration and its remaining limitations.

## Join the observations without renewing freshness

[`capture_mute.py`](../tools/owner-trial/capture_mute.py) runs the actual logger
collector, context collector, and logger collector again in that order. All
54 read commands share one 60-second budget. A component cannot reset the
outer deadline. The capture requires explicit boot, run, logger tag and USB
identities, four distinct reviewed readers and a pinned supplemental inventory.

Before publishing, the coordinator reads the saved component JSON and artifacts
again through the existing descriptor-based checks. Every artifact length and
digest must match. All four allocation snapshots must agree, both logger
readbacks must pass, and the logger must fit captured RAM without overlapping
the display or supplemental ranges. The complete display validator and bounded
protected-range union are reused. Provenance cannot change between reads.

The last step links `capture.json` into place. It has the existing
`mg186-mute-capture-v1` shape and eight artifacts, so the assembler consumes it
without a conversion. `session.json` records the component digests, command
count, times and known ranges. Partial output and `failure.json` survive a
failure. A component record or `session.json` alone is not a completed capture.

Fourteen integration/failure groups pass in normal and optimized Python. They
exercise all 54 command failure positions, changed allocation across context,
deadline/provenance changes, modified serialized files, symlink replacement,
protected overlaps, CLI input pins and actual assembler consumption. Transport
and hardware data are synthetic; the factory and mute-module fixture pins are
explicit test substitutions. No SSH was invoked.

## Keep the logger and factory module from normal unloading

[`owner_trial_lease.c`](../tools/owner-modules/owner_trial_lease.c) is a new,
separate stock-kernel module. The existing logger and allocation profile remain
unchanged. Its fixed profile is `mg186-mute-modules-v1`, and loading it requires
`arm=1` and a fresh 32-character lowercase hexadecimal `run` identity.

Under the stock `module_mutex`, it finds `ram_log_probe` and `mtk_mod`, requires
both to be LIVE and takes references. The explicit LIVE check matters: this
stock `try_module_get` also accepts a COMING module. Any acquisition or
registration failure releases exactly the references obtained.

Only after acquiring both targets does it register a read-only misc device,
`/dev/owner_trial_lease`, requesting mode 0600. Reading returns an immutable
profile/run/target receipt. An ordinary read-only open obtains the keeper's
`file_operations.owner` reference. Thus the intended chain is:

```text
open device FD -> keeper module -> logger and factory modules
```

`O_PATH` does not create that chain. The FD must stay open in the process
coordinating the trial; opening it separately for every command would leave
gaps. After the final FD closes, the keeper can be unloaded normally. Its exit
withdraws the misc device before releasing the two targets. Multiple FDs are
allowed; this is not an exclusive-session lock. The supported kernel must have
forced module unloading disabled.

Twenty-three cases pass against the actual keeper source under explicit host
models, both with ASan/UBSan and optimized. They cover acquisition failures,
module states, registration/open races, cleanup ordering, multiple FDs and
read behavior. They model the kernel services and do not execute real VFS or
module-loader concurrency.

The isolated offline ARM build produced module SHA-256
`c4a9af20e4bff83e5e17e81cd5a8efc6e5a07e24ab353641b5828a42bd7276a5`.
All 16 imports match actual active export records in the pinned stock Image.
Full DWARF layouts for `module`, `file` and `file_operations` equal a previously
loaded helper's layouts. The new compiled `miscdevice` is 36 bytes; its field
offsets independently agree with archived stock register/open/device-node
instructions. The stock code also confirms the `fops.owner` acquisition path.

The prepared configuration is not byte-identical to factory: the retained
build report lists the existing six active crypto/FIQ differences. Original
source comparisons, exact imports and the scoped ABI checks support this
component; they do not erase that difference or prove actual module loading.

## Retain the FD through a persistent read worker

[`held_read_worker.c`](../tools/owner-trial/held_read_worker.c) opens the keeper
with an ordinary read-only descriptor, checks its character-device identity,
root ownership, mode 0600, sysfs device number and complete run-bound receipt.
Only then does it acknowledge startup. It retains the FD throughout the
session and passes it to each executed reader without `FD_CLOEXEC`.

The worker accepts bounded binary frames containing argv, output limit and
timeout. It executes argv directly, with no shell interpolation. The three
collector applets map to explicit BusyBox; other commands must use canonical
`/tmp/` reader paths. The reviewed caller still owns command semantics and
reader identity: this transport is not an untrusted-command sandbox.

There are at most 54 commands, 10 seconds per command, 128 KiB stdout and 4 KiB
stderr. The session has one 60-second budget including idle time. A heartbeat
after the final command leaves the keeper held and renews no deadline. A
failure is terminal. Child stdin is detached from the protocol, and process
groups are killed on timeout/output overflow with bounded cleanup. An escaped
or uninterruptible task is not certified stopped; it may retain its inherited
FD. Response transmission uses the session deadline; the host also rejects a
response arriving after the shorter request deadline.

[`held_reader.py`](../tools/owner-trial/held_reader.py) implements the matching
host transport. Its `capture` method binds the capture run to the held run and
checks a heartbeat before and after the existing coordinator. The caller keeps
the context open for later preparation. If the final heartbeat fails, an
acquisition may remain on disk, but the held session is failed. No reconnect or
retry can turn it back into a valid session. Local SSH cleanup does not prove
remote termination. The existing collectors can still be used separately;
they do not automatically obtain this lifetime support.

Seventeen process-test groups pass with sanitizers and optimized, including the
actual host adapter talking to the compiled rehearsal worker. Eleven adapter
groups pass in normal and optimized Python, including a complete synthetic
54-read acquisition over one local stream. The rehearsal build replaces device
acquisition with an inherited regular receipt file and uses a different
handshake, so its evidence cannot be silently presented as a live capture.

Static ARM production and rehearsal binaries build with soft-float ARMv7 and
no dynamic interpreter. Six additional groups execute the rehearsal worker
under QEMU Linux-user, covering all 54 commands plus heartbeat, inherited FD,
binary output, zero output, failure, timeout, overflow and receipt/argv refusal.
QEMU translates syscalls into the VM kernel; fixture children run native VM
Python. This does not execute stock Linux 3.18 VFS or the real misc device.
The production worker is compiled only and has never executed on the TV.

Final production-worker SHA-256:
`cdd39071cca4d7de9408e260831dc20d0d2d16bff2a0cf788837c3557babb90d`.
Rehearsal-worker SHA-256:
`4e6df719398798f387ea1a40522f122033603b6ec6179a369bc4842cbc6bd613`.
The local archive retains an earlier preliminary build separately; only the
final build is bound to the current source and evidence summary.

## Assemble the package before releasing the session

[`prepare_held.py`](../tools/owner-trial/prepare_held.py) now connects the actual
collector and assembler through an already open `HeldReader`. It starts with an
unused command budget, verifies the separately reviewed build pin and every
build artifact, then obtains and rereads the capture through that same process.
The boot/run/tag/USB bindings, provenance, process identity and original
deadline must remain consistent.

After assembly, the coordinator reads the saved package and JSON back and
compares their complete bytes, sizes and hashes. A final heartbeat precedes the
exclusive `prepared.json` commit. Success leaves the caller's reader open;
failure permanently poisons and closes it, preserving partial output and a
failure record where possible. `package.json` alone does not establish completed
preparation. Freshness is enforced even for this API's rehearsal mode.

Seventeen groups pass in normal and optimized Python. They use the real
collector and assembler, a local framed peer and explicitly substituted
synthetic factory/mute fixture pins. The tests cover changed input/output files,
provenance/process/deadline changes, assembly failures, final-heartbeat failure
and failed publication. This observes a held preparation session; it does not
approve upload, actual staging, watchdog arming or launch.

## Fix the earlier metadata reader's size limit

Inspection found that the earlier `read-kmeta` accepted at most 4,096 bytes,
while the collector requests the complete 5,760-byte OSD table. The source and
actual archived ARM instructions both reject that request before opening the
device. Splitting the table would exceed the current 54-command contract.

The new public [`read_kmeta.c`](../tools/owner-trial/read_kmeta.c) accepts up to
8,192 bytes in one read. It preserves the earlier bounded virtual window
`[0xbee00000,0xe8000000)`, uses 64-bit file offsets, strictly parses hexadecimal
addresses and decimal sizes, and checks the complete extent. Addresses outside
that helper window fail even if a generic collector layout accepts them.

It opens only `/dev/kmem` read-only, performs one exact `pread`, closes only the
descriptor it opened and emits binary output after a complete read and
successful close. Short/error reads produce no output; partial/interrupted
writes are handled explicitly. It leaves the inherited keeper FD alone.

Sixty-six syscall-model cases pass with host sanitizers, optimized host code and
compiled ARM code under QEMU. They include 640/5,760/8,192-byte reads, boundaries,
overflow, invalid arguments and IO failures. All device syscalls are explicit
substitutes in the harness. The production static ARM reader is built but never
executed; SHA-256:
`3d951a36b99e35b942660c00295279ca76b8e872d68a8ca67c07e47655e5117b`.
The old reader binaries remain unchanged. The other three historical reader
sources match the collector interfaces, but their complete original build
commands were not found; fresh reproducible bindings remain the next task.

## What remains outside these components

Module references do not freeze driver state, stop DSP/DMA, pin reader contents,
prove physical RAM retention or make a supplemental inventory complete. USB
write/recovery evidence, final board DT/build/loader binding, actual staging
allocation and owner-observed hardware validation remain separate requirements.
The broader audio backend still needs first-installation quiescence, routing,
processor startup/acknowledgement and a controlled quiet playback test.

Capture, pinned assembler inputs and the final package are now joined while
the same session is held. The complete real reader set still needs matching
build and behavior bindings; path hashes alone do not exclude replacement races.
No live deployment command is provided by this checkpoint.

## Reproduce the public checks

From the repository root, with Python 3 and a host C compiler:

```sh
python3 tools/owner-trial/test_capture_mute.py
python3 -O tools/owner-trial/test_capture_mute.py
python3 tools/owner-modules/test_owner_trial_lease.py
python3 tools/owner-modules/test_owner_trial_lease.py --mode optimized
python3 tools/owner-trial/test_held_reader.py
python3 -O tools/owner-trial/test_held_reader.py
python3 tools/owner-trial/test_held_read_worker.py --mode sanitize
python3 tools/owner-trial/test_held_read_worker.py --mode optimized
python3 tools/owner-trial/test_prepare_held.py
python3 -O tools/owner-trial/test_prepare_held.py
python3 tools/owner-trial/test_read_kmeta.py --mode sanitize
python3 tools/owner-trial/test_read_kmeta.py --mode optimized
```

The stock module build/export/ABI evidence additionally requires separately
held matching source, configuration and binaries. Proprietary bytes and device
bindings stay out of Git. The local frozen archives are:

| Archive | Manifest SHA-256 |
| --- | --- |
| `private/audio-mute-capture-session-2026-11-30/` | `671600cdd00d5eaf1fc0c05cac5d90e7e2a63784f6b833b6c3a9f1a3b5a4a5c8` |
| `private/audio-trial-lease-2026-11-30/` | `b35e96f77b044a51c5b20dccf8a6625cd13a3386cf1a7787d904a021507c11b9` |
| `private/audio-held-reader-2026-11-30/` | `c7d854af0b4c510f6c6e398ba02748cea3f407d4537ee95d16df593c10d4bb4d` |
| `private/audio-held-preparation-2026-11-30/` | `8b0021bd19f30377b060f59c9759b5f6f1bde66ea436f76b521905e29ad96460` |
| `private/audio-metadata-reader-2026-11-30/` | `7c683c7da6b32aec6b310ea842f577f5caa7812fe90f984bc6c1298dba78780a` |
