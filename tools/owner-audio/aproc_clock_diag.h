/* One-shot observation of the archived MG186 reset/calibration sequence. */
#ifndef OWNER_APROC_CLOCK_DIAG_H
#define OWNER_APROC_CLOCK_DIAG_H
#include "aproc_registers.h"

#define OWNER_CLOCK_DIAG_MAX_POLLS 1024u
#define OWNER_CLOCK_DIAG_WRITES 5u
#define OWNER_CLOCK_DIAG_FAIL_BIT 0x80000000u
#define OWNER_CLOCK_DIAG_RESET_BIT 0x40000000u
#define OWNER_CLOCK_DIAG_BUSY_BIT 0x00008000u

enum owner_aproc_clock_diag_result {
	OWNER_CLOCK_DIAG_COMPLETE = 0, OWNER_CLOCK_DIAG_INVALID = -1,
	OWNER_CLOCK_DIAG_IO = -2, OWNER_CLOCK_DIAG_DRIFT = -3,
	OWNER_CLOCK_DIAG_BUSY = -4, OWNER_CLOCK_DIAG_TIMEOUT = -5,
	OWNER_CLOCK_DIAG_CANCELLED = -6, OWNER_CLOCK_DIAG_UNOBSERVED = -7,
	OWNER_CLOCK_DIAG_RESET_SET = -8
};
enum owner_aproc_clock_diag_phase {
	OWNER_CLOCK_DIAG_DIVIDER = 1, OWNER_CLOCK_DIAG_WINDOW,
	OWNER_CLOCK_DIAG_SOURCE, OWNER_CLOCK_DIAG_RESET,
	OWNER_CLOCK_DIAG_RESET_WAIT, OWNER_CLOCK_DIAG_START,
	OWNER_CLOCK_DIAG_POLL, OWNER_CLOCK_DIAG_SETTLE,
	OWNER_CLOCK_DIAG_BEFORE_COUNT, OWNER_CLOCK_DIAG_COUNT,
	OWNER_CLOCK_DIAG_AFTER_COUNT, OWNER_CLOCK_DIAG_DONE
};
enum owner_aproc_clock_diag_write_valid {
	OWNER_CLOCK_DIAG_WRITE_BEFORE = 1u,
	OWNER_CLOCK_DIAG_WRITE_AFTER = 2u
};
enum owner_aproc_clock_diag_valid {
	OWNER_CLOCK_DIAG_LAST_CONTROL_VALID = 1u,
	OWNER_CLOCK_DIAG_POST_RESET_VALID = 2u,
	OWNER_CLOCK_DIAG_FIRST_POLL_VALID = 4u,
	OWNER_CLOCK_DIAG_LAST_POLL_VALID = 8u,
	OWNER_CLOCK_DIAG_BEFORE_COUNT_VALID = 16u,
	OWNER_CLOCK_DIAG_COUNTER_VALID = 32u,
	OWNER_CLOCK_DIAG_AFTER_COUNT_VALID = 64u
};
enum owner_aproc_clock_diag_observed {
	OWNER_CLOCK_DIAG_BUSY_SEEN = 1u,
	OWNER_CLOCK_DIAG_IDLE_AFTER_BUSY = 2u
};
struct owner_aproc_clock_diag_write {
	unsigned int before, attempted, after, valid;
};
struct owner_aproc_clock_diag {
	unsigned int source, terminal_phase, valid, write_attempt_mask;
	unsigned int polls, flags_seen, observed, last_control;
	struct owner_aproc_clock_diag_write writes[OWNER_CLOCK_DIAG_WRITES];
	unsigned int post_reset_wait, first_poll, last_poll;
	unsigned int before_count, counter, after_count;
};

/*
 * Diagnostic only: COMPLETE means an observed busy-to-idle transition followed
 * by an idle/config-bracketed raw counter read. It does not mean reset worked,
 * the counter is physically fresh, flags are healthy, or a clock is ready.
 * Raw bit 30/31 observations remain in the report even on COMPLETE. No physical
 * polarity, write-to-clear, self-clear, or counter-latch behavior is assumed.
 * This API must not be used as a production clock success or startup guard.
 *
 * Caller exclusively owns/serializes the shared CKGEN meter, including every
 * alias/driver, throughout the call and later recovery. A private lock alone
 * does not establish this. Use process context with IRQs enabled. Ordered IO
 * callbacks map control 0xd0c0 and counter 0xd0cc relative to the verified
 * register mapping. delay_us(context, us) must provide a bounded wait of at
 * least us, or return nonzero to cancel. All callbacks must be bounded and
 * non-reentrant. The adapter must enforce any wall-clock deadline separately.
 *
 * io, its context, and report are valid, separate, non-overlapping objects for
 * the call; input/callback state must not alias report. Callbacks must not
 * inspect or modify report. The io descriptor remains immutable. Invalid
 * arguments leave report unchanged. After every valid attempt, report is
 * replaced by the complete/partial evidence; inspect validity bits before
 * using fields. On IO failure an output value from that callback is invalid.
 * write_attempt_mask bit i means writes[i].attempted was passed to write(),
 * whose effect is uncertain on error. It never means a write was verified.
 * The report is published once, at return; it is not a live event buffer.
 *
 * Accept only selectors 3/5, and 1..MAX_POLLS. Reject initial busy/reset without
 * writing; inherited bit 31 is permitted as raw evidence. Perform factory
 * divider-zero/window-zero/source/reset-set writes, wait 20 us, then start
 * once. Reject pre-reset bit 30 appearing before the reset write. Preserve
 * other bits in every RMW and reject drift in selector/window/divider fields
 * (mask 0x77f03); bit 15 must stay idle before our start. Unknown/reserved bits
 * are preserved from each current read and recorded, not assumed stable.
 * After reset, bits 30/31 may take any value
 * and are recorded, never interpreted as physical reset success or failure.
 * No explicit reset clear is written. The first start readback is poll 1;
 * immediate idle is UNOBSERVED. Poll at most max_polls with 1-us waits between
 * busy observations. After observed completion wait 10 us, then check idle and
 * config on both sides of the counter read. Initial count equality/difference
 * is not a freshness criterion. No frequency conversion is performed.
 *
 * Any error after a write attempt can leave changed/active hardware: retain
 * ownership for deliberate recovery. No rollback, retry, release, PLL/routing
 * programming, DSP start, or unmute occurs. Even COMPLETE is only a diagnostic
 * observation and does not establish that the meter is reusable/healthy.
 */
int owner_aproc_trace_audio_clock(const struct owner_aproc_register_io *io,
	int (*delay_us)(void *context, unsigned int us), unsigned int source,
	unsigned int max_polls, struct owner_aproc_clock_diag *report);
#endif
