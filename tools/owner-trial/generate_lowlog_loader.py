#!/usr/bin/env python3
"""Generate a separate guarded loader from the pinned owner source; no device IO.

The legacy source is never modified. Build the generated file as
owner_handoff_lowlog.ko with lowlog_layout.h beside it. This is an additional
allocation and terminal-entry gate, not a complete image verifier, peripheral
shutdown implementation, live ownership acquisition mechanism or launcher.

PRIVATE EXPERIMENT: --xhci-halt adds only xHCI preparation/halt integration.
Default output remains byte-identical to the frozen public generator. This does
not establish complete controller/system DMA coverage or authorize deployment.
This private copy additionally admits --usb-stop for that xHC plus bound MUSB
slot1; both older modes retain byte-identical output.
"""
import argparse
import hashlib
import os
from pathlib import Path
import stat

BASE_SHA256 = "069d402add433b0a64d770ca8392aa5405697435df9b1e79d00b7103ab1c54c5"

PARAMETERS = '''
/* Separate profile: the live armed allocation is checked before any write. */
static char *layout_profile;
static unsigned int decomp_bytes;
static unsigned int protected_spans[OWNER_LOWLOG_MAX_WORDS];
static unsigned int protected_words;
module_param(layout_profile, charp, 0444);
module_param(decomp_bytes, uint, 0444);
module_param_array_named(protected, protected_spans, uint, &protected_words, 0444);
MODULE_PARM_DESC(layout_profile, "Required mg186-mute-lowlog-v1");
MODULE_PARM_DESC(decomp_bytes, "Independently bound complete decompressor runtime footprint");
MODULE_PARM_DESC(protected, "Canonical captured page-aligned start,length pairs; not live ownership proof");

static int lowlog_mapping_valid(struct page *head, unsigned int order, void *base)
{
	unsigned int i;
	unsigned long physical = page_to_phys(head);
	unsigned long limit = (unsigned long)high_memory;
	if (!base || order != OWNER_LOWLOG_STAGE_ORDER ||
	    limit < OWNER_LOWLOG_STAGE_SIZE ||
	    (unsigned long)base > limit - OWNER_LOWLOG_STAGE_SIZE)
		return 0;
	for (i = 0; i < (1u << OWNER_LOWLOG_STAGE_ORDER); ++i) {
		struct page *page = nth_page(head, i);
		void *mapped = page_address(page);
		if (PageHighMem(page) || !mapped ||
		    (unsigned long)mapped != (unsigned long)base + i * PAGE_SIZE ||
		    page_to_phys(page) != physical + i * PAGE_SIZE ||
		    virt_to_phys(mapped) != physical + i * PAGE_SIZE)
			return 0;
	}
	return 1;
}
'''

INPUT_GATE = '''
	BUILD_BUG_ON(PAGE_SIZE != 4096);
	if (!layout_profile || strcmp(layout_profile, OWNER_LOWLOG_PROFILE) ||
	    dtb_phys || !watchdog_reset || trace_reset != 4 ||
	    owner_lowlog_inputs(bootlog_phys, decomp_bytes,
	        protected_spans, protected_words))
		return -EINVAL;
'''

IMAGE_GATE = '''
	if (owner_lowlog_image(img_len, decomp_bytes)) {
		ret = -EINVAL;
		goto free_img;
	}
'''

STAGE_GATE = '''
	/* This allocation belongs to THIS invocation, including arm=1.
	 * A previous arm=0 address was freed and is never accepted as evidence. */
	if (owner_lowlog_stage(stage_phys, order, __pa(high_memory), bootlog_phys,
	        decomp_bytes, protected_spans, protected_words) ||
	    !lowlog_mapping_valid(pg, order, stage)) {
		pr_err("owner_handoff_lowlog: actual staging layout refused before writes\\n");
		ret = -EINVAL;
		goto free_pages;
	}
	pr_info("owner_handoff_lowlog: actual owned stage=%08x bytes=%u layout checked; captured spans require live ownership\\n",
		stage_phys, OWNER_LOWLOG_STAGE_SIZE);
'''

