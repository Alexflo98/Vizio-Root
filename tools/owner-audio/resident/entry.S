/* SPDX-License-Identifier: MIT */
.syntax unified
.arch armv6
.arm
.section .text.entry,"ax",%progbits
.global owner_terminal_entry
.type owner_terminal_entry,%function
owner_terminal_entry:
	/* No stack, literal or data access before actual mode/endian validation. */
	mrs r12, cpsr
	orr r3, r12, #0xc0
	msr cpsr_c, r3
	mrs r3, cpsr
	tst r3, #0x200
	bne owner_terminal_park
	and r3, r3, #0xff
	cmp r3, #0xd2
	bne owner_terminal_park
	ldr sp, =__owner_stack_top
	mov r0, r12
	bl owner_terminal_main
	b owner_terminal_park
.size owner_terminal_entry, .-owner_terminal_entry
.ltorg

.section .text.park,"ax",%progbits
.global owner_terminal_park
.type owner_terminal_park,%function
owner_terminal_park:
	/* Register-only fallback; no exception return or restored factory state. */
	mrs r3, cpsr
	orr r3, r3, #0xc0
	msr cpsr_c, r3
.global owner_terminal_park_loop
.type owner_terminal_park_loop,%function
owner_terminal_park_loop:
	b owner_terminal_park_loop
.size owner_terminal_park_loop, .-owner_terminal_park_loop
.size owner_terminal_park, .-owner_terminal_park
.section .note.GNU-stack,"",%progbits
