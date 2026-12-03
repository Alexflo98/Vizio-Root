// SPDX-License-Identifier: GPL-2.0
/*
 * owner_handoff.c — warm handoff to an owner-built ARM zImage, MG186 / V505-G9.
 *
 * Launches the owner kernel FROM the running, rooted stock kernel (Linux 3.18.25,
 * ARM, SMP). It does NOT touch U-Boot, the enforcement fuse, or any flash/eMMC
 * slot. Nothing is written to persistent storage; recovery from any failure is a
 * power cycle. See docs/mg186-path-a-warm-handoff-design.md for the rationale and
 * docs/mg186-b1-b2-static-gates.md for why persistence is out of scope.
 *
 * Mechanism (CONFIG_KEXEC is compiled out on this kernel, so we relocate-and-jump
 * ourselves):
 *   1. read the owner zImage into a physically-contiguous staging buffer,
 *   2. build a tiny MMU-off register-setup shim (ARM, position-independent),
 *   3. park the secondary CPUs, mask interrupts,
 *   4. soft_restart(shim_phys): the kernel flushes caches + turns the MMU off and
 *      branches to the shim, which sets r0/r1/r2 per the ARM boot protocol and
 *      jumps to the zImage. The zImage self-decompresses to 0x8000 (overwriting the
 *      now-abandoned stock kernel) and boots. We never return.
 *
 * SAFETY GATE: the jump only happens with module param `arm=1`. Loaded with the
 * default `arm=0` this module is a *dry run*: it resolves the needed symbols,
 * performs the 4 MB contiguous allocation, loads and sanity-checks the image, then
 * frees everything and refuses to load (-EAGAIN). Use the dry run to answer the
 * live open-questions in the design doc without any jump.
 *
 * Built for the Linux 3.18 ARM API and tested through CPU offlining on V505-G9.
 * New-kernel startup is under diagnosis. Treat every live step as potentially
 * a hang-until-reset; the optional watchdog was tested separately.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/mm.h>
#include <linux/gfp.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/kallsyms.h>
#include <linux/cpu.h>
#include <linux/cpumask.h>
#include <linux/sched.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/highmem.h>
#include <linux/kdebug.h>
#include <linux/notifier.h>
#include <asm/cacheflush.h>
#include <asm/irqflags.h>

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MG186 warm handoff to an owner-built ARM zImage (power-cycle recoverable)");

static char *image = "/lib/owner/zImage-with-stock-dtb";   /* owner zImage, sha256 ea3f2d6c... */
module_param(image, charp, 0444);
MODULE_PARM_DESC(image, "path to the owner zImage (with appended DTB)");

static ulong dtb_phys;                 /* 0 => rely on the zImage's appended DTB */
module_param(dtb_phys, ulong, 0444);
MODULE_PARM_DESC(dtb_phys, "physical DTB address for r2, or 0 to use the appended DTB");

static bool arm;                       /* must be 1 to actually jump */
module_param(arm, bool, 0444);
MODULE_PARM_DESC(arm, "set 1 to perform the handoff jump; 0 = safe dry run only");

/* Let a remote log reader drain each handoff checkpoint before execution stops. */
static unsigned int trace_pause_ms;
module_param(trace_pause_ms, uint, 0444);
MODULE_PARM_DESC(trace_pause_ms, "pause at handoff checkpoints, 0..5000 ms (default 0)");

static void trace_checkpoint(const char *stage)
{
	pr_emerg("owner_handoff: checkpoint %s\n", stage);
	if (trace_pause_ms)
		msleep(trace_pause_ms);
}

/* The caller must hold this 64 KiB RAM allocation through the handoff. */
static ulong bootlog_phys;
module_param(bootlog_phys, ulong, 0444);
MODULE_PARM_DESC(bootlog_phys, "physical address of an allocated 64 KiB boot-log buffer");
static bool watchdog_reset;
module_param(watchdog_reset, bool, 0444);
MODULE_PARM_DESC(watchdog_reset, "arm the factory timed-reset routine before jumping");
static void __iomem *watchdog_map;
static u32 *handoff_log_page;
static unsigned int trace_reset;
module_param(trace_reset, uint, 0444);
MODULE_PARM_DESC(trace_reset, "0: stock reset, 1: traced reset, 2: MMU-off stub, 3: assembly tail, 4: single-flush assembly tail");
static pgd_t *reset_pgd;
static struct mm_struct *reset_init_mm;
static void (*p_cpu_proc_fin)(void);
static u32 reset_stub_phys;
static bool die_trace_registered;
struct owner_fault_info {
	int (*fn)(unsigned long, unsigned int, struct pt_regs *);
	int sig, code;
	const char *name;
};
static struct owner_fault_info *data_faults, *instruction_faults;
static struct owner_fault_info saved_data_faults[32], saved_instruction_faults[32];
static bool fault_tables_hooked;

