/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_WORKER_LINUX_H
#define OWNER_STAR_WORKER_LINUX_H
#include "star_worker_gate.h"
struct platform_device;

enum owner_star_worker_linux_result {
    OWNER_STAR_LINUX_INVALID = -100, OWNER_STAR_LINUX_SPENT = -101,
    OWNER_STAR_LINUX_PROFILE = -102, OWNER_STAR_LINUX_CONTEXT = -103,
    OWNER_STAR_LINUX_OWNERSHIP = -104, OWNER_STAR_LINUX_READ = -105,
    OWNER_STAR_LINUX_TASK_BUSY = -106, OWNER_STAR_LINUX_GEOMETRY = -107,
    OWNER_STAR_LINUX_CLOCK = -108, OWNER_STAR_LINUX_SLEEP = -109
};
struct owner_star_worker_linux {
    unsigned int consumed;
    int result;
    struct owner_star_worker_request request;
};
struct owner_star_worker_linux_report {
    int result, backend_error, last_sleep_rc;
    unsigned int core_ran, safe_reads, task_trylocks, task_unlocks;
    unsigned int rcu_entries, rcu_leaves, task_gets, task_puts;
    unsigned int clock_reads, sleeps;
    unsigned long failed_read_address;
    unsigned int failed_read_bytes;
    struct owner_star_worker_report gate;
};

/* Private phase inside a genuine retained Star binding, NOT a standalone
 * identity/lifetime binder or reusable hardware-admission token. Caller must
 * first verify exact stock Star platform/device profile and hold a real device
 * reference plus current task's PM and actual device mutex ownership. This
 * function verifies the real owners but acquires/releases neither fence. It
 * reads no netdev, mappings or registers and takes no RTNL. Run before RTNL and
 * BEFORE offlining CPUs or changing IRQ/preemption state. Keep both fences
 * continuously held through any claimed use/transfer; dropping either ends the
 * observation's validity. No report can establish that historical control flow.
 *
 * State is exclusively zero-initialized once; all state/report/limits/pdev
 * objects are genuine, live and nonoverlapping. Invalid/spent calls preserve
 * state/report. Admission consumes before any lookup/read; no automatic retry.
 * Limits use the same CLOCK_MONOTONIC nanosecond domain as real ktime_get and
 * deadline must fit positive signed64. Caller owns report storage; callbacks
 * and their small context are synchronous. Core codes are returned unchanged;
 * backend_error identifies the first adapter error separately.
 *
 * Uses real RCU traversal/get/put, nonwaiting task alloc_lock and safe reads.
 * RCU's delayed process-list put retains task/stack during inspection; exact
 * matches acquire an additional real task reference before dropping task lock.
 * NULL vfork_done exclusion relies on the separately verified creation fence.
 * Nonnull vfork_done must pass the pinned 8KiB stack/data-word geometry and
 * status-preserving read; checked data is compared only to this exact pdev.
 * Names and the stale latest-worker global are never used as identity.
 *
 * All temporary references are released outside RCU/task locks before return.
 * Waits use min(now+1ms, shared deadline), zero slack and absolute monotonic
 * schedule_hrtimeout_range, sleeping only the observing caller. No observed
 * task is cancelled, woken or signalled; no private completion is consumed.
 * Requested duration is bounded policy, not a scheduling or kernel-service
 * latency guarantee. Late/backward time fails closed. ktime_get/RCU/unlock/put
 * retain their stock semantics; this is unsuitable after terminal CPU exclusion.
 *
 * Success means only every matched driver body in a complete fenced scan has
 * exited. No hardware initialization success, all-writer exclusion, DMA drain,
 * electrical accessibility or memory-reuse approval follows.
 */
int owner_star_worker_observe_stock(struct owner_star_worker_linux *state,
    struct platform_device *retained_pdev,
    const struct owner_star_worker_limits *limits,
    struct owner_star_worker_linux_report *report);
#endif
