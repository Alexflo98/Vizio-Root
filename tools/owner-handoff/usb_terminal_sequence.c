/* SPDX-License-Identifier: MIT */
#include "usb_terminal_sequence.h"
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

struct sequence {
    const struct owner_usb_sequence_io *io;
    struct owner_usb_sequence_report *report;
    uint64_t first, last, budget;
    unsigned int slot;
    enum owner_usb_sequence_result clock_failure;
};

static unsigned int channels(const struct owner_usb_sequence_plan *p, unsigned int slot)
{
    unsigned int i;
    for (i = 0; i < p->controller_count; ++i)
        if (p->controllers[i].slot == slot)
            return p->controllers[i].profile == OWNER_USB_SEQUENCE_QMU7 ? 7u : 8u;
    return 0;
}

static int valid_plan(const struct owner_usb_sequence_plan *p)
{
    unsigned int i, j, count, used;
    if (!p || !p->controllers || !p->operations || !p->controller_count ||
        p->controller_count > OWNER_USB_SEQUENCE_MAX_CONTROLLERS ||
        !p->operation_count || p->operation_count > OWNER_USB_SEQUENCE_MAX_OPERATIONS)
        return 0;
    for (i = 0; i < p->controller_count; ++i) {
        const struct owner_usb_sequence_controller *c = &p->controllers[i];
        if (c->slot >= OWNER_USB_SEQUENCE_MAX_CONTROLLERS ||
            (c->profile != OWNER_USB_SEQUENCE_DMA8 && c->profile != OWNER_USB_SEQUENCE_QMU7))
            return 0;
        for (j = 0; j < i; ++j) if (p->controllers[j].slot == c->slot) return 0;
        used = 0;
        for (j = 0; j < p->operation_count; ++j) used |= p->operations[j].slot == c->slot;
        if (!used) return 0;
    }
    for (i = 0; i < p->operation_count; ++i) {
        const struct owner_usb_sequence_operation *o = &p->operations[i];
        count = channels(p, o->slot);
        if (!count || (o->direction != OWNER_USB_SEQUENCE_RX &&
                       o->direction != OWNER_USB_SEQUENCE_TX)) return 0;
        if (o->kind == OWNER_USB_SEQUENCE_QMU_STOP) {
            if (count != 7 || o->channel || o->tx_debug_scan ||
                !o->max_polls || o->max_polls > OWNER_USB_QMU_MAX_POLLS ||
                !((o->direction == OWNER_USB_SEQUENCE_RX && o->endpoint >= 1 && o->endpoint <= 4) ||
                  (o->direction == OWNER_USB_SEQUENCE_TX && o->endpoint == 1))) return 0;
        } else if (o->kind == OWNER_USB_SEQUENCE_DMA_ABORT) {
            if (!o->endpoint || o->endpoint > OWNER_USB_DMA_ENDPOINT_MAX ||
                o->channel >= count || o->max_polls || o->tx_debug_scan > 1) return 0;
        } else return 0;
        for (j = 0; j < i; ++j) {
            const struct owner_usb_sequence_operation *before = &p->operations[j];
            if (before->slot != o->slot) continue;
            if (before->direction == o->direction && before->endpoint == o->endpoint) return 0;
            if (before->kind == OWNER_USB_SEQUENCE_DMA_ABORT && o->kind == before->kind &&
                before->channel == o->channel) return 0;
        }
    }
    return 1;
}

static int sample(void *context, uint64_t *value)
{
    struct sequence *s = context;
    uint64_t now;
    if (s->clock_failure) return -1;
    ++s->report->clock_attempts;
    if (s->io->now_ns(s->io->context, &now) ||
        (s->report->time_valid && now < s->last)) {
        s->clock_failure = OWNER_USB_SEQUENCE_CLOCK_ERROR;
        return -1;
    }
    if (!s->report->time_valid) s->first = now;
    s->last = now;
    s->report->time_valid = 1;
    s->report->elapsed_ns = now - s->first;
    if (s->report->elapsed_ns >= s->budget) {
        s->clock_failure = OWNER_USB_SEQUENCE_DEADLINE;
        return -1;
    }
    *value = now;
    return 0;
}

