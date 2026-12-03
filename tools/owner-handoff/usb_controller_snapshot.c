/* SPDX-License-Identifier: MIT */
#include "usb_controller_snapshot.h"
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

static uint32_t word(const uint8_t *p, unsigned int offset)
{
    return (uint32_t)p[offset] | ((uint32_t)p[offset + 1] << 8) |
           ((uint32_t)p[offset + 2] << 16) | ((uint32_t)p[offset + 3] << 24);
}

static enum owner_usb_snapshot_result refuse(
    struct owner_usb_controller_decoded *out, enum owner_usb_snapshot_result why)
{
    out->result = why;
    return why;
}

static int separate(const void *a, unsigned long an, const void *b, unsigned long bn)
{
    unsigned long av = (unsigned long)a, bv = (unsigned long)b;
    if (!a || !b || av > ~0ul - an || bv > ~0ul - bn)
        return 0;
    return av + an <= bv || bv + bn <= av;
}

static int endpoint_identity(const struct owner_usb_controller_decoded *out,
                             unsigned int tx, unsigned int ep)
{
    const struct owner_usb_snapshot_endpoint *e = &out->endpoints[tx][ep];
    return e->number == ep && e->transmit == tx;
}

static void operation(struct owner_usb_controller_decoded *out,
                      enum owner_usb_sequence_kind kind, unsigned int tx,
                      unsigned int ep, unsigned int channel, unsigned int polls)
{
    struct owner_usb_sequence_operation *op = &out->operations[out->operation_count++];
    op->slot = OWNER_USB_SNAPSHOT_SLOT;
    op->kind = kind;
    op->direction = tx ? OWNER_USB_SEQUENCE_TX : OWNER_USB_SEQUENCE_RX;
    op->endpoint = ep;
    op->channel = channel;
    op->max_polls = polls;
    op->tx_debug_scan = kind == OWNER_USB_SEQUENCE_DMA_ABORT;
}

enum owner_usb_snapshot_result owner_usb_controller_snapshot_decode(
    const struct owner_usb_controller_snapshot *s, unsigned int qmu_max_polls,
    struct owner_usb_controller_decoded *out)
{
    const uint8_t *p;
    unsigned int i, j, tx, ep, off, mask, used_endpoints[2] = {0, 0};
    unsigned int qmu;
    uint32_t base;

    if (!qmu_max_polls || qmu_max_polls > 128 ||
        !separate(s, sizeof(*s), out, sizeof(*out)))
        return OWNER_USB_SNAPSHOT_INVALID;
    memset(out, 0, sizeof(*out));
    out->stage = OWNER_USB_SNAPSHOT_INPUT;
    if (s->private_valid != 1 || s->control_valid_mask != 0xff)
        return refuse(out, OWNER_USB_SNAPSHOT_INCOMPLETE);
    if (s->expected_profile != OWNER_USB_SEQUENCE_DMA8 &&
        s->expected_profile != OWNER_USB_SEQUENCE_QMU7)
        return refuse(out, OWNER_USB_SNAPSHOT_PROFILE);
    qmu = s->expected_profile == OWNER_USB_SEQUENCE_QMU7;
    if (qmu ? (s->qmu_config_valid != 1 || s->qmu_enable_valid != 1 ||
               s->qmu_csr_valid_mask != 0x1f) :
              (s->qmu_config_valid || s->qmu_enable_valid || s->qmu_csr_valid_mask))
        return refuse(out, OWNER_USB_SNAPSHOT_INCOMPLETE);
    base = s->private_address;
    if (!base || (base & 3) || base > 0xffffffffu - OWNER_USB_SNAPSHOT_BYTES ||
        !s->device_address || (s->device_address & 3))
        return refuse(out, OWNER_USB_SNAPSHOT_POINTER);