CPU_SYMBOLS = '''
	/* The checked terminal route requires the shared PM exclusion and the
	 * preferred hotplug API; a cpu_down loop does not close the hotplug gate. */
	p_disable_nonboot_cpus = (void *)kallsyms_lookup_name("disable_nonboot_cpus");
	p_pm_mutex = (void *)kallsyms_lookup_name("pm_mutex");
	if (!p_disable_nonboot_cpus || !p_pm_mutex) {
		pr_err("owner_handoff_lowlog: required CPU-offline/PM symbols absent\\n");
		return -ENOSYS;
	}
'''

TERMINAL_GUARD = '''/* Guarded generated terminal route; no legacy-loader mutation. */
/* A C-returning jump may have changed MMU/cache state. The handler has no stack,
 * literal, logger, watchdog or virtual-data access. It cannot catch an arbitrary
 * impossible return from the separate __noreturn owner_reset_finish tail. */
extern void __noreturn owner_lowlog_terminal_park(void);
asm(
".pushsection .text.owner_lowlog_terminal_park, \\"ax\\", %progbits\\n"
".align 2\\n"
".global owner_lowlog_terminal_park\\n"
".type owner_lowlog_terminal_park, %function\\n"
"owner_lowlog_terminal_park:\\n"
"cpsid if\\n"
"1: b 1b\\n"
".size owner_lowlog_terminal_park, .-owner_lowlog_terminal_park\\n"
".popsection\\n"
);

static noinline int park_secondaries(void)
{
	unsigned long saved_flags;
	int ret;

	if (!p_disable_nonboot_cpus || !p_pm_mutex || !watchdog_map)
		return -ENOSYS;
	/* Same PM mutex used by stock suspend across disable/enable_nonboot_cpus.
	 * Acquire while scheduling is legal; no waiting on a competing PM owner. */
	if (!mutex_trylock(p_pm_mutex))
		return -EBUSY;
	ret = set_cpus_allowed_ptr(current, cpumask_of(0));
	if (ret)
		goto unlock_pm;
	if (raw_smp_processor_id() != 0) {
		ret = -EIO;
		goto unlock_pm;
	}
	ret = p_disable_nonboot_cpus();
	if (ret) {
		/* Stock leaves its gate unchanged on error, and some CPUs may already
		 * be offline. Do not pretend that enabling them is a proven rollback. */
		pr_err("owner_handoff_lowlog: CPU offline failed %d; partial CPU state left unchanged\\n", ret);
		goto unlock_pm;
	}
	if (raw_smp_processor_id() != 0 ||
	    !cpumask_equal(cpu_online_mask, cpumask_of(0))) {
		pr_err("owner_handoff_lowlog: CPU0-only witness failed; hotplug state left unchanged\\n");
		ret = -EIO;
		goto unlock_pm;
	}
	if (trace_reset)
		prepare_trace_reset();
	record_handoff_stage(101);
	preempt_disable();
	saved_flags = arch_local_irq_save();
	local_fiq_disable();
	/* Final witness while preemption, IRQ and FIQ are masked. Failure is still
	 * precommit: restore precisely this invocation's masks/preempt increment,
	 * release its PM mutex, and free only loader-owned staging on the caller. */
	if (raw_smp_processor_id() != 0 ||
	    !cpumask_equal(cpu_online_mask, cpumask_of(0))) {
		arch_local_irq_restore(saved_flags); /* ARM restores both IRQ and FIQ. */
		preempt_enable();
		pr_err("owner_handoff_lowlog: masked CPU0-only witness failed; hotplug state left unchanged\\n");
		ret = -EIO;
		goto unlock_pm;
	}
	/* Terminal commit: no printk, sleep, unlock, mask restoration or freeing
	 * after watchdog arming. This excludes stock CPU writers, not peripheral DMA. */
	record_handoff_stage(102);
	writel(0x7fffffffU - 0x01b00000U * 45, watchdog_map + 0x104);
	writel(1, watchdog_map + 0x100);
	dsb();
	record_handoff_stage(103);
	return 0; /* PM mutex held, preemption disabled, IRQ/FIQ masked. */

unlock_pm:
	mutex_unlock(p_pm_mutex);
	return ret;
}
'''

