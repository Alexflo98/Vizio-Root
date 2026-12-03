/* SPDX-License-Identifier: MIT */
/* Reversible Star metadata snapshot; no driver, MMIO or terminal operation. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mutex.h>
#include <linux/kallsyms.h>
#include <linux/sched.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <asm/thread_info.h>
#include <asm/ptrace.h>
#include "star_binding_linux.h"

#if !defined(CONFIG_MODULE_UNLOAD) || defined(CONFIG_MODULE_FORCE_UNLOAD) || \
    !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || !defined(CONFIG_PREEMPT_RCU)
#error "Star diagnostic requires reviewed normal-unload/owner/RCU profile"
#endif

#define DIAGNOSTIC_PROFILE "mg186-star-binding-diag-v1"
#define BUDGET_NS 250000000ull
#define MAX_SIGNED_NS 0x7fffffffffffffffull
#define RECEIPT_FORMAT "format=MG186-STAR-BINDING-DIAG-1 profile=" \
    DIAGNOSTIC_PROFILE " run=%s status=%s step=%s errno=%d" \
    " prepare_called=%u prepare_rc=%d release_called=%u release_rc=%d" \
    " binding_phase=%u binding_stage=%u binding_result=%d cleanup_error=%d" \
    " worker_called=%u worker_rc=%d worker_backend=%d worker_core_ran=%u" \
    " worker_scan_complete=%u worker_matched=%u worker_completed=%u" \
    " worker_gets=%u worker_puts=%u worker_rcu_enter=%u worker_rcu_leave=%u" \
    " worker_trylocks=%u worker_unlocks=%u gate_gets=%u gate_puts=%u" \
    " cleanup=%s pm=%s self_pin=%s deadline_check=%s budget_ns=250000000" \
    " snapshot=1 binding_retained=%s mmio=none"

static int arm;
static char profile[64], run[33];
static char receipt[1536] = "format=MG186-STAR-BINDING-DIAG-1 status=NOT_RUN";
static bool attempted;
static struct owner_star_binding state;
/* Scoped scalar receipt observations survive wiping the released binding. */
static struct {
    unsigned int phase, stage, worker_called;
    int binding_result, cleanup_error, worker_rc, worker_backend;
    unsigned int core_ran, scan_complete, matched, completed;
    unsigned int gets, puts, rcu_enter, rcu_leave, trylocks, unlocks;
    unsigned int gate_gets, gate_puts;
} observed;

module_param(arm, int, 0400);
module_param_string(profile, profile, sizeof(profile), 0400);
module_param_string(run, run, sizeof(run), 0400);
module_param_string(receipt, receipt, sizeof(receipt), 0400);
MODULE_PARM_DESC(arm, "Required 1: one reversible Star metadata observation");
MODULE_PARM_DESC(profile, "Required mg186-star-binding-diag-v1");
MODULE_PARM_DESC(run, "Fresh 32 lowercase hexadecimal observation identity");
MODULE_PARM_DESC(receipt, "Output snapshot; init replaces any load-time value");

