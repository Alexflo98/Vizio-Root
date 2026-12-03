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
#include "musb_io_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || !defined(CONFIG_CPU_V7) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_PREEMPT) || !defined(CONFIG_PREEMPT_COUNT) || \
    !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || !defined(CONFIG_ARM_DMA_MEM_BUFFERABLE) || \
    !defined(CONFIG_ARM_ARCH_TIMER) || !defined(CONFIG_USB_MTK53xx_HCD_MODULE) || \
    defined(CONFIG_PM_RUNTIME) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || defined(CONFIG_THUMB2_KERNEL) || \
    defined(CONFIG_OUTER_CACHE_SYNC) || defined(CONFIG_ARCH_HAS_BARRIERS) || \
    CONFIG_PHYS_OFFSET != 0 || CONFIG_NR_CPUS != 4
#error "MUSB IO requires the reviewed stock ARM32/PM/ordering profile"
#endif

#define STOCK_PM 0xc05d29a8UL
#define STOCK_ONLINE_SLOT 0xc04103c0UL
#define STOCK_ONLINE_BITS 0xc05c9c70UL
#define STOCK_CPU_MAP 0xc05ce7acUL
#define STOCK_MAC 0xf0050000UL
#define STOCK_MAC_BYTES 0x4000UL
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
    BUILD_BUG_ON(sizeof(struct device) != 0x108);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct device, driver) != 0x50);
    BUILD_BUG_ON(offsetof(struct device, driver_data) != 0x58);
    BUILD_BUG_ON(offsetof(struct device, power) != 0x5c);
    BUILD_BUG_ON(sizeof(struct dev_pm_info) != 0x38);
    BUILD_BUG_ON(sizeof(struct usb_hcd) != 0x158);
    BUILD_BUG_ON(offsetof(struct usb_hcd, self) + offsetof(struct usb_bus, controller) != 0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, driver) != 0xc0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, flags) != 0xcc);
    BUILD_BUG_ON(offsetof(struct usb_hcd, state) != 0x154);
    BUILD_BUG_ON(offsetof(struct usb_hcd, hcd_priv) != 0x158);
    BUILD_BUG_ON(HCD_FLAG_HW_ACCESSIBLE != 0 || HCD_FLAG_DEAD != 6);
    BUILD_BUG_ON(HC_STATE_RUNNING != 1);
    BUILD_BUG_ON(OWNER_USB_SNAPSHOT_BYTES != 0x700);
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

static int resource_overlap(const void *p, unsigned long bytes,
    const struct owner_usb_binding_linux *b)
{
    const struct owner_usb_binding_device *d = &b->binding.devices[1];
    return (d->device && overlaps(p, bytes, d->device, sizeof(struct device))) ||
        (d->hcd && overlaps(p, bytes, d->hcd, 0x158UL + OWNER_USB_SNAPSHOT_BYTES)) ||
        (b->profile.core_start && b->profile.core_bytes &&
         overlaps(p, bytes, (void *)b->profile.core_start, b->profile.core_bytes));
}

static int error(struct owner_musb_io_linux *s, int rc)
{
    if (!s->backend_error) s->backend_error = rc;
    return s->backend_error;
}

static uint32_t private_word(const struct owner_musb_io_linux *s, unsigned int offset)
{
    return ACCESS_ONCE(*(uint32_t *)(s->private_address + offset));
}

static unsigned int private_byte(const struct owner_musb_io_linux *s, unsigned int offset)
{
    return ACCESS_ONCE(*(uint8_t *)(s->private_address + offset));
}