static void record_handoff_stage(u32 stage)
{
	if (!handoff_log_page)
		return;
	handoff_log_page[0] = 0x3152444c; /* LDR1, while still in the stock kernel */
	handoff_log_page[1] = stage;
	asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(handoff_log_page[2]));
	asm volatile("mrc p15, 0, %0, c2, c0, 1" : "=r"(handoff_log_page[3]));
	asm volatile("mrc p15, 0, %0, c2, c0, 2" : "=r"(handoff_log_page[4]));
	asm volatile("mrc p15, 0, %0, c3, c0, 0" : "=r"(handoff_log_page[5]));
	asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(handoff_log_page[6]));
	asm volatile("mrs %0, cpsr" : "=r"(handoff_log_page[7]));
	handoff_log_page[11] = trace_reset;
	handoff_log_page[12] = reset_stub_phys;
	handoff_log_page[13] = (unsigned long)&handoff_log_page;
	asm volatile("mov %0, r8" : "=r"(handoff_log_page[14]));
	asm volatile("mov %0, lr" : "=r"(handoff_log_page[15]));
	if (handoff_log_page[6] & (1U << 2))
		__cpuc_flush_dcache_area(handoff_log_page, 64);
	dsb();
}

static int trace_die(struct notifier_block *nb, unsigned long event, void *data)
{
	struct die_args *args = data;
	if (!handoff_log_page)
		return NOTIFY_DONE;
	handoff_log_page[0] = 0x31544c46; /* FLT1 */
	handoff_log_page[1] = args->err;
	handoff_log_page[2] = args->regs->ARM_pc;
	handoff_log_page[3] = args->regs->ARM_lr;
	asm volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(handoff_log_page[4]));
	asm volatile("mrc p15, 0, %0, c6, c0, 2" : "=r"(handoff_log_page[5]));
	asm volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(handoff_log_page[6]));
	asm volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(handoff_log_page[7]));
	__cpuc_flush_dcache_area(handoff_log_page, 64);
	dsb();
	return NOTIFY_DONE;
}
static struct notifier_block die_trace = {
	.notifier_call = trace_die,
	.priority = 0x7fffffff,
};

static __noreturn int capture_abort(unsigned long address, unsigned int status,
	struct pt_regs *regs, u32 magic)
{
	u32 previous = handoff_log_page[1];
	handoff_log_page[0] = magic;
	handoff_log_page[1] = status;
	handoff_log_page[2] = regs->ARM_pc;
	handoff_log_page[3] = address;
	handoff_log_page[4] = regs->ARM_lr;
	handoff_log_page[5] = regs->ARM_sp;
	handoff_log_page[6] = regs->ARM_cpsr;
	handoff_log_page[7] = previous;
	__cpuc_flush_dcache_area(handoff_log_page, 128);
	dsb();
	writel(0x7fff0000U, watchdog_map + 0x104);
	writel(1, watchdog_map + 0x100);
	dsb();
	for (;;)
		cpu_relax();
}
static int capture_data_abort(unsigned long addr, unsigned int fsr, struct pt_regs *regs)
{
	return capture_abort(addr, fsr, regs, 0x31424144); /* DAB1 */
}
static int capture_prefetch_abort(unsigned long addr, unsigned int fsr, struct pt_regs *regs)
{
	return capture_abort(addr, fsr, regs, 0x31424150); /* PAB1 */
}
static void hook_abort_tables(void)
{
	unsigned int i;
	memcpy(saved_data_faults, data_faults, sizeof(saved_data_faults));
	memcpy(saved_instruction_faults, instruction_faults, sizeof(saved_instruction_faults));
	for (i = 0; i < 32; ++i) {
		data_faults[i].fn = capture_data_abort;
		instruction_faults[i].fn = capture_prefetch_abort;
	}
	fault_tables_hooked = true;
	__cpuc_flush_dcache_area(data_faults, sizeof(saved_data_faults));
	__cpuc_flush_dcache_area(instruction_faults, sizeof(saved_instruction_faults));
	dsb();
}
static void restore_abort_tables(void)
{
	if (!fault_tables_hooked)
		return;
	memcpy(data_faults, saved_data_faults, sizeof(saved_data_faults));
	memcpy(instruction_faults, saved_instruction_faults, sizeof(saved_instruction_faults));
	fault_tables_hooked = false;
}

/* ---- resolved kernel symbols (not all are exported to modules in 3.18) ---- */
typedef void (*soft_restart_fn)(unsigned long);
typedef void (*phys_reset_fn)(unsigned long);        /* cpu_reset, called at its phys addr */
static soft_restart_fn       p_soft_restart;         /* preferred one-shot primitive       */
static void (*p_setup_mm_for_reboot)(void);          /* fallback: switch to idmap           */
static void (*p_flush_cache_all)(void);              /* fallback: clean+invalidate L1       */
static unsigned long         sym_cpu_reset;          /* fallback: addr of cpu_reset (asm)   */
static int  (*p_disable_nonboot_cpus)(void);
static int  (*p_cpu_down)(unsigned int);

/*
 * We need a way to turn the MMU off and branch to a physical address. Two routes,
 * in order of preference, both reusing the kernel's own identity-mapped reset code
 * (a loadable module cannot easily identity-map a from-scratch trampoline of its
 * own — see handoff_asm.S and the README):
 *   1. soft_restart(addr)                       — the whole teardown in one call.
 *   2. setup_mm_for_reboot(); flush_cache_all(); cpu_reset(phys addr)
 *      — replicates __soft_restart() using the idmap-resident cpu_reset for the
 *        actual MMU-off; cpu_reset turns the MMU off then branches, so the target
 *        (our shim) is reached flat/physical.
 */
