# USB controller ownership before warm handoff

November 30, 2026. The bounded QMU and ordinary DMA abort components are checked
offline. This continuation investigates the controller-wide prerequisites for
using them. It adds no live backend, detach operation or loader change.

## Why a controller lock or USB-core admission flag is insufficient

The archived candidate has writers outside the endpoint lock's protected region.
Completion callbacks drop and reacquire that lock; QMU dequeue disables a queue
after dropping it; PM uses a different lock. A controller snapshot taken under
the endpoint lock is therefore not an ownership barrier for the entire attempt.

The exact enqueue path also configures a fresh endpoint before calling the
USB-core link/admission function. Clearing `RH_RUNNING` can reject the eventual
submission while still allowing preceding INDEX/FIFO register writes. A retained
owner backend needs exclusion before that candidate enqueue work begins.

Two candidate timers matter. The delayed resume timer can set `HW_ACCESSIBLE`,
initialize QMU again and select its DMA channel. The other timer handles port
events/reset. The candidate has no timer-deletion import. Normal USB-core
removal cancels its own root-hub timer, which does not establish cancellation
of those two driver timers or exclusion of their rearming paths.

Do not infer a runtime-PM workqueue from the generic source alone: the archived
stock configuration disables `CONFIG_PM_RUNTIME`, and its exact removal path
does not contain the conditional wakeup-work cancellation. The reviewed
compiled paths include the hub thread/root-hub timer, candidate timers, hard IRQ,
system/delayed PM, enqueue, dequeue and endpoint disable.

## Managed removal and retained ownership are different operations

Normal `usb_remove_hcd` disconnects devices and flushes transfers before the
final driver stop callback. The ordinary abort has a valid framework software
contract, as documented in the [earlier review](mg186-handoff-dma-and-qmu.md).
Normal removal returns transfers, frees resources and has waits that are not
deadline-bounded. It is not a retain-everything barrier for the owner components.

The candidate platform-remove wrapper is particularly unsuitable as a shortcut:
it disables QMU and frees its rings **before** calling `usb_remove_hcd`. Those
operations precede core admission and IRQ shutdown. Neither platform unbind nor
direct manipulation of the admission flag supplies the proposed retained-owner
transition unchanged.

## Aggregation must validate the actual channel and queue plan

Calling the single-channel abort repeatedly is insufficient for contradictory
snapshots. Two enabled TX channels assigned to the same endpoint cause the first
abort to disable itself and then report the other as a conflict. Changing the
order does not resolve that cycle. Reject duplicate occupied same-direction
mappings before executing a plan; RX and TX for the same endpoint are distinct.

QMU and ordinary DMA coexist: QMU reserves channel 7 while ordinary DMA uses
seven channels in that profile. They also share endpoint DMA-enable controls.
A genuine same-direction QMU/ordinary overlap needs explicit refusal. Conversely,
the software queue-enabled flag can remain stale after queue disable; it must
not alone be promoted to current queue activity.

The bounded review identifies a possible separate component: a pure decoder for
a supplied 0x700-byte candidate controller image and fixed register snapshots.
It can check channel rows, endpoint backlinks, ring descriptors, profile counts,
reserved-channel use and conflicting mappings, then describe the required
operations. It must not execute them or certify that the supplied snapshot was
obtained under exclusive ownership. It need not precede the terminal route below,
which can obtain hardware observations after CPU exclusion. The executor needs one budget
and retained resources across all operations, not a renewed budget per queue.

## A sleeping teardown needs an independent recovery guard

The current loader arms the watchdog after CPU offlining and IRQ/FIQ masking,
explicitly preventing the stock feeder from refreshing it. A sleeping teardown
must run while scheduling and interrupts still work. Moving the register writes
earlier does not establish the same recovery guarantee.

The exact archived factory module identifies the relevant writers:

| Routine | Static observation |
| --- | --- |
| `_WatchDogBody` | Repeatedly stores the computed preload at watchdog base + `0x104`, calls `x_thread_delay` with argument 500, then loops. |
| `_HWatchDogBody` | Repeatedly writes base + `0x10c`, with delay argument 100. |
| `PDWNC_MTK_WatchDogInit` | Creates threads referencing both bodies. |
| `PDWNC_WatchDogEnDis` | Changes a watchdog control byte through the masked-write helper; it does not suspend either feeder. |
| `WDT_pm_resume` | Writes three counters and restores control, adding a PM ownership requirement. |

These are compiled-code observations, not observations of current thread handles,
which threads are scheduled, or actual delay duration. A sleeping teardown would
require further thread-handle and suspension analysis before an early guard.
The terminal route below avoids that dependency. No feeder was stopped and no
watchdog was armed.

The public checker verifies eight selected function identities and relocation
records in an owner-supplied matching module:

```sh
python3 tools/owner-handoff/verify_watchdog_profile.py \
  --module /path/to/matching/dtv_driver.ko --output /path/to/new-profile.json
```

It performs static file inspection only. Normal and optimized Python accepted
the exact archived input; an altered module and an existing output were refused.
It does not execute the module, contact a TV or establish a stop protocol.

## Selected next route: stop engines at the existing terminal boundary

The current loader already parks secondaries, masks CPU0 IRQ/FIQ and arms the
watchdog before jumping. After confirmed whole-CPU exclusion, stock timer, PM,
enqueue and callback code cannot run. The bounded raw register operations can
potentially run there without taking driver locks, sleeping, invoking callbacks
or freeing objects. Suspended software may hold locks; this route must never
attempt to acquire them or resume the interrupted driver paths.

Prebind controller identity, lifetime and MMIO mappings before entering that
boundary. Obtain needed hardware observations after CPU exclusion, or operate
the validated fixed queue/channel profile; do not promote a pre-parking software
snapshot into current hardware state. Validate the all-CPU stop witness and
nonblocking clock/register callbacks. Keep former stock allocations unrecycled
until all required peripheral stops succeed. Any failure after attempted writes
must stay terminal for watchdog recovery, without returning to stock or freeing
resources. USB success alone cannot cover Ethernet, MMC or other bus masters.

This is the primary next implementation direction. It reuses the existing
watchdog timing instead of requiring a new sleeping detach guard. Its backend,
aggregate ordering/budget, live bindings and physical behavior are still unproved.

The subsequent [terminal-entry checkpoint](mg186-terminal-entry.md) implements
checked CPU0 affinity, required preferred offlining, PM mutex ownership, repeated
CPU0-only witnesses and a raw ARM park after an ordinary jump return in the
separate generated loader. Its legacy source and previous artifacts remain
unchanged. Kernel CPU-hotplug execution exclusion is the relevant software
contract; online bookkeeping does not certify electrical power-off of every
CPU. The subsequent [aggregate executor](mg186-usb-terminal-sequence.md) implements
one shared budget and syntactic conflict checks over a supplied ordered plan.
Actual hardware ordering, observation and the live adapter remain open.

The [checkpoint evidence](evidence/mg186-usb-controller-ownership-2026-11-30.json)
binds the source review, exact instruction checks and watchdog profile. All work
remains local. These findings change the required integration order; they do not
establish physical handoff readiness, owner audio or independent replacement boot.