static int binding_matches(const struct owner_musb_io_linux *s, unsigned int terminal)
{
    const struct owner_usb_binding_linux *b = s->binding;
    const struct owner_usb_binding *c = &b->binding;
    const struct owner_usb_binding_device *d = &c->devices[1];
    const struct owner_usb_binding_observation *o = &d->observed;
    if (c->phase != (terminal ? OWNER_USB_BINDING_TERMINAL : OWNER_USB_BINDING_HELD) ||
        c->result != OWNER_USB_BINDING_OK || c->expected_mask != 2 ||
        !c->module || c->module != s->module || b->profile.module != s->module ||
        c->ops.context != b || c->mapping != &b->static_handle ||
        c->devices[0].device || c->devices[0].hcd || c->devices[0].locked ||
        d->locked != 1 || d->device != s->device || d->hcd != s->hcd ||
        !d->device || !d->hcd || o->id != 1 ||
        (unsigned long)o->controller != s->private_address ||
        (unsigned long)o->stock_regs != s->registers ||
        o->ordinary_channels != s->ordinary_channels || o->qmu_supported != s->qmu_supported ||
        o->tx_endpoints != 9 || o->rx_endpoints != 9 ||
        s->qmu_supported > 1 || s->ordinary_channels != (s->qmu_supported ? 7 : 8) ||
        b->profile.hc_driver != s->hc_driver || b->profile.platform_driver != s->platform_driver ||
        b->profile.controllers != s->controllers ||
        c->resource.start != STOCK_MAC || c->resource.bytes != STOCK_MAC_BYTES ||
        b->static_handle.base != STOCK_MAC || b->static_handle.physical != STOCK_MAC ||
        b->static_handle.bytes != STOCK_MAC_BYTES ||
        b->static_mapping.module != s->module || b->static_mapping.mac_virtual != STOCK_MAC ||
        b->static_mapping.expected_physical != STOCK_MAC ||
        b->static_mapping.aperture_bytes != STOCK_MAC_BYTES ||
        b->static_mapping.mapped_virtual != 0xf0000000UL ||
        b->static_mapping.mapped_physical != 0xf0000000UL ||
        b->static_mapping.mapped_bytes != 0x200000UL ||
        b->static_mapping.mapped_flags != 0x40000001UL)
        return 0;
    return 1;
}

static int accessible(const struct owner_musb_io_linux *s)
{
    const unsigned char *power = (const unsigned char *)&s->device->power;
    unsigned long flags = ACCESS_ONCE(s->hcd->flags);
    if ((ACCESS_ONCE(power[4]) & 0x0c) || (ACCESS_ONCE(power[5]) & 1) ||
        !(flags & 1) || (flags & (1UL << 6)) ||
        ACCESS_ONCE(s->hcd->state) != HC_STATE_RUNNING ||
        (private_word(s, 0x66c) & 0x10)) return 0;
    /* No arbitrary pointer following: generic objects are the retained binding;
     * private scalars are within its exact 0x700-byte allocation. */
    if ((unsigned long)ACCESS_ONCE(s->device->driver) != s->platform_driver ||
        ACCESS_ONCE(s->device->driver_data) != s->hcd ||
        ACCESS_ONCE(s->hcd->self.controller) != s->device ||
        (unsigned long)ACCESS_ONCE(s->hcd->driver) != s->hc_driver ||
        private_byte(s, 0) != 1 || private_word(s, 0x188) != s->private_address ||
        private_word(s, 0x190) != s->registers ||
        private_byte(s, 0x18c) != s->ordinary_channels ||
        private_byte(s, 0x672) != 9 || private_byte(s, 0x673) != 9 ||
        private_byte(s, 0x678) != s->qmu_supported ||
        private_word(s, 0x6f8) != (unsigned long)s->device) return 0;
    return 1;
}

static int witness(struct owner_musb_io_linux *s, unsigned int terminal)
{
    struct thread_info *ti;
    unsigned long cpsr;
    if (s->backend_error) return s->backend_error;
    if (s->phase != (terminal ? OWNER_MUSB_IO_TERMINAL : OWNER_MUSB_IO_PREPARING))
        return error(s, OWNER_MUSB_IO_CONTEXT);
    ti = current_thread_info(); cpsr = native_cpsr();
    if ((cpsr & CPSR_PROFILE_MASK) != SVC_MODE || ti != s->thread ||
        ACCESS_ONCE(ti->task) != s->task || ACCESS_ONCE(ti->cpu) != 0 ||
        native_hwid() != s->cpu0_hwid) return error(s, OWNER_MUSB_IO_CONTEXT);
    if (terminal) {
        if ((cpsr & (PSR_I_BIT | PSR_F_BIT)) != (PSR_I_BIT | PSR_F_BIT) ||
            ACCESS_ONCE(ti->preempt_count) != 1 || ACCESS_ONCE(*s->online_bits) != 1)
            return error(s, OWNER_MUSB_IO_CONTEXT);
    } else if ((cpsr & PSR_I_BIT) || ACCESS_ONCE(ti->preempt_count) != 0) {
        return error(s, OWNER_MUSB_IO_CONTEXT);
    }
    if (!binding_matches(s, terminal) || ACCESS_ONCE(s->pm->owner) != s->task ||
        ACCESS_ONCE(s->device->mutex.owner) != s->task)
        return error(s, OWNER_MUSB_IO_OWNERSHIP);
    if (s->clock->reader != s->reader || s->clock->rate_hz != s->rate_hz ||
        (s->clock->phase != OWNER_TERMINAL_CLOCK_READY &&
         s->clock->phase != OWNER_TERMINAL_CLOCK_ACTIVE))
        return error(s, OWNER_MUSB_IO_CLOCK);
    if (!accessible(s)) return error(s, OWNER_MUSB_IO_ACCESS);
    return 0;
}

