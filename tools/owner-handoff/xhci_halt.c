/* SPDX-License-Identifier: MIT */
#include "xhci_halt.h"

static enum owner_xhci_halt_result sample(const struct owner_xhci_halt_io *io,
    struct owner_xhci_halt_report *r, unsigned int start_halt)
{
    uint64_t now;
    ++r->clock_attempts;
    if (io->now_ns(io->context, &now) || (r->time_valid && now < r->last_ns))
        return OWNER_XHCI_HALT_CLOCK_ERROR;
    if (!r->time_valid) r->first_ns = now;
    r->last_ns = now;
    r->time_valid = 1;
    r->elapsed_ns = now - r->first_ns;
    if (start_halt) {
        r->halt_start_ns = now;
        r->halt_time_valid = 1;
    }
    if (r->halt_time_valid) r->halt_elapsed_ns = now - r->halt_start_ns;
    if (now >= r->shared_deadline_ns) return OWNER_XHCI_HALT_SHARED_DEADLINE;
    if (r->halt_time_valid && r->halt_elapsed_ns >= OWNER_XHCI_HALT_ALLOWANCE_NS)
        return OWNER_XHCI_HALT_TIMEOUT;
    return OWNER_XHCI_HALT_CONFIRMED;
}

static enum owner_xhci_halt_result read_register(const struct owner_xhci_halt_io *io,
    struct owner_xhci_halt_report *r, uint32_t offset, uint32_t *value,
    unsigned int *valid)
{
    enum owner_xhci_halt_result result;
    uint32_t observed;
    int rc;
    result = sample(io, r, 0);
    if (result) return result;
    ++r->read_attempts;
    if (r->stage == OWNER_XHCI_HALT_STATUS_POLL) ++r->polls;
    rc = io->read32(io->context, offset, &observed);
    if (!rc) { *value = observed; *valid = 1; }
    else r->io_error = rc;
    result = sample(io, r, 0);
    if (result) return result;
    if (rc) return OWNER_XHCI_HALT_IO_ERROR;
    if (observed == 0xffffffffu) return OWNER_XHCI_HALT_REMOVED;
    return OWNER_XHCI_HALT_CONFIRMED;
}

enum owner_xhci_halt_result owner_xhci_halt_once(
    struct owner_xhci_halt_request *request, const struct owner_xhci_halt_io *io,
    unsigned int max_polls, uint64_t shared_deadline_ns,
    struct owner_xhci_halt_report *report)
{
    struct owner_xhci_halt_report r = { 0 };
    enum owner_xhci_halt_result result;
    int rc;
    if (!request || !io || !report || !io->read32 || !io->write32 || !io->now_ns ||
        !max_polls || max_polls > OWNER_XHCI_MAX_POLLS || !shared_deadline_ns)
        return OWNER_XHCI_HALT_INVALID;
    if (request->consumed) return OWNER_XHCI_HALT_SPENT;
    request->consumed = 1;
    r.shared_deadline_ns = shared_deadline_ns;
    r.stage = OWNER_XHCI_HALT_INITIAL_STATUS;
    result = read_register(io, &r, OWNER_XHCI_STATUS,
                          &r.initial_status, &r.initial_status_valid);
    if (result) goto done;
    if (r.initial_status & OWNER_XHCI_STATUS_TRANSITION) {
        result = OWNER_XHCI_HALT_TRANSITION; goto done;
    }
    r.stage = OWNER_XHCI_HALT_INITIAL_COMMAND;
    result = read_register(io, &r, OWNER_XHCI_COMMAND,
                          &r.initial_command, &r.initial_command_valid);
    if (result) goto done;
    if (r.initial_command & OWNER_XHCI_COMMAND_TRANSITION) {
        result = OWNER_XHCI_HALT_TRANSITION; goto done;
    }
    if ((r.initial_status & OWNER_XHCI_HALTED_BIT) &&
        (r.initial_command & OWNER_XHCI_RUN)) {
        result = OWNER_XHCI_HALT_INCONSISTENT; goto done;
    }
    r.written_command = r.initial_command & ~OWNER_XHCI_IRQ_ENABLES;
    if (!(r.initial_status & OWNER_XHCI_HALTED_BIT))
        r.written_command &= ~OWNER_XHCI_RUN;
    r.stage = OWNER_XHCI_HALT_COMMAND_WRITE;
    result = sample(io, &r, 0);
    if (result) goto done;
    ++r.write_attempts;
    rc = io->write32(io->context, OWNER_XHCI_COMMAND, r.written_command);
    if (!rc) r.write_succeeded = 1;
    else r.io_error = rc;
    result = sample(io, &r, 1); /* Local16ms starts after the write returned. */
    if (result) goto done;
    if (rc) { result = OWNER_XHCI_HALT_IO_ERROR; goto done; }

    r.stage = OWNER_XHCI_HALT_STATUS_POLL;
    for (;;) {
        result = read_register(io, &r, OWNER_XHCI_STATUS,
                              &r.last_status, &r.last_status_valid);
        if (result) goto done;
        if (r.last_status & OWNER_XHCI_STATUS_TRANSITION) {
            result = OWNER_XHCI_HALT_TRANSITION; goto done;
        }
        if (r.last_status & OWNER_XHCI_HALTED_BIT) break;
        if (r.polls == max_polls) { result = OWNER_XHCI_HALT_POLL_LIMIT; goto done; }
    }
    r.stage = OWNER_XHCI_HALT_FINAL_COMMAND;
    result = read_register(io, &r, OWNER_XHCI_COMMAND,
                          &r.final_command, &r.final_command_valid);
    if (result) goto done;
    if (r.final_command & OWNER_XHCI_COMMAND_TRANSITION) {
        result = OWNER_XHCI_HALT_TRANSITION; goto done;
    }
    if (r.final_command & (OWNER_XHCI_RUN | OWNER_XHCI_IRQ_ENABLES)) {
        result = OWNER_XHCI_HALT_READBACK; goto done;
    }
    r.stage = OWNER_XHCI_HALT_FINAL_TIME;
    result = sample(io, &r, 0);
done:
    r.result = result;
    *report = r;
    return result;
}