static int resolve_syms(void)
{
	if (trace_reset) {
		pgd_t **table = (void *)kallsyms_lookup_name("idmap_pgd");
		reset_init_mm = (void *)kallsyms_lookup_name("init_mm");
		p_cpu_proc_fin = (void *)kallsyms_lookup_name("cpu_v7_proc_fin");
		if (!table || !*table || !reset_init_mm || !p_cpu_proc_fin || !bootlog_phys)
			return -ENOSYS;
		reset_pgd = *table;
		data_faults = (void *)kallsyms_lookup_name("fsr_info");
		instruction_faults = (void *)kallsyms_lookup_name("ifsr_info");
		if (!data_faults || !instruction_faults || !watchdog_reset)
			return -ENOSYS;
		pr_info("owner_handoff: trace idmap=%pK kernel_pgd=%pK\n",
			reset_pgd, reset_init_mm->pgd);
	}
	if (watchdog_reset) {
		void __iomem **map = (void *)kallsyms_lookup_name("pPdwncIoMap");
		if (!map || !*map)
			return -ENOSYS;
		watchdog_map = *map;
	}
	p_soft_restart        = (soft_restart_fn)kallsyms_lookup_name("soft_restart");
	p_setup_mm_for_reboot = (void *)kallsyms_lookup_name("setup_mm_for_reboot");
	p_flush_cache_all     = (void *)kallsyms_lookup_name("flush_cache_all");
	sym_cpu_reset         = kallsyms_lookup_name("cpu_reset");
	if (trace_reset) {
		p_flush_cache_all = (void *)kallsyms_lookup_name("v7_flush_kern_cache_all");
		sym_cpu_reset = kallsyms_lookup_name("cpu_v7_reset");
		if (!p_setup_mm_for_reboot || !p_flush_cache_all || !sym_cpu_reset)
			return -ENOSYS;
	}

	if (!p_soft_restart && !(p_setup_mm_for_reboot && sym_cpu_reset)) {
		pr_err("owner_handoff: no usable MMU-off primitive (need soft_restart, or setup_mm_for_reboot+cpu_reset)\n");
		return -ENOSYS;
	}
	/* Prefer disable_nonboot_cpus(); fall back to a cpu_down() loop. */
	p_disable_nonboot_cpus = (void *)kallsyms_lookup_name("disable_nonboot_cpus");
	p_cpu_down             = (void *)kallsyms_lookup_name("cpu_down");
	if (!p_disable_nonboot_cpus && !p_cpu_down) {
		pr_err("owner_handoff: no CPU-offline primitive found\n");
		return -ENOSYS;
	}
	pr_info("owner_handoff: soft_restart=%pK setup_mm_for_reboot=%pK cpu_reset=0x%08lx flush_cache_all=%pK\n",
		p_soft_restart, p_setup_mm_for_reboot, sym_cpu_reset, p_flush_cache_all);
	pr_info("owner_handoff: disable_nonboot_cpus=%pK cpu_down=%pK  (jump route: %s)\n",
		p_disable_nonboot_cpus, p_cpu_down,
		p_soft_restart ? "soft_restart" : "cpu_reset fallback");
	return 0;
}

/* The idmap predates module loading. Copy only mappings needed by this trace. */
static void trace_map_range(unsigned long start, unsigned long length)
{
	unsigned long first = pgd_index(start);
	unsigned long last = pgd_index(start + length - 1);
	unsigned long i;
	for (i = first; i <= last; ++i)
		memcpy(reset_pgd + i, (char *)reset_init_mm->pgd + i * sizeof(pgd_t),
			sizeof(pgd_t));
	__cpuc_flush_dcache_area(reset_pgd + first,
		(last - first + 1) * sizeof(pgd_t));
	dsb();
}

static void prepare_trace_reset(void)
{
	unsigned long stack_address = (unsigned long)&stack_address;
	trace_map_range((unsigned long)THIS_MODULE->module_core, THIS_MODULE->core_size);
	trace_map_range((unsigned long)THIS_MODULE->module_init, THIS_MODULE->init_size);
	trace_map_range((unsigned long)handoff_log_page, PAGE_SIZE);
	trace_map_range(stack_address & ~(THREAD_SIZE - 1), THREAD_SIZE);
	if (trace_reset >= 2) {
		u32 *entries = (u32 *)reset_pgd;
		/* Use the same Normal-memory attributes as the running kernel text. */
		u32 descriptor = entries[sym_cpu_reset >> 20];
		entries[reset_stub_phys >> 20] =
			(reset_stub_phys & 0xfff00000) | (descriptor & 0xfffff);
		entries[bootlog_phys >> 20] =
			(bootlog_phys & 0xfff00000) | (descriptor & 0xfffff);
		__cpuc_flush_dcache_area(reset_pgd, PTRS_PER_PGD * sizeof(pgd_t));
		dsb();
	}
}

