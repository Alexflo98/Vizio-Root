/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/kallsyms.h>
#include <linux/device.h>
#include <linux/usb.h>
#include <linux/usb/hcd.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/preempt.h>
#include <linux/preempt_mask.h>
#include <linux/io.h>
#include <asm/thread_info.h>
#include <asm/ptrace.h>
#include "xhci_io_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || !defined(CONFIG_CPU_V7) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_PREEMPT) || !defined(CONFIG_PREEMPT_COUNT) || \
    !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || !defined(CONFIG_ARM_DMA_MEM_BUFFERABLE) || \
    !defined(CONFIG_ARM_ARCH_TIMER) || !defined(CONFIG_USB_XHCI_MTK_UPS) || \
    defined(CONFIG_USB_XHCI_MTK_UPS_MODULE) || defined(CONFIG_PM_RUNTIME) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || defined(CONFIG_OUTER_CACHE_SYNC) || \
    defined(CONFIG_ARCH_HAS_BARRIERS) || CONFIG_PHYS_OFFSET != 0 || CONFIG_NR_CPUS != 4
#error "xHCI IO requires the reviewed stock ARM32/PM/ordering profile"
#endif

#define STOCK_PM 0xc05d29a8UL
#define STOCK_ONLINE_SLOT 0xc04103c0UL
#define STOCK_ONLINE_BITS 0xc05c9c70UL
#define STOCK_CPU_MAP 0xc05ce7acUL
#define STOCK_REGISTERS 0xf00d4000UL
#define STOCK_REGISTER_BYTES 0x1000UL
#define STOCK_READER0 0xc029496cUL
#define STOCK_READER1 0xc0294978UL
#define CPU_HWID_MASK 0x00ffffffUL
#define CPSR_PROFILE_MASK (MODE_MASK | PSR_T_BIT | PSR_E_BIT)

static void layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(THREAD_SIZE != 8192);
    BUILD_BUG_ON(offsetof(struct thread_info, preempt_count) != 4);
    BUILD_BUG_ON(offsetof(struct thread_info, task) != 12);
    BUILD_BUG_ON(offsetof(struct thread_info, cpu) != 20);
    BUILD_BUG_ON(offsetof(struct mutex, owner) != 16);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct device, power) != 0x5c);
    BUILD_BUG_ON(sizeof(struct dev_pm_info) != 0x38);
    BUILD_BUG_ON(offsetof(struct usb_hcd, flags) != 0xcc);
    BUILD_BUG_ON(offsetof(struct usb_hcd, state) != 0x154);
    BUILD_BUG_ON(offsetof(struct usb_hcd, hcd_priv) != 0x158);
    BUILD_BUG_ON(HCD_FLAG_HW_ACCESSIBLE != 0 || HCD_FLAG_DEAD != 6);
    BUILD_BUG_ON(HC_STATE_RUNNING != 1);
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
    /* Volatile, unlike a cached logical/thread CPU observation. */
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

static int error(struct owner_xhci_io_linux *s, int result)
{
    if (!s->backend_error) s->backend_error = result;
    return result;
}

static int binding_matches(const struct owner_xhci_io_linux *s, unsigned int terminal)
{
    const struct owner_xhci_binding *b = s->binding;
    if (b->phase != (terminal ? OWNER_XHCI_BINDING_TERMINAL : OWNER_XHCI_BINDING_HELD) ||
        b->result != OWNER_XHCI_BINDING_OK || b->device_locked != 1 ||
        b->device != s->device || b->primary != s->primary || b->shared != s->shared ||
        !b->device || !b->primary || !b->shared || b->primary == b->shared ||
        b->xhci != (unsigned long)b->primary + 0x158UL ||
        b->registers != s->registers || b->operational != s->operational ||
        b->profile.platform_driver != 0xc05ded28UL ||
        b->profile.hc_driver != 0xc05cb128UL || b->profile.hcd_private_bytes != 0xac4 ||
        b->resource_start != STOCK_REGISTERS || b->resource_bytes != STOCK_REGISTER_BYTES ||
        b->mapping.registers != STOCK_REGISTERS ||
        b->mapping.resource_start != STOCK_REGISTERS ||
        b->mapping.resource_bytes != STOCK_REGISTER_BYTES ||
        b->mapping.mapped_virtual != 0xf0000000UL ||
        b->mapping.mapped_physical != 0xf0000000UL ||
        b->mapping.mapped_bytes != 0x200000UL || b->mapping.mapped_flags != 0x40000001UL)
        return 0;
    return 1;
}

