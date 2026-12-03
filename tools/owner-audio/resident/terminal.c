/* SPDX-License-Identifier: MIT */
#include "terminal.h"
#include <stddef.h>

#define CHECK(name, condition) typedef char name[(condition) ? 1 : -1]
CHECK(word_is_32_bits, sizeof(unsigned int) == 4);
CHECK(pointer_is_32_bits, sizeof(void *) == 4);
CHECK(context_is_48_bytes, sizeof(struct owner_terminal_context) == 48);
CHECK(context_cookie_at_20, offsetof(struct owner_terminal_context, cookie) == 20);
CHECK(context_guards_at_24, offsetof(struct owner_terminal_context, guard_checks) == 24);
CHECK(context_result_at_40, offsetof(struct owner_terminal_context, result) == 40);
CHECK(lane_report_is_668_bytes, sizeof(struct owner_aproc_lane_stop_report) == 668);

struct owner_terminal_context owner_terminal_context
	__attribute__((section(".owner.context"), aligned(8)));
struct owner_aproc_lane_stop_report owner_terminal_report
	__attribute__((section(".owner.report"), aligned(8)));

/* Absolute symbol supplied by the linker; bytes/literal pinned by packaging.
 * r0=index,r1=value; returns1 accepted/0 rejected. Preserves r1/r4-r11/SP.
 * Reads APROC f0008904 before each accepted mailbox store. */
extern unsigned int owner_factory_mailbox_write(unsigned int, unsigned int);
extern void __aeabi_memclr8(void *, unsigned int);

static void mask_interrupts(void)
{
	unsigned int value;
	__asm__ volatile("mrs %0, cpsr\n\torr %0, %0, #0xc0\n\tmsr cpsr_c, %0"
		: "=&r"(value) : : "memory", "cc");
}

static void publication_barrier(void)
{
	unsigned int zero = 0;
	__asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(zero) : "memory");
}

__attribute__((noinline)) int owner_terminal_local_state(void)
{
	unsigned int cpsr, stack;
	__asm__ volatile("mrs %0, cpsr\n\tmov %1, sp"
		: "=&r"(cpsr), "=r"(stack) : : "memory");
	/* ARM IRQ, I+F masked, little-endian. A and flags are not reinterpreted. */
	return (cpsr & 0x2ffu) == 0xd2u && !(stack & 7u) &&
		stack >= OWNER_TERMINAL_STACK_BOTTOM && stack <= OWNER_TERMINAL_STACK_TOP;
}

static int context_valid(void *context)
{
	return context == &owner_terminal_context &&
		owner_terminal_context.magic == OWNER_TERMINAL_MAGIC &&
		owner_terminal_context.active == 1u;
}

int owner_terminal_guard(void *context)
{
	if (!owner_terminal_local_state() || !context_valid(context)) return -1;
	/* 12 mask IOs + 18*(5+polls) lane IOs + one final guard.
	 * This bounds software work only, never elapsed time or a stalled bus. */
	if (owner_terminal_context.guard_checks >= owner_terminal_context.guard_limit)
		return -1;
	++owner_terminal_context.guard_checks;
	return 0;
}

static int address_allowed(unsigned int address)
{
	return address == 0xf0008034u || address == 0xf0000000u ||
		address == 0xf0000c00u || address == 0xf0000c0cu ||
		address == 0xf0000e00u || address == 0xf0000e0cu ||
		address == 0xf0001000u || address == 0xf000100cu;
}

int owner_terminal_read(void *context, unsigned int address, unsigned int *value)
{
	unsigned int output = (unsigned int)value;
	if (!context_valid(context) || !address_allowed(address) || (output & 3u) ||
	    output < OWNER_TERMINAL_STACK_BOTTOM || output > OWNER_TERMINAL_STACK_TOP-4u)
		return -1;
	*value = *(volatile unsigned int *)address;
	return 0;
}

int owner_terminal_write(void *context, unsigned int address, unsigned int value)
{
	if (!context_valid(context) || !address_allowed(address)) return -1;
	*(volatile unsigned int *)address = value;
	return 0;
}

const struct owner_aproc_lane_stop_ops owner_terminal_ops = {
	&owner_terminal_context, owner_terminal_read, owner_terminal_write,
	owner_terminal_guard
};

void owner_terminal_main(unsigned int entry_cpsr)
{
	const volatile unsigned int *record = (const volatile unsigned int *)OWNER_TERMINAL_RECORD;
	unsigned int cookie;
	int result = OWNER_LANE_INVALID, state_before_mask;
	if (!owner_terminal_local_state()) owner_terminal_park();
	__aeabi_memclr8(&owner_terminal_context, sizeof(owner_terminal_context));
	__aeabi_memclr8(&owner_terminal_report, sizeof(owner_terminal_report));
	owner_terminal_context.magic = OWNER_TERMINAL_MAGIC;
	owner_terminal_context.entry_cpsr = entry_cpsr;
	owner_terminal_context.type = record[0];
	owner_terminal_context.command = record[1];
	owner_terminal_context.polls = record[2];
	cookie = record[3];
	owner_terminal_context.cookie = cookie;
	owner_terminal_context.phase = OWNER_TERMINAL_ENTERED;
	owner_terminal_context.result = result;
	/* No nonzero identity means no mailbox or lane operation at all. */
	if (!cookie) owner_terminal_park();
	if (owner_factory_mailbox_write(3u, 0u) != 1u) owner_terminal_park();
	publication_barrier();
	owner_terminal_context.phase = OWNER_TERMINAL_INVALIDATED;
	if (owner_terminal_context.type == 1u && owner_terminal_context.command == 3u &&
	    owner_terminal_context.polls && owner_terminal_context.polls <= OWNER_APROC_LANE_MAX_POLLS) {
		owner_terminal_context.guard_limit = 103u + 18u*owner_terminal_context.polls;
		owner_terminal_context.active = 1u;
		owner_terminal_context.phase = OWNER_TERMINAL_RUNNING;
		result = owner_aproc_stop_lane_requests(&owner_terminal_ops,
			owner_terminal_context.polls, &owner_terminal_report);
	}
	/* Never restore factory execution, including a partial/failed core attempt. */
	state_before_mask = owner_terminal_local_state();
	mask_interrupts();
	if (!owner_terminal_local_state() || owner_terminal_context.magic != OWNER_TERMINAL_MAGIC ||
	    owner_terminal_context.cookie != cookie) owner_terminal_park();
	/* Re-masking cannot erase evidence of exclusion loss after the final core
	 * guard. Keep the partial report, but do not publish REQUESTS_CLEAR. */
	if (!state_before_mask) result = OWNER_LANE_GUARD;
	owner_terminal_context.active = 0u;
	owner_terminal_context.result = result;
	owner_terminal_context.phase = OWNER_TERMINAL_RESULT;
	if (owner_factory_mailbox_write(4u, (unsigned int)result) != 1u) owner_terminal_park();
	publication_barrier();
	if (owner_factory_mailbox_write(3u, cookie) != 1u) owner_terminal_park();
	owner_terminal_park();
}