/*
 * No C-generated accesses or function returns after the final cache flush.
 * r4-r8 survive the verified factory cache/finish routines. The stack is used
 * only inside those routines, before their final return. The argument block is
 * consumed before cache shutdown; this entry never returns to its C caller.
 */
extern void __noreturn owner_reset_finish(const u32 *args);
asm(".pushsection .text, \"ax\"\n"
    ".align 2\n"
    ".type owner_reset_finish, %function\n"
    "owner_reset_finish:\n"
    "ldmia r0, {r4-r9}\n" /* shim, stub, virtual log, flush, finish, skip flush */
    "mov r0, #120\n"
    "str r0, [r6, #4]\n"
    "str r4, [r6, #32]\n"
    "str r5, [r6, #36]\n"
    "str r7, [r6, #40]\n"
    "str r8, [r6, #44]\n"
    "mcr p15, 0, r6, c7, c10, 1\n"
    "add r0, r6, #32\n"
    "mcr p15, 0, r0, c7, c10, 1\n"
    "dsb sy\n"
    "blx r7\n"
    "mov r0, #121\n"
    "str r0, [r6, #4]\n"
    "mcr p15, 0, r6, c7, c10, 1\n"
    "dsb sy\n"
    "blx r8\n"
    "mrc p15, 0, r0, c1, c0, 0\n"
    "str r0, [r6, #24]\n"
    "mov r0, #122\n"
    "str r0, [r6, #4]\n"
    "dsb sy\n"
    "mov r0, #123\n"
    "str r0, [r6, #4]\n"
    "cmp r9, #0\n"
    "blxeq r7\n"
    "mrc p15, 0, r0, c1, c0, 0\n"
    "str r0, [r6, #24]\n"
    "mov r0, #115\n"
    "str r0, [r6, #4]\n"
    "dsb sy\n"
    "mov r0, #116\n"
    "str r0, [r6, #4]\n"
    "dsb sy\n"
    "mov r0, r4\n"
    "bx r5\n"
    ".size owner_reset_finish, .-owner_reset_finish\n"
    ".popsection\n");

/* Turn the MMU off and branch to shim_phys. Does not return. */
static void do_handoff_jump(u32 shim_phys)
{
	if (trace_reset) {
		phys_reset_fn phys_reset = (void *)virt_to_phys((void *)sym_cpu_reset);
		u32 tail_args[6] = { shim_phys, reset_stub_phys,
			(u32)handoff_log_page, (u32)p_flush_cache_all, (u32)p_cpu_proc_fin,
			trace_reset == 4 };
		if (trace_reset >= 2)
			phys_reset = (void *)(unsigned long)reset_stub_phys;
		record_handoff_stage(110);
		p_setup_mm_for_reboot();
		record_handoff_stage(111);
		if (trace_reset >= 3)
			owner_reset_finish(tail_args);
		p_flush_cache_all();
		p_cpu_proc_fin();
		p_flush_cache_all();
		record_handoff_stage(114);
		if (trace_reset == 2) {
			unsigned int i;
			volatile u32 *identity_code = (void *)(unsigned long)reset_stub_phys;
			handoff_log_page[8] = reset_stub_phys;
			handoff_log_page[9] = ((u32 *)reset_pgd)[reset_stub_phys >> 20];
			handoff_log_page[10] = ((u32 *)reset_pgd)[bootlog_phys >> 20];
			for (i = 0; i < 16; ++i)
				handoff_log_page[16 + i] = identity_code[i];
			dsb();
		}
		phys_reset(shim_phys);
	} else if (p_soft_restart) {
		p_soft_restart(shim_phys);
	} else {
		phys_reset_fn phys_reset;

		p_setup_mm_for_reboot();                 /* switch to idmap (flat + kernel) */
		if (p_flush_cache_all)
			p_flush_cache_all();             /* clean+invalidate L1 to DRAM     */
		/* cpu_reset lives in .idmap.text; call it at its physical address.     */
		phys_reset = (phys_reset_fn)(unsigned long)virt_to_phys((void *)sym_cpu_reset);
		phys_reset(shim_phys);                   /* MMU off, then bx shim_phys      */
	}
}

/* Read the whole file at `path` into a kmalloc'd buffer; caller frees. 3.18 API. */
static int read_file(const char *path, void **out, size_t *out_len)
{
	struct file *f;
	loff_t pos = 0, size;
	void *buf;
	int ret;

	f = filp_open(path, O_RDONLY, 0);
	if (IS_ERR(f))
		return PTR_ERR(f);

	size = i_size_read(file_inode(f));
	if (size <= 0 || size > (64 << 20)) {        /* sanity bound */
		ret = -EINVAL;
		goto out;
	}
	buf = vmalloc(size);
	if (!buf) {
		ret = -ENOMEM;
		goto out;
	}
	while (pos < size) {
		/* 3.18: int kernel_read(struct file *, loff_t, char *, unsigned long) */
		ret = kernel_read(f, pos, (char *)buf + pos, size - pos);
		if (ret < 0) {
			vfree(buf);
			goto out;
		}
		if (ret == 0)
			break;
		pos += ret;
	}
	*out = buf;
	*out_len = (size_t)pos;
	ret = 0;
out:
	filp_close(f, NULL);
	return ret;
}

