# Retire the factory audio worker before taking its place

Stopping the factory worker requires more than seeing its request byte clear.
The exact archived instructions clear the global handle, request and running
fields **before** making the final client notification. A replacement producer
must also establish that this callback has finished. Static inspection now
identifies a task-registry boundary that can supply that software completion
check. The native binder and requester are not implemented yet.

This is a prerequisite for the [conditional inherited-audio route](mg186-mixer-reset-and-first-bank.md).
It does not grant a PCM bank, stop the DSP, exclude replacement workers or prove
physical cache visibility. No factory function was executed and no TV was
accessed for this review.

## Request stop without invoking destructive teardown

Let `B` denote loaded factory `.bss + 0x6ad60`. Its global stop request is the
byte at `B+0xd64`, running observation is at `B+0xd65`, worker handle is at
`B+0xd6c`, and stream semaphore handle is at `B+0xd70`.

The factory global deinitializer locks that semaphore, requests stop and waits
without a bound, then deletes the semaphore. The per-stream stop also waits
without a bound and clears the stream FIFO afterward. Neither function can be
called unchanged for a bounded transition that preserves the existing audio
allocation. A future requester must use the grounded nonwaiting semaphore mode,
retain the genuine handle, publish one byte request and retain a single deadline.
It must not clear a timed-out request to manufacture cancellation.

The worker processes stop after its previous complete transfer iteration. That
matters because a transfer can post a bank before its last PCM stores and cache
operations. The per-stream acknowledgment follows its stop-path notifications,
but the global acknowledgment precedes the final notification callback. Raw flag
polling alone supplies no general SMP release/acquire completion edge.

Public stream IDs also differ from mixer IDs. Public IDs `0,1,2,3` map to mixers
`1,0,1,2` and worker rows `1,2,3,4`. IDs 0 and 2 share mixer 1. Stopping one public
stream therefore does not necessarily exclude every producer for that mixer.

## Bind the real task, then observe ordered registry removal

The worker handle is an actual `task_struct *`, but the factory's stored pointer
is not a caller-owned task reference. `x_thread_create` stores the task returned
by `kthread_create_on_node` in both its registry descriptor and the caller's
handle before waking it.

The registry head is `.bss+0xd933c`; its spinlock is `.bss+0xd9340`. A descriptor
contains previous/next links at `+0/+4`, task pointer at `+8`, callback at `+0x10`
and copied argument count at `+0x14`. The feeder callback must be the profiled
`_AudFeedMixSndThread`, with zero argument bytes. Its name is only supporting
diagnostic information.

After the callback returns, the XOS thread wrapper acquires that registry lock,
unlinks and frees its descriptor, unlocks, then calls nonreturning
`complete_and_exit(NULL, 0)`. The scoped exact-code review found only two callers
of the unlink helper: current-thread exit and creation-failure cleanup before a
successful handle publication. The former also covers explicit nonreturning
`x_thread_exit` from the callback.

This supports the following implementation contract:

1. Under genuine lifecycle exclusion, read the handle as a numeric pointer.
   Find it in a bounded RCU process-list scan and take a real task reference
   there. Never dereference the unpinned saved handle.
2. Trylock the profiled registry lock with the required IRQ discipline. Complete
   a bounded, checked traversal and positively match the pinned task, exact
   callback, argument count and current worker state. Refuse an incomplete or
   inconsistent walk. Retain no descriptor pointer after unlocking.
3. Request global stop while preserving the semaphore and allowing scheduling
   and the worker's remaining notifications to run.
4. Reacquire the same registry lock for bounded observations. Complete absence
   of the previously admitted, still-pinned task establishes retirement of its
   ordinary callback path. Unlock between observations. The lock ordering
   supplies the software visibility edge missing from raw flag polling.
5. Release only references actually acquired. A consumed stop request has no
   established rollback or factory-restart contract; terminal coordination must
   retain the required resources on failure.

Task references prevent pointer reuse. Registry removal does not require waiting
for every subsequent kernel task-exit operation, but does require the prior
positive identity check. A bare head read, name match or truncated scan cannot
establish absence. The argument assumes the selected normal control flow and
excludes forced unload or arbitrary corruption.

## Exclude rearm separately

Holding the stream semaphore does not close all producer paths. A ring-play
call can already have passed its stop operation; clip-play and initialization
can change state without taking the retained old semaphore. Initialization can
replace the semaphore and reset metadata before its eventual same-name thread
creation check. Once the old registry record is removed, a replacement worker
can be created.

Consequently, old-task retirement is one necessary result, not an all-writer
lease. The next bridge still needs a real lifecycle/creation fence, exclusion of
other direct producers, final DSP notification retirement and justified bank
ownership. The current review supplies no ready global fence or live test.

The subsequent bounded outer-caller review identifies one narrower gate:
`AUD_Init` holds an initialized semaphore at `.bss+0x6abd0` through the normal
`AUD_DRVInit` → `_AUD_MixSndInit` creation chain. `FBM_Init` runs before acquiring
that semaphore, so it does not protect the allocation. The already-open ALSA
branch bypasses `AUD_Init` and still calls clip-play and metadata initialization.
The gate therefore cannot authorize takeover on its own.

The terminal coordinator must close new userspace/control admissions and finish
in-flight calls, exclude PM/resume starts and retire already-created parallel
resume work, account for registered callbacks and deferred work, and exclude
separate APROC/test producers. These are concrete entry classes, not a completed
caller inventory. Freezing userspace or entering a single-CPU terminal phase is
only a proposed policy: neither retroactively proves that earlier kernel
transactions completed. No new partial-lock primitive is presented as a lease.

## Evidence retained locally

`private/audio-feeder-stop-boundary-2026-11-30/` preserves the stop/callback
trace and four added factory spans totaling 1,092 bytes. Its manifest SHA-256 is
`d74acc51a7f4f5738a3d64be5d25f3609ff9c2ae7255a5f38a756ace8b4b01bd`.

`private/audio-feeder-task-retirement-2026-11-30/` preserves eight selected
module spans totaling 1,080 bytes and the 28-byte stock completion wrapper.
Its manifest SHA-256 is
`72b7c42d2fd677b9b9c60c8b51e96d775ba2dba2dab653c17c5150b70ebd3fc7`.
The archive records corrected extraction boundaries and the scoped caller audit.
These archives contain owner-supplied vendor material and are not included in
the public repository. They document static evidence, not executed validation.

`private/audio-feeder-lifecycle-fence-2026-11-30/` adds seven outer-caller spans
totaling 4,100 bytes and records the partial initialization gate, bypasses and
remaining admission requirements. Its manifest SHA-256 is
`2f857e34c22090892fa3eab4558818c49e58079d2275e966ab726f939ef79204`.
