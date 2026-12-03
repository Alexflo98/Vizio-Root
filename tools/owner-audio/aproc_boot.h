/* Bounded MG186 boot orchestration. No physical backend is supplied. */
#ifndef OWNER_APROC_BOOT_H
#define OWNER_APROC_BOOT_H

#define OWNER_BOOT_MAX_POLLS 1024u

struct owner_aproc_boot_event {
	unsigned int epoch, header, argument1, argument2;
};

struct owner_aproc_boot_ops {
	void *context;
	/* Assert and verify board-level mute. Never unmute in these operations. */
	int (*mute)(void *context);
	/* Hold the processor, mask/synchronize old IRQ work, and verify that all
	 * memory writers/DMA are quiescent before prepare can change the reservation.
	 * Register readback of a run bit alone does not establish this. */
	int (*hold)(void *context);
	/* Validate/stage firmware, configure clocks, mappings and boot parameters,
	 * clear required shared words and complete cache synchronization while held.
	 * This must not release the processor or enable audible output. */
	int (*prepare)(void *context);
	/* Mask/synchronize old IRQ handlers, drain pending hardware/software events,
	 * reset boot state and install capture for this attempt while still held. */
	int (*arm)(void *context, unsigned int epoch);
	/* Release only the prepared processor. Couple the capture boundary to this
	 * release under IRQ exclusion; publish only events after that boundary with
	 * this epoch, including an immediate completion during this callback.
	 * An epoch label on an old mailbox value is NOT a fresh event. */
	int (*start)(void *context, unsigned int epoch);
	/* Nonblocking dequeue of a captured IRQ event: 0 empty, 1 event, else error.
	 * Acknowledge/drain IRQs in the backend, never by polling stale mailbox data. */
	int (*next)(void *context, struct owner_aproc_boot_event *event);
	/* One bounded sleep interval; nonzero cancels. Never an unbounded wait. */
	int (*wait)(void *context);
	/* Mask IRQs, synchronize handlers and drain capture. Must tolerate a partial
	 * arm/start failure and repeated cleanup. Do not free the memory reservation. */
	int (*disarm)(void *context);
};

enum owner_aproc_boot_phase {
	OWNER_BOOT_MUTE, OWNER_BOOT_HOLD, OWNER_BOOT_PREPARE, OWNER_BOOT_ARM,
	OWNER_BOOT_START, OWNER_BOOT_WAIT, OWNER_BOOT_NOTIFIED, OWNER_BOOT_STOP
};

enum owner_aproc_boot_result {
	OWNER_BOOT_OK = 0, OWNER_BOOT_INVALID = -1, OWNER_BOOT_IO_ERROR = -2,
	OWNER_BOOT_TIMEOUT = -3, OWNER_BOOT_CANCELLED = -4,
	OWNER_BOOT_CLEANUP_FAILED = -5
};

#define OWNER_BOOT_MUTE_FAILED 1u
#define OWNER_BOOT_HOLD_FAILED 2u
#define OWNER_BOOT_DISARM_FAILED 4u

struct owner_aproc_boot_report {
	enum owner_aproc_boot_phase phase;
	int cause;
	unsigned int epoch, polls, boot_status, cleanup_failed;
};

/*
 * Exclusive, serialized ownership of the processor, reservation and callbacks
 * is required for the entire attempt and subsequent runtime/stop. No callback
 * may reenter this API. Inputs/result/context must be valid nonoverlapping C
 * objects; backend-owned resources must outlive a successful call. All callbacks
 * must terminate; the poll budget bounds work, not wall time in a broken backend.
 * Use a nonzero epoch not shared with any outstanding attempt. Backend IRQ
 * draining and the start boundary establish freshness, not this number alone.
 *
 * Success means a matching NONZERO boot notification from this attempt, with
 * physical mute retained. It is not playback readiness, firmware health, initial
 * bank ownership or confirmation of DMA layout. IRQ capture remains armed.
 *
 * After any operational failure, attempt mute, hold and disarm independently,
 * even if an earlier cleanup step fails. The report preserves the original
 * cause/phase and flags every cleanup failure; CLEANUP_FAILED takes precedence
 * as the return value. Keep the reservation owned on all paths. No automatic
 * restart occurs. Invalid arguments perform no callbacks and preserve report.
 */
int owner_aproc_boot_run(const struct owner_aproc_boot_ops *ops,
	unsigned int epoch, unsigned int polls, struct owner_aproc_boot_report *report);

/* Explicit stop after success, or retry cleanup after a failure. Always attempt
 * all three cleanup actions. Zero means all backend cleanup checks succeeded;
 * it does not free memory, unregister other resources or turn off the TV. */
int owner_aproc_boot_stop(const struct owner_aproc_boot_ops *ops,
	struct owner_aproc_boot_report *report);
#endif
