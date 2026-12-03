/* SPDX-License-Identifier: MIT
 * Owner-only read protocol v1 for one pinned prepared APROC payload.
 * Place exactly 64 bytes at 0xd70c, replacing the type1/command1 callback.
 * Its existing literal at 0xdef8 contains command-record address 0x9dd9c.
 * Request: arg1=aligned approved address, arg2=nonzero unique cookie.
 * Reply words3..4: cookie, value. Commit cookie last; words5..6 are untouched.
 * This deliberately changes the factory four-word read protocol. It requires
 * a matching owner host and exclusive ownership of both request channels.
 * No target whitelist, timeout, fault recovery or physical bus proof is here.
 */
.syntax unified
.arch armv6
.arm
.section .text.owner_aproc_read_v1,"ax",%progbits
.balign 4
.global owner_aproc_read_v1
.type owner_aproc_read_v1,%function
/* This is a fixed-address replacement, not a relocatable callable object.
 * Encode BL to the pinned helper explicitly; ELF R_ARM_CALL interworking
 * relocations must not be copied unlinked into the prepared image. */
owner_aproc_read_v1:
.Lentry:
	ldr r0, [pc, #0x7e4]
	push {r4, r5, r6, lr}
	ldmib r0, {r3, r4, r5}
	mov r0, #3
	mov r1, #0
	.inst 0xebffcad2 /* bl 0x270 from 0xd720 */
	/* Pinned helper preserves r1=0, and reads 0xf0008904 before its store. */
	mcr p15, 0, r1, c7, c10, 4
	ldr r1, [r4]
	mov r0, #4
	.inst 0xebffcace /* bl 0x270 from 0xd730 */
	mov r0, #0
	mcr p15, 0, r0, c7, c10, 4
	mov r1, r5
	mov r0, #3
	pop {r4, r5, r6, lr}
	b .Lentry + (0x270 - 0xd70c)
.size owner_aproc_read_v1, .-owner_aproc_read_v1