int owner_musb_io_prepare_stock(struct owner_musb_io_linux *s,
    struct owner_usb_binding_linux *b, struct owner_terminal_clock *clock)
{
    const struct owner_usb_binding_device *d;
    unsigned long pm, slot, map;
    int rc;
    layout();
    if (!span(s, sizeof(*s)) || !span(b, sizeof(*b)) || !span(clock, sizeof(*clock)) ||
        ((unsigned long)s % __alignof__(*s)) || ((unsigned long)b % __alignof__(*b)) ||
        ((unsigned long)clock % __alignof__(*clock)) ||
        overlaps(s, sizeof(*s), b, sizeof(*b)) ||
        overlaps(s, sizeof(*s), clock, sizeof(*clock)) ||
        overlaps(b, sizeof(*b), clock, sizeof(*clock)) ||
        resource_overlap(s, sizeof(*s), b) || resource_overlap(clock, sizeof(*clock), b))
        return OWNER_MUSB_IO_INVALID;
    if (s->phase != OWNER_MUSB_IO_FRESH) return OWNER_MUSB_IO_SPENT;
    s->phase = OWNER_MUSB_IO_PREPARING;
    d = &b->binding.devices[1];
    s->binding = b; s->clock = clock; s->module = b->binding.module;
    s->device = d->device; s->hcd = d->hcd;
    s->private_address = (unsigned long)d->observed.controller;
    s->registers = (unsigned long)d->observed.stock_regs;
    s->ordinary_channels = d->observed.ordinary_channels;
    s->qmu_supported = d->observed.qmu_supported;
    s->hc_driver = b->profile.hc_driver; s->platform_driver = b->profile.platform_driver;
    s->controllers = b->profile.controllers;
    s->reader = clock->reader; s->rate_hz = clock->rate_hz;
    s->thread = current_thread_info(); s->task = ACCESS_ONCE(s->thread->task);
    if ((unsigned long)kallsyms_lookup_name != 0xc007e1ccUL) {
        rc = OWNER_MUSB_IO_STOCK_PROFILE; goto failed;
    }
    if (!binding_matches(s, 0) || s->registers != OWNER_USB_SNAPSHOT_REGISTERS ||
        !span(s->hcd, 0x158UL + OWNER_USB_SNAPSHOT_BYTES) ||
        ((unsigned long)s->hcd & (__alignof__(struct usb_hcd) - 1)) ||
        s->private_address != (unsigned long)s->hcd + 0x158UL ||
        !span(s->device, sizeof(*s->device)) || !s->hc_driver || !s->platform_driver) {
        rc = OWNER_MUSB_IO_OWNERSHIP; goto failed;
    }
    if (clock->phase != OWNER_TERMINAL_CLOCK_READY || clock->sample_valid ||
        !s->rate_hz || ((unsigned long)s->reader != STOCK_READER0 &&
                       (unsigned long)s->reader != STOCK_READER1)) {
        rc = OWNER_MUSB_IO_CLOCK; goto failed;
    }
    pm = kallsyms_lookup_name("pm_mutex");
    slot = kallsyms_lookup_name("cpu_online_mask");
    map = kallsyms_lookup_name("__cpu_logical_map");
    if (pm != STOCK_PM || slot != STOCK_ONLINE_SLOT || map != STOCK_CPU_MAP) {
        rc = OWNER_MUSB_IO_STOCK_PROFILE; goto failed;
    }
    s->pm = (struct mutex *)pm;
    s->online_bits = *(const unsigned long *const volatile *)slot;
    s->cpu0_hwid = ACCESS_ONCE(*(unsigned long *)map);
    if ((unsigned long)s->online_bits != STOCK_ONLINE_BITS ||
        (s->cpu0_hwid & ~CPU_HWID_MASK)) { rc = OWNER_MUSB_IO_STOCK_PROFILE; goto failed; }
    rc = witness(s, 0);
    if (rc) goto failed;
    s->phase = OWNER_MUSB_IO_PREPARED;
    return 0;
failed:
    error(s, rc); s->phase = OWNER_MUSB_IO_FAILED;
    return rc;
}

