/* SPDX-License-Identifier: MIT */
#include "star_external_observer.h"

struct external_site {
    enum owner_star_external_bank bank;
    uint32_t offset, mask, expected;
};
static const struct external_site sites[OWNER_STAR_EXTERNAL_WORDS] = {
    { OWNER_STAR_EXTERNAL_PDWNC, 0x90u, 0x0fu, 0x0fu },
    { OWNER_STAR_EXTERNAL_PDWNC, 0x94u, 0x1f7u, 0x01u },
    { OWNER_STAR_EXTERNAL_CKGEN, 0x164u, 0x02u, 0x00u },
    { OWNER_STAR_EXTERNAL_CKGEN, 0x1c0u, 0x06000000u, 0x06000000u }
};

static enum owner_star_external_result sample(
    const struct owner_star_external_ops *ops,
    struct owner_star_external_report *report)
{
    uint64_t now;
    int rc;

    ++report->clock_attempts;
    rc = ops->now_ns(ops->context, &now);
    if (rc) {
        if (!report->clock_error) report->clock_error = rc;
        return OWNER_STAR_EXTERNAL_CLOCK_ERROR;
    }
    if (report->time_valid && now < report->last_ns)
        return OWNER_STAR_EXTERNAL_TIME_BACKWARD;
    if (!report->time_valid) {
        report->first_ns = now;
        report->time_valid = 1;
    }
    report->last_ns = now;
    report->elapsed_ns = now - report->first_ns;
    return now >= report->deadline_ns ? OWNER_STAR_EXTERNAL_DEADLINE :
                                      OWNER_STAR_EXTERNAL_BITS_MATCHED;
}

enum owner_star_external_result owner_star_external_observe_once(
    struct owner_star_external_request *request,
    const struct owner_star_external_ops *ops, uint64_t absolute_deadline_ns,
    struct owner_star_external_report *report)
{
    struct owner_star_external_report observed = { 0 };
    enum owner_star_external_result result;
    unsigned int i;
    uint32_t value;
    int rc;

    if (!request || !ops || !report || !ops->read32 || !ops->now_ns ||
        !absolute_deadline_ns) return OWNER_STAR_EXTERNAL_INVALID;
    if (request->consumed) return OWNER_STAR_EXTERNAL_SPENT;
    request->consumed = 1;
    observed.deadline_ns = absolute_deadline_ns;
    observed.mismatch_index = OWNER_STAR_EXTERNAL_WORDS;

    for (i = 0; i < OWNER_STAR_EXTERNAL_WORDS; ++i) {
        observed.stage = (enum owner_star_external_stage)i;
        observed.phase = OWNER_STAR_EXTERNAL_PRE_CLOCK;
        result = sample(ops, &observed);
        if (result) goto done;
        observed.phase = OWNER_STAR_EXTERNAL_READ;
        ++observed.read_attempts;
        rc = ops->read32(ops->context, sites[i].bank, sites[i].offset, &value);
        if (!rc) {
            observed.raw[i] = value;
            observed.valid_mask |= 1u << i;
            ++observed.read_completions;
        } else if (!observed.io_error) {
            observed.io_error = rc;
        }
        observed.phase = OWNER_STAR_EXTERNAL_POST_CLOCK;
        result = sample(ops, &observed);
        if (result) goto done;
        if (rc) { result = OWNER_STAR_EXTERNAL_IO_ERROR; goto done; }
        if ((value & sites[i].mask) != sites[i].expected) {
            observed.mismatch_index = i;
            result = OWNER_STAR_EXTERNAL_PREREQUISITE_MISMATCH;
            goto done;
        }
    }
    observed.stage = OWNER_STAR_EXTERNAL_FINAL_TIME;
    observed.phase = OWNER_STAR_EXTERNAL_FINISH_CLOCK;
    result = sample(ops, &observed);
done:
    observed.result = result;
    *report = observed;
    return result;
}
