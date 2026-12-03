/* SPDX-License-Identifier: MIT */
#include "usb_dma_abort.h"

struct attempt {
    const struct owner_usb_dma_abort_io *io;
    struct owner_usb_dma_abort_report observed;
    uint64_t first, last, budget;
};

static enum owner_usb_dma_abort_result clock_check(struct attempt *a)
{
    uint64_t now;
    if (a->io->now_ns(a->io->context, &now)) return OWNER_USB_DMA_CLOCK_ERROR;
    if (a->observed.time_valid && now < a->last) return OWNER_USB_DMA_CLOCK_ERROR;
    if (!a->observed.time_valid) a->first = now;
    a->last = now;
    a->observed.time_valid = 1;
    a->observed.elapsed_ns = now - a->first;
    return a->observed.elapsed_ns >= a->budget ? OWNER_USB_DMA_DEADLINE : 0;
}

static enum owner_usb_dma_abort_result read_value(
    struct attempt *a, unsigned int width, uint32_t offset, uint32_t *value)
{
    enum owner_usb_dma_abort_result result = clock_check(a);
    uint8_t v8 = 0;
    uint16_t v16 = 0;
    uint32_t v32 = 0;
    int failed;
    if (result) return result;
    ++a->observed.read_attempts;
    if (width == 1) {
        failed = a->io->read8(a->io->context, offset, &v8);
        v32 = v8;
    } else if (width == 2) {
        failed = a->io->read16(a->io->context, offset, &v16);
        v32 = v16;
    } else {
        failed = a->io->read32(a->io->context, offset, &v32);
    }
    if (!failed) {
        *value = v32;
        a->observed.read_valid = 1;
        a->observed.last_read_width = width;
        a->observed.last_read_offset = offset;
        a->observed.last_read_value = v32;
    }
    result = clock_check(a);
    return result ? result : failed ? OWNER_USB_DMA_IO_ERROR : 0;
}

static enum owner_usb_dma_abort_result write_value(
    struct attempt *a, uint32_t offset, uint32_t value)
{
    enum owner_usb_dma_abort_result result = clock_check(a);
    int failed;
    if (result) return result;
    ++a->observed.write_attempts;
    a->observed.last_write_offset = offset;
    a->observed.last_write_value = value;
    failed = a->io->write32(a->io->context, offset, value);
    a->observed.last_write_succeeded = !failed;
    if (!failed) ++a->observed.successful_write_callbacks;
    result = clock_check(a);
    return result ? result : failed ? OWNER_USB_DMA_IO_ERROR : 0;
}

enum owner_usb_dma_abort_result owner_usb_dma_abort_once(
    struct owner_usb_dma_abort_request *request,
    const struct owner_usb_dma_abort_io *io,
    enum owner_usb_dma_direction direction, unsigned int endpoint,
    unsigned int channel_count, unsigned int channel, unsigned int tx_debug_scan,
    uint64_t budget_ns, struct owner_usb_dma_abort_report *report)
{
    struct attempt a = { 0 };
    enum owner_usb_dma_abort_result result;
    uint32_t irq, word, csr, mask, bit;
    unsigned int i;

    if (!request || !io || !report || !io->read8 || !io->read16 || !io->read32 ||
        !io->write32 || !io->now_ns ||
        (direction != OWNER_USB_DMA_RX && direction != OWNER_USB_DMA_TX) ||
        !endpoint || endpoint > OWNER_USB_DMA_ENDPOINT_MAX ||
        (channel_count != 7 && channel_count != 8) || channel >= channel_count ||
        tx_debug_scan > 1 || !budget_ns || budget_ns > OWNER_USB_DMA_MAX_BUDGET_NS)
        return OWNER_USB_DMA_INVALID;
    if (request->consumed) return OWNER_USB_DMA_SPENT;
    request->consumed = 1;
    a.io = io;
    a.budget = budget_ns;
    a.observed.control_offset = 0x204u + 16u * channel;
    a.observed.csr_offset = (direction == OWNER_USB_DMA_TX ? 0x102u : 0x106u) +
                            16u * endpoint;
    mask = direction == OWNER_USB_DMA_TX ? 0x9400u : 0xe800u;
    bit = 1u << channel;

    result = read_value(&a, 1, 0x200u, &irq);
    if (result) goto done;
    if (irq & bit) {
        result = read_value(&a, 4, 0x200u, &word);
        if (result) goto done;
        result = write_value(&a, 0x200u, (word & ~0xffu) | bit);
        if (result) goto done;
    }
    result = write_value(&a, a.observed.control_offset, 0);
    if (result) goto done;
    result = read_value(&a, 2, a.observed.csr_offset, &csr);
    if (result) goto done;
    if (csr & mask) {
        if (direction == OWNER_USB_DMA_TX && tx_debug_scan) {
            for (i = 0; i < channel_count; ++i) {
                result = read_value(&a, 4, 0x204u + 16u * i, &word);
                if (result) goto done;
                ++a.observed.scanned_channels;
                if (((word >> 4) & 0xfu) == endpoint && (word & 3u) == 3u) {
                    a.observed.conflict_valid = 1;
                    a.observed.conflict_channel = i;
                    result = OWNER_USB_DMA_TX_CONFLICT;
                    goto done;
                }
            }
        }
        result = read_value(&a, 4, a.observed.csr_offset & ~3u, &word);
        if (result) goto done;
        result = write_value(&a, a.observed.csr_offset & ~3u,
                             (word & 0xffffu) | ((csr & ~mask) << 16));
    }
done:
    a.observed.result = result;
    *report = a.observed;
    return result;
}