TERMINAL_CALL = '''	/* Precommit errors remain normal loader-owned allocation cleanup. */
	pr_emerg("owner_handoff_lowlog: attempting guarded terminal entry\\n");
	trace_checkpoint("before_cpu_offline");
	ret = park_secondaries();
	if (ret)
		goto free_pages;

	/* park_secondaries succeeded: terminal, watchdog armed, PM mutex retained.
	 * No stock CPU writer can be admitted through this guarded path. Peripheral
	 * DMA stopping and memory retention remain separate integration requirements. */
	if (trace_reset)
		hook_abort_tables();
	do_handoff_jump(shim_phys);
	owner_lowlog_terminal_park();
'''


XHCI_INCLUDES = '''#include "xhci_binding_linux.h"
#include "terminal_clock_linux.h"
#include "xhci_io_linux.h"
#if !defined(CONFIG_MODULE_UNLOAD) || defined(CONFIG_MODULE_FORCE_UNLOAD)
#error "Integrated xHCI loader requires normal unload and excludes forced unload"
#endif
'''

XHCI_STATE = '''/* Private opt-in integration. This one xHC is not a complete DMA inventory. */
#define OWNER_LOWLOG_RETAINED_FAILURE 1
#define OWNER_LOWLOG_XHCI_BUDGET_NS @BUDGET@ull
#define OWNER_LOWLOG_XHCI_MAX_POLLS @POLLS@u
static struct owner_xhci_binding lowlog_xhci_binding;
static struct owner_terminal_clock lowlog_clock;
static struct owner_xhci_io_linux lowlog_xhci_io;
static struct owner_xhci_io_report lowlog_xhci_report;

static int lowlog_xhci_owned_empty(void)
{
	return !lowlog_xhci_binding.device && !lowlog_xhci_binding.primary &&
		!lowlog_xhci_binding.shared && !lowlog_xhci_binding.device_locked;
}

/* Caller still owns the actual PM mutex. No phase reset or retry is allowed.
 * Permanent-map/profile numeric observations own no independent resource. */
static int lowlog_xhci_cleanup_precommit(void)
{
	int rc = 0;
	if (lowlog_xhci_binding.phase == OWNER_XHCI_BINDING_HELD)
		rc = owner_xhci_binding_release_preterminal_stock(&lowlog_xhci_binding);
	if (rc || !lowlog_xhci_owned_empty() ||
	    (lowlog_xhci_binding.phase != OWNER_XHCI_BINDING_FRESH &&
	     lowlog_xhci_binding.phase != OWNER_XHCI_BINDING_FAILED &&
	     lowlog_xhci_binding.phase != OWNER_XHCI_BINDING_RELEASED)) {
		/* Preserve all residual resources and staging/code. Loader holds its
		 * COMING reference; an extra self-pin prevents normal later unload.
		 * Do not raw-park here: watchdog commitment may not have happened. */
		__module_get(THIS_MODULE);
		pr_err("owner_handoff_lowlog: xHCI cleanup unconfirmed; retained self/reference state, no handoff\\n");
		return OWNER_LOWLOG_RETAINED_FAILURE;
	}
	return 0;
}
'''

XHCI_SYMBOLS = '''
	/* Exact stock services used before reversible preparation, including the
	 * exceptional self-pin. This does not authenticate the whole kernel. */
	if ((unsigned long)p_disable_nonboot_cpus != 0xc002415cUL ||
	    (unsigned long)p_pm_mutex != 0xc05d29a8UL ||
	    (unsigned long)kallsyms_lookup_name != 0xc007e1ccUL ||
	    (unsigned long)mutex_trylock != 0xc040b310UL ||
	    (unsigned long)mutex_unlock != 0xc040b39cUL ||
	    (unsigned long)set_cpus_allowed_ptr != 0xc0042accUL ||
	    (unsigned long)__module_get != 0xc007a5a8UL)
		return -EXDEV;
'''

