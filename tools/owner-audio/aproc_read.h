/* SPDX-License-Identifier: MIT */
/* Owner-read-v1 host transaction core. No live mapping or ownership adapter. */
#ifndef OWNER_APROC_READ_H
#define OWNER_APROC_READ_H

#define OWNER_READ_V1_IMAGE_SHA256 "48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f"
#define OWNER_READ_MAX_POLLS 1024u
#define OWNER_READ_COMMAND 0x880u
#define OWNER_READ_ADDRESS 0x884u
#define OWNER_READ_COOKIE_ARGUMENT 0x888u
#define OWNER_READ_TRIGGER 0x920u
#define OWNER_READ_REPLY_COOKIE 0x80cu
#define OWNER_READ_REPLY_DATA 0x810u

struct owner_aproc_read_session;

struct owner_aproc_read_ops {
	void *context;
	/* Validate the retained lease, raw-client/lifecycle exclusion and deadline.
	 * Called before every operation and before publishing a usable state. */
	int (*guard)(void *context, const void *lease,
		const struct owner_aproc_read_session *session);
	/* Verify the exact running owner payload, not just a file/configuration
	 * value. Zero means the image and lease are actually bound together. */
	int (*verify_image)(void *context, const void *lease, const char *sha256);
	/* 0 approved readable word, 1 denied, negative operational error. */
	int (*allow_target)(void *context, const void *lease, unsigned int address);
	/* 0 both request streams retired/admissible, 1 busy, negative error.
	 * Must establish real retirement: raw pending-clear is not a proven
	 * completion contract. This callback must never submit a request. */
	int (*admit)(void *context, const void *lease);
	/* Ordered 32-bit device accesses at verified host BIM-relative offsets.
	 * Nonzero is an error; a failed write may already have taken effect.
	 * A failed read's output is not valid. */
	int (*read)(void *context, unsigned int offset, unsigned int *value);
	int (*write)(void *context, unsigned int offset, unsigned int value);
	/* Full required host device ordering for request and reply operations. */
	int (*barrier)(void *context);
	/* One bounded sleepable interval. Nonzero cancels; never submits/retries. */
	int (*wait)(void *context);
};

enum owner_aproc_read_state {
	OWNER_READ_UNUSED, OWNER_READ_READY, OWNER_READ_ACTIVE,
	OWNER_READ_REPLIED, OWNER_READ_POISONED, OWNER_READ_EXHAUSTED
};
enum owner_aproc_read_result {
	OWNER_READ_OK = 0, OWNER_READ_INVALID = -1, OWNER_READ_BAD_STATE = -2,
	OWNER_READ_TARGET_DENIED = -3, OWNER_READ_BUSY = -4,
	OWNER_READ_CANCELLED = -5, OWNER_READ_IO_ERROR = -6,
	OWNER_READ_LEASE_LOST = -7, OWNER_READ_IMAGE_MISMATCH = -8,
	OWNER_READ_STALE_COOKIE = -9, OWNER_READ_PROTOCOL_ERROR = -10,
	OWNER_READ_TIMEOUT = -11
};
enum owner_aproc_read_phase {
	OWNER_READ_BIND, OWNER_READ_TARGET, OWNER_READ_ADMISSION,
	OWNER_READ_BASELINE, OWNER_READ_FRAME, OWNER_READ_POST,
	OWNER_READ_RESPONSE, OWNER_READ_RETIRE, OWNER_READ_DONE
};
enum owner_aproc_read_operation {
	OWNER_READ_OP_NONE, OWNER_READ_OP_GUARD, OWNER_READ_OP_IMAGE,
	OWNER_READ_OP_TARGET, OWNER_READ_OP_ADMIT, OWNER_READ_OP_READ,
	OWNER_READ_OP_WRITE, OWNER_READ_OP_BARRIER, OWNER_READ_OP_WAIT
};