/* zImage magic lives at byte offset 0x24 (little-endian 0x016f2818). */
static bool looks_like_zimage(const void *img, size_t len)
{
	const u32 *w = img;
	if (len < 0x30)
		return false;
	return w[0x24 / 4] == 0x016f2818;
}

/*
 * MMU-off register-setup shim (ARM, position-independent). Default form:
 *   mov r0,#0 ; mvn r1,#0 ; ldr r2,[pc,#0] ; ldr pc,[pc,#0] ; .word dtb ; .word zImage
 * Entered by soft_restart() with the MMU already off; sets the ARM boot protocol
 * registers (r0=0, r1=~0 for DT, r2=dtb) and branches to the zImage entry.
 */
#define SHIM_WORDS 14
static void build_shim(u32 shim[SHIM_WORDS], u32 zimage_phys, u32 dtb)
{
	if (bootlog_phys) {
		/* Record SHM1 and stage 1 after the MMU is disabled. */
		shim[0] = 0xe3a00000;  /* mov r0, #0 */
		shim[1] = 0xe3e01000;  /* mvn r1, #0 */
		shim[2] = 0xe59f2018;  /* ldr r2, [pc, #24] -> dtb */
		shim[3] = 0xe59f3018;  /* ldr r3, [pc, #24] -> log buffer */
		shim[4] = 0xe59fc018;  /* ldr ip, [pc, #24] -> SHM1 */
		shim[5] = 0xe583c000;  /* str ip, [r3] */
		shim[6] = 0xe3a0c001;  /* mov ip, #1 */
		shim[7] = 0xe583c004;  /* str ip, [r3, #4] */
		shim[8] = 0xf57ff04f;  /* dsb sy */
		shim[9] = 0xe59ff008;  /* ldr pc, [pc, #8] -> zImage */
		shim[10] = dtb;
		shim[11] = bootlog_phys;
		shim[12] = 0x314d4853;
		shim[13] = zimage_phys;
		return;
	}

	shim[0] = 0xe3a00000;   /* mov r0, #0            */
	shim[1] = 0xe3e01000;   /* mvn r1, #0  (0xffffffff, device-tree boot) */
	shim[2] = 0xe59f2000;   /* ldr r2, [pc, #0]  -> shim[4] (dtb)         */
	shim[3] = 0xe59ff000;   /* ldr pc, [pc, #0]  -> shim[5] (zImage)      */
	shim[4] = dtb;          /* .word dtb_phys                             */
	shim[5] = zimage_phys;  /* .word zImage entry phys                    */
}

/*
 * Scatter-gather MMU-off ARMv7 shim: copies page_count 4 KiB pages listed at
 * list_phys sequentially to dst_phys in 32-byte bursts (ldmia/stmia),
 * invalidates I-cache, sets r0/r1/r2 per ARM DT boot protocol, and branches
 * to dst_phys. Used whenever DMA order-10 is fragmented so handoff works
 * reliably at any TV uptime without rebooting.
 */
static void build_sg_shim(u32 *shim, u32 list_phys, u32 dst_phys, u32 page_count, u32 dtb)
{
	shim[0]  = 0xe59f4044;  /* ldr   r4, [pc, #68] -> shim[19] (list_phys)  */
	shim[1]  = 0xe59f5044;  /* ldr   r5, [pc, #68] -> shim[20] (dst_phys)   */
	shim[2]  = 0xe59f6044;  /* ldr   r6, [pc, #68] -> shim[21] (page_count) */
	shim[3]  = 0xe4947004;  /* ldr   r7, [r4], #4  ; outer: next src page   */
	shim[4]  = 0xe3a08a01;  /* mov   r8, #4096     ; 0x1000 bytes           */
	shim[5]  = 0xe8b71e0f;  /* ldmia r7!, {r0-r3, r9-r12} ; load 32 bytes   */
	shim[6]  = 0xe8a51e0f;  /* stmia r5!, {r0-r3, r9-r12} ; store 32 bytes  */
	shim[7]  = 0xe2588020;  /* subs  r8, r8, #32                            */
	shim[8]  = 0x1afffffb;  /* bne   shim[5]                                */
	shim[9]  = 0xe2566001;  /* subs  r6, r6, #1                             */
	shim[10] = 0x1afffff7;  /* bne   shim[3]                                */
	shim[11] = 0xe3a00000;  /* mov   r0, #0                                 */
	shim[12] = 0xee070f15;  /* mcr   p15, 0, r0, c7, c5, 0  ; ICIALLU       */
	shim[13] = 0xf57ff04f;  /* dsb   sy                                     */
	shim[14] = 0xf57ff06f;  /* isb   sy                                     */
	shim[15] = 0xe3e01000;  /* mvn   r1, #0        ; 0xffffffff (DT boot)   */
	shim[16] = 0xe59f2010;  /* ldr   r2, [pc, #16] -> shim[22] (dtb_phys)   */
	shim[17] = 0xe59ff004;  /* ldr   pc, [pc, #4]  -> shim[20] (dst_phys)   */
	shim[18] = 0xeafffffe;  /* b     .             ; unreachable guard      */
	shim[19] = list_phys;
	shim[20] = dst_phys;
	shim[21] = page_count;
	shim[22] = dtb;
}

