/* SPDX-License-Identifier: MIT */
#ifndef OWNER_TERMINAL_CLOCK_H
#define OWNER_TERMINAL_CLOCK_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

typedef uint64_t (*owner_terminal_counter_fn)(void);
typedef uint32_t (*owner_terminal_rate_fn)(void);
struct owner_terminal_clock_binding {
    owner_terminal_counter_fn const *selected_reader_slot;
    owner_terminal_rate_fn get_rate;
    owner_terminal_counter_fn physical_helpers[2];
};
enum owner_terminal_clock_phase {
    OWNER_TERMINAL_CLOCK_FRESH = 0,
    OWNER_TERMINAL_CLOCK_PREPARING,
    OWNER_TERMINAL_CLOCK_READY,
    OWNER_TERMINAL_CLOCK_ACTIVE,
    OWNER_TERMINAL_CLOCK_FAILED
};
enum owner_terminal_clock_result {
    OWNER_TERMINAL_CLOCK_OK = 0,
    OWNER_TERMINAL_CLOCK_INVALID = -1,
    OWNER_TERMINAL_CLOCK_SPENT = -2,
    OWNER_TERMINAL_CLOCK_UNSUPPORTED_READER = -3,
    OWNER_TERMINAL_CLOCK_ZERO_RATE = -4,
    OWNER_TERMINAL_CLOCK_NOT_PREPARED = -5,
    OWNER_TERMINAL_CLOCK_BACKWARD = -6,
    OWNER_TERMINAL_CLOCK_OVERFLOW = -7
};
struct owner_terminal_clock {
    enum owner_terminal_clock_phase phase;
    enum owner_terminal_clock_result result;
    owner_terminal_counter_fn reader;
    uint32_t rate_hz;
    unsigned int sample_valid;
    uint64_t epoch_ticks, last_ticks, last_ns;
};

/*
 * Caller zero-initializes state ONCE, exclusively owns it, and provides valid,
 * distinct, nonoverlapping objects. The binding, slot and getter are real stock
 * objects already resolved and bound to the reviewed stock profile by the caller,
 * under PM exclusion/CPU0 affinity. The two distinct supported helpers must be
 * the exact reviewed physical CP15 leaves, not arbitrary substitute functions.
 * This core does not resolve addresses, verify code, establish ownership/access,
 * or certify that the supplied stock profile is the currently running kernel.
 *
 * Invalid argument structure and spent prepare preserve all state and perform no
 * slot read or callback. Admitted prepare consumes state BEFORE loading the slot;
 * a null/unknown selected reader fails without calling the getter. Otherwise it
 * freezes that function and the getter's nonzero cached Hz before terminal entry.
 * No hardcoded frequency, CNTFRQ equality requirement, reset or reprepare exists.
 * READY means a software binding only, never physical readiness or launch approval.
 *
 * now_ns is an aggregate-compatible callback. It calls only the frozen function;
 * no later slot/getter/binding reads occur. First sample establishes one epoch.
 * Strict raw backward/reset/wrap and delta*1e9 overflow poison the state. Output
 * and all last-valid sample fields remain unchanged on failure. Failed states
 * return the latched cause without another read. Invalid output/state pointers
 * and calls before preparation perform no read and preserve state/output.
 * Equal ticks are allowed. Successful ns = floor((ticks-epoch)*1e9/rate_hz).
 * Integer/tick resolution and a frozen counter do not provide a hard wall-time
 * bound. No modular wrap forgiveness or changing conversion rate is permitted.
 *
 * Terminal caller must retain code/data and CPU0/PM exclusion, with the normal
 * initialized stock privilege/counter access state. Reader must be bounded and
 * nonblocking with IRQ/FIQ/scheduling unavailable. The actual stock uint64 leaf
 * cannot report an access error: this adapter cannot catch traps or interrupt
 * stalls, prove frequency accuracy/continuity, exclude secure-world changes, or
 * observe a complete hidden wrap between samples. It supplies no IO backend,
 * timer programming, retries, resource release, terminal park or recovery action.
 */
enum owner_terminal_clock_result owner_terminal_clock_prepare(
    struct owner_terminal_clock *state,
    const struct owner_terminal_clock_binding *binding);
int owner_terminal_clock_now_ns(void *context, uint64_t *value);
#endif
