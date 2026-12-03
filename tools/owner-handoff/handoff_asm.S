/* SPDX-License-Identifier: GPL-2.0 */
/*
 * handoff_asm.S — standalone ARMv7 MMU-off handoff stub (LAST RESORT, NOT wired
 * into the module by default).
 *
 * owner_handoff.c performs the MMU-off transition by reusing the kernel's own
 * identity-mapped reset code (soft_restart, or setup_mm_for_reboot + cpu_reset).
 * That is the correct approach for a loadable module, because a module cannot
 * easily place its own code in an identity mapping, and THIS stub turns the MMU
 * off itself — which only works if the stub is already running at an address
 * where virtual == physical (an identity mapping covers its page). If you enter
 * it at the module's ordinary kernel virtual address and it clears SCTLR.M, the
 * next instruction fetch is taken as a physical address and does not land on this
 * code. So this stub is usable ONLY if you first make its page identity-mapped
 * (e.g. relocate it into the kernel's idmap region, or add an identity mapping for
 * its physical range). It is provided for completeness and for the case where even
 * cpu_reset cannot be resolved.
 *
 * Preconditions when entered:
 *   - running with virtual == physical for this code (identity mapped),
 *   - caches already cleaned to DRAM by the caller (flush_cache_all + any outer/L2
 *     flush), so the zImage and this stub are coherent in RAM,
 *   - r0 = zImage entry physical address,
 *   - r1 = DTB physical address (0 to use the zImage's appended DTB).
 *
 * To build it into the module, make it multi-object (see README / Makefile) and
 * call it only after establishing the identity mapping for its page.
 *
 *   void handoff_trampoline(u32 zimage_phys, u32 dtb_phys);  // does not return
 */

#include <linux/linkage.h>

	.text
	.arm
	.align	2

ENTRY(handoff_trampoline)
	mov	r4, r0			@ r4 = zImage entry phys (preserve across CP15)
	mov	r5, r1			@ r5 = dtb phys
	cpsid	if			@ mask IRQ + FIQ

	dsb
	isb
	mrc	p15, 0, r0, c1, c0, 0	@ read SCTLR
	bic	r0, r0, #(1 << 0)	@ M  = 0  : MMU off
	bic	r0, r0, #(1 << 2)	@ C  = 0  : data/unified cache off
	bic	r0, r0, #(1 << 12)	@ I  = 0  : instruction cache off
	mcr	p15, 0, r0, c1, c0, 0	@ write SCTLR
	isb				@ ensure MMU/cache state change is in effect

	mov	r0, #0
	mcr	p15, 0, r0, c8, c7, 0	@ TLBIALL : invalidate entire unified TLB
	mcr	p15, 0, r0, c7, c5, 0	@ ICIALLU : invalidate entire instruction cache
	mcr	p15, 0, r0, c7, c5, 6	@ BPIALL  : invalidate branch predictor
	dsb
	isb

	mov	r0, #0			@ r0 = 0            (ARM boot protocol)
	mvn	r1, #0			@ r1 = 0xffffffff   (device-tree boot)
	mov	r2, r5			@ r2 = dtb phys     (0 => appended DTB)
	bx	r4			@ enter the zImage in ARM state; no return
ENDPROC(handoff_trampoline)
