/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/kallsyms.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/netdevice.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/preempt.h>
#include <linux/preempt_mask.h>
#include <linux/io.h>
#include <asm/thread_info.h>
#include <asm/ptrace.h>
#include "star_external_io_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || !defined(CONFIG_CPU_V7) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_PREEMPT) || !defined(CONFIG_PREEMPT_COUNT) || \
    !defined(CONFIG_PREEMPT_RCU) || !defined(CONFIG_MAC5886_MII) || \
    !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || !defined(CONFIG_ARM_DMA_MEM_BUFFERABLE) || \
    !defined(CONFIG_ARM_ARCH_TIMER) || !defined(CONFIG_KALLSYMS_ALL) || \
    !defined(CONFIG_OF_ADDRESS) || defined(CONFIG_OF_DYNAMIC) || \
    defined(CONFIG_PM_RUNTIME) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || defined(CONFIG_THUMB2_KERNEL) || \
    defined(CONFIG_OUTER_CACHE_SYNC) || defined(CONFIG_ARCH_HAS_BARRIERS) || \
    CONFIG_PHYS_OFFSET != 0 || CONFIG_NR_CPUS != 4
#error "Star external IO requires the reviewed stock ARM32/OF/ordering profile"
#endif

#define STOCK_PM 0xc05d29a8UL
#define STOCK_RTNL 0xc05e5f98UL
#define STOCK_ONLINE_SLOT 0xc04103c0UL
#define STOCK_ONLINE_BITS 0xc05c9c70UL
#define STOCK_CPU_MAP 0xc05ce7acUL
#define STOCK_CKGEN 0xf000d000UL
#define STOCK_PDWNC 0xf0028000UL
#define STOCK_READER0 0xc029496cUL
#define STOCK_READER1 0xc0294978UL
#define CPU_HWID_MASK 0x00ffffffUL
#define CPSR_PROFILE_MASK (MODE_MASK | PSR_T_BIT | PSR_E_BIT)

static const struct {
    enum owner_star_external_bank bank;
    uint32_t offset;
} reads[OWNER_STAR_EXTERNAL_WORDS] = {
    { OWNER_STAR_EXTERNAL_PDWNC, 0x90u },
    { OWNER_STAR_EXTERNAL_PDWNC, 0x94u },
    { OWNER_STAR_EXTERNAL_CKGEN, 0x164u },
    { OWNER_STAR_EXTERNAL_CKGEN, 0x1c0u }
};

static void layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(THREAD_SIZE != 8192);
    BUILD_BUG_ON(offsetof(struct thread_info, preempt_count) != 4);
    BUILD_BUG_ON(offsetof(struct thread_info, task) != 12);
    BUILD_BUG_ON(offsetof(struct thread_info, cpu) != 20);
    BUILD_BUG_ON(offsetof(struct task_struct, state) != 0);
    BUILD_BUG_ON(offsetof(struct task_struct, rcu_read_lock_nesting) != 0x264);
    BUILD_BUG_ON(offsetof(struct mutex, owner) != 16);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct platform_device, dev) != 0x10);
}

static unsigned long native_cpsr(void)
{
    unsigned long value;
    asm volatile("mrs %0, cpsr" : "=r" (value) : : "memory");
    return value;
}