static int accessible(const struct owner_xhci_io_linux *s)
{
    const unsigned char *power = (const unsigned char *)&s->device->power;
    unsigned char first, second;
    unsigned long flags;
    /* Archived DWARF and suspend/resume instructions bind these two packed
     * bytes. ACCESS_ONCE cannot take an address of a C bitfield. */
    first = ACCESS_ONCE(power[4]);
    second = ACCESS_ONCE(power[5]);
    if ((first & 0x0c) || (second & 1)) return 0;
    flags = ACCESS_ONCE(s->primary->flags);
    if (!(flags & 1) || (flags & (1UL << 6)) ||
        ACCESS_ONCE(s->primary->state) != HC_STATE_RUNNING) return 0;
    flags = ACCESS_ONCE(s->shared->flags);
    if (!(flags & 1) || (flags & (1UL << 6)) ||
        ACCESS_ONCE(s->shared->state) != HC_STATE_RUNNING) return 0;
    return 1;
}

static int witness(struct owner_xhci_io_linux *s, unsigned int terminal)
{
    struct thread_info *ti;
    unsigned long cpsr;
    if (s->backend_error) return s->backend_error;
    if (s->phase != (terminal ? OWNER_XHCI_IO_TERMINAL : OWNER_XHCI_IO_PREPARING))
        return error(s, OWNER_XHCI_IO_CONTEXT);
    ti = current_thread_info();
    cpsr = native_cpsr();
    if ((cpsr & CPSR_PROFILE_MASK) != SVC_MODE || ti != s->thread ||
        ACCESS_ONCE(ti->task) != s->task || ACCESS_ONCE(ti->cpu) != 0 ||
        native_hwid() != s->cpu0_hwid)
        return error(s, OWNER_XHCI_IO_CONTEXT);
    if (terminal) {
        if ((cpsr & (PSR_I_BIT | PSR_F_BIT)) != (PSR_I_BIT | PSR_F_BIT) ||
            ACCESS_ONCE(ti->preempt_count) != 1 || ACCESS_ONCE(*s->online_bits) != 1)
            return error(s, OWNER_XHCI_IO_CONTEXT);
    } else if ((cpsr & PSR_I_BIT) || ACCESS_ONCE(ti->preempt_count) != 0) {
        return error(s, OWNER_XHCI_IO_CONTEXT);
    }
    if (!binding_matches(s, terminal) || ACCESS_ONCE(s->pm->owner) != s->task ||
        ACCESS_ONCE(s->device->mutex.owner) != s->task)
        return error(s, OWNER_XHCI_IO_OWNERSHIP);
    if (s->clock->reader != s->reader || s->clock->rate_hz != s->rate_hz ||
        (s->clock->phase != OWNER_TERMINAL_CLOCK_READY &&
         s->clock->phase != OWNER_TERMINAL_CLOCK_ACTIVE))
        return error(s, OWNER_XHCI_IO_CLOCK);
    if (!accessible(s)) return error(s, OWNER_XHCI_IO_ACCESS);
    return 0;
}

int owner_xhci_io_prepare_stock(struct owner_xhci_io_linux *s,
    struct owner_xhci_binding *b, struct owner_terminal_clock *clock)
{
    unsigned long pm, slot, map;
    int rc;
    layout();
    if (!span(s, sizeof(*s)) || !span(b, sizeof(*b)) || !span(clock, sizeof(*clock)) ||
        overlaps(s, sizeof(*s), b, sizeof(*b)) ||
        overlaps(s, sizeof(*s), clock, sizeof(*clock)) ||
        overlaps(b, sizeof(*b), clock, sizeof(*clock))) return OWNER_XHCI_IO_INVALID;
    if (s->phase != OWNER_XHCI_IO_FRESH) return OWNER_XHCI_IO_SPENT;
    s->phase = OWNER_XHCI_IO_PREPARING;
    s->binding = b; s->clock = clock;
    s->device = b->device; s->primary = b->primary; s->shared = b->shared;
    s->registers = b->registers; s->operational = b->operational;
    s->reader = clock->reader; s->rate_hz = clock->rate_hz;
    s->thread = current_thread_info(); s->task = ACCESS_ONCE(s->thread->task);
    if ((unsigned long)kallsyms_lookup_name != 0xc007e1ccUL) {
        rc = OWNER_XHCI_IO_STOCK_PROFILE; goto failed;
    }
    if (!binding_matches(s, 0) || s->registers != STOCK_REGISTERS ||
        (s->operational & 3) || s->operational < s->registers + 0x1c ||
        s->operational > s->registers + 0xfc) {
        rc = OWNER_XHCI_IO_OWNERSHIP; goto failed;
    }
    if (clock->phase != OWNER_TERMINAL_CLOCK_READY || clock->sample_valid ||
        !s->rate_hz || ((unsigned long)s->reader != STOCK_READER0 &&
                       (unsigned long)s->reader != STOCK_READER1)) {
        rc = OWNER_XHCI_IO_CLOCK; goto failed;
    }
    pm = kallsyms_lookup_name("pm_mutex");
    slot = kallsyms_lookup_name("cpu_online_mask");
    map = kallsyms_lookup_name("__cpu_logical_map");
    if (pm != STOCK_PM || slot != STOCK_ONLINE_SLOT || map != STOCK_CPU_MAP) {
        rc = OWNER_XHCI_IO_STOCK_PROFILE; goto failed;
    }
    s->pm = (struct mutex *)pm;
    s->online_bits = *(const unsigned long *const volatile *)slot;
    s->cpu0_hwid = ACCESS_ONCE(*(unsigned long *)map);
    if ((unsigned long)s->online_bits != STOCK_ONLINE_BITS ||
        (s->cpu0_hwid & ~CPU_HWID_MASK)) {
        rc = OWNER_XHCI_IO_STOCK_PROFILE; goto failed;
    }
    rc = witness(s, 0);
    if (rc) goto failed;
    s->phase = OWNER_XHCI_IO_PREPARED;
    return 0;
failed:
    error(s, rc); s->phase = OWNER_XHCI_IO_FAILED;
    return rc;
}