#define SG_MAX_PAGES   1024U
#define SG_MAX_REJECT  2048U

static bool phys_in_range(u32 p, u32 start, u32 len)
{
	return p >= start && p < start + len;
}

static struct page *alloc_page_outside(u32 avoid_start, u32 avoid_len,
				       struct page **rejects, unsigned int *n_rejects)
{
	while (*n_rejects < SG_MAX_REJECT) {
		struct page *p = alloc_page(GFP_KERNEL | __GFP_NOWARN);
		u32 pa;
		if (!p)
			return NULL;
		pa = (u32)page_to_phys(p);
		if (pa >= 0x01000000U && !phys_in_range(pa, avoid_start, avoid_len))
			return p;
		rejects[(*n_rejects)++] = p;
	}
	return NULL;
}

static void build_reset_trace_stub(u32 *stub)
{
	const u32 instructions[16] = {
		0xe59f3030, 0xe59fc030, 0xe583c000, 0xe3a0c0c8,
		0xe583c004, 0xf57ff04f, 0xee111f10, 0xe3c11001,
		0xee011f10, 0xf57ff06f, 0xe3a0c0c9, 0xe583c004,
		0xf57ff04f, 0xe12fff10, 0, 0x314e5254 /* TRN1 */
	};
	memcpy(stub, instructions, sizeof(instructions));
	stub[14] = bootlog_phys;
}

static int park_secondaries(void)
{
	int ret = 0;

	/* Run the handoff on CPU0 so the surviving CPU is the one we expect. */
	set_cpus_allowed_ptr(current, cpumask_of(0));

	if (p_disable_nonboot_cpus) {
		ret = p_disable_nonboot_cpus();
		if (ret)
			pr_err("owner_handoff: disable_nonboot_cpus failed %d\n", ret);
		return ret;
	}
	/* Fallback: offline every online CPU except this one. */
	{
		int cpu;
		for_each_online_cpu(cpu) {
			if (cpu == smp_processor_id())
				continue;
			ret = p_cpu_down(cpu);
			if (ret) {
				pr_err("owner_handoff: cpu_down(%d) failed %d\n", cpu, ret);
				return ret;
			}
		}
	}
	return 0;
}