static unsigned long native_hwid(void)
{
    unsigned long value;
    asm volatile("mrc p15, 0, %0, c0, c0, 5" : "=r" (value) : : "memory");
    return value & CPU_HWID_MASK;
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

static int error(struct owner_star_external_io_linux *s, int rc)
{
    if (!s->backend_error) s->backend_error = rc;
    return s->backend_error;
}

static int binding_matches(const struct owner_star_external_io_linux *s,
                           unsigned int terminal)
{
    const struct owner_star_binding *b = s->binding;
    const struct owner_star_profile *p = &s->profile;
    return b->phase == (terminal ? OWNER_STAR_BINDING_TERMINAL : OWNER_STAR_BINDING_HELD) &&
        b->stage == OWNER_STAR_BINDING_COMPLETE && !b->result && !b->cleanup_error &&
        b->owner == s->task && b->device == s->device && b->pdev == s->pdev &&
        b->netdev == s->netdev && s->device && s->pdev && s->netdev &&
        s->device == &s->pdev->dev && b->device_locked == 1 &&
        b->rtnl_locked == 1 && b->netdev_held == 1 &&
        b->profile.platform_driver == p->platform_driver &&
        b->profile.netdev_ops == p->netdev_ops && b->profile.saved_pdev == p->saved_pdev &&
        b->profile.raw_rtnl_unlock == p->raw_rtnl_unlock &&
        b->profile.pm_mutex == STOCK_PM && b->profile.rtnl_mutex == STOCK_RTNL &&
        p->pm_mutex == STOCK_PM && p->rtnl_mutex == STOCK_RTNL;
}

static int mapping_matches(const struct owner_star_external_io_linux *s)
{
    const struct owner_star_control_mapping *m = &s->mapping;
    const struct owner_star_control_window_observation *ck = &m->control[OWNER_STAR_CONTROL_CKGEN];
    const struct owner_star_control_window_observation *pd = &m->control[OWNER_STAR_CONTROL_PDWNC];
    return s->ckgen == STOCK_CKGEN && s->pdwnc == STOCK_PDWNC &&
        m->star.mapped_virtual == 0xf0000000UL && m->star.mapped_physical == 0xf0000000UL &&
        m->star.mapped_bytes == 0x200000UL && m->star.mapped_flags == 0x40000001UL &&
        m->star.window[OWNER_STAR_MAP_IPLL].registers == s->ckgen &&
        m->star.window[OWNER_STAR_MAP_PDWNC].registers == s->pdwnc &&
        ck->node && pd->node && ck->registers == s->ckgen && pd->registers == s->pdwnc &&
        ck->resource_start == STOCK_CKGEN && pd->resource_start == STOCK_PDWNC &&
        ck->resource_bytes == 0x1000 && pd->resource_bytes == 0x1000 &&
        (ck->resource_flags & IORESOURCE_TYPE_BITS) == IORESOURCE_MEM &&
        (pd->resource_flags & IORESOURCE_TYPE_BITS) == IORESOURCE_MEM;
}

static int witness(struct owner_star_external_io_linux *s,
                   unsigned int terminal, unsigned int mapped)
{
    struct thread_info *ti;
    unsigned long cpsr;
    if (s->backend_error) return s->backend_error;
    if (s->phase != (terminal ? OWNER_STAR_EXTERNAL_IO_TERMINAL : OWNER_STAR_EXTERNAL_IO_PREPARING))
        return error(s, OWNER_STAR_EXTERNAL_IO_CONTEXT);
    ti = current_thread_info();
    cpsr = native_cpsr();
    if ((cpsr & CPSR_PROFILE_MASK) != SVC_MODE || ti != s->thread ||
        ACCESS_ONCE(ti->task) != s->task || ACCESS_ONCE(ti->cpu) != 0 ||
        native_hwid() != s->cpu0_hwid || ACCESS_ONCE(*s->online_bits) != 1 ||
        ACCESS_ONCE(s->task->state) != TASK_RUNNING ||
        ACCESS_ONCE(s->task->rcu_read_lock_nesting) != 0)
        return error(s, OWNER_STAR_EXTERNAL_IO_CONTEXT);
    if (terminal) {
        if ((cpsr & (PSR_I_BIT | PSR_F_BIT)) != (PSR_I_BIT | PSR_F_BIT) ||
            ACCESS_ONCE(ti->preempt_count) != 1)
            return error(s, OWNER_STAR_EXTERNAL_IO_CONTEXT);
    } else if ((cpsr & PSR_I_BIT) || ACCESS_ONCE(ti->preempt_count) != 0) {
        return error(s, OWNER_STAR_EXTERNAL_IO_CONTEXT);
    }
    if (!binding_matches(s, terminal) || ACCESS_ONCE(s->pm->owner) != s->task ||
        ACCESS_ONCE(s->rtnl->owner) != s->task ||
        ACCESS_ONCE(s->device->mutex.owner) != s->task)
        return error(s, OWNER_STAR_EXTERNAL_IO_OWNERSHIP);
    if (s->clock->reader != s->reader || s->clock->rate_hz != s->rate_hz ||
        s->clock->result != OWNER_TERMINAL_CLOCK_OK ||
        (s->clock->phase != OWNER_TERMINAL_CLOCK_READY &&
         s->clock->phase != OWNER_TERMINAL_CLOCK_ACTIVE) ||
        (!terminal && (s->clock->phase != OWNER_TERMINAL_CLOCK_READY || s->clock->sample_valid)))
        return error(s, OWNER_STAR_EXTERNAL_IO_CLOCK);
    if (mapped && !mapping_matches(s)) return error(s, OWNER_STAR_EXTERNAL_IO_MAPPING);
    return 0;
}

int owner_star_external_io_prepare_stock(struct owner_star_external_io_linux *s,
    struct owner_star_binding *b, struct owner_terminal_clock *clock)
{
    unsigned long pm, slot, map;
    int rc;
    layout();
    if (!span(s, sizeof(*s)) || !span(b, sizeof(*b)) || !span(clock, sizeof(*clock)) ||
        overlaps(s, sizeof(*s), b, sizeof(*b)) ||
        overlaps(s, sizeof(*s), clock, sizeof(*clock)) ||
        overlaps(b, sizeof(*b), clock, sizeof(*clock))) return OWNER_STAR_EXTERNAL_IO_INVALID;
    if (s->phase != OWNER_STAR_EXTERNAL_IO_FRESH) return OWNER_STAR_EXTERNAL_IO_SPENT;
    s->phase = OWNER_STAR_EXTERNAL_IO_PREPARING;
    s->binding = b; s->clock = clock;
    s->device = b->device; s->pdev = b->pdev; s->netdev = b->netdev;
    s->profile = b->profile;
    s->reader = clock->reader; s->rate_hz = clock->rate_hz;
    s->thread = current_thread_info(); s->task = ACCESS_ONCE(s->thread->task);
    if ((unsigned long)kallsyms_lookup_name != 0xc007e1ccUL) {
        rc = OWNER_STAR_EXTERNAL_IO_STOCK_PROFILE; goto failed;
    }
    if (!binding_matches(s, 0)) { rc = OWNER_STAR_EXTERNAL_IO_OWNERSHIP; goto failed; }
    if (clock->phase != OWNER_TERMINAL_CLOCK_READY || clock->sample_valid ||
        !s->rate_hz || ((unsigned long)s->reader != STOCK_READER0 &&
                       (unsigned long)s->reader != STOCK_READER1)) {
        rc = OWNER_STAR_EXTERNAL_IO_CLOCK; goto failed;
    }
    pm = kallsyms_lookup_name("pm_mutex");
    slot = kallsyms_lookup_name("cpu_online_mask");
    map = kallsyms_lookup_name("__cpu_logical_map");
    if (pm != STOCK_PM || slot != STOCK_ONLINE_SLOT || map != STOCK_CPU_MAP) {
        rc = OWNER_STAR_EXTERNAL_IO_STOCK_PROFILE; goto failed;
    }
    s->pm = (struct mutex *)pm; s->rtnl = (struct mutex *)STOCK_RTNL;
    s->online_bits = *(const unsigned long *const volatile *)slot;
    s->cpu0_hwid = ACCESS_ONCE(*(unsigned long *)map);
    if ((unsigned long)s->online_bits != STOCK_ONLINE_BITS || (s->cpu0_hwid & ~CPU_HWID_MASK)) {
        rc = OWNER_STAR_EXTERNAL_IO_STOCK_PROFILE; goto failed;
    }
    rc = witness(s, 0, 0);
    if (rc) goto failed;
    s->mapping_error = owner_star_control_mapping_check_stock(b, &s->mapping);
    if (s->mapping_error) { rc = OWNER_STAR_EXTERNAL_IO_MAPPING; goto failed; }
    s->ckgen = s->mapping.control[OWNER_STAR_CONTROL_CKGEN].registers;
    s->pdwnc = s->mapping.control[OWNER_STAR_CONTROL_PDWNC].registers;
    rc = witness(s, 0, 1);
    if (rc) goto failed;
    s->phase = OWNER_STAR_EXTERNAL_IO_PREPARED;
    return 0;
failed:
    error(s, rc); s->phase = OWNER_STAR_EXTERNAL_IO_FAILED;
    return rc;
}

static int read_register(void *context, enum owner_star_external_bank bank,
                         uint32_t offset, uint32_t *out)
{
    struct owner_star_external_io_linux *s = context;
    unsigned int index = s->mmio_read_attempts;
    unsigned long base;
    uint32_t value;
    int rc;
    if (!out || index >= OWNER_STAR_EXTERNAL_WORDS ||
        bank != reads[index].bank || offset != reads[index].offset)
        return error(s, OWNER_STAR_EXTERNAL_IO_INVALID);
    rc = witness(s, 1, 1); if (rc) return rc;
    base = bank == OWNER_STAR_EXTERNAL_PDWNC ? s->pdwnc : s->ckgen;
    ++s->mmio_read_attempts;
    value = readl((void __iomem *)(base + offset));
    s->raw[index] = value; s->raw_valid_mask |= 1u << index;
    rc = witness(s, 1, 1); if (rc) return rc;
    *out = value;
    return 0;
}

static int counter(void *context, uint64_t *out)
{
    struct owner_star_external_io_linux *s = context;
    uint64_t value;
    int rc, clock_rc;
    if (!out) return error(s, OWNER_STAR_EXTERNAL_IO_INVALID);
    rc = witness(s, 1, 1); if (rc) return rc;
    ++s->counter_attempts;
    clock_rc = owner_terminal_clock_now_ns(s->clock, &value);
    rc = witness(s, 1, 1); if (rc) return rc;
    if (clock_rc) return error(s, OWNER_STAR_EXTERNAL_IO_CLOCK);
    *out = value;
    return 0;
}

int owner_star_external_io_observe_terminal_once(
    struct owner_star_external_io_linux *s, uint64_t absolute_deadline_ns,
    struct owner_star_external_io_report *report)
{
    struct owner_star_external_io_report r = { 0 };
    struct owner_star_external_ops ops = { s, read_register, counter };
    unsigned int i;
    int rc;
    if (!span(s, sizeof(*s)) || !span(report, sizeof(*report)) || !absolute_deadline_ns ||
        overlaps(s, sizeof(*s), report, sizeof(*report))) return OWNER_STAR_EXTERNAL_IO_INVALID;
    if (s->phase != OWNER_STAR_EXTERNAL_IO_PREPARED) return OWNER_STAR_EXTERNAL_IO_SPENT;
    if (overlaps(s->binding, sizeof(*s->binding), report, sizeof(*report)) ||
        overlaps(s->clock, sizeof(*s->clock), report, sizeof(*report)))
        return OWNER_STAR_EXTERNAL_IO_INVALID;
    s->phase = OWNER_STAR_EXTERNAL_IO_TERMINAL;
    r.observer_result = OWNER_STAR_EXTERNAL_INVALID;
    r.observation.result = OWNER_STAR_EXTERNAL_INVALID;
    rc = witness(s, 1, 1);
    if (!rc) {
        r.core_ran = 1;
        r.observer_result = owner_star_external_observe_once(&s->request, &ops,
            absolute_deadline_ns, &r.observation);
        if (r.observer_result < 0) rc = OWNER_STAR_EXTERNAL_IO_OBSERVER_FAILED;
        else {
            rc = witness(s, 1, 1);
            if (!rc) rc = r.observer_result;
        }
    }
    s->phase = rc < 0 ? OWNER_STAR_EXTERNAL_IO_FAILED : OWNER_STAR_EXTERNAL_IO_COMPLETE;
    r.result = rc; r.backend_error = s->backend_error; r.clock_result = s->clock->result;
    r.mmio_read_attempts = s->mmio_read_attempts; r.counter_attempts = s->counter_attempts;
    r.raw_valid_mask = s->raw_valid_mask;
    for (i = 0; i < OWNER_STAR_EXTERNAL_WORDS; ++i) r.raw[i] = s->raw[i];
    *report = r;
    return rc;
}