XHCI_PREPARE = '''	/* Existing actual PM ownership + checked CPU0 affinity; scheduling is
	 * still legal. Both component states are fresh static zero-once storage. */
	ret = owner_xhci_binding_prepare_stock(&lowlog_xhci_binding);
	if (ret) {
		ret = lowlog_xhci_binding.error ? lowlog_xhci_binding.error : -EIO;
		goto unlock_pm;
	}
	ret = owner_terminal_clock_prepare_stock(&lowlog_clock);
	if (ret)
		goto unlock_pm;
	ret = owner_xhci_io_prepare_stock(&lowlog_xhci_io, &lowlog_xhci_binding,
		&lowlog_clock);
	if (ret)
		goto unlock_pm;
'''

XHCI_UNWIND = '''unlock_pm:
	/* On a final-witness error this is reached only after saved I/F state and
	 * this invocation's preempt increment have been restored. Partial CPU
	 * offlining/hotplug gate/idmap changes are deliberately not rolled back. */
	if (lowlog_xhci_cleanup_precommit())
		ret = OWNER_LOWLOG_RETAINED_FAILURE;
	mutex_unlock(p_pm_mutex);
	return ret;
'''

XHCI_TERMINAL = '''	/* Already committed by the successful masked guard/watchdog path. Even a
	 * pre-write failure below cannot resume stock or reach allocation cleanup. */
	if (owner_xhci_binding_retain_for_terminal_stock(&lowlog_xhci_binding))
		owner_lowlog_terminal_park();
	{
		u64 now, deadline;
		/* First real terminal counter sample establishes the same ns epoch
		 * used by all backend callbacks. Still reject unexpected overflow. */
		if (owner_terminal_clock_now_ns(&lowlog_clock, &now) ||
		    now > ~0ull - OWNER_LOWLOG_XHCI_BUDGET_NS)
			owner_lowlog_terminal_park();
		deadline = now + OWNER_LOWLOG_XHCI_BUDGET_NS;
		if (owner_xhci_io_halt_terminal_once(&lowlog_xhci_io,
			OWNER_LOWLOG_XHCI_MAX_POLLS, deadline, &lowlog_xhci_report))
			owner_lowlog_terminal_park();
	}
	/* This confirms only this xHC's scoped halt. Complete USB/system coverage
	 * and all other handoff admission conditions remain external requirements. */
'''


