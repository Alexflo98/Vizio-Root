/* Assembly breadcrumbs for the per-boot MG186 diagnostic image.
 * r0 and r3 are scratch. Preserve r1/r2 and the r4/r7/r8 boot arguments.
 */
#ifndef OWNER_DECOMP_LOG_PHYS
#error "Set OWNER_DECOMP_LOG_PHYS to this boot's held log allocation"
#endif
	.macro owner_decomp_stage, phase
	movw r0, #(OWNER_DECOMP_LOG_PHYS & 0xffff)
	movt r0, #(OWNER_DECOMP_LOG_PHYS >> 16)
	mov r3, #\phase
	str r3, [r0, #4]
	mrc p15, 0, r3, c1, c0, 0
	tst r3, #4
	mcrne p15, 0, r0, c7, c10, 1
	dsb sy
	.endm
