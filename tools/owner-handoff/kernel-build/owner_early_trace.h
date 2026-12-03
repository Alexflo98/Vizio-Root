/* Diagnostic-only MG186 ARM entry tracing at a fixed physical RAM base.
 * The decompressor passes a held log allocation in r3 and OWNR in r12.
 * Early page tables give that allocation its normal kernel linear address.
 */
#if (CONFIG_PHYS_OFFSET != 0 && CONFIG_PHYS_OFFSET != 0x01000000) || defined(CONFIG_ARM_LPAE) || defined(CONFIG_THUMB2_KERNEL) || defined(CONFIG_ARM_PATCH_PHYS_VIRT)
#error "MG186 entry tracing requires the verified ARM short-descriptor configuration"
#endif
	.macro owner_early_stage, phase, addr=r3, tmp=r0, mapped=0
	.if \mapped
	ldr \addr, =owner_early_log_phys
	.else
	ldr \addr, =(owner_early_log_phys - PAGE_OFFSET + PLAT_PHYS_OFFSET)
	.endif
	ldr \addr, [\addr]
	cmp \addr, #0
	beq .Lowner_skip\@
	.if \mapped
	sub \addr, \addr, #PLAT_PHYS_OFFSET
	add \addr, \addr, #PAGE_OFFSET
	.endif
	mov \tmp, #\phase
	str \tmp, [\addr, #4]
	mrc p15, 0, \tmp, c1, c0, 0
	tst \tmp, #4
	mcrne p15, 0, \addr, c7, c10, 1
	dsb sy
.Lowner_skip\@:
	.endm