static int read_register(void *context, uint32_t offset, uint32_t *out)
{
    struct owner_xhci_io_linux *s = context;
    uint32_t value;
    int rc;
    if (!out || (offset != OWNER_XHCI_COMMAND && offset != OWNER_XHCI_STATUS))
        return error(s, OWNER_XHCI_IO_INVALID);
    rc = witness(s, 1); if (rc) return rc;
    ++s->mmio_read_attempts;
    value = readl((void __iomem *)(s->operational + offset));
    s->last_read_offset = offset; s->last_read_value = value; s->last_read_valid = 1;
    rc = witness(s, 1); if (rc) return rc;
    *out = value;
    return 0;
}

static int write_register(void *context, uint32_t offset, uint32_t value)
{
    struct owner_xhci_io_linux *s = context;
    int rc;
    if (offset != OWNER_XHCI_COMMAND || s->mmio_write_attempts ||
        (value & (OWNER_XHCI_RUN | OWNER_XHCI_IRQ_ENABLES | OWNER_XHCI_COMMAND_TRANSITION)))
        return error(s, OWNER_XHCI_IO_INVALID);
    rc = witness(s, 1); if (rc) return rc;
    ++s->mmio_write_attempts;
    writel(value, (void __iomem *)s->operational);
    rc = witness(s, 1); if (rc) return rc;
    return 0;
}

static int counter(void *context, uint64_t *out)
{
    struct owner_xhci_io_linux *s = context;
    uint64_t value;
    int rc;
    if (!out) return error(s, OWNER_XHCI_IO_INVALID);
    rc = witness(s, 1); if (rc) return rc;
    ++s->counter_attempts;
    rc = owner_terminal_clock_now_ns(s->clock, &value);
    if (rc) return error(s, OWNER_XHCI_IO_CLOCK);
    rc = witness(s, 1); if (rc) return rc;
    *out = value;
    return 0;
}

int owner_xhci_io_halt_terminal_once(struct owner_xhci_io_linux *s,
    unsigned int max_polls, uint64_t shared_deadline_ns,
    struct owner_xhci_io_report *report)
{
    struct owner_xhci_io_report r = { 0 };
    struct owner_xhci_halt_io io = { s, read_register, write_register, counter };
    int rc;
    if (!span(s, sizeof(*s)) || !span(report, sizeof(*report)) ||
        !max_polls || max_polls > OWNER_XHCI_MAX_POLLS || !shared_deadline_ns ||
        overlaps(s, sizeof(*s), report, sizeof(*report))) return OWNER_XHCI_IO_INVALID;
    if (s->phase != OWNER_XHCI_IO_PREPARED) return OWNER_XHCI_IO_SPENT;
    if (overlaps(s->binding, sizeof(*s->binding), report, sizeof(*report)) ||
        overlaps(s->clock, sizeof(*s->clock), report, sizeof(*report))) return OWNER_XHCI_IO_INVALID;
    s->phase = OWNER_XHCI_IO_TERMINAL;
    r.halt_result = OWNER_XHCI_HALT_INVALID; r.halt.result = OWNER_XHCI_HALT_INVALID;
    rc = witness(s, 1);
    if (!rc) {
        r.core_ran = 1;
        r.halt_result = owner_xhci_halt_once(&s->request, &io,
            max_polls, shared_deadline_ns, &r.halt);
        rc = r.halt_result ? OWNER_XHCI_IO_HALT_FAILED : witness(s, 1);
    }
    s->phase = rc ? OWNER_XHCI_IO_FAILED : OWNER_XHCI_IO_COMPLETE;
    r.result = rc; r.backend_error = s->backend_error; r.clock_result = s->clock->result;
    r.mmio_read_attempts = s->mmio_read_attempts;
    r.mmio_write_attempts = s->mmio_write_attempts; r.counter_attempts = s->counter_attempts;
    r.last_read_valid = s->last_read_valid;
    r.last_read_offset = s->last_read_offset; r.last_read_value = s->last_read_value;
    *report = r;
    return rc;
}
