/* SPDX-License-Identifier: MIT */
#ifndef OWNER_STAR_BINDING_LINUX_H
#define OWNER_STAR_BINDING_LINUX_H
#include "star_profile_linux.h"
#include "star_worker_linux.h"
struct device;
struct platform_device;
struct net_device;
struct task_struct;
enum owner_star_binding_phase {
    OWNER_STAR_BINDING_FRESH, OWNER_STAR_BINDING_PREPARING,
    OWNER_STAR_BINDING_HELD, OWNER_STAR_BINDING_RELEASED,
    OWNER_STAR_BINDING_FAILED, OWNER_STAR_BINDING_RETAINED_FAILURE,
    OWNER_STAR_BINDING_TERMINAL
};
enum owner_star_binding_stage {
    OWNER_STAR_BINDING_BEGIN, OWNER_STAR_BINDING_PROFILE,
    OWNER_STAR_BINDING_LOOKUP, OWNER_STAR_BINDING_DEVICE_LOCK,
    OWNER_STAR_BINDING_DEVICE_IDENTITY, OWNER_STAR_BINDING_WORKERS,
    OWNER_STAR_BINDING_RTNL, OWNER_STAR_BINDING_NETDEV,
    OWNER_STAR_BINDING_COMPLETE
};
struct owner_star_binding {
    enum owner_star_binding_phase phase;
    enum owner_star_binding_stage stage;
    int result, cleanup_error;
    struct task_struct *owner;
    struct device *device;
    struct platform_device *pdev;
    struct net_device *netdev;
    unsigned int device_locked, rtnl_locked, netdev_held;
    struct owner_star_profile profile;
    struct owner_star_worker_linux worker;
    struct owner_star_worker_linux_report worker_report;
};
/* Consume-once retained METADATA binding, not a controller-access backend.
 * Caller owns zero-initialized state, valid nonoverlapping limits/code storage,
 * serializes entries, and holds the real stock PM mutex as the current task.
 * This API borrows PM; it never locks/unlocks it. Scheduling/IRQ-enabled context
 * is required for prepare/release. limits.deadline_ns is an absolute positive
 * signed64 CLOCK_MONOTONIC deadline, shared with worker observation.
 *
 * Exact retained profile -> actual bus lookup/ref -> device trylock -> actual
 * registered platform/global identity -> worker gate -> RTNL trylock -> bound
 * registered netdev/backlinks/ref. Waiting never holds RTNL. No mapping, MMIO,
 * network control, driver callback, power/CPU/IRQ change or launch is performed.
 * Genuine device mutex and RTNL ownership exclude the reviewed normal removal
 * and registration paths; they do not freeze ordinary packet/IRQ/proc writers.
 *
 * This strictly read-only RTNL section queues no registration/todo work. Its
 * preterminal release uses the exact profile-bound __rtnl_unlock rather than
 * draining unrelated global net_todo_list via rtnl_unlock. No queued work is
 * detached, processed or declared complete. This special release must be
 * reconsidered if network-mutating operations are ever added. Ordinary kernel
 * reference/lock operations have their normal latency; no hard wall-time claim.
 *
 * Normal failure unwinds netdev ref, RTNL, device lock/ref. If ownership cannot
 * be confirmed for cleanup, retain ALL remaining resources and report
 * RETAINED_FAILURE/cleanup_error. Caller must retain code/state residency in
 * that exceptional case; it is not recovery or permission to exit/unload a
 * task/module holding locks. No forced cleanup or retry exists.
 * HELD remains valid only with the same continuously owned PM/device/RTNL
 * fences. Terminal transfer checks owners, then forbids every release; it does
 * not establish native CPU exclusion, hardware access, DMA stop or RAM reuse.
 */
int owner_star_binding_prepare_stock(struct owner_star_binding *state,
    const struct owner_star_worker_limits *limits);
int owner_star_binding_release_preterminal_stock(struct owner_star_binding *state);
int owner_star_binding_retain_for_terminal_stock(struct owner_star_binding *state);
#endif
