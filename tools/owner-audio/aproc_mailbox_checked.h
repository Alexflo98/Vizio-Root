/* Fallible MG186 bank submission. No mapping or hardware backend is supplied. */
#ifndef OWNER_APROC_MAILBOX_CHECKED_H
#define OWNER_APROC_MAILBOX_CHECKED_H
#include "aproc_mailbox.h"

struct owner_aproc_checked_io {
	void *context;
	/* Zero means the output is valid; nonzero is an IO failure. */
	int (*read)(void *context, unsigned int offset, unsigned int *value);
	/* Nonzero may mean the write happened: never infer rollback. */
	int (*write)(void *context, unsigned int offset, unsigned int value);
	/* Order/complete preceding writes; no processor acknowledgment implied. */
	int (*barrier)(void *context);
	/* Bounded interval: 0 continues, positive cancels, negative is IO failure. */
	int (*wait)(void *context);
};

enum owner_aproc_checked_status {
	OWNER_APROC_CHECKED_QUEUED = 0,
	OWNER_APROC_CHECKED_INVALID = -1,
	OWNER_APROC_CHECKED_BUSY = -2,
	OWNER_APROC_CHECKED_CANCELLED = -3,
	OWNER_APROC_CHECKED_IO_ERROR = -4,
	OWNER_APROC_CHECKED_DIRTY = -5,
	OWNER_APROC_CHECKED_POSSIBLY_QUEUED = -6
};

enum owner_aproc_checked_stage {
	OWNER_APROC_CHECK_VALIDATE,
	OWNER_APROC_CHECK_READ_BUSY,
	OWNER_APROC_CHECK_WAIT,
	OWNER_APROC_CHECK_COMMAND,
	OWNER_APROC_CHECK_ARGUMENT,
	OWNER_APROC_CHECK_VALUE,
	OWNER_APROC_CHECK_PAYLOAD_BARRIER,
	OWNER_APROC_CHECK_TRIGGER,
	OWNER_APROC_CHECK_TRIGGER_BARRIER,
	OWNER_APROC_CHECK_COMPLETE
};

#define OWNER_APROC_WRITE_COMMAND 1u
#define OWNER_APROC_WRITE_ARGUMENT 2u
#define OWNER_APROC_WRITE_VALUE 4u
#define OWNER_APROC_WRITE_TRIGGER 8u
#define OWNER_APROC_BARRIER_PAYLOAD 1u
#define OWNER_APROC_BARRIER_TRIGGER 2u

struct owner_aproc_checked_result {
	int status, backend_rc;
	unsigned int stage, reads, waits;
	unsigned int writes_attempted, writes_completed;
	unsigned int barriers_attempted, barriers_completed;
};

/* Same exclusive mailbox and verified mixer/bank ownership preconditions as
 * owner_aproc_queue_bank. Callbacks/context must remain valid and stable,
 * serialized and nonreentrant. Each callback must be bounded; this core bounds
 * counts (1..201 reads and at most polls-1 waits), not elapsed time. A native
 * backend may enforce a shared absolute deadline via these error returns.
 *
 * Attempt masks record callback invocation, not proof of a device write.
 * Completion masks mean the callback returned zero. First error stops further
 * IO. Before any write, BUSY/CANCELLED/IO_ERROR leave no command mutation by this
 * call and allow retry under unchanged ownership. DIRTY means a payload write
 * was attempted but the trigger was NOT attempted. POSSIBLY_QUEUED means the
 * trigger was attempted and its write or following barrier failed. Neither may
 * be retried without external mailbox/stream recovery; no rollback is supplied.
 * QUEUED requires both ordering barriers, including one after the trigger.
 * It means posting only, never DSP acknowledgment, completion or playback.
 */
struct owner_aproc_checked_result owner_aproc_queue_bank_checked(
	const struct owner_aproc_checked_io *io, unsigned int mixer,
	unsigned int bank, unsigned int polls);
#endif
