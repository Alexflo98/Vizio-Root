// SPDX-License-Identifier: MIT
/* Hold the existing logger/stock-driver modules against NORMAL unload.
 * A continuously open misc FD pins this keeper through fops.owner; the keeper
 * retains both target references until exit. No RAM/MMIO access or handoff.
 * This does not freeze driver state, pin reader files or establish DMA idle. */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/errno.h>

#if !defined(CONFIG_ARM) || !defined(CONFIG_ARCH_MT5886) || \
    !defined(CONFIG_MACH_MT5886) || !defined(CONFIG_MODULE_UNLOAD) || \
    defined(CONFIG_MODULE_FORCE_UNLOAD) || defined(CONFIG_ARM_LPAE) || \
    CONFIG_PHYS_OFFSET != 0
#error "owner_trial_lease requires audited stock ARM32 MG186, without forced module unload"
#endif

#define TRIAL_LEASE_PROFILE "mg186-mute-modules-v1"
/* find_module's caller must hold this exported stock module-list mutex. */
extern struct mutex module_mutex;

static bool arm;
static char *profile;
static char *run;
module_param(arm, bool, 0);
module_param(profile, charp, 0444);
module_param(run, charp, 0444);
MODULE_PARM_DESC(arm, "Explicitly acquire the two fixed target module references");
MODULE_PARM_DESC(profile, "Required profile mg186-mute-modules-v1");
MODULE_PARM_DESC(run, "Fresh32 lowercase hexadecimal capture run identity");

static const char *const target_names[] = { "ram_log_probe", "mtk_mod" };
static struct module *held[2];
static bool registered;
static char receipt[160];
static unsigned int receipt_bytes;

static int valid_run(const char *value)
{
	unsigned int i;
	if (!value || strnlen(value, 33) != 32) return 0;
	for (i = 0; i < 32; ++i)
		if (!((value[i] >= '0' && value[i] <= '9') ||
		      (value[i] >= 'a' && value[i] <= 'f'))) return 0;
	return 1;
}

static void put_targets(void)
{
	unsigned int i;
	for (i = 2; i; --i) {
		if (!held[i-1]) continue;
		module_put(held[i-1]);
		held[i-1] = NULL;
	}
}

static int lease_open(struct inode *inode, struct file *file)
{
	(void)inode;
	/* misc_open's fops_get already owns a reference to THIS_MODULE here.
	 * Refuse the small registration window while our init is COMING. */
	if (THIS_MODULE->state != MODULE_STATE_LIVE || !registered ||
	    !held[0] || !held[1]) return -ENODEV;
	if (!(file->f_mode & FMODE_READ) || (file->f_mode & FMODE_WRITE))
		return -EPERM;
	return 0;
}

static ssize_t lease_read(struct file *file, char __user *buffer,
	size_t count, loff_t *position)
{
	(void)file;
	return simple_read_from_buffer(buffer, count, position, receipt, receipt_bytes);
}

static const struct file_operations lease_operations = {
	.owner = THIS_MODULE,
	.open = lease_open,
	.read = lease_read,
};

static struct miscdevice lease_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "owner_trial_lease",
	.fops = &lease_operations,
	.mode = 0600,
};

static int __init owner_trial_lease_init(void)
{
	unsigned int i;
	int rc = 0;
	if (registered || held[0] || held[1]) return -EBUSY;
	if (!arm) return -EPERM;
	if (!profile || strcmp(profile, TRIAL_LEASE_PROFILE) || !valid_run(run))
		return -EINVAL;
	mutex_lock(&module_mutex);
	for (i = 0; i < 2; ++i) {
		struct module *target = find_module(target_names[i]);
		if (!target || target->state != MODULE_STATE_LIVE) { rc = -ENODEV; break; }
		/* try_module_get alone also permits COMING in this stock kernel. */
		if (!try_module_get(target)) { rc = -EBUSY; break; }
		held[i] = target;
	}
	mutex_unlock(&module_mutex);
	if (rc) goto failed;
	receipt_bytes = scnprintf(receipt, sizeof(receipt),
		"profile=%s\nrun=%s\ntargets=ram_log_probe,mtk_mod\n",
		TRIAL_LEASE_PROFILE, run);
	/* Publish only after acquiring both target references. */
	rc = misc_register(&lease_device);
	if (rc) goto failed;
	registered = true;
	return 0;
failed:
	put_targets();
	receipt_bytes = 0;
	return rc;
}

static void __exit owner_trial_lease_exit(void)
{
	if (registered) misc_deregister(&lease_device);
	registered = false;
	put_targets();
	receipt_bytes = 0;
}

module_init(owner_trial_lease_init);
module_exit(owner_trial_lease_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner mute-trial module lifetime keeper; no memory IO or launch");
