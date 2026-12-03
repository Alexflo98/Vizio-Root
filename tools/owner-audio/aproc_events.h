/* Bounded, serialized IRQ0 event storage and release transaction state. */
#ifndef OWNER_APROC_EVENTS_H
#define OWNER_APROC_EVENTS_H
#include "aproc_registers.h"

#define OWNER_EVENTS_CAPACITY 8u
#define OWNER_EVENTS_CAPTURE_FAILED 1u
#define OWNER_EVENTS_OVERFLOW 2u
#define OWNER_EVENTS_RELEASE_FAILED 4u
#define OWNER_EVENTS_BACKEND_FAILED 8u

enum owner_aproc_events_state {
	OWNER_EVENTS_CLOSED, OWNER_EVENTS_ARMED, OWNER_EVENTS_STARTING,
	OWNER_EVENTS_LIVE, OWNER_EVENTS_FAULTED
};
enum owner_aproc_events_result {
	OWNER_EVENTS_OK = 0, OWNER_EVENTS_IGNORED = 1,
	OWNER_EVENTS_INVALID = -1, OWNER_EVENTS_STATE = -2,
	OWNER_EVENTS_EPOCH = -3, OWNER_EVENTS_FAULT = -4
};
struct owner_aproc_events {
	enum owner_aproc_events_state state;
	unsigned int epoch, head, count, faults, discarded_before_start;
	struct owner_aproc_boot_event events[OWNER_EVENTS_CAPACITY];
};

/*
 * Initialize once before registering callbacks; do not reinitialize a live or
 * previously exposed object. Each arm needs a strictly increasing, nonzero
 * epoch; after UINT_MAX retire the object only once ALL references/handlers
 * are quiescent. close preserves the epoch to reject accidental reuse.
 *
 * ALL operations require external serialization shared by IRQ capture and
 * the boot worker. No atomics, allocation, hardware locks or IRQ registration
 * are hidden here. Objects, IO and output must be valid and nonoverlapping;
 * fields are private to these operations except read-only diagnostics under
 * the same lock. Eight slots bound storage; overflow faults the entire attempt.
 * Successful software state transitions do not prove hardware freshness.
 */
int owner_aproc_events_init(struct owner_aproc_events *events);

/* Call while held, after masking/synchronizing handlers, draining the real
 * source and clearing pending controller delivery. CLOSED -> ARMED only.
 * Registration failure must close/fault the state and unwind real resources;
 * never leave an installed callback table entry after a failed request. */
int owner_aproc_events_arm(struct owner_aproc_events *events, unsigned int epoch);

/* Under IRQ exclusion, after a final drain while the processor is held,
 * transition ARMED -> STARTING immediately before the actual release write.
 * Prevent any stale capture between that drain and release. Captures from the
 * new processor may be queued during STARTING but are not consumable yet. */
int owner_aproc_events_begin(struct owner_aproc_events *events, unsigned int epoch);

/* Complete the release transaction. Zero release_result commits STARTING to
 * LIVE only if no capture/backend fault occurred. Any other value faults and
 * discards provisional events, even if the release write may have happened.
 * An error during release must NEVER expose a queued successful boot notice. */
int owner_aproc_events_finish(struct owner_aproc_events *events,
	unsigned int epoch, int release_result);

/* Publish a fully captured, successfully acknowledged event. The caller must
 * establish its origin at the fresh hardware release boundary; attaching the
 * current epoch to stale mailbox bytes does not satisfy this contract.
 * Return 0 accepted, 1 ignored (old epoch or pre-release capture), negative on
 * error. ARMED captures are discarded, STARTING captures are provisional,
 * LIVE captures are consumable. On overflow latch a fault and empty the queue.
 * In FAULTED state no further events are accepted until explicit close/arm. */
int owner_aproc_events_push(struct owner_aproc_events *events,
	const struct owner_aproc_boot_event *event);

/* Nonblocking boot next callback: 1 event, 0 empty, negative on error.
 * Only LIVE may be consumed. All other returns leave output unchanged.
 * A latched fault takes precedence over every queued boot notification. */
int owner_aproc_events_next(struct owner_aproc_events *events,
	struct owner_aproc_boot_event *event);

/* Report capture/overflow/release/backend faults, OR-ing diagnostic bits and
 * discarding queued events. Faults remain sticky through close, until arm.
 * Wrong epochs return EPOCH without changing the current attempt. */
int owner_aproc_events_fail(struct owner_aproc_events *events,
	unsigned int epoch, unsigned int faults);

/* Close the software gate and empty the queue; idempotent. This does NOT mask,
 * synchronize, acknowledge, unregister or stop any hardware. The backend must
 * perform those operations before destroying the object or starting again. */
int owner_aproc_events_close(struct owner_aproc_events *events);

/* Dedicated IRQ0 capture adapter: invokes the tested snapshot/ack primitive,
 * then publishes only a complete, successfully acknowledged event. A read or
 * ack failure faults the attempt and clears any queued boot notice. Caller
 * must have validated the IRQ source and hold the shared serialization above.
 * Nonzero error requires backend fault/mask handling; this helper cannot stop
 * IRQ delivery. Wrong epoch returns IGNORED without IO. CLOSED/FAULTED do no IO.
 * A pre-release ARMED capture is acknowledged then discarded, never relabeled
 * for later use. No register is polled to guess source freshness. */
int owner_aproc_events_capture_irq0(struct owner_aproc_events *events,
	unsigned int epoch, const struct owner_aproc_register_io *io);
#endif
