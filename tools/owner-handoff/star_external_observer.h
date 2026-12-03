/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_EXTERNAL_OBSERVER_H
#define OWNER_STAR_EXTERNAL_OBSERVER_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define OWNER_STAR_EXTERNAL_WORDS 4u
#define OWNER_STAR_EXTERNAL_MAX_CLOCKS 9u

enum owner_star_external_bank {
    OWNER_STAR_EXTERNAL_PDWNC = 0,
    OWNER_STAR_EXTERNAL_CKGEN = 1
};
enum owner_star_external_result {
    OWNER_STAR_EXTERNAL_BITS_MATCHED = 0,
    OWNER_STAR_EXTERNAL_PREREQUISITE_MISMATCH = 1,
    OWNER_STAR_EXTERNAL_INVALID = -1,
    OWNER_STAR_EXTERNAL_SPENT = -2,
    OWNER_STAR_EXTERNAL_IO_ERROR = -3,
    OWNER_STAR_EXTERNAL_CLOCK_ERROR = -4,
    OWNER_STAR_EXTERNAL_TIME_BACKWARD = -5,
    OWNER_STAR_EXTERNAL_DEADLINE = -6
};
enum owner_star_external_stage {
    OWNER_STAR_EXTERNAL_PDWNC_90 = 0,
    OWNER_STAR_EXTERNAL_PDWNC_94,
    OWNER_STAR_EXTERNAL_CKGEN_164,
    OWNER_STAR_EXTERNAL_CKGEN_1C0,
    OWNER_STAR_EXTERNAL_FINAL_TIME
};
enum owner_star_external_phase {
    OWNER_STAR_EXTERNAL_PRE_CLOCK = 0,
    OWNER_STAR_EXTERNAL_READ,
    OWNER_STAR_EXTERNAL_POST_CLOCK,
    OWNER_STAR_EXTERNAL_FINISH_CLOCK
};
struct owner_star_external_ops {
    void *context;
    int (*read32)(void *context, enum owner_star_external_bank bank,
                  uint32_t offset, uint32_t *value);
    int (*now_ns)(void *context, uint64_t *now);
};
struct owner_star_external_request { unsigned int consumed; };
struct owner_star_external_report {
    enum owner_star_external_result result;
    enum owner_star_external_stage stage;
    enum owner_star_external_phase phase;
    uint32_t raw[OWNER_STAR_EXTERNAL_WORDS];
    unsigned int valid_mask, read_attempts, read_completions, clock_attempts;
    /* WORDS means no predicate was rejected; a clock/IO failure may precede it. */
    unsigned int mismatch_index;
    int io_error, clock_error;
    unsigned int time_valid;
    uint64_t deadline_ns, first_ns, last_ns, elapsed_ns;
};

/*
 * Pure one-pass observation, with no live backend, MAC access, write, polling,
 * delay, retry, allocation or ownership acquisition. The fixed read order is:
 * PDWNC+0x90: (raw & 0xf)==0xf; PDWNC+0x94: (raw & 0x1f7)==1;
 * CKGEN+0x164: (raw & 2)==0; CKGEN+0x1c0: (raw & 0x06000000)==0x06000000.
 * Bit3 of PDWNC+0x94 is deliberately outside the predicate. Unmasked bits are
 * retained but do not affect the result. Stop at the first failure/mismatch.
 *
 * Caller owns genuine retained hardware, code, mapping and context lifetimes,
 * safe ordered reads and all required access/PM/device/worker/terminal fences.
 * None is established by an argument or result here. PDWNC/CKGEN are shared
 * controls; this sequence does not exclude external writers or form an atomic
 * snapshot. This result is not MAC initialization, clock delivery, successful
 * resume, readiness, DMA drain, RAM reuse or permission for a later MAC access.
 *
 * Caller serializes valid mutually nonoverlapping request/ops/report storage
 * and zero-initializes request only once. Callbacks may reference/read those
 * objects through context but must not reenter or mutate them. Other context
 * state may be updated, and context may be NULL if the callbacks support it.
 * Invalid/spent calls make no callbacks
 * and preserve request/report. An admitted call consumes before any callback;
 * every admitted return publishes the complete or partial local report once.
 *
 * Callback return0 means success; ANY nonzero return means failure. A failed
 * read/clock output is ignored. Successful raw reads remain valid even if the
 * post-read clock fails. Raw IO/clock return codes are retained independently;
 * a post-read clock failure takes precedence over an IO error or mismatch.
 * mismatch_index is set only after a successful post-read time check.
 *
 * The nonzero absolute deadline uses the same uint64 monotonic epoch as now_ns.
 * Each read has pre/post clock checks, followed by one final success-time check:
 * at most four reads and nine clocks. No local allowance or deadline renewal.
 * Equal times are allowed; a backward/wrapped sample, clock error or now>=the
 * deadline fails. Time fields retain only successful nondecreasing samples
 * (including an expired sample); a rejected backward sample cannot replace them.
 * Checks bound operation count, not a stalled callback, bus fault or wall time.
 * All callbacks must terminate and be legal in the caller's actual context.
 */
enum owner_star_external_result owner_star_external_observe_once(
    struct owner_star_external_request *request,
    const struct owner_star_external_ops *ops, uint64_t absolute_deadline_ns,
    struct owner_star_external_report *report);
#endif
