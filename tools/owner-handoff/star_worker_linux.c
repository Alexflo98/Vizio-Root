/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/kallsyms.h>
#include <linux/platform_device.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/rcupdate.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/hrtimer.h>
#include <linux/timekeeping.h>
#include <linux/string.h>
#include <asm/thread_info.h>
#include <asm/ptrace.h>
#include "star_worker_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_CPU_V7) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_PREEMPT) || !defined(CONFIG_PREEMPT_COUNT) || \
    !defined(CONFIG_PREEMPT_RCU) || !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || \
    !defined(CONFIG_HIGH_RES_TIMERS) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || defined(CONFIG_THUMB2_KERNEL) || \
    defined(CONFIG_DEBUG_SPINLOCK) || defined(CONFIG_DEBUG_LOCK_ALLOC) || \
    CONFIG_PHYS_OFFSET != 0
#error "Star worker observation requires the reviewed stock MG186 task/RCU profile"
#endif

#define STOCK_PM 0xc05d29a8UL
#define PAUSE_NS 1000000ull
#define MAX_SIGNED_NS 0x7fffffffffffffffull

struct worker_context {
    struct platform_device *pdev;
    struct mutex *pm;
    struct task_struct *task;
    struct thread_info *thread;
    struct owner_star_worker_linux_report *report;
    uint64_t last_ns;
    unsigned int clock_valid, scanning;
};

static void layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(THREAD_SIZE != 8192 || sizeof(ktime_t) != 8);
    BUILD_BUG_ON(offsetof(struct thread_info, preempt_count) != 4);
    BUILD_BUG_ON(offsetof(struct thread_info, task) != 12);
    BUILD_BUG_ON(offsetof(struct mutex, owner) != 16);
    BUILD_BUG_ON(offsetof(struct platform_device, dev) != 16);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct task_struct, state) != 0);
    BUILD_BUG_ON(offsetof(struct task_struct, stack) != 4);
    BUILD_BUG_ON(offsetof(struct task_struct, usage) != 8);
    BUILD_BUG_ON(offsetof(struct task_struct, flags) != 12);
    BUILD_BUG_ON(offsetof(struct task_struct, rcu_read_lock_nesting) != 0x264);
    BUILD_BUG_ON(offsetof(struct task_struct, tasks) != 0x298);
    BUILD_BUG_ON(offsetof(struct task_struct, exit_state) != 0x2f0);
    BUILD_BUG_ON(offsetof(struct task_struct, vfork_done) != 0x378);
    BUILD_BUG_ON(offsetof(struct task_struct, alloc_lock) != 0x510);
    BUILD_BUG_ON(sizeof(spinlock_t) != 4 || sizeof(atomic_t) != 4);
    BUILD_BUG_ON(PF_KTHREAD != 0x00200000 || EXIT_DEAD != 0x10 || EXIT_ZOMBIE != 0x20);
    BUILD_BUG_ON(TASK_RUNNING != 0 || TASK_UNINTERRUPTIBLE != 2);
    BUILD_BUG_ON(HRTIMER_MODE_ABS != 0 || CLOCK_MONOTONIC != 1);
}

static int span(const void *p, unsigned long bytes)
{
    return p && bytes && (unsigned long)p <= ~0UL - (bytes - 1);
}
static int overlaps(const void *a, unsigned long an, const void *b, unsigned long bn)
{
    unsigned long av = (unsigned long)a, bv = (unsigned long)b;
    return av <= bv ? bv - av < an : av - bv < bn;
}
static int error(struct worker_context *c, int rc)
{
    if (!c->report->backend_error) c->report->backend_error = rc;
    return rc;
}
static int read_checked(struct worker_context *c, void *out, const void *p, unsigned int bytes)
{
    ++c->report->safe_reads;
    if (!span(p, bytes) || probe_kernel_read(out, p, bytes)) {
        if (!c->report->failed_read_bytes) {
            c->report->failed_read_address = (unsigned long)p;
            c->report->failed_read_bytes = bytes;
        }
        return error(c, OWNER_STAR_LINUX_READ);
    }
    return 0;
}
static int task_span(const struct task_struct *task)
{
    return (unsigned long)task >= PAGE_OFFSET && !((unsigned long)task & 3) &&
        span(task, offsetof(struct task_struct, alloc_lock) + sizeof(spinlock_t));
}

static int services(void)
{
    /* Archived Image 5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883.
     * Service-address gates bind this profile, not whole-kernel authentication. */
    return (unsigned long)kallsyms_lookup_name == 0xc007e1ccUL &&
        (unsigned long)&init_task == 0xc05cd690UL &&
        (unsigned long)probe_kernel_read == 0xc009ed30UL &&
        (unsigned long)__put_task_struct == 0xc002164cUL &&
        (unsigned long)__rcu_read_lock == 0xc0060ff8UL &&
        (unsigned long)__rcu_read_unlock == 0xc0061034UL &&
        (unsigned long)_raw_spin_trylock == 0xc040d0f0UL &&
        (unsigned long)_raw_spin_unlock == 0xc040ccacUL &&
        (unsigned long)ktime_get == 0xc006cd58UL &&
        (unsigned long)schedule_hrtimeout_range == 0xc040c578UL;
}