static int read8(void *context, uint32_t offset, uint8_t *value)
{
    struct sequence *s = context;
    ++s->report->read_attempts;
    return s->io->read8(s->io->context, s->slot, offset, value);
}
static int read16(void *context, uint32_t offset, uint16_t *value)
{
    struct sequence *s = context;
    ++s->report->read_attempts;
    return s->io->read16(s->io->context, s->slot, offset, value);
}
static int read32(void *context, uint32_t offset, uint32_t *value)
{
    struct sequence *s = context;
    ++s->report->read_attempts;
    return s->io->read32(s->io->context, s->slot, offset, value);
}
static int write32(void *context, uint32_t offset, uint32_t value)
{
    struct sequence *s = context;
    ++s->report->write_attempts;
    return s->io->write32(s->io->context, s->slot, offset, value);
}

enum owner_usb_sequence_result owner_usb_terminal_once(
    struct owner_usb_sequence_request *request,
    const struct owner_usb_sequence_io *io,
    const struct owner_usb_sequence_plan *plan, uint64_t budget_ns,
    struct owner_usb_sequence_report *report)
{
    struct sequence s = { 0 };
    struct owner_usb_qmu_stop_io qio = { &s, read32, write32, sample };
    struct owner_usb_dma_abort_io dio = { &s, read8, read16, read32, write32, sample };
    uint64_t now, remaining;
    unsigned int i;
    if (!request || !io || !report || !io->read8 || !io->read16 || !io->read32 ||
        !io->write32 || !io->now_ns || !budget_ns ||
        budget_ns > OWNER_USB_SEQUENCE_MAX_BUDGET_NS || !valid_plan(plan))
        return OWNER_USB_SEQUENCE_INVALID;
    if (request->consumed) return OWNER_USB_SEQUENCE_SPENT;
    request->consumed = 1;
    memset(report, 0, sizeof(*report));
    report->operation_count = plan->operation_count;
    s.io = io; s.report = report; s.budget = budget_ns;
    for (i = 0; i < plan->operation_count; ++i) {
        const struct owner_usb_sequence_operation *o = &plan->operations[i];
        struct owner_usb_sequence_child_report *child = &report->children[i];
        report->operation_index = i;
        if (sample(&s, &now)) goto clock_failed;
        remaining = s.budget - report->elapsed_ns;
        s.slot = o->slot;
        child->started = 1; child->kind = o->kind;
        ++report->operations_started;
        if (o->kind == OWNER_USB_SEQUENCE_QMU_STOP) {
            struct owner_usb_qmu_stop_request q = { 0 };
            child->result = owner_usb_qmu_stop_once(&q, &qio,
                o->direction == OWNER_USB_SEQUENCE_TX ? OWNER_USB_QMU_TX : OWNER_USB_QMU_RX,
                o->endpoint, o->max_polls, remaining, &child->observed.qmu);
            child->succeeded = child->result == OWNER_USB_QMU_INITIALLY_INACTIVE ||
                               child->result == OWNER_USB_QMU_INACTIVE_AFTER_STOP;
        } else {
            struct owner_usb_dma_abort_request q = { 0 };
            child->result = owner_usb_dma_abort_once(&q, &dio,
                o->direction == OWNER_USB_SEQUENCE_TX ? OWNER_USB_DMA_TX : OWNER_USB_DMA_RX,
                o->endpoint, channels(plan, o->slot), o->channel, o->tx_debug_scan,
                remaining, &child->observed.dma);
            child->succeeded = child->result == OWNER_USB_DMA_SEQUENCE_COMPLETE;
        }
        if (s.clock_failure) goto clock_failed;
        if (!child->succeeded) {
            report->result = OWNER_USB_SEQUENCE_CHILD_FAILED;
            return report->result;
        }
        ++report->operations_completed;
    }
    report->operation_index = plan->operation_count;
    if (sample(&s, &now)) goto clock_failed;
    report->result = OWNER_USB_SEQUENCES_COMPLETE;
    return report->result;
clock_failed:
    report->result = s.clock_failure;
    return report->result;
}
