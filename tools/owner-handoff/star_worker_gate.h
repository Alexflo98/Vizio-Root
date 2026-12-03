/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_WORKER_GATE_H
#define OWNER_STAR_WORKER_GATE_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

/* Conservative bounded policy, not hardware-derived task-count limits. */
#define OWNER_STAR_MAX_SCAN_STEPS 4096u
#define OWNER_STAR_MAX_WORKERS 16u
#define OWNER_STAR_MAX_EXIT_POLLS 4096u

enum owner_star_worker_result {
    OWNER_STAR_WORKER_BODIES_EXITED = 0,
    OWNER_STAR_WORKER_INVALID = -1,
    OWNER_STAR_WORKER_SPENT = -2,
    OWNER_STAR_WORKER_CALLBACK = -3,
    OWNER_STAR_WORKER_CLOCK = -4,
    OWNER_STAR_WORKER_DEADLINE = -5,
    OWNER_STAR_WORKER_SCAN_LIMIT = -6,
    OWNER_STAR_WORKER_CAPACITY = -7,
    OWNER_STAR_WORKER_MALFORMED = -8,
    OWNER_STAR_WORKER_POLL_LIMIT = -9,
    OWNER_STAR_WORKER_EXIT_STATE = -10
};
enum owner_star_worker_stage {
    OWNER_STAR_STAGE_BEGIN, OWNER_STAR_STAGE_ENTER, OWNER_STAR_STAGE_NEXT,
    OWNER_STAR_STAGE_INSPECT, OWNER_STAR_STAGE_LEAVE, OWNER_STAR_STAGE_EXIT,
    OWNER_STAR_STAGE_PAUSE, OWNER_STAR_STAGE_FINISH
};
/* inspect_get returns precisely NOT_MATCH or MATCH, otherwise failure. */
enum owner_star_worker_match { OWNER_STAR_NOT_MATCH = 0, OWNER_STAR_MATCH = 1 };

struct owner_star_worker_ops {
    void *context;
    void *sentinel;
    int (*scan_enter)(void *context);
    void (*scan_leave)(void *context);
    int (*next)(void *context, void *cursor, void **task);
    int (*inspect_get)(void *context, void *task, void **retained);
    int (*exit_state)(void *context, void *task, uint32_t *state);
    int (*pause)(void *context, uint64_t absolute_deadline_ns);
    int (*now_ns)(void *context, uint64_t *now);
    void (*put)(void *context, void *task);
};
struct owner_star_worker_limits {
    unsigned int scan_steps, workers, exit_polls;
    uint64_t deadline_ns;
};
struct owner_star_worker_request { unsigned int consumed; };
struct owner_star_worker_observation {
    /* Historical identity only after put; never a retained reference/token. */
    void *task;
    unsigned int polls, state_valid;
    uint32_t last_state;
};
struct owner_star_worker_report {
    enum owner_star_worker_result result;
    enum owner_star_worker_stage stage;
    int callback_rc;
    unsigned int scan_entered, scan_complete, scan_steps, inspect_attempts;
    unsigned int matched, completed, acquired, released, polls, pauses;
    unsigned int time_valid;
    uint64_t last_ns, elapsed_ns;
    struct owner_star_worker_observation workers[OWNER_STAR_MAX_WORKERS];
};

/*
 * Pure, preterminal callback coordinator; no Linux locks or task layout here.
 * Caller serializes valid nonoverlapping request/ops/limits/report/context
 * storage, forbids callback reentry or mutation of request/ops/limits/report,
 * and zero-initializes request once. Callback context itself may be updated.
 * Invalid/spent calls preserve state/report and perform no callbacks.
 * An admitted call consumes before its first clock and cannot be retried.
 *
 * Required external adapter contract: hold actual PM ownership AND the retained
 * exact Star platform-device mutex continuously from before discovery through
 * this call and any claimed use/transfer. Bind device/driver/net-device lifetime
 * and creation/publication relation first. No boolean or this report proves
 * those conditions. Releasing either fence invalidates the scoped observation.
 *
 * sentinel is the prebound process-list init-task sentinel. scan_enter returns
 * 0 only after acquiring RCU; any failure transfers NO scan ownership. next
 * performs a checked list step under that RCU; only the exact sentinel ends the
 * scan. NULL/failed reads and truncation refuse. A non-sentinel cycle reaches a
 * limit or repeated-match refusal; it cannot produce success. scan_steps counts
 * next calls INCLUDING the final sentinel step. No truncated scan may wait.
 *
 * inspect_get must trylock the task, validate live kthread data with bounded,
 * status-preserving reads and checked stack range, match the exact bound pdev,
 * and acquire a real task reference while under RCU. Unknown/unreadable/lock-
 * busy state is failure, never NOT_MATCH. The fenced publication relation alone
 * justifies treating locked NULL vfork_done as not an active matching worker.
 * It must release every task lock before returning. MATCH transfers one exact
 * task reference; NOT_MATCH requires NULL. ANY nonnull output, even on failure
 * or malformed/duplicate output, transfers ONE reference which this core puts.
 * Thus aliases represent separately acquired references, never deduplicated.
 *
 * scan_leave and put are infallible, bounded ownership releases. Every acquired
 * reference is put outside RCU/task locks on all admitted outcomes, even expiry.
 * All matching references remain held until the full scan and wait terminate.
 * exit_state uses checked observations; only 0 (pending), 0x10 or 0x20 are known.
 * pause is a bounded non-cancelling delay, outside RCU/task locks, constrained by
 * the same absolute deadline. It must not signal/wake/stop the observed tasks or
 * consume their private completion. No allowance restarts between workers.
 *
 * All callbacks must terminate; clock is nonblocking and safe under RCU. Time
 * is sampled around scan/inspect/wait operations and before final success.
 * now>=deadline and backward/wrapped time fail closed. Post-callback clock
 * failure takes precedence; callback_rc retains that callback's raw failure.
 * Final success is deadline checked AFTER all mandatory reference cleanup.
 * Cleanup cannot be skipped/interrupted by expiry. Checks do not impose a hard
 * real-time bound on a stalled callback. Poll count is global exit_state calls.
 * Reports preserve successful last observations on later failures.
 *
 * Success means only this completely covered set's driver thread bodies have
 * exited (possibly no matches). It does not prove initialization succeeded,
 * tasks are unscheduled, all writers are excluded, hardware accessible, DMA
 * idle or RAM reusable. No hardware/launch/terminal ownership is established.
 */
enum owner_star_worker_result owner_star_worker_gate_once(
    struct owner_star_worker_request *request,
    const struct owner_star_worker_ops *ops,
    const struct owner_star_worker_limits *limits,
    struct owner_star_worker_report *report);
#endif
