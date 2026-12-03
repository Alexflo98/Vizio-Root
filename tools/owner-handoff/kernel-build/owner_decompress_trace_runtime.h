/* SPDX-License-Identifier: MIT
 * Position-independent assembly breadcrumbs reading log_phys from OWNDCFG1.
 * r0 and r3 are scratch. Preserves r1/r2 and r4/r7/r8 boot arguments.
 * Skips cleanly when log_phys == 0.
 */
	.macro owner_decomp_load_phys, reg
	ldr	\reg, 998f
997:	add	\reg, pc, \reg
	ldr	\reg, [\reg, #8]
	b	999f
998:	.word	owner_decomp_cfg - (997b + 8)
999:
	.endm

	.macro owner_decomp_stage, phase
	owner_decomp_load_phys r0
	cmp	r0, #0
	beq	996f
	mov	r3, #\phase
	str	r3, [r0, #4]
	mrc	p15, 0, r3, c1, c0, 0
	tst	r3, #4
	mcrne	p15, 0, r0, c7, c10, 1
	dsb	sy
996:
	.endm
