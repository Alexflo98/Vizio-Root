/* RAM-only ABI probe for the isolated MG186 owner kernel. */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/kallsyms.h>
#include <linux/sched.h>
#include <linux/types.h>
#include <asm/ptrace.h>

extern dma_addr_t MtkIommuGetIova(char *name);
extern dma_addr_t MtkIommuGetCpuAddr(char *name);
extern void disable_uart0(unsigned long seconds);
extern void restore_uart0(unsigned long unused);
extern void set_kernel_loglevel(int level);
extern void dump_backtrace(struct pt_regs *regs, struct task_struct *task);

static int __init owner_compat_init(void)
{
    unsigned int *forbid;
    int *levels;
    int level;
    int bad = 0;
    char unknown[] = "owner-compat-no-such-iommu-device";

    forbid = (void *)kallsyms_lookup_name("_forbid_uart0");
    levels = (void *)kallsyms_lookup_name("console_printk");
    if (!forbid || !levels || ACCESS_ONCE(*forbid) != 0) {
        pr_err("owner-compat: unexpected initial UART suppression state\n");
        return -EINVAL;
    }
    level = ACCESS_ONCE(*levels);
    /* These two interfaces modify software state only; neither arms a timer. */
    disable_uart0(0);
    if (ACCESS_ONCE(*forbid) != 1)
        bad = 1;
    restore_uart0(0);
    if (ACCESS_ONCE(*forbid) != 0)
        bad = 1;
    /* The boot diagnostic uses level 8. Restore it after checking the setter. */
    set_kernel_loglevel(level);
    if (ACCESS_ONCE(*levels) != clamp(level, 0, 7))
        bad = 1;
    ACCESS_ONCE(*levels) = level;
    if (MtkIommuGetIova(unknown) || MtkIommuGetCpuAddr(unknown))
        bad = 1;
    pr_info("owner-compat: backtrace probe begins\n");
    dump_backtrace(NULL, NULL);
    if (bad) {
        pr_err("owner-compat: API checks FAILED\n");
        return -EINVAL;
    }
    pr_info("owner-compat: PASS six interfaces, UART restored, log level unchanged; no factory driver loaded\n");
    return 0;
}

static void __exit owner_compat_exit(void) {}
module_init(owner_compat_init);
module_exit(owner_compat_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MG186 owner-kernel software interface probe");