    p = s->private_bytes;
    out->stage = OWNER_USB_SNAPSHOT_CONTROLLER;
    out->controller.slot = OWNER_USB_SNAPSHOT_SLOT;
    out->controller.profile = s->expected_profile;
    out->channel_count = p[0x18c];
    out->used_bitmap = p[0x18d];
    out->registers = word(p, 0x190);
    out->dma_owner = word(p, 0x188);
    out->resume_events = word(p, 0x66c);
    out->tx_endpoints = p[0x672];
    out->rx_endpoints = p[0x673];
    out->qmu_support = p[0x678];
    out->ring_device = word(p, 0x6f8);
    if (p[0] != OWNER_USB_SNAPSHOT_SLOT ||
        out->registers != OWNER_USB_SNAPSHOT_REGISTERS ||
        out->dma_owner != base || out->channel_count != (qmu ? 7u : 8u) ||
        !!out->qmu_support != qmu || (out->resume_events & 0x10) ||
        !out->tx_endpoints || out->tx_endpoints > 9 ||
        !out->rx_endpoints || out->rx_endpoints > 9 ||
        (out->used_bitmap >> out->channel_count))
        return refuse(out, OWNER_USB_SNAPSHOT_PROFILE);
    if (qmu && out->ring_device != s->device_address)
        return refuse(out, OWNER_USB_SNAPSHOT_POINTER);

    out->stage = OWNER_USB_SNAPSHOT_CHANNEL_ROWS;
    for (i = 0; i < 8; ++i) {
        struct owner_usb_snapshot_channel *c = &out->channels[i];
        out->index = i;
        off = 0x88 + 0x20 * i;
        c->address = base + off;
        c->backlink = word(p, off);
        c->control = s->control[i];
        c->start = word(p, off + 4);
        c->count = word(p, off + 8);
        c->actual = word(p, off + 0xc);
        c->status = word(p, off + 0x14);
        c->desired_mode = p[off + 0x18];
        c->index = p[off + 0x19];
        c->endpoint = p[off + 0x1a];
        c->protocol = p[off + 0x1b];
        c->transmit = p[off + 0x1c];
        c->used = (out->used_bitmap >> i) & 1;
        c->enabled = c->control & 1;
        out->channels_valid_mask |= 1u << i;
        if (c->control == 0xffffffffu)
            return refuse(out, OWNER_USB_SNAPSHOT_CHANNEL);
        if (i >= out->channel_count) /* Reserved QMU engine, not ordinary DMA. */
            continue;
        if (c->enabled && !c->used)
            return refuse(out, OWNER_USB_SNAPSHOT_ORPHAN);
        if (!c->used)
            continue;
        tx = c->transmit;
        ep = c->endpoint;
        if (tx > 1 || !ep || ep > 8 ||
            ep >= (tx ? out->tx_endpoints : out->rx_endpoints) ||
            c->index != i || c->backlink != base + 0x88 || c->status > 5)
            return refuse(out, OWNER_USB_SNAPSHOT_CHANNEL);
        if (c->enabled && (((c->control >> 1) & 1) != tx ||
                           ((c->control >> 4) & 15) != ep))
            return refuse(out, OWNER_USB_SNAPSHOT_CHANNEL);
        if (used_endpoints[tx] & (1u << ep))
            return refuse(out, OWNER_USB_SNAPSHOT_CONFLICT);
        used_endpoints[tx] |= 1u << ep;
    }

    out->stage = OWNER_USB_SNAPSHOT_ENDPOINT_ROWS;
    for (tx = 0; tx < 2; ++tx) {
        for (ep = 0; ep < 9; ++ep) {
            struct owner_usb_snapshot_endpoint *e = &out->endpoints[tx][ep];
            out->index = tx * 9 + ep;
            off = 0x19c + 0x264 * tx + 0x44 * ep;
            e->number = p[off];
            e->transmit = p[off + 1];
            e->urb = word(p, off + 8);
            e->channel = word(p, off + 0x24);
            e->software_qmu = p[off + 0x38];
            out->endpoints_valid_mask[tx] |= 1u << ep;
            if (!e->channel)
                continue;
            if (!ep || ep >= (tx ? out->tx_endpoints : out->rx_endpoints) ||
                !endpoint_identity(out, tx, ep) || e->channel < base + 0x88)
                return refuse(out, OWNER_USB_SNAPSHOT_ENDPOINT);
            mask = e->channel - (base + 0x88);
            if (mask % 0x20 || mask / 0x20 >= out->channel_count)
                return refuse(out, OWNER_USB_SNAPSHOT_ENDPOINT);
            i = mask / 0x20;
            if (!out->channels[i].used || out->channels[i].endpoint != ep ||
                out->channels[i].transmit != tx)
                return refuse(out, OWNER_USB_SNAPSHOT_ENDPOINT);
        }
    }
    for (i = 0; i < out->channel_count; ++i) {
        const struct owner_usb_snapshot_channel *c = &out->channels[i];
        if (c->used && out->endpoints[c->transmit][c->endpoint].channel != c->address) {
            out->index = c->transmit * 9 + c->endpoint;
            return refuse(out, OWNER_USB_SNAPSHOT_ENDPOINT);
        }
    }