static int sample(void *context, uint64_t *out)
{
    struct owner_musb_io_linux *s = context;
    struct owner_musb_io_report *r = &s->observed;
    uint64_t value;
    int rc;
    if (!out) return error(s, OWNER_MUSB_IO_INVALID);
    rc = witness(s, 1); if (rc) return rc;
    ++r->counter_attempts;
    rc = owner_terminal_clock_now_ns(s->clock, &value);
    if (rc) return error(s, OWNER_MUSB_IO_CLOCK);
    if (r->time_valid && value < r->last_ns) return error(s, OWNER_MUSB_IO_CLOCK);
    if (!r->time_valid) r->first_ns = value;
    r->last_ns = value; r->time_valid = 1; r->elapsed_ns = value - r->first_ns;
    rc = witness(s, 1); if (rc) return rc;
    if (value >= r->shared_deadline_ns) r->deadline_reasons |= OWNER_MUSB_IO_DEADLINE_SHARED;
    if (r->elapsed_ns >= OWNER_USB_SEQUENCE_MAX_BUDGET_NS)
        r->deadline_reasons |= OWNER_MUSB_IO_DEADLINE_LOCAL;
    if (r->deadline_reasons) return error(s, OWNER_MUSB_IO_DEADLINE);
    *out = value;
    return 0;
}

static int control_index(uint32_t offset)
{
    if (offset < 0x204 || offset > 0x274 || ((offset - 0x204) & 15)) return -1;
    return (offset - 0x204) >> 4;
}

static int queue_index(uint32_t offset)
{
    if (offset == 0xa00) return 4;
    if (offset < 0x810 || offset > 0x840 || ((offset - 0x810) & 15)) return -1;
    return (offset - 0x810) >> 4;
}

static int selected_endpoint(const struct owner_musb_io_linux *s,
    uint32_t offset, unsigned int aligned, uint32_t *mask)
{
    const struct owner_usb_controller_decoded *d = &s->observed.decoded;
    unsigned int i;
    for (i = 0; i < d->operation_count; ++i) {
        const struct owner_usb_sequence_operation *o = &d->operations[i];
        uint32_t csr;
        if (o->kind != OWNER_USB_SEQUENCE_DMA_ABORT) continue;
        csr = (o->direction == OWNER_USB_SEQUENCE_TX ? 0x102u : 0x106u) + 16u * o->endpoint;
        if (offset == (aligned ? csr & ~3u : csr)) {
            *mask = o->direction == OWNER_USB_SEQUENCE_TX ? 0x9400u : 0xe800u;
            return 1;
        }
    }
    return 0;
}

static int read_allowed(const struct owner_musb_io_linux *s, unsigned int width, uint32_t offset)
{
    unsigned int executing = s->observed.stage == OWNER_MUSB_IO_EXECUTE;
    uint32_t mask;
    if (!executing && s->observed.stage != OWNER_MUSB_IO_REGISTER_CAPTURE) return 0;
    if (width == 1) return executing && offset == 0x200;
    if (width == 2) return (!executing && s->qmu_supported && offset == 0x220) ||
        (executing && selected_endpoint(s, offset, 0, &mask));
    if (width != 4) return 0;
    if (control_index(offset) >= 0) return 1;
    if (s->qmu_supported && (queue_index(offset) >= 0 || (!executing && offset == 0xb00))) return 1;
    return executing && (offset == 0x200 || selected_endpoint(s, offset, 1, &mask));
}

static int read_value(struct owner_musb_io_linux *s, unsigned int slot,
    unsigned int width, uint32_t offset, uint32_t *out)
{
    struct owner_musb_io_report *r = &s->observed;
    uint64_t now;
    uint32_t value;
    int rc;
    if (!out || slot != 1 || !read_allowed(s, width, offset))
        return error(s, OWNER_MUSB_IO_INVALID);
    rc = sample(s, &now); if (rc) return rc;
    ++r->mmio_read_attempts;
    if (width == 1) value = readb((void __iomem *)(s->registers + offset));
    else if (width == 2) value = readw((void __iomem *)(s->registers + offset));
    else value = readl((void __iomem *)(s->registers + offset));
    r->last_read_valid = 1; r->last_read_width = width;
    r->last_read_offset = offset; r->last_read_value = value;
    rc = sample(s, &now); if (rc) return rc;
    *out = value;
    return 0;
}

