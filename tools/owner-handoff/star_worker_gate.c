/* SPDX-License-Identifier: MIT */
#include "star_worker_gate.h"
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

struct gate_clock { uint64_t first, last; unsigned int valid; };

static enum owner_star_worker_result sample(
    const struct owner_star_worker_ops *ops,
    const struct owner_star_worker_limits *limits,
    struct gate_clock *clock, struct owner_star_worker_report *report)
{
    uint64_t now;
    if (ops->now_ns(ops->context, &now)) return OWNER_STAR_WORKER_CLOCK;
    if (clock->valid && now < clock->last) return OWNER_STAR_WORKER_CLOCK;
    if (!clock->valid) { clock->first = now; clock->valid = 1; }
    clock->last = now;
    report->time_valid = 1;
    report->last_ns = now;
    report->elapsed_ns = now - clock->first;
    return now >= limits->deadline_ns ? OWNER_STAR_WORKER_DEADLINE : 0;
}

enum owner_star_worker_result owner_star_worker_gate_once(
    struct owner_star_worker_request *request,
    const struct owner_star_worker_ops *ops,
    const struct owner_star_worker_limits *limits,
    struct owner_star_worker_report *report)
{
    struct gate_clock clock = { 0, 0, 0 };
    enum owner_star_worker_result result;
    void *cursor, *task, *pending = 0;
    unsigned int scanning = 0, i, j;
    uint32_t state;
    int rc;

    if (!request || !ops || !limits || !report || !ops->sentinel ||
        !ops->scan_enter || !ops->scan_leave || !ops->next || !ops->inspect_get ||
        !ops->exit_state || !ops->pause || !ops->now_ns || !ops->put ||
        !limits->scan_steps || limits->scan_steps > OWNER_STAR_MAX_SCAN_STEPS ||
        !limits->workers || limits->workers > OWNER_STAR_MAX_WORKERS ||
        !limits->exit_polls || limits->exit_polls > OWNER_STAR_MAX_EXIT_POLLS ||
        !limits->deadline_ns) return OWNER_STAR_WORKER_INVALID;
    if (request->consumed) return OWNER_STAR_WORKER_SPENT;
    request->consumed = 1;
    memset(report, 0, sizeof(*report));
    result = sample(ops, limits, &clock, report);
    if (result) goto cleanup;
    report->stage = OWNER_STAR_STAGE_ENTER;
    rc = ops->scan_enter(ops->context);
    report->callback_rc = rc;
    if (!rc) { scanning = 1; report->scan_entered = 1; }
    result = sample(ops, limits, &clock, report);
    if (result) goto cleanup;
    if (rc) { result = OWNER_STAR_WORKER_CALLBACK; goto cleanup; }

    cursor = ops->sentinel;
    while (report->scan_steps < limits->scan_steps) {
        report->stage = OWNER_STAR_STAGE_NEXT;
        result = sample(ops, limits, &clock, report);
        if (result) goto cleanup;
        task = 0;
        ++report->scan_steps;
        rc = ops->next(ops->context, cursor, &task);
        report->callback_rc = rc;
        result = sample(ops, limits, &clock, report);
        if (result) goto cleanup;
        if (rc) { result = OWNER_STAR_WORKER_CALLBACK; goto cleanup; }
        if (task == ops->sentinel) { report->scan_complete = 1; break; }
        if (!task || task == cursor) { result = OWNER_STAR_WORKER_MALFORMED; goto cleanup; }
        report->stage = OWNER_STAR_STAGE_INSPECT;
        result = sample(ops, limits, &clock, report);
        if (result) goto cleanup;
        ++report->inspect_attempts;
        rc = ops->inspect_get(ops->context, task, &pending);
        report->callback_rc = rc;
        if (pending) ++report->acquired;
        result = sample(ops, limits, &clock, report);
        if (result) goto cleanup;
        if (rc != OWNER_STAR_NOT_MATCH && rc != OWNER_STAR_MATCH) {
            result = OWNER_STAR_WORKER_CALLBACK; goto cleanup;
        }
        if ((!rc && pending) || (rc && pending != task)) {
            result = OWNER_STAR_WORKER_MALFORMED; goto cleanup;
        }
        if (rc) {
            if (report->matched == limits->workers) {
                result = OWNER_STAR_WORKER_CAPACITY; goto cleanup;
            }
            for (j = 0; j < report->matched; ++j)
                if (report->workers[j].task == task) {
                    result = OWNER_STAR_WORKER_MALFORMED; goto cleanup;
                }
            report->workers[report->matched++].task = pending;
            pending = 0;
        }
        cursor = task;
    }
    if (!report->scan_complete) { result = OWNER_STAR_WORKER_SCAN_LIMIT; goto cleanup; }
    report->stage = OWNER_STAR_STAGE_LEAVE;
    ops->scan_leave(ops->context);
    scanning = 0;
    result = sample(ops, limits, &clock, report);
    if (result) goto cleanup;

    for (i = 0; i < report->matched; ++i) {
        for (;;) {
            report->stage = OWNER_STAR_STAGE_EXIT;
            result = sample(ops, limits, &clock, report);
            if (result) goto cleanup;
            if (report->polls == limits->exit_polls) {
                result = OWNER_STAR_WORKER_POLL_LIMIT; goto cleanup;
            }
            ++report->polls;
            ++report->workers[i].polls;
            rc = ops->exit_state(ops->context, report->workers[i].task, &state);
            report->callback_rc = rc;
            if (!rc) {
                report->workers[i].last_state = state;
                report->workers[i].state_valid = 1;
            }
            result = sample(ops, limits, &clock, report);
            if (result) goto cleanup;
            if (rc) { result = OWNER_STAR_WORKER_CALLBACK; goto cleanup; }
            if (state == 0x10u || state == 0x20u) { ++report->completed; break; }
            if (state) { result = OWNER_STAR_WORKER_EXIT_STATE; goto cleanup; }
            if (report->polls == limits->exit_polls) {
                result = OWNER_STAR_WORKER_POLL_LIMIT; goto cleanup;
            }
            report->stage = OWNER_STAR_STAGE_PAUSE;
            result = sample(ops, limits, &clock, report);
            if (result) goto cleanup;
            ++report->pauses;
            rc = ops->pause(ops->context, limits->deadline_ns);
            report->callback_rc = rc;
            result = sample(ops, limits, &clock, report);
            if (result) goto cleanup;
            if (rc) { result = OWNER_STAR_WORKER_CALLBACK; goto cleanup; }
        }
    }
    result = OWNER_STAR_WORKER_BODIES_EXITED;

cleanup:
    if (scanning) ops->scan_leave(ops->context);
    if (pending) { ops->put(ops->context, pending); ++report->released; }
    for (i = report->matched; i; --i) {
        ops->put(ops->context, report->workers[i - 1].task);
        ++report->released;
    }
    if (!result) {
        report->stage = OWNER_STAR_STAGE_FINISH;
        result = sample(ops, limits, &clock, report);
    }
    report->result = result;
    return result;
}