static int valid_run(void)
{
    unsigned int i;
    if (strnlen(run, sizeof(run)) != 32) return 0;
    for (i = 0; i < 32; ++i)
        if (!((run[i] >= '0' && run[i] <= '9') ||
              (run[i] >= 'a' && run[i] <= 'f'))) return 0;
    return 1;
}
static int stock_services(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4 || sizeof(ktime_t) != 8);
    BUILD_BUG_ON(offsetof(struct mutex, owner) != 16);
    BUILD_BUG_ON(offsetof(struct thread_info, task) != 12);
    BUILD_BUG_ON(offsetof(struct thread_info, preempt_count) != 4);
    BUILD_BUG_ON(offsetof(struct task_struct, rcu_read_lock_nesting) != 0x264);
    return (unsigned long)kallsyms_lookup_name == 0xc007e1ccUL &&
        (unsigned long)mutex_trylock == 0xc040b310UL &&
        (unsigned long)mutex_unlock == 0xc040b39cUL &&
        (unsigned long)__module_get == 0xc007a5a8UL &&
        (unsigned long)probe_kernel_read == 0xc009ed30UL &&
        (unsigned long)ktime_get == 0xc006cd58UL;
}
static int context(struct task_struct *owner, struct thread_info *thread)
{
    unsigned long cpsr;
    struct thread_info *ti = current_thread_info();
    asm volatile("mrs %0, cpsr" : "=r" (cpsr) : : "memory");
    return ti == thread && ACCESS_ONCE(ti->task) == owner &&
        !ACCESS_ONCE(ti->preempt_count) && !ACCESS_ONCE(owner->rcu_read_lock_nesting) &&
        ACCESS_ONCE(owner->state) == TASK_RUNNING &&
        (cpsr & (MODE_MASK | PSR_T_BIT | PSR_E_BIT | PSR_I_BIT)) == SVC_MODE;
}
static int known_pm(struct mutex *pm, struct task_struct *owner,
                    struct thread_info *thread)
{
    struct task_struct *found;
    return context(owner, thread) &&
        !probe_kernel_read(&found, &pm->owner, sizeof(found)) && found == owner;
}
static int owned_empty(void)
{
    return !state.device && !state.pdev && !state.netdev &&
        !state.device_locked && !state.rtnl_locked && !state.netdev_held;
}
static int worker_cleanup_known(void)
{
    const struct owner_star_worker_linux_report *w = &state.worker_report;
    const struct owner_star_worker_report *g = &w->gate;
    if (!state.worker.consumed)
        return !state.worker.request.consumed && !state.worker.result &&
            !w->result && !w->backend_error && !w->core_ran &&
            !w->task_gets && !w->task_puts && !w->rcu_entries && !w->rcu_leaves &&
            !w->task_trylocks && !w->task_unlocks && !g->acquired && !g->released;
    if (state.worker.consumed != 1 || w->task_gets != w->task_puts ||
        w->rcu_entries != w->rcu_leaves || w->rcu_entries > 1 ||
        g->acquired != g->released || w->task_gets != g->acquired ||
        w->task_trylocks > OWNER_STAR_MAX_SCAN_STEPS || w->task_unlocks > w->task_trylocks)
        return 0;
    /* A refused nonwaiting trylock is an attempt, not a held spinlock. */
    return w->task_unlocks == w->task_trylocks ||
        (w->backend_error == OWNER_STAR_LINUX_TASK_BUSY &&
         w->task_trylocks - w->task_unlocks == 1);
}
static int worker_complete(void)
{
    const struct owner_star_worker_linux_report *w = &state.worker_report;
    const struct owner_star_worker_report *g = &w->gate;
    return worker_cleanup_known() && state.worker.consumed == 1 &&
        state.worker.request.consumed == 1 && state.worker.result == 0 &&
        !w->result && !w->backend_error && w->core_ran == 1 &&
        g->result == OWNER_STAR_WORKER_BODIES_EXITED && g->scan_complete == 1 &&
        g->stage == OWNER_STAR_STAGE_FINISH && g->matched <= OWNER_STAR_MAX_WORKERS &&
        g->matched == g->completed && g->matched == g->acquired &&
        g->scan_steps >= 1 && g->scan_steps <= OWNER_STAR_MAX_SCAN_STEPS &&
        w->rcu_entries == 1 && w->rcu_leaves == 1 &&
        w->task_trylocks == w->task_unlocks;
}
static void record_observations(void)
{
    const struct owner_star_worker_linux_report *w = &state.worker_report;
    const struct owner_star_worker_report *g = &w->gate;
    observed.phase = state.phase; observed.stage = state.stage;
    observed.binding_result = state.result; observed.cleanup_error = state.cleanup_error;
    observed.worker_called = state.worker.consumed;
    observed.worker_rc = w->result; observed.worker_backend = w->backend_error;
    observed.core_ran = w->core_ran; observed.scan_complete = g->scan_complete;
    observed.matched = g->matched; observed.completed = g->completed;
    observed.gets = w->task_gets; observed.puts = w->task_puts;
    observed.rcu_enter = w->rcu_entries; observed.rcu_leave = w->rcu_leaves;
    observed.trylocks = w->task_trylocks; observed.unlocks = w->task_unlocks;
    observed.gate_gets = g->acquired; observed.gate_puts = g->released;
}