static int read8(void *context, unsigned int slot, uint32_t offset, uint8_t *out)
{
    uint32_t value;
    int rc;
    if (!out) return error(context, OWNER_MUSB_IO_INVALID);
    rc = read_value(context, slot, 1, offset, &value);
    if (!rc) *out = value;
    return rc;
}

static int read16(void *context, unsigned int slot, uint32_t offset, uint16_t *out)
{
    uint32_t value;
    int rc;
    if (!out) return error(context, OWNER_MUSB_IO_INVALID);
    rc = read_value(context, slot, 2, offset, &value);
    if (!rc) *out = value;
    return rc;
}

static int read32(void *context, unsigned int slot, uint32_t offset, uint32_t *out)
{
    return read_value(context, slot, 4, offset, out);
}

static int write32(void *context, unsigned int slot, uint32_t offset, uint32_t value)
{
    struct owner_musb_io_linux *s = context;
    struct owner_musb_io_report *r = &s->observed;
    uint64_t now;
    uint32_t mask, bit = value & 0xff;
    int index, allowed = 0, rc;
    if (slot != 1 || r->stage != OWNER_MUSB_IO_EXECUTE)
        return error(s, OWNER_MUSB_IO_INVALID);
    index = control_index(offset);
    if (index >= 0) allowed = (unsigned int)index < s->ordinary_channels && !value &&
        (r->decoded.used_bitmap & (1u << index));
    else if (offset == 0x200) allowed = bit && !(bit & (bit - 1)) &&
        (bit & r->decoded.used_bitmap) == bit;
    else if (s->qmu_supported && (index = queue_index(offset)) >= 0)
        allowed = value == OWNER_USB_QMU_STOP && r->decoded.queues[index].enabled;
    else if (selected_endpoint(s, offset, 1, &mask)) allowed = !((value >> 16) & mask);
    if (!allowed) return error(s, OWNER_MUSB_IO_INVALID);
    rc = sample(s, &now); if (rc) return rc;
    ++r->mmio_write_attempts;
    r->last_write_valid = 1; r->last_write_offset = offset; r->last_write_value = value;
    writel(value, (void __iomem *)(s->registers + offset));
    return sample(s, &now);
}

static int capture(struct owner_musb_io_linux *s)
{
    struct owner_musb_io_report *r = &s->observed;
    struct owner_usb_controller_snapshot *p = &r->snapshot;
    uint64_t now;
    uint32_t value;
    unsigned int at, end, i;
    int rc;
    p->private_address = s->private_address; p->device_address = (unsigned long)s->device;
    p->expected_profile = s->qmu_supported ? OWNER_USB_SEQUENCE_QMU7 : OWNER_USB_SEQUENCE_DMA8;
    r->stage = OWNER_MUSB_IO_PRIVATE_CAPTURE;
    /* Fixed 448 aligned loads in 64-byte chunks. No private pointer is followed;
     * byte stores avoid imposing C struct layout/alias rules on the snapshot. */
    for (at = 0; at < OWNER_USB_SNAPSHOT_BYTES;) {
        rc = sample(s, &now); if (rc) return rc;
        end = at + 64;
        for (; at < end; at += 4) {
            value = private_word(s, at);
            p->private_bytes[at] = value;
            p->private_bytes[at + 1] = value >> 8;
            p->private_bytes[at + 2] = value >> 16;
            p->private_bytes[at + 3] = value >> 24;
            r->private_bytes_copied = at + 4;
        }
        rc = sample(s, &now); if (rc) return rc;
    }
    p->private_valid = 1;
    r->stage = OWNER_MUSB_IO_REGISTER_CAPTURE;
    for (i = 0; i < OWNER_USB_SNAPSHOT_CHANNELS; ++i) {
        rc = read32(s, 1, 0x204 + 16 * i, &p->control[i]);
        if (rc) return rc;
        p->control_valid_mask |= 1u << i;
    }
    if (!s->qmu_supported) return 0;
    rc = read16(s, 1, 0x220, &p->qmu_config); if (rc) return rc;
    p->qmu_config_valid = 1;
    rc = read32(s, 1, 0xb00, &p->qmu_enable); if (rc) return rc;
    p->qmu_enable_valid = 1;
    for (i = 0; i < OWNER_USB_SNAPSHOT_QUEUES; ++i) {
        rc = read32(s, 1, i == 4 ? 0xa00 : 0x810 + 16 * i, &p->qmu_csr[i]);
        if (rc) return rc;
        p->qmu_csr_valid_mask |= 1u << i;
    }
    return 0;
}

