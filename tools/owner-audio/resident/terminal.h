/* SPDX-License-Identifier: MIT */
/* Offline terminal-v1 resident ABI. No physical stop/visibility guarantee. */
#ifndef OWNER_APROC_TERMINAL_H
#define OWNER_APROC_TERMINAL_H

#include "../aproc_lane_stop.h"

#define OWNER_TERMINAL_ENTRY 0x01800000u
#define OWNER_TERMINAL_BYTES 0x00020000u
#define OWNER_TERMINAL_CONTEXT 0x01810000u
#define OWNER_TERMINAL_REPORT 0x01810100u
#define OWNER_TERMINAL_STACK_BOTTOM 0x0181e000u
#define OWNER_TERMINAL_STACK_TOP 0x01820000u
#define OWNER_TERMINAL_RECORD 0x0009dd9cu
#define OWNER_TERMINAL_MAGIC 0x54524d31u

enum owner_terminal_phase {
	OWNER_TERMINAL_ENTERED = 1, OWNER_TERMINAL_INVALIDATED,
	OWNER_TERMINAL_RUNNING, OWNER_TERMINAL_RESULT
};

/* Fixed 48-byte diagnostic record; no coherent host RAM visibility claimed.
 * Offsets: magic0, entry_cpsr4, type8, command12, polls16, cookie20,
 * guard_checks24, guard_limit28, active32, phase36, result40, reserved44. */
struct owner_terminal_context {
	unsigned int magic, entry_cpsr, type, command, polls, cookie;
	unsigned int guard_checks, guard_limit, active, phase;
	int result;
	unsigned int reserved;
};

extern struct owner_terminal_context owner_terminal_context;
extern struct owner_aproc_lane_stop_report owner_terminal_report;
extern const struct owner_aproc_lane_stop_ops owner_terminal_ops;

void owner_terminal_park(void) __attribute__((noreturn));
void owner_terminal_main(unsigned int entry_cpsr) __attribute__((noreturn));
int owner_terminal_local_state(void);
int owner_terminal_guard(void *context);
int owner_terminal_read(void *context, unsigned int address, unsigned int *value);
int owner_terminal_write(void *context, unsigned int address, unsigned int value);

#endif