static int __init owner_star_binding_diag_init(void)
{
    struct mutex *pm;
    struct thread_info *thread;
    struct task_struct *owner;
    struct owner_star_worker_limits limits = { 4096, 16, 4096, 0 };
    unsigned long pm_address;
    s64 start = 0, finish;
    unsigned int prepare_called = 0, release_called = 0;
    int prepare_rc = 0, release_rc = 0, rc = -EINVAL;
    int run_ok, cleanup_ok = 1, pm_unknown = 0, budget_started = 0;
    const char *step = "admission", *cleanup = "not-needed";
    const char *pm_status = "not-acquired", *self_pin = "none";
    const char *binding_retained = "0", *deadline_check = "not-run";

    /* Eight strings <=32 each; 24 integers <=11 each. Deliberately overcounts
     * format placeholders already included in sizeof(RECEIPT_FORMAT). */
    BUILD_BUG_ON(sizeof(RECEIPT_FORMAT) + 8 * 32 + 24 * 11 > sizeof(receipt));
    if (attempted) return 0;
    attempted = true;
    run_ok = valid_run();
    if (arm != 1) { rc = -EPERM; goto publish; }
    if (!run_ok || strcmp(profile, DIAGNOSTIC_PROFILE)) goto publish;
    step = "services";
    if (!stock_services()) { rc = -ENOSYS; goto publish; }
    thread = current_thread_info(); owner = ACCESS_ONCE(thread->task);
    step = "context";
    if (!context(owner, thread)) { rc = -EWOULDBLOCK; goto publish; }
    step = "pm-resolve";
    pm_address = kallsyms_lookup_name("pm_mutex");
    if (pm_address != 0xc05d29a8UL) { rc = -ENODEV; goto publish; }
    pm = (struct mutex *)pm_address;
    step = "pm-lock";
    if (!mutex_trylock(pm)) { rc = -EBUSY; goto publish; }
    step = "pm-owner";
    if (!known_pm(pm, owner, thread)) { pm_unknown = 1; rc = -EUCLEAN; goto finish; }
    step = "deadline";
    start = ktime_to_ns(ktime_get());
    if (start < 0 || (uint64_t)start > MAX_SIGNED_NS - BUDGET_NS) {
        deadline_check = "failed"; rc = -ETIME; goto finish;
    }
    limits.deadline_ns = (uint64_t)start + BUDGET_NS;
    budget_started = 1;
    step = "prepare"; prepare_called = 1;
    prepare_rc = owner_star_binding_prepare_stock(&state, &limits);
    rc = prepare_rc < 0 ? prepare_rc : (prepare_rc ? -EIO : 0);
    if (!prepare_rc) {
        step = "release"; release_called = 1;
        release_rc = owner_star_binding_release_preterminal_stock(&state);
        if (release_rc) rc = -EIO;
    }
    cleanup_ok = owned_empty() && !state.cleanup_error && worker_cleanup_known() &&
        ((!prepare_rc && !release_rc && state.phase == OWNER_STAR_BINDING_RELEASED) ||
         (prepare_rc && (state.phase == OWNER_STAR_BINDING_FAILED ||
                        state.phase == OWNER_STAR_BINDING_FRESH)));
    if (!rc && (!worker_complete() || state.result || state.stage != OWNER_STAR_BINDING_COMPLETE)) {
        rc = -EIO; step = "worker-report";
    }
finish:
    record_observations();
    /* Mandatory cleanup may overrun. Sample one shared monotonic allowance
     * afterward; never renew it. A late result is a clean FAIL, not a hard
     * wall-time guarantee and not a reason to skip known resource cleanup. */
    if (budget_started) {
        if (!context(owner, thread)) {
            /* Do not retry a failed scheduling/context witness and later
             * accidentally report PASS without the final deadline sample. */
            pm_unknown = 1; deadline_check = "unconfirmed";
        } else {
            finish = ktime_to_ns(ktime_get());
            if (finish < start || (uint64_t)finish >= limits.deadline_ns) {
                deadline_check = "failed";
                if (!rc) { rc = -ETIME; step = "deadline"; }
            } else deadline_check = "passed";
        }
    }
    if (!pm_unknown && known_pm(pm, owner, thread)) {
        mutex_unlock(pm); pm_status = "released";
    } else {
        pm_unknown = 1; pm_status = "unconfirmed";
    }
    if (!cleanup_ok || pm_unknown) {
        /* One reference preserves code/state residency only. It cannot recover
         * locks owned by an init task or authorize task exit/forced unload. */
        __module_get(THIS_MODULE);
        self_pin = "held"; binding_retained = "unconfirmed";
        cleanup = "unconfirmed"; step = "cleanup"; rc = -EUCLEAN;
    } else {
        if (prepare_called) cleanup = "confirmed";
        memset(&state, 0, sizeof(state));
        if (!rc) step = "complete";
    }
publish:
    /* Init always returns0 so FAIL is inspectable. Only the exact fresh PASS
     * plus confirmed release is success; loading alone proves nothing. */
    scnprintf(receipt, sizeof(receipt), RECEIPT_FORMAT,
        run_ok ? run : "invalid", rc ? "FAIL" : "PASS", step, rc,
        prepare_called, prepare_rc, release_called, release_rc,
        observed.phase, observed.stage, observed.binding_result, observed.cleanup_error,
        observed.worker_called, observed.worker_rc, observed.worker_backend,
        observed.core_ran, observed.scan_complete, observed.matched, observed.completed,
        observed.gets, observed.puts, observed.rcu_enter, observed.rcu_leave,
        observed.trylocks, observed.unlocks, observed.gate_gets, observed.gate_puts,
        cleanup, pm_status, self_pin, deadline_check, binding_retained);
    return 0;
}
static void __exit owner_star_binding_diag_exit(void)
{
    /* Every supported normal path releases resources. Unknown cleanup is
     * self-pinned; no retry, guessed unlock or second cleanup entry exists. */
}
module_init(owner_star_binding_diag_init);
module_exit(owner_star_binding_diag_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner reversible PM-held Star metadata and worker snapshot");