/* Treat all fields as opaque. Exactly one zero-initialized object belongs to
 * each real ownership lifetime; guard must bind this object to that lease.
 * Do not copy, reset, modify or reuse a live session, or substitute a second
 * session/seed to restart cookie history under the same lease. */
struct owner_aproc_read_session {
	struct owner_aproc_read_ops ops;
	const void *lease;
	unsigned int state, next_cookie, last_cookie;
};

struct owner_aproc_read_report {
	unsigned int phase, operation, cookie, baseline_cookie;
	unsigned int cookie_before, cookie_after, sample_value;
	unsigned int baseline_valid, cookie_before_valid, cookie_after_valid;
	/* sample_valid means a read returned data; only reply_valid means that
	 * ordered matching-cookie validation and the final guard succeeded. */
	unsigned int sample_valid, reply_valid, request_retired;
	unsigned int admission_polls, reply_polls, waits, guard_checks;
	unsigned int reads, writes_attempted, barriers_attempted;
	unsigned int trigger_attempted, last_offset;
	int callback_result;
};

/* Configure a fresh zeroed session; no callbacks or IO. Copy ops/context and
 * retain lease identity, preventing later caller changes to ops from rebinding
 * retirement to another device. first_cookie must be nonzero. Successful init
 * is not proof that the physical lease/image is valid; read verifies both.
 * Invalid inputs and reinitialization leave the session unchanged. */
int owner_aproc_read_init(struct owner_aproc_read_session *session,
	const struct owner_aproc_read_ops *ops, const void *lease,
	unsigned int first_cookie);

/*
 * Read one approved aligned APROC-visible word using the patched command1.
 * admission_polls and reply_polls are each 1..1024. The two loops bound work,
 * not time inside a broken callback. Every callback must terminate within
 * the retained lease's overall deadline. External serialization is required;
 * ACTIVE rejects synchronous reentry but is not an SMP lock.
 *
 * Preconditions: exclusive ownership of both channels, reply words, firmware
 * and all raw/indirect producers; stable module/handle lifetime; matching
 * physical mailbox ordering; and a justified request-admission implementation.
 * These are real backend contracts, not caller-provided readiness booleans.
 * The session/lease remains owned through reply and explicit retirement.
 *
 * No writes occur on admission busy/cancellation or denied target; the session
 * returns READY only after a final guard. Other operational failures poison
 * the session. A preexisting matching cookie is an identity collision and
 * poisons before submission. A cookie is consumed before entering the first
 * write stage, including failures. It never wraps or gets reused.
 *
 * After posting, sample cookie/barrier/data/barrier/cookie. Both cookies must
 * match this request, then a final guard must succeed. A third nonzero cookie
 * (neither baseline nor this request) or a changing committed cookie is a
 * protocol error. On success value is published and state becomes REPLIED,
 * not READY. Reply publication does not establish request-slot retirement.
 *
 * Any uncertain write, post-submit cancellation/timeout, IO/guard/image error
 * retains the lease and becomes POISONED. No rollback, release, reset, recovery
 * shortcut or automatic retry is provided. Invalid arguments/state leave
 * session/report/value unchanged. Other failures publish only the report;
 * value remains unchanged. Raw report samples are not validated return data.
 *
 * All objects/ranges are valid, disjoint and externally serialized. Callbacks
 * must not modify session/ops/lease identity or inspect/modify report/value.
 * The copied ops/context and backing resources outlive the entire session.
 */
int owner_aproc_read_word(struct owner_aproc_read_session *session,
	unsigned int address, unsigned int admission_polls, unsigned int reply_polls,
	unsigned int *value, struct owner_aproc_read_report *report);

/* REPLIED -> bounded independent retirement -> READY or EXHAUSTED. No request,
 * response or output data write occurs here. Busy exhaustion, cancellation or
 * any operational error poisons the session, retaining the lease for deliberate
 * recovery. last_cookie remains consumed. There is no reset/recovery API. */
int owner_aproc_read_retire(struct owner_aproc_read_session *session,
	unsigned int polls, struct owner_aproc_read_report *report);

#endif