int owner_musb_stop_terminal_once(struct owner_musb_io_linux *s,
    unsigned int qmu_max_polls, uint64_t shared_deadline_ns,
    struct owner_musb_io_report *report)
{
    struct owner_usb_sequence_io io = { s, read8, read16, read32, write32, sample };
    struct owner_usb_sequence_plan plan;
    struct owner_musb_io_report *r;
    uint64_t now, remaining, shared_remaining;
    int rc;
    if (!span(s, sizeof(*s)) || !span(report, sizeof(*report)) ||
        ((unsigned long)s % __alignof__(*s)) || ((unsigned long)report % __alignof__(*report)) ||
        !qmu_max_polls || qmu_max_polls > OWNER_USB_QMU_MAX_POLLS || !shared_deadline_ns ||
        overlaps(s, sizeof(*s), report, sizeof(*report))) return OWNER_MUSB_IO_INVALID;
    if (s->phase != OWNER_MUSB_IO_PREPARED) return OWNER_MUSB_IO_SPENT;
    if (overlaps(s->binding, sizeof(*s->binding), report, sizeof(*report)) ||
        overlaps(s->clock, sizeof(*s->clock), report, sizeof(*report)) ||
        resource_overlap(report, sizeof(*report), s->binding)) return OWNER_MUSB_IO_INVALID;
    s->phase = OWNER_MUSB_IO_TERMINAL;
    r = &s->observed;
    r->snapshot_result = OWNER_USB_SNAPSHOT_INVALID;
    r->decoded.result = OWNER_USB_SNAPSHOT_INVALID;
    r->sequence_result = OWNER_USB_SEQUENCE_INVALID;
    r->sequence.result = OWNER_USB_SEQUENCE_INVALID;
    r->shared_deadline_ns = shared_deadline_ns;
    rc = sample(s, &now);
    if (rc) goto done;
    rc = capture(s);
    if (rc) goto done;
    r->stage = OWNER_MUSB_IO_DECODE;
    rc = sample(s, &now); if (rc) goto done;
    r->decoder_ran = 1;
    r->snapshot_result = owner_usb_controller_snapshot_decode(&r->snapshot, qmu_max_polls, &r->decoded);
    rc = sample(s, &now); if (rc) goto done;
    if (r->snapshot_result == OWNER_USB_SNAPSHOT_EMPTY) {
        r->stage = OWNER_MUSB_IO_FINAL;
        rc = sample(s, &now);
        if (!rc) rc = OWNER_MUSB_IO_EMPTY;
        goto done;
    }
    if (r->snapshot_result != OWNER_USB_SNAPSHOT_READY || !r->decoded.complete ||
        !r->decoded.plan_valid) { rc = error(s, OWNER_MUSB_IO_SNAPSHOT); goto done; }
    plan.controllers = &r->decoded.controller; plan.controller_count = 1;
    plan.operations = r->decoded.operations; plan.operation_count = r->decoded.operation_count;
    remaining = OWNER_USB_SEQUENCE_MAX_BUDGET_NS - r->elapsed_ns;
    shared_remaining = shared_deadline_ns - now;
    if (shared_remaining < remaining) remaining = shared_remaining;
    r->stage = OWNER_MUSB_IO_EXECUTE; r->sequence_ran = 1;
    r->sequence_result = owner_usb_terminal_once(&s->request, &io, &plan, remaining, &r->sequence);
    if (s->backend_error) { rc = s->backend_error; goto done; }
    if (r->sequence_result) { rc = error(s, OWNER_MUSB_IO_SEQUENCE); goto done; }
    r->stage = OWNER_MUSB_IO_FINAL;
    rc = sample(s, &now);
done:
    s->phase = rc < 0 ? OWNER_MUSB_IO_FAILED : OWNER_MUSB_IO_COMPLETE;
    r->result = rc; r->backend_error = s->backend_error; r->clock_result = s->clock->result;
    *report = *r;
    return rc;
}
