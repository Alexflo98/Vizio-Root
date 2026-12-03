/* SPDX-License-Identifier: MIT */
#ifndef OWNER_TERMINAL_CLOCK_LINUX_H
#define OWNER_TERMINAL_CLOCK_LINUX_H
#include "terminal_clock.h"

enum owner_terminal_clock_stock_result {
    OWNER_TERMINAL_CLOCK_STOCK_WRONG_CPU = -100,
    OWNER_TERMINAL_CLOCK_STOCK_PROFILE = -101
};

/* Stock MG186 ARM32 resolver, called BEFORE terminal commitment. Caller already
 * holds the stock PM mutex and checked CPU0 affinity, and retains kernel/code/
 * state lifetime. The CPU check is one observation, not affinity or ownership.
 * Fresh-state preflight resolves four actual symbols and verifies the archived
 * addresses and selected function bytes. Preflight failures leave state fresh;
 * there is no automatic retry. After preflight, core prepare consumes the state
 * before reading the live selector or calling the cached-rate getter.
 *
 * Returns a core result, or STOCK_WRONG_CPU/STOCK_PROFILE. No counter read,
 * allocation, timer write, locking or terminal park is performed. Matching these
 * selected bytes is not full-kernel authentication or evidence of current
 * counter access, frequency accuracy, continuity or physical readiness.
 */
int owner_terminal_clock_prepare_stock(struct owner_terminal_clock *state);
#endif
