/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_STOP_REQUEST_H
#define OWNER_STAR_STOP_REQUEST_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_STAR_STOP_READS 3u
#define OWNER_STAR_STOP_WRITES 4u
#define OWNER_STAR_STOP_MAX_CLOCKS 15u

enum owner_star_stop_result {
    OWNER_STAR_STOP_REQUESTS_ISSUED = 0,
    OWNER_STAR_STOP_INVALID = -1,
    OWNER_STAR_STOP_SPENT = -2,
    OWNER_STAR_STOP_IO_ERROR = -3,
    OWNER_STAR_STOP_CLOCK_ERROR = -4,
    OWNER_STAR_STOP_TIME_BACKWARD = -5,
    OWNER_STAR_STOP_DEADLINE = -6,
    OWNER_STAR_STOP_ACTION_BITS = -7,
    OWNER_STAR_STOP_ALL_ONES = -8
};
enum owner_star_stop_stage {
    OWNER_STAR_STOP_MASK_WRITE = 0,
    OWNER_STAR_STOP_TX_READ,
    OWNER_STAR_STOP_TX_WRITE,
    OWNER_STAR_STOP_RX_READ,
    OWNER_STAR_STOP_RX_WRITE,
    OWNER_STAR_STOP_STATUS_READ,
    OWNER_STAR_STOP_STATUS_WRITE,
    OWNER_STAR_STOP_FINAL_TIME
};
enum owner_star_stop_phase {
    OWNER_STAR_STOP_PRE_CLOCK = 0,
    OWNER_STAR_STOP_IO,
    OWNER_STAR_STOP_POST_CLOCK,
    OWNER_STAR_STOP_FINISH_CLOCK
};
struct owner_star_stop_ops {
    void *context;
    int (*read32)(void *context, uint32_t offset, uint32_t *value);
    int (*write32)(void *context, uint32_t offset, uint32_t value);
    int (*now_ns)(void *context, uint64_t *now);
};
struct owner_star_stop_request { unsigned int consumed; };
struct owner_star_stop_report {
    enum owner_star_stop_result result;
    enum owner_star_stop_stage stage;
    enum owner_star_stop_phase phase;
    /* Reads: TX, RX, interrupt status. Writes: mask, TX, RX, status. */
    uint32_t raw[OWNER_STAR_STOP_READS];
    uint32_t written[OWNER_STAR_STOP_WRITES];
    unsigned int raw_valid_mask, write_attempt_mask, write_success_mask;
    unsigned int read_attempts, write_attempts, clock_attempts;
    int io_error, clock_error;
    unsigned int time_valid;
    uint64_t deadline_ns, first_ns, last_ns, elapsed_ns;
};

/* Pure callback policy, NOT a hardware backend or DMA-drain operation.
 * Exact admitted register order (offsets relative to a separately bound MAC):
 * write54=1ff, read34, write34=raw|2, read38, write38=raw|2,
 * read50, write50=raw. No descriptor COWN stores, IRQ management, packet/buffer
 * reclamation, polling, retries, rollback or new clock allowance.
 *
 * START bit0 and RESUME bit2 are refused in either control sample BEFORE that
 * channel's write; all-ones reads are also refused. These are conservative new
 * admission rules. The factory instead rewrites raw|2 without these checks.
 * No semantics for action-bit readback/priority/self-clear are established.
 * Other sampled bits are preserved, including STOP if already set. Exact1ff
 * is the factory mask, not proof every interrupt source is disabled. A status
 * write echoes only the sampled word, not proof all pending sources are gone.
 *
 * Caller must separately establish actual register accessibility, retained
 * device/code/mapping/buffer lifetimes and complete terminal writer exclusion.
 * External power predicates and a held netdev reference alone do NOT supply
 * these. Callback addresses/operations must be genuinely legal and ordered.
 * Keep all resources on EVERY admitted outcome: even a failed write callback
 * may have modified hardware. No return value permits RAM reuse or a jump.
 * REQUESTS_ISSUED means only all callbacks and time checks succeeded, never
 * HALTED, DRAINED, clock readiness, memory protection or working audio.
 *
 * Request/ops/report are valid exclusive mutually nonoverlapping storage;
 * zero request once, serialize calls, and never reset/retry consumed state.
 * Callbacks may read these through context but must not mutate or reenter them.
 * Context may be NULL if callbacks support it. Invalid/spent calls preserve
 * state/report and perform no callbacks. Admission consumes before callbacks;
 * every admitted outcome publishes complete or partial report once.
 *
 * All callback nonzero results fail; failed read/clock output is ignored.
 * Successful read raw, proposed write value, attempted write and successful
 * write status survive a subsequent time failure. A failed write remains an
 * uncertain attempt, never counted as successful or assumed ineffective.
 * Post-IO time failure precedes the IO failure/admission decision while retaining
 * independent raw IO/clock errors. First nonzero errors remain recorded.
 *
 * One nonzero absolute deadline shares now_ns's monotonic uint64 epoch.
 * Pre/post time checks surround each IO, plus one final check (max7 IO/15 clocks).
 * Equal times pass; backward/wrapped time or now>=deadline fails. Accepted
 * nondecreasing samples include an expired sample; rejected samples do not
 * replace last_ns. Callback count is bounded, not a stalled callback or trap.
 */
enum owner_star_stop_result owner_star_stop_request_once(
    struct owner_star_stop_request *request, const struct owner_star_stop_ops *ops,
    uint64_t absolute_deadline_ns, struct owner_star_stop_report *report);
#endif