static int __init handoff_init(void)
{
	void *img = NULL;
	size_t img_len = 0;
	struct page *pg = NULL;
	struct page **sg_pages = NULL;
	struct page **sg_rejects = NULL;
	struct page *sg_list_pg = NULL;
	struct page *sg_shim_pg = NULL;
	unsigned int sg_count = 0, sg_nreject = 0, i;
	unsigned int order = 0;
	const char *stage_mode = "contiguous-low";
	void *stage = NULL;
	u32 stage_phys = 0, shim_phys = 0;
	u32 *shim = NULL;
	int ret;

	if (trace_reset > 4)
		return -EINVAL;
#ifdef CONFIG_ARM_LPAE
	if (trace_reset)
		return -EOPNOTSUPP;
#endif
	if (bootlog_phys && ((bootlog_phys & 0xffff) ||
	    bootlog_phys < 0x00800000 || bootlog_phys >= 0x27000000))
		return -EINVAL;
	if (trace_pause_ms > 5000)
		return -EINVAL;

	ret = resolve_syms();
	if (ret)
		return ret;

	ret = read_file(image, &img, &img_len);
	if (ret) {
		pr_err("owner_handoff: cannot read %s: %d\n", image, ret);
		return ret;
	}
	if (!looks_like_zimage(img, img_len)) {
		pr_err("owner_handoff: %s is not an ARM zImage (bad magic)\n", image);
		ret = -EINVAL;
		goto free_img;
	}

	/* Tier 1: physically-contiguous lowmem staging when DMA order-10 is free. */
	order = get_order(img_len + PAGE_SIZE);
	pg = alloc_pages(GFP_KERNEL | __GFP_NOWARN, order);
	if (pg) {
		stage = page_address(pg);
		stage_phys = page_to_phys(pg);

		/* Layout: [ zImage ][ pad to page ][ shim ] */
		memcpy(stage, img, img_len);
		shim = (u32 *)(stage + ALIGN(img_len, PAGE_SIZE));
		shim_phys = stage_phys + ALIGN(img_len, PAGE_SIZE);
		build_shim(shim, stage_phys, (u32)dtb_phys);
		if (trace_reset >= 2) {
			reset_stub_phys = shim_phys + 64;
			build_reset_trace_stub(shim + 16);
		}
		flush_icache_range((unsigned long)stage,
			(unsigned long)shim + 128);
		__cpuc_flush_dcache_area(stage,
			(unsigned long)shim + 128 - (unsigned long)stage);
		stage_mode = "contiguous-low";
	} else {
		/*
		 * Tier 2: physically-contiguous HighMem staging (zero MMU-off copy!).
		 * On MG186 after hours of uptime, DMA order-10 hits 0 while HighMem
		 * still has plenty of contiguous 4 MiB blocks (0x1f000000..0x32f00000
		 * in Bank 0). We stage zImage directly into a HighMem order-10 block
		 * via kmap/kunmap and place the tiny 14-word proven build_shim() in
		 * a single lowmem order-0 page.
		 */
		unsigned int hi_order = get_order(img_len);
		struct page *hi_rejects[16];
		unsigned int hi_nreject = 0;
		struct page *hi_fallback = NULL;
		struct page *hi_pg = NULL;

		while (hi_nreject < ARRAY_SIZE(hi_rejects)) {
			struct page *cand = alloc_pages(GFP_KERNEL | __GFP_HIGHMEM | __GFP_NOWARN, hi_order);
			u32 pa;
			if (!cand)
				break;
			pa = (u32)page_to_phys(cand);
			if (pa >= 0x01000000U && pa + (PAGE_SIZE << hi_order) <= 0x32f00000U) {
				hi_pg = cand;
				break;
			}
			if (!hi_fallback && pa >= 0x01000000U) {
				hi_fallback = cand;
				continue;
			}
			hi_rejects[hi_nreject++] = cand;
		}
		for (i = 0; i < hi_nreject; ++i)
			__free_pages(hi_rejects[i], hi_order);
		if (!hi_pg && hi_fallback) {
			hi_pg = hi_fallback;
			hi_fallback = NULL;
		} else if (hi_fallback) {
			__free_pages(hi_fallback, hi_order);
		}

		if (hi_pg) {
			sg_shim_pg = alloc_page(GFP_KERNEL | __GFP_NOWARN);
			if (!sg_shim_pg) {
				__free_pages(hi_pg, hi_order);
				hi_pg = NULL;
			}
		}

		if (hi_pg) {
			unsigned long base_pfn = page_to_pfn(hi_pg);
			unsigned int n_pages = (unsigned int)((img_len + PAGE_SIZE - 1) >> PAGE_SHIFT);

			pg = hi_pg;
			order = hi_order;
			stage_phys = (u32)page_to_phys(pg);
			for (i = 0; i < n_pages; ++i) {
				struct page *p = pfn_to_page(base_pfn + i);
				void *va = kmap(p);
				size_t off = (size_t)i * PAGE_SIZE;
				size_t copy_n = (off + PAGE_SIZE <= img_len) ? PAGE_SIZE : (img_len - off);

				memcpy(va, (const u8 *)img + off, copy_n);
				if (copy_n < PAGE_SIZE)
					memset((u8 *)va + copy_n, 0, PAGE_SIZE - copy_n);
				flush_icache_range((unsigned long)va, (unsigned long)va + PAGE_SIZE);
				__cpuc_flush_dcache_area(va, PAGE_SIZE);
				kunmap(p);
			}

			shim = (u32 *)page_address(sg_shim_pg);
			shim_phys = (u32)page_to_phys(sg_shim_pg);
			memset(shim, 0, PAGE_SIZE);
			build_shim(shim, stage_phys, (u32)dtb_phys);
			if (trace_reset >= 2) {
				reset_stub_phys = shim_phys + 64;
				build_reset_trace_stub(shim + 16);
			}
			flush_icache_range((unsigned long)shim, (unsigned long)shim + 128);
			__cpuc_flush_dcache_area(shim, 128);
			stage_mode = "contiguous-high";
		} else {
			/* Tier 3: last-resort scatter-gather fallback if both DMA and HighMem lack order-10. */
			u32 dst_phys = 0x16000000U;
			u32 dst_len = ALIGN(img_len, PAGE_SIZE);
			u32 *list_va;
			u32 list_phys;

			if (bootlog_phys && phys_in_range((u32)bootlog_phys, dst_phys, dst_len + 0x10000U))
				dst_phys = 0x17000000U;
			sg_count = dst_len >> PAGE_SHIFT;
			if (sg_count == 0 || sg_count > SG_MAX_PAGES) {
				pr_err("owner_handoff: image too large for scatter-gather (%u pages)\n", sg_count);
				ret = -ENOMEM;
				goto free_img;
			}
			sg_pages = kzalloc(sg_count * sizeof(*sg_pages), GFP_KERNEL);
			sg_rejects = kzalloc(SG_MAX_REJECT * sizeof(*sg_rejects), GFP_KERNEL);
			if (!sg_pages || !sg_rejects) {
				ret = -ENOMEM;
				goto free_pages;
			}
			sg_list_pg = alloc_page_outside(dst_phys, dst_len, sg_rejects, &sg_nreject);
			sg_shim_pg = alloc_page_outside(dst_phys, dst_len, sg_rejects, &sg_nreject);
			if (!sg_list_pg || !sg_shim_pg) {
				pr_err("owner_handoff: scatter-gather control page alloc failed\n");
				ret = -ENOMEM;
				goto free_pages;
			}
			list_va = (u32 *)page_address(sg_list_pg);
			list_phys = (u32)page_to_phys(sg_list_pg);
			memset(list_va, 0, PAGE_SIZE);
			for (i = 0; i < sg_count; ++i) {
				void *dst_va;
				size_t off = (size_t)i * PAGE_SIZE;
				size_t copy_n = (off + PAGE_SIZE <= img_len) ? PAGE_SIZE : (img_len - off);

				sg_pages[i] = alloc_page_outside(dst_phys, dst_len, sg_rejects, &sg_nreject);
				if (!sg_pages[i]) {
					pr_err("owner_handoff: scatter-gather page %u/%u alloc failed\n", i, sg_count);
					ret = -ENOMEM;
					goto free_pages;
				}
				dst_va = page_address(sg_pages[i]);
				memcpy(dst_va, (const u8 *)img + off, copy_n);
				if (copy_n < PAGE_SIZE)
					memset((u8 *)dst_va + copy_n, 0, PAGE_SIZE - copy_n);
				__cpuc_flush_dcache_area(dst_va, PAGE_SIZE);
				list_va[i] = (u32)page_to_phys(sg_pages[i]);
			}
			__cpuc_flush_dcache_area(list_va, PAGE_SIZE);

			shim = (u32 *)page_address(sg_shim_pg);
			shim_phys = (u32)page_to_phys(sg_shim_pg);
			memset(shim, 0, PAGE_SIZE);
			build_sg_shim(shim, list_phys, dst_phys, sg_count, (u32)dtb_phys);
			if (trace_reset >= 2) {
				reset_stub_phys = shim_phys + 128;
				build_reset_trace_stub(shim + 32);
			}
			flush_icache_range((unsigned long)shim, (unsigned long)shim + 256);
			__cpuc_flush_dcache_area(shim, 256);
			stage_phys = dst_phys;
			order = 0;
			stage_mode = "scatter-gather";
		}
	}

	pr_info("owner_handoff: image=%zu bytes mode=%s order=%u stage_phys=0x%08x shim_phys=0x%08x dtb=0x%08lx\n",
		img_len, stage_mode, order, stage_phys, shim_phys, dtb_phys);

	if (!arm) {
		pr_info("owner_handoff: DRY RUN ok (arm=0). Symbols resolved, %s alloc succeeded, image valid. Not jumping.\n",
			stage_mode);
		ret = -EAGAIN;              /* refuse to stay loaded on a dry run */
		goto free_pages;
	}
	if (bootlog_phys) {
		if (!pfn_valid(bootlog_phys >> PAGE_SHIFT)) {
			ret = -EINVAL;
			goto free_pages;
		}
		handoff_log_page = kmap(pfn_to_page(bootlog_phys >> PAGE_SHIFT));
		if (trace_reset) {
			ret = register_die_notifier(&die_trace);
			if (ret)
				goto free_pages;
			die_trace_registered = true;
		}
		pr_info("owner_handoff: retained log at 0x%08lx\n", bootlog_phys);
		record_handoff_stage(100);
	}

	/* ---- point of no return beyond here ---- */
	pr_emerg("owner_handoff: committing warm handoff to owner zImage; power-cycle to recover\n");

	trace_checkpoint("before_cpu_offline");
	ret = park_secondaries();
	if (ret)
		goto free_pages;           /* secondaries may be partially offline; see README */

	if (trace_reset)
		prepare_trace_reset();
	record_handoff_stage(101);
	trace_checkpoint("cpus_offline_before_mmu_switch");
	local_irq_disable();
	local_fiq_disable();
	record_handoff_stage(102);
	if (watchdog_reset) {
		/* Arm after interrupts are masked so the stock feeder cannot refresh it. */
		writel(0x7fffffffU - 0x01b00000U * 45, watchdog_map + 0x104);
		writel(1, watchdog_map + 0x100);
	}
	record_handoff_stage(103);
	if (trace_reset)
		hook_abort_tables();

	/*
	 * Turn the MMU off and branch to shim_phys (soft_restart, or the
	 * setup_mm_for_reboot + cpu_reset fallback). The shim then sets r0/r1/r2
	 * and jumps to the zImage. Does not return.
	 */
	do_handoff_jump(shim_phys);
	restore_abort_tables();

	/* Unreachable. If we are here, the jump failed before leaving the kernel. */
	pr_emerg("owner_handoff: MMU-off jump returned — handoff FAILED\n");
	local_fiq_enable();
	local_irq_enable();
	ret = -EIO;

free_pages:
	restore_abort_tables();
	if (die_trace_registered) {
		unregister_die_notifier(&die_trace);
		die_trace_registered = false;
	}
	if (handoff_log_page) {
		kunmap(pfn_to_page(bootlog_phys >> PAGE_SHIFT));
		handoff_log_page = NULL;
	}
	if (pg)
		__free_pages(pg, order);
	if (sg_pages) {
		for (i = 0; i < sg_count; ++i)
			if (sg_pages[i])
				__free_page(sg_pages[i]);
		kfree(sg_pages);
	}
	if (sg_rejects) {
		for (i = 0; i < sg_nreject; ++i)
			if (sg_rejects[i])
				__free_page(sg_rejects[i]);
		kfree(sg_rejects);
	}
	if (sg_list_pg)
		__free_page(sg_list_pg);
	if (sg_shim_pg)
		__free_page(sg_shim_pg);
free_img:
	vfree(img);
	return ret;
}

static void __exit handoff_exit(void) { }

module_init(handoff_init);
module_exit(handoff_exit);