def add_xhci(text, budget_ns, max_polls):
    """Opt-in private experiment; preserve default output and pinned legacy."""
    if (type(budget_ns) is not int or not 1 <= budget_ns <= 100000000 or
            type(max_polls) is not int or not 1 <= max_polls <= 1000000):
        raise ValueError("xhci-halt requires budget 1..100000000 ns and polls 1..1000000")

    def once(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError("Generated xHCI integration point changed")
        text = text.replace(old, new, 1)

    once('#include "lowlog_layout.h"\n', '#include "lowlog_layout.h"\n' + XHCI_INCLUDES)
    once('static pgd_t *reset_pgd;', XHCI_STATE.replace('@BUDGET@', str(budget_ns))
         .replace('@POLLS@', str(max_polls)) + '\nstatic pgd_t *reset_pgd;')
    once(CPU_SYMBOLS, CPU_SYMBOLS + XHCI_SYMBOLS)
    once('\tret = p_disable_nonboot_cpus();\n', XHCI_PREPARE + '\tret = p_disable_nonboot_cpus();\n')
    once('unlock_pm:\n\tmutex_unlock(p_pm_mutex);\n\treturn ret;\n', XHCI_UNWIND)
    once('\tret = park_secondaries();\n\tif (ret)\n',
         '\tret = park_secondaries();\n'
         '\tif (ret == OWNER_LOWLOG_RETAINED_FAILURE)\n'
         '\t\treturn 0; /* Self-pinned failure: keep staging/image/config/log mappings. */\n'
         '\tif (ret)\n')
    # The earlier jump helper also contains this name, so use the complete unique
    # successful-terminal callsite. Abort hooks remain before the actual backend.
    once('\t\thook_abort_tables();\n\tdo_handoff_jump(shim_phys);\n',
         '\t\thook_abort_tables();\n' + XHCI_TERMINAL + '\tdo_handoff_jump(shim_phys);\n')
    return text


USB_INCLUDES = '''#include "xhci_binding_linux.h"
#include "terminal_clock_linux.h"
#include "xhci_io_linux.h"
#include "musb_io_linux.h"
#if !defined(CONFIG_MODULE_UNLOAD) || defined(CONFIG_MODULE_FORCE_UNLOAD)
#error "Integrated USB loader requires normal unload and excludes forced unload"
#endif
'''

USB_STATE = '''/* Private opt-in: one bound xHC and registered MUSB slot1 only.
 * Omitted controllers/other DMA masters are not declared idle. */
#define OWNER_LOWLOG_RETAINED_FAILURE 1
#define OWNER_LOWLOG_USB_BUDGET_NS @BUDGET@ull
#define OWNER_LOWLOG_XHCI_MAX_POLLS @XHCI_POLLS@u
#define OWNER_LOWLOG_MUSB_MAX_POLLS @MUSB_POLLS@u
static struct owner_xhci_binding lowlog_xhci_binding;
static struct owner_usb_binding_linux lowlog_musb_binding;
static struct owner_terminal_clock lowlog_clock;
static struct owner_xhci_io_linux lowlog_xhci_io;
static struct owner_xhci_io_report lowlog_xhci_report;
static struct owner_musb_io_linux lowlog_musb_io;
static struct owner_musb_io_report lowlog_musb_report;

static int lowlog_xhci_owned_empty(void)
{
	return !lowlog_xhci_binding.device && !lowlog_xhci_binding.primary &&
		!lowlog_xhci_binding.shared && !lowlog_xhci_binding.device_locked;
}

static int lowlog_musb_owned_empty(void)
{
	unsigned int id;
	if (lowlog_musb_binding.binding.module || lowlog_musb_binding.binding.mapping ||
	    lowlog_musb_binding.static_handle.base || lowlog_musb_binding.static_handle.physical ||
	    lowlog_musb_binding.static_handle.bytes)
		return 0;
	for (id = 0; id < 2; ++id)
		if (lowlog_musb_binding.binding.devices[id].device ||
		    lowlog_musb_binding.binding.devices[id].hcd ||
		    lowlog_musb_binding.binding.devices[id].locked)
			return 0;
	return 1;
}

/* Actual PM ownership is still held. Release only HELD components, in reverse
 * acquisition order, without short-circuiting the second independent cleanup.
 * Failed preparation already unwinds its own acquisitions. Do not reset/retry. */
static int lowlog_usb_cleanup_precommit(void)
{
	int failed = 0;
	if (lowlog_musb_binding.binding.phase == OWNER_USB_BINDING_HELD &&
	    owner_usb_binding_release_preterminal_stock(&lowlog_musb_binding))
		failed = 1;
	if (!lowlog_musb_owned_empty() ||
	    (lowlog_musb_binding.binding.phase != OWNER_USB_BINDING_FRESH &&
	     lowlog_musb_binding.binding.phase != OWNER_USB_BINDING_FAILED &&
	     lowlog_musb_binding.binding.phase != OWNER_USB_BINDING_RELEASED))
		failed = 1;
	if (lowlog_xhci_binding.phase == OWNER_XHCI_BINDING_HELD &&
	    owner_xhci_binding_release_preterminal_stock(&lowlog_xhci_binding))
		failed = 1;
	if (!lowlog_xhci_owned_empty() ||
	    (lowlog_xhci_binding.phase != OWNER_XHCI_BINDING_FRESH &&
	     lowlog_xhci_binding.phase != OWNER_XHCI_BINDING_FAILED &&
	     lowlog_xhci_binding.phase != OWNER_XHCI_BINDING_RELEASED))
		failed = 1;
	if (failed) {
		/* Exactly one self-pin, even if both components retain residual state.
		 * Preserve all loader allocations/code. No pre-watchdog raw park or
		 * invented cleanup/recovery; caller releases only its known PM lock. */
		__module_get(THIS_MODULE);
		pr_err("owner_handoff_lowlog: USB cleanup unconfirmed; retained state, no handoff\\n");
		return OWNER_LOWLOG_RETAINED_FAILURE;
	}
	return 0;
}
'''

USB_PREPARE = '''	/* Actual PM owner/checked CPU0, still scheduling-allowed. One shared
	 * clock remains fresh READY through both backend prepares: neither reads it. */
	ret = owner_xhci_binding_prepare_stock(&lowlog_xhci_binding);
	if (ret) {
		ret = lowlog_xhci_binding.error ? lowlog_xhci_binding.error : -EIO;
		goto unlock_pm;
	}
	ret = owner_usb_binding_prepare_stock(&lowlog_musb_binding, 2);
	if (ret) {
		ret = lowlog_musb_binding.binding.callback_error ?
			lowlog_musb_binding.binding.callback_error : -EIO;
		goto unlock_pm;
	}
	ret = owner_terminal_clock_prepare_stock(&lowlog_clock);
	if (ret)
		goto unlock_pm;
	ret = owner_xhci_io_prepare_stock(&lowlog_xhci_io, &lowlog_xhci_binding,
		&lowlog_clock);
	if (ret)
		goto unlock_pm;
	ret = owner_musb_io_prepare_stock(&lowlog_musb_io, &lowlog_musb_binding,
		&lowlog_clock);
	if (ret)
		goto unlock_pm;
'''

USB_UNWIND = '''unlock_pm:
	/* Masked-witness failure already restored this invocation's I/F/preempt
	 * state. Partial CPU/hotplug/idmap state is deliberately not rolled back.
	 * Only our own cleanup outcome may manufacture the positive sentinel. */
	if (ret > 0)
		ret = -EIO;
	if (lowlog_usb_cleanup_precommit())
		ret = OWNER_LOWLOG_RETAINED_FAILURE;
	mutex_unlock(p_pm_mutex);
	return ret;
'''

USB_TERMINAL = '''	/* Successful guard has committed the watchdog and CPU/mask exclusion.
	 * Both lifetimes become terminal before any counter/backend access. A
	 * partial retain failure also parks; neither component may be released. */
	if (owner_xhci_binding_retain_for_terminal_stock(&lowlog_xhci_binding))
		owner_lowlog_terminal_park();
	if (owner_usb_binding_retain_for_terminal_stock(&lowlog_musb_binding))
		owner_lowlog_terminal_park();
	{
		u64 now, deadline;
		int musb_result;
		if (owner_terminal_clock_now_ns(&lowlog_clock, &now) ||
		    now > ~0ull - OWNER_LOWLOG_USB_BUDGET_NS)
			owner_lowlog_terminal_park();
		deadline = now + OWNER_LOWLOG_USB_BUDGET_NS;
		if (owner_xhci_io_halt_terminal_once(&lowlog_xhci_io,
			OWNER_LOWLOG_XHCI_MAX_POLLS, deadline, &lowlog_xhci_report))
			owner_lowlog_terminal_park();
		/* Same epoch/deadline, never a renewed allowance. MUSB independently
		 * caps capture+decode+execution at5ms; xHCI keeps its local16ms bound. */
		musb_result = owner_musb_stop_terminal_once(&lowlog_musb_io,
			OWNER_LOWLOG_MUSB_MAX_POLLS, deadline, &lowlog_musb_report);
		if (musb_result != OWNER_MUSB_IO_OK && musb_result != OWNER_MUSB_IO_EMPTY)
			owner_lowlog_terminal_park();
		/* EMPTY retains an observation-only report with sequence_ran0. It is
		 * not promoted to full controller stop or safe memory reclamation. */
	}
	/* Only this bound xHC and registered MUSB slot1 were addressed. Complete
	 * DMA coverage, retained memory and all launch prerequisites remain external. */
'''


def add_usb(text, budget_ns, xhci_max_polls, musb_max_polls):
    """Private joined mode; no change to either existing generated mode."""
    if (type(budget_ns) is not int or not 1 <= budget_ns <= 100000000 or
            type(xhci_max_polls) is not int or not 1 <= xhci_max_polls <= 1000000 or
            type(musb_max_polls) is not int or not 1 <= musb_max_polls <= 128):
        raise ValueError("usb-stop requires budget1..100000000, xHCI polls1..1000000, MUSB polls1..128")

    def once(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError("Generated joined USB integration point changed")
        text = text.replace(old, new, 1)

    once('#include "lowlog_layout.h"\n', '#include "lowlog_layout.h"\n' + USB_INCLUDES)
    state = USB_STATE.replace('@BUDGET@', str(budget_ns))
    state = state.replace('@XHCI_POLLS@', str(xhci_max_polls)).replace('@MUSB_POLLS@', str(musb_max_polls))
    once('static pgd_t *reset_pgd;', state + '\nstatic pgd_t *reset_pgd;')
    once(CPU_SYMBOLS, CPU_SYMBOLS + XHCI_SYMBOLS)
    once('\tret = p_disable_nonboot_cpus();\n', USB_PREPARE + '\tret = p_disable_nonboot_cpus();\n')
    once('unlock_pm:\n\tmutex_unlock(p_pm_mutex);\n\treturn ret;\n', USB_UNWIND)
    once('\tret = park_secondaries();\n\tif (ret)\n',
         '\tret = park_secondaries();\n'
         '\tif (ret == OWNER_LOWLOG_RETAINED_FAILURE)\n'
         '\t\treturn 0; /* Self-pinned failure: keep staging/image/config/log mappings. */\n'
         '\tif (ret)\n')
    once('\t\thook_abort_tables();\n\tdo_handoff_jump(shim_phys);\n',
         '\t\thook_abort_tables();\n' + USB_TERMINAL + '\tdo_handoff_jump(shim_phys);\n')
    return text


def replace_region(text, start, end, replacement):
    if text.count(start) != 1 or text.count(end) != 1:
        raise ValueError("Legacy source region changed")
    first, last = text.index(start), text.index(end)
    if first >= last:
        raise ValueError("Legacy source region ordering changed")
    return text[:first] + replacement + text[last:]


def generate(data, *, xhci_halt=False, xhci_budget_ns=None, xhci_max_polls=None,
             usb_stop=False, usb_budget_ns=None, musb_max_polls=None):
    if hashlib.sha256(data).hexdigest() != BASE_SHA256:
        raise ValueError("Unsupported legacy loader source")
    text = data.decode("utf-8")
    edits = [
        ("#include <asm/irqflags.h>\n", "#include <asm/irqflags.h>\n#include <linux/mutex.h>\n"
         "#include <linux/preempt.h>\n#include \"lowlog_layout.h\"\n"
         "#if !defined(CONFIG_ARM) || !defined(CONFIG_ARCH_MT5886) || "
         "!defined(CONFIG_MACH_MT5886) || defined(CONFIG_ARM_LPAE) || CONFIG_PHYS_OFFSET != 0\n"
         "#error \"Guarded loader requires the audited stock ARM32 physical-zero ABI\"\n#endif\n"),
        ("static pgd_t *reset_pgd;", PARAMETERS + "\nstatic pgd_t *reset_pgd;"),
        ("\tif (trace_reset > 4)\n", INPUT_GATE + "\n\tif (trace_reset > 4)\n"),
        ("\t/* Contiguous staging: image + one page for the shim, physically contiguous. */",
         IMAGE_GATE + "\n\t/* Contiguous staging: image + one page for the shim, physically contiguous. */"),
        ("\torder = get_order(img_len + PAGE_SIZE);", "\torder = OWNER_LOWLOG_STAGE_ORDER;"),
        ("\tstage_phys = page_to_phys(pg);\n", "\tstage_phys = page_to_phys(pg);\n" + STAGE_GATE),
        ("static int  (*p_cpu_down)(unsigned int);", "static struct mutex *p_pm_mutex;"),
        ('\tpr_info("owner_handoff: disable_nonboot_cpus=%pK cpu_down=%pK  (jump route: %s)\\n",\n'
         '\t\tp_disable_nonboot_cpus, p_cpu_down,\n',
         '\tpr_info("owner_handoff_lowlog: disable_nonboot_cpus=%pK pm_mutex=%pK  (jump route: %s)\\n",\n'
         '\t\tp_disable_nonboot_cpus, p_pm_mutex,\n'),
    ]
    for old, new in edits:
        if text.count(old) != 1:
            raise ValueError("Legacy source insertion point changed")
        text = text.replace(old, new, 1)
    text = replace_region(text,
        '\t/* Prefer disable_nonboot_cpus(); fall back to a cpu_down() loop. */',
        '\tpr_info("owner_handoff: soft_restart=%pK', CPU_SYMBOLS)
    text = replace_region(text, 'static int park_secondaries(void)\n',
                          '\nstatic int __init handoff_init(void)\n', TERMINAL_GUARD)
    text = replace_region(text, '\t/* ---- point of no return beyond here ---- */',
                          '\nfree_pages:\n', TERMINAL_CALL)
    # Allocation policy stays unchanged; terminal entry has its own pinned output.
    if text.count("alloc_pages(GFP_KERNEL, order)") != 1:
        raise ValueError("Allocation policy changed")
    if type(usb_stop) is not bool:
        raise ValueError("usb_stop must be an explicit boolean")
    if usb_stop:
        if xhci_halt or xhci_budget_ns is not None:
            raise ValueError("usb-stop is separate from xhci-halt/xhci-budget-ns")
        text = add_usb(text, usb_budget_ns, xhci_max_polls, musb_max_polls)
    elif usb_budget_ns is not None or musb_max_polls is not None:
        raise ValueError("usb budget/MUSB polls require explicit usb-stop opt-in")
    elif xhci_halt:
        text = add_xhci(text, xhci_budget_ns, xhci_max_polls)
    elif xhci_budget_ns is not None or xhci_max_polls is not None:
        raise ValueError("xhci budget/polls require explicit xhci-halt opt-in")
    return text.encode("utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--xhci-halt", action="store_true",
                        help="Private opt-in: prepare and halt this xHC only")
    parser.add_argument("--xhci-budget-ns", type=int,
                        help="Required with opt-in: shared terminal budget, 1..100000000")
    parser.add_argument("--xhci-max-polls", type=int,
                        help="Required with opt-in: finite poll cap, 1..1000000")
    parser.add_argument("--usb-stop", action="store_true",
                        help="Private opt-in: bound xHC plus registered MUSB slot1")
    parser.add_argument("--usb-budget-ns", type=int,
                        help="Required with usb-stop: one shared budget, 1..100000000")
    parser.add_argument("--musb-max-polls", type=int,
                        help="Required with usb-stop: MUSB queue cap, 1..128")
    args = parser.parse_args()
    descriptor = os.open(args.source, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    try:
        metadata = os.fstat(descriptor)
        if not stat.S_ISREG(metadata.st_mode) or metadata.st_size > 65536:
            parser.error("Expected a bounded regular owner source file")
        chunks, total = [], 0
        while total <= 65536:
            chunk = os.read(descriptor, 65537 - total)
            if not chunk:
                break
            chunks.append(chunk)
            total += len(chunk)
        if total > 65536:
            parser.error("Source exceeds supported size")
        data = generate(b"".join(chunks), xhci_halt=args.xhci_halt,
                        xhci_budget_ns=args.xhci_budget_ns, xhci_max_polls=args.xhci_max_polls,
                        usb_stop=args.usb_stop, usb_budget_ns=args.usb_budget_ns,
                        musb_max_polls=args.musb_max_polls)
    finally:
        os.close(descriptor)
    with args.output.open("xb") as stream:
        stream.write(data)
    print(hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    main()
