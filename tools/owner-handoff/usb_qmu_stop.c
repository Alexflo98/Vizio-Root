/* SPDX-License-Identifier: MIT */
#include "usb_qmu_stop.h"

struct clock_state { uint64_t first, last; unsigned int valid; };

static enum owner_usb_qmu_stop_result check_clock(
    const struct owner_usb_qmu_stop_io *io, struct clock_state *clock,
    uint64_t budget, struct owner_usb_qmu_stop_report *report)
{
    uint64_t now;
    if (io->now_ns(io->context, &now))
        return OWNER_USB_QMU_CLOCK_ERROR;
    if (clock->valid && now < clock->last)
        return OWNER_USB_QMU_CLOCK_ERROR;
    if (!clock->valid) {
        clock->first = now;
        clock->valid = 1;
    }
    clock->last = now;
    report->time_valid = 1;
    report->elapsed_ns = now - clock->first;
    return report->elapsed_ns >= budget ? OWNER_USB_QMU_DEADLINE : 0;
}

enum owner_usb_qmu_stop_result owner_usb_qmu_stop_once(
    struct owner_usb_qmu_stop_request *request,
    const struct owner_usb_qmu_stop_io *io,
    enum owner_usb_qmu_direction direction, unsigned int endpoint,
    unsigned int max_polls, uint64_t budget_ns,
    struct owner_usb_qmu_stop_report *report)
{
    struct owner_usb_qmu_stop_report observed = { 0 };
    struct clock_state clock = { 0, 0, 0 };
    enum owner_usb_qmu_stop_result result;
    uint32_t status;
    int failed;

    if (!request || !io || !report || !io->read32 || !io->write32 || !io->now_ns ||
        !max_polls || max_polls > OWNER_USB_QMU_MAX_POLLS ||
        !budget_ns || budget_ns > OWNER_USB_QMU_MAX_BUDGET_NS ||
        !((direction == OWNER_USB_QMU_RX && endpoint >= 1 && endpoint <= 4) ||
          (direction == OWNER_USB_QMU_TX && endpoint == 1)))
        return OWNER_USB_QMU_INVALID;
    if (request->consumed)
        return OWNER_USB_QMU_SPENT;
    observed.csr_offset = direction == OWNER_USB_QMU_RX ?
        0x810u + 16u * (endpoint - 1) : 0xa00u;
    request->consumed = 1;

    for (;;) {
        result = check_clock(io, &clock, budget_ns, &observed);
        if (result) break;
        ++observed.polls;
        failed = io->read32(io->context, observed.csr_offset, &status);
        if (!failed) {
            observed.last_status = status;
            observed.status_valid = 1;
        }
        result = check_clock(io, &clock, budget_ns, &observed);
        if (result) break;
        if (failed) { result = OWNER_USB_QMU_IO_ERROR; break; }
        if (!(status & OWNER_USB_QMU_ACTIVE)) {
            result = observed.write_attempts ? OWNER_USB_QMU_INACTIVE_AFTER_STOP :
                                              OWNER_USB_QMU_INITIALLY_INACTIVE;
            break;
        }
        if (observed.polls == max_polls) { result = OWNER_USB_QMU_POLL_LIMIT; break; }

        result = check_clock(io, &clock, budget_ns, &observed);
        if (result) break;
        ++observed.write_attempts;
        failed = io->write32(io->context, observed.csr_offset, OWNER_USB_QMU_STOP);
        result = check_clock(io, &clock, budget_ns, &observed);
        if (result) break;
        if (failed) { result = OWNER_USB_QMU_IO_ERROR; break; }
    }
    observed.result = result;
    *report = observed;
    return result;
}