static int witness(struct worker_context *c)
{
    struct task_struct *owner;
    struct thread_info *ti = current_thread_info();
    unsigned long cpsr;
    asm volatile("mrs %0, cpsr" : "=r" (cpsr) : : "memory");
    if (ti != c->thread || ACCESS_ONCE(ti->task) != c->task ||
        ACCESS_ONCE(ti->preempt_count) != 0 ||
        ACCESS_ONCE(c->task->state) != TASK_RUNNING ||
        ACCESS_ONCE(c->task->rcu_read_lock_nesting) != (int)c->scanning ||
        (cpsr & (MODE_MASK | PSR_T_BIT | PSR_E_BIT | PSR_I_BIT)) != SVC_MODE)
        return error(c, OWNER_STAR_LINUX_CONTEXT);
    if (read_checked(c, &owner, &c->pm->owner, sizeof(owner)))
        return c->report->backend_error;
    if (owner != c->task) return error(c, OWNER_STAR_LINUX_OWNERSHIP);
    if (read_checked(c, &owner, &c->pdev->dev.mutex.owner, sizeof(owner)))
        return c->report->backend_error;
    if (owner != c->task) return error(c, OWNER_STAR_LINUX_OWNERSHIP);
    return 0;
}

static int scan_enter(void *context)
{
    struct worker_context *c = context;
    int rc;
    if (c->scanning) return error(c, OWNER_STAR_LINUX_CONTEXT);
    rc = witness(c); if (rc) return rc;
    rcu_read_lock();
    c->scanning = 1;
    ++c->report->rcu_entries;
    return 0; /* From here the core owns one unconditional scan_leave. */
}
static void scan_leave(void *context)
{
    struct worker_context *c = context;
    rcu_read_unlock();
    c->scanning = 0;
    ++c->report->rcu_leaves;
}
static int scan_next_task(void *context, void *cursor, void **out)
{
    struct worker_context *c = context;
    struct task_struct *task = cursor;
    struct list_head *node;
    unsigned long address;
    int rc;
    if (!c->scanning || !task_span(task)) return error(c, OWNER_STAR_LINUX_CONTEXT);
    rc = witness(c); if (rc) return rc;
    rc = read_checked(c, &node, &task->tasks.next, sizeof(node)); if (rc) return rc;
    /* Checked single pointer read followed by the list traversal's dependency
     * ordering. RCU protects process removal until this scan leaves. */
    smp_read_barrier_depends();
    address = (unsigned long)node;
    if (!node || (address & 3) || address < offsetof(struct task_struct, tasks))
        return error(c, OWNER_STAR_LINUX_GEOMETRY);
    task = (struct task_struct *)(address - offsetof(struct task_struct, tasks));
    if (!task_span(task)) return error(c, OWNER_STAR_LINUX_GEOMETRY);
    *out = task;
    return 0;
}
static int inspect_get(void *context, void *candidate, void **out)
{
    struct worker_context *c = context;
    struct task_struct *task = candidate;
    unsigned long flags, stack, vfork, data;
    int rc;
    if (!c->scanning || !task_span(task)) return error(c, OWNER_STAR_LINUX_CONTEXT);
    rc = witness(c); if (rc) return rc;
    rc = read_checked(c, &flags, &task->flags, sizeof(flags)); if (rc) return rc;
    if (!(flags & PF_KTHREAD)) return OWNER_STAR_NOT_MATCH;
    ++c->report->task_trylocks;
    if (!spin_trylock(&task->alloc_lock)) return error(c, OWNER_STAR_LINUX_TASK_BUSY);
    rc = read_checked(c, &vfork, &task->vfork_done, sizeof(vfork));
    if (rc || !vfork) goto unlock;
    rc = read_checked(c, &stack, &task->stack, sizeof(stack)); if (rc) goto unlock;
    if (!stack || stack < PAGE_OFFSET || (stack & (THREAD_SIZE - 1)) ||
        stack > ~0UL - THREAD_SIZE || (vfork & 3) ||
        vfork < stack + 20 || vfork > stack + THREAD_SIZE - 4) {
        rc = error(c, OWNER_STAR_LINUX_GEOMETRY); goto unlock;
    }
    rc = read_checked(c, &data, (const void *)(vfork - 20), sizeof(data));
    if (rc) goto unlock;
    if (data == (unsigned long)c->pdev) {
        /* release_task:c0024904 queues delayed_put_task_struct via call_rcu;
         * that callback c00243f8..4440 drops the list reference and frees only
         * on zero. RCU therefore retains task+stack for inspection before this
         * additional matching reference is acquired under alloc_lock. */
        get_task_struct(task);
        ++c->report->task_gets;
        *out = task;
        rc = OWNER_STAR_MATCH;
    }
unlock:
    task_unlock(task);
    ++c->report->task_unlocks;
    return rc;
}
static int task_exit_state(void *context, void *candidate, uint32_t *out)
{
    struct worker_context *c = context;
    struct task_struct *task = candidate;
    uint32_t value;
    int rc;
    if (c->scanning || !task_span(task)) return error(c, OWNER_STAR_LINUX_CONTEXT);
    rc = witness(c); if (rc) return rc;
    rc = read_checked(c, &value, &task->exit_state, sizeof(value)); if (rc) return rc;
    *out = value;
    return 0;
}
static void task_put(void *context, void *candidate)
{
    struct worker_context *c = context;
    /* Mandatory core cleanup, even after an ownership/clock/read failure.
     * The core releases RCU and every inspect callback released its task lock. */
    ++c->report->task_puts;
    put_task_struct((struct task_struct *)candidate);
}
static int clock_now(void *context, uint64_t *out)
{
    struct worker_context *c = context;
    s64 ns;
    int rc = witness(c);
    if (rc) return rc;
    ++c->report->clock_reads;
    ns = ktime_to_ns(ktime_get());
    if (ns < 0 || (c->clock_valid && (uint64_t)ns < c->last_ns))
        return error(c, OWNER_STAR_LINUX_CLOCK);
    c->clock_valid = 1;
    c->last_ns = (uint64_t)ns;
    rc = witness(c); if (rc) return rc;
    *out = (uint64_t)ns;
    return 0;
}
static int pause_observer(void *context, uint64_t deadline)
{
    struct worker_context *c = context;
    uint64_t now, until;
    ktime_t expires;
    int rc;
    if (c->scanning) return error(c, OWNER_STAR_LINUX_CONTEXT);
    rc = clock_now(c, &now); if (rc) return rc;
    if (now >= deadline) return 0; /* Core's post-clock records expiry. */
    until = deadline - now > PAUSE_NS ? now + PAUSE_NS : deadline;
    expires = ns_to_ktime(until);
    set_current_state(TASK_UNINTERRUPTIBLE);
    ++c->report->sleeps;
    rc = schedule_hrtimeout_range(&expires, 0, HRTIMER_MODE_ABS);
    /* Nonnull absolute monotonic path resets TASK_RUNNING in actual stock
     * c040c4b8/c040c558. Restore explicitly on every returned service outcome. */
    __set_current_state(TASK_RUNNING);
    c->report->last_sleep_rc = rc;
    if (rc) return error(c, OWNER_STAR_LINUX_SLEEP);
    return witness(c);
}

