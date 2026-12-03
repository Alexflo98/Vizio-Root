/* SPDX-License-Identifier: MIT */
#include "terminal_clock.h"
#ifdef __KERNEL__
#include <linux/compiler.h>
#include <linux/math64.h>
#endif

static enum owner_terminal_clock_result fail(struct owner_terminal_clock *s,
    enum owner_terminal_clock_result result)
{
    s->phase = OWNER_TERMINAL_CLOCK_FAILED;
    s->result = result;
    return result;
}

enum owner_terminal_clock_result owner_terminal_clock_prepare(
    struct owner_terminal_clock *s,
    const struct owner_terminal_clock_binding *b)
{
    owner_terminal_counter_fn selected;
    if (!s || !b || !b->selected_reader_slot || !b->get_rate ||
        !b->physical_helpers[0] || !b->physical_helpers[1] ||
        b->physical_helpers[0] == b->physical_helpers[1])
        return OWNER_TERMINAL_CLOCK_INVALID;
    if (s->phase != OWNER_TERMINAL_CLOCK_FRESH)
        return OWNER_TERMINAL_CLOCK_SPENT;
    s->phase = OWNER_TERMINAL_CLOCK_PREPARING;
    s->result = OWNER_TERMINAL_CLOCK_OK;
#ifdef __KERNEL__
    selected = ACCESS_ONCE(*b->selected_reader_slot);
#else
    selected = *(owner_terminal_counter_fn const volatile *)b->selected_reader_slot;
#endif
    s->reader = selected;
    if (!selected || (selected != b->physical_helpers[0] &&
                      selected != b->physical_helpers[1]))
        return fail(s, OWNER_TERMINAL_CLOCK_UNSUPPORTED_READER);
    s->rate_hz = b->get_rate();
    if (!s->rate_hz) return fail(s, OWNER_TERMINAL_CLOCK_ZERO_RATE);
    s->phase = OWNER_TERMINAL_CLOCK_READY;
    return OWNER_TERMINAL_CLOCK_OK;
}

int owner_terminal_clock_now_ns(void *context, uint64_t *value)
{
    struct owner_terminal_clock *s = context;
    uint64_t ticks, delta, ns;
    if (!s || !value) return OWNER_TERMINAL_CLOCK_INVALID;
    if (s->phase == OWNER_TERMINAL_CLOCK_FAILED) return s->result;
    if (s->phase != OWNER_TERMINAL_CLOCK_READY && s->phase != OWNER_TERMINAL_CLOCK_ACTIVE)
        return OWNER_TERMINAL_CLOCK_NOT_PREPARED;
    ticks = s->reader();
    if (!s->sample_valid) {
        s->epoch_ticks = s->last_ticks = ticks;
        s->last_ns = *value = 0;
        s->sample_valid = 1;
        s->phase = OWNER_TERMINAL_CLOCK_ACTIVE;
        return OWNER_TERMINAL_CLOCK_OK;
    }
    if (ticks < s->last_ticks) return fail(s, OWNER_TERMINAL_CLOCK_BACKWARD);
    delta = ticks - s->epoch_ticks;
    if (delta > (~0ull / 1000000000ull))
        return fail(s, OWNER_TERMINAL_CLOCK_OVERFLOW);
    ns = delta * 1000000000ull;
#ifdef __KERNEL__
    ns = div_u64(ns, s->rate_hz);
#else
    ns /= s->rate_hz;
#endif
    s->last_ticks = ticks;
    s->last_ns = *value = ns;
    return OWNER_TERMINAL_CLOCK_OK;
}
