/* SPDX-License-Identifier: MIT */
#include "star_stop_request.h"

static enum owner_star_stop_result sample(const struct owner_star_stop_ops *ops,
    struct owner_star_stop_report *r)
{
    uint64_t now;
    int rc;
    ++r->clock_attempts;
    rc = ops->now_ns(ops->context, &now);
    if (rc) {
        if (!r->clock_error) r->clock_error = rc;
        return OWNER_STAR_STOP_CLOCK_ERROR;
    }
    if (r->time_valid && now < r->last_ns) return OWNER_STAR_STOP_TIME_BACKWARD;
    if (!r->time_valid) { r->first_ns = now; r->time_valid = 1; }
    r->last_ns = now; r->elapsed_ns = now - r->first_ns;
    return now >= r->deadline_ns ? OWNER_STAR_STOP_DEADLINE :
                                  OWNER_STAR_STOP_REQUESTS_ISSUED;
}

enum owner_star_stop_result owner_star_stop_request_once(
    struct owner_star_stop_request *request, const struct owner_star_stop_ops *ops,
    uint64_t absolute_deadline_ns, struct owner_star_stop_report *report)
{
    struct owner_star_stop_report r = { 0 };
    enum owner_star_stop_result result;
    unsigned int step, index;
    uint32_t offset, value;
    int rc;

    if (!request || !ops || !report || !ops->read32 || !ops->write32 ||
        !ops->now_ns || !absolute_deadline_ns) return OWNER_STAR_STOP_INVALID;
    if (request->consumed) return OWNER_STAR_STOP_SPENT;
    request->consumed = 1;
    r.deadline_ns = absolute_deadline_ns;

    for (step = 0; step < 7; ++step) {
        r.stage = (enum owner_star_stop_stage)step;
        r.phase = OWNER_STAR_STOP_PRE_CLOCK;
        result = sample(ops, &r);
        if (result) goto done;
        r.phase = OWNER_STAR_STOP_IO;
        if (step & 1u) {
            index = step / 2;
            offset = index == 0 ? 0x34u : index == 1 ? 0x38u : 0x50u;
            ++r.read_attempts;
            rc = ops->read32(ops->context, offset, &value);
            if (!rc) { r.raw[index] = value; r.raw_valid_mask |= 1u << index; }
        } else {
            index = step / 2;
            offset = index == 0 ? 0x54u : index == 1 ? 0x34u :
                     index == 2 ? 0x38u : 0x50u;
            value = index == 0 ? 0x1ffu : index == 3 ? r.raw[2] : r.raw[index - 1] | 2u;
            r.written[index] = value;
            r.write_attempt_mask |= 1u << index;
            ++r.write_attempts;
            rc = ops->write32(ops->context, offset, value);
            if (!rc) r.write_success_mask |= 1u << index;
        }
        if (rc && !r.io_error) r.io_error = rc;
        r.phase = OWNER_STAR_STOP_POST_CLOCK;
        result = sample(ops, &r);
        if (result) goto done;
        if (rc) { result = OWNER_STAR_STOP_IO_ERROR; goto done; }
        if (step & 1u) {
            if (value == 0xffffffffu) { result = OWNER_STAR_STOP_ALL_ONES; goto done; }
            if (step != 5 && (value & 5u)) { result = OWNER_STAR_STOP_ACTION_BITS; goto done; }
        }
    }
    r.stage = OWNER_STAR_STOP_FINAL_TIME;
    r.phase = OWNER_STAR_STOP_FINISH_CLOCK;
    result = sample(ops, &r);
done:
    r.result = result;
    *report = r;
    return result;
}
