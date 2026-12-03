/* SPDX-License-Identifier: MIT */
/* Exact byte-count EABI helpers. No stack, imports or data outside arguments. */
.syntax unified
.arch armv6
.arm
.section .text.runtime,"ax",%progbits
.global __aeabi_memclr8
.type __aeabi_memclr8,%function
__aeabi_memclr8:
	mov r2, #0
1:
	cmp r1, #4
	blo 2f
	str r2, [r0], #4
	sub r1, r1, #4
	b 1b
2:
	cmp r1, #0
	bxeq lr
	strb r2, [r0], #1
	sub r1, r1, #1
	b 2b
.size __aeabi_memclr8, .-__aeabi_memclr8

.global __aeabi_memcpy4
.type __aeabi_memcpy4,%function
__aeabi_memcpy4:
1:
	cmp r2, #4
	blo 2f
	ldr r3, [r1], #4
	str r3, [r0], #4
	sub r2, r2, #4
	b 1b
2:
	cmp r2, #0
	bxeq lr
	ldrb r3, [r1], #1
	strb r3, [r0], #1
	sub r2, r2, #1
	b 2b
.size __aeabi_memcpy4, .-__aeabi_memcpy4
.section .note.GNU-stack,"",%progbits