int owner_star_worker_observe_stock(struct owner_star_worker_linux *state,
    struct platform_device *pdev, const struct owner_star_worker_limits *limits,
    struct owner_star_worker_linux_report *report)
{
    struct worker_context c = { 0 };
    struct owner_star_worker_ops ops;
    unsigned long pm;
    int rc;
    layout();
    if (!span(state, sizeof(*state)) || !span(pdev, sizeof(*pdev)) ||
        (unsigned long)pdev < PAGE_OFFSET || ((unsigned long)pdev & 3) ||
        !span(limits, sizeof(*limits)) || !span(report, sizeof(*report)) ||
        overlaps(state, sizeof(*state), limits, sizeof(*limits)) ||
        overlaps(state, sizeof(*state), report, sizeof(*report)) ||
        overlaps(limits, sizeof(*limits), report, sizeof(*report)) ||
        overlaps(state, sizeof(*state), pdev, sizeof(*pdev)) ||
        overlaps(report, sizeof(*report), pdev, sizeof(*pdev)) ||
        overlaps(limits, sizeof(*limits), pdev, sizeof(*pdev)) ||
        !limits->scan_steps || limits->scan_steps > OWNER_STAR_MAX_SCAN_STEPS ||
        !limits->workers || limits->workers > OWNER_STAR_MAX_WORKERS ||
        !limits->exit_polls || limits->exit_polls > OWNER_STAR_MAX_EXIT_POLLS ||
        !limits->deadline_ns || limits->deadline_ns > MAX_SIGNED_NS)
        return OWNER_STAR_LINUX_INVALID;
    if (state->consumed || state->request.consumed) return OWNER_STAR_LINUX_SPENT;
    state->consumed = 1;
    memset(report, 0, sizeof(*report));
    c.pdev = pdev; c.report = report;
    c.thread = current_thread_info(); c.task = ACCESS_ONCE(c.thread->task);
    if (!services()) { rc = error(&c, OWNER_STAR_LINUX_PROFILE); goto done; }
    pm = kallsyms_lookup_name("pm_mutex");
    if (pm != STOCK_PM) { rc = error(&c, OWNER_STAR_LINUX_PROFILE); goto done; }
    c.pm = (struct mutex *)pm;
    rc = witness(&c); if (rc) goto done;
    ops.context = &c; ops.sentinel = &init_task;
    ops.scan_enter = scan_enter; ops.scan_leave = scan_leave;
    ops.next = scan_next_task; ops.inspect_get = inspect_get;
    ops.exit_state = task_exit_state; ops.pause = pause_observer;
    ops.now_ns = clock_now; ops.put = task_put;
    report->core_ran = 1;
    rc = owner_star_worker_gate_once(&state->request, &ops, limits, &report->gate);
done:
    report->result = rc; state->result = rc;
    return rc;
}