    if (qmu) {
        out->stage = OWNER_USB_SNAPSHOT_QUEUE_ROWS;
        out->index = 0;
        out->qmu_selector = (s->qmu_config >> 4) & 15;
        out->qmu_enable = s->qmu_enable;
        if (out->qmu_selector != 7 || (s->qmu_enable & ~0x000f0001u))
            return refuse(out, OWNER_USB_SNAPSHOT_QMU);
        for (i = 0; i < 5; ++i) {
            struct owner_usb_snapshot_queue *q = &out->queues[i];
            out->index = i;
            tx = i == 4;
            ep = tx ? 1 : i + 1;
            q->transmit = tx;
            q->endpoint = ep;
            q->software_qmu = out->endpoints[tx][ep].software_qmu;
            q->enabled = (s->qmu_enable >> (tx ? 0 : 16 + i)) & 1;
            q->csr = s->qmu_csr[i];
            q->active = !!(q->csr & 0x8000);
            out->queues_valid_mask |= 1u << i;
            if (q->csr == 0xffffffffu || (q->active && !q->enabled))
                return refuse(out, OWNER_USB_SNAPSHOT_QMU);
            if (!q->enabled)
                continue;
            if (ep >= (tx ? out->tx_endpoints : out->rx_endpoints) ||
                !endpoint_identity(out, tx, ep))
                return refuse(out, OWNER_USB_SNAPSHOT_ENDPOINT);
            if (used_endpoints[tx] & (1u << ep))
                return refuse(out, OWNER_USB_SNAPSHOT_CONFLICT);
        }
        out->stage = OWNER_USB_SNAPSHOT_RING_ROWS;
        for (i = 0; i < 5; ++i) {
            struct owner_usb_snapshot_queue *q = &out->queues[i];
            out->index = i;
            off = 0x680 + 0x18 * i;
            q->logical = word(p, off);
            q->mapped = word(p, off + 4);
            q->consumer = word(p, off + 8);
            q->producer = word(p, off + 0xc);
            q->stride = word(p, off + 0x10);
            q->length = word(p, off + 0x14);
            q->bytes = 0x2800;
            out->rings_valid_mask |= 1u << i;
            if (!q->logical || !q->mapped || ((q->logical | q->mapped) & 31) ||
                q->logical > 0xffffffffu - q->bytes ||
                q->mapped > 0xffffffffu - q->bytes ||
                q->stride != 0x20 || q->length != 0x140 ||
                q->consumer >= q->length || q->producer >= q->length)
                return refuse(out, OWNER_USB_SNAPSHOT_RING);
            for (j = 0; j < i; ++j) {
                const struct owner_usb_snapshot_queue *prev = &out->queues[j];
                if ((q->logical < prev->logical + prev->bytes &&
                     prev->logical < q->logical + q->bytes) ||
                    (q->mapped < prev->mapped + prev->bytes &&
                     prev->mapped < q->mapped + q->bytes))
                    return refuse(out, OWNER_USB_SNAPSHOT_RING);
            }
        }
    }

    out->stage = OWNER_USB_SNAPSHOT_OPERATIONS;
    out->index = 0;
    if (qmu)
        for (i = 0; i < 5; ++i)
            if (out->queues[i].enabled)
                operation(out, OWNER_USB_SEQUENCE_QMU_STOP, out->queues[i].transmit,
                          out->queues[i].endpoint, 0, qmu_max_polls);
    for (i = 0; i < out->channel_count; ++i)
        if (out->channels[i].used)
            operation(out, OWNER_USB_SEQUENCE_DMA_ABORT, out->channels[i].transmit,
                      out->channels[i].endpoint, i, 0);
    out->complete = 1;
    out->plan_valid = !!out->operation_count;
    return refuse(out, out->plan_valid ? OWNER_USB_SNAPSHOT_READY : OWNER_USB_SNAPSHOT_EMPTY);
}
