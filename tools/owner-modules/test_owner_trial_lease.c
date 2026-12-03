/* SPDX-License-Identifier: MIT
 * Actual keeper source with explicit host models; no real kernel or TV. */
#define _POSIX_C_SOURCE 200809L
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <sys/types.h>

#define CONFIG_ARM 1
#define CONFIG_ARCH_MT5886 1
#define CONFIG_MACH_MT5886 1
#define CONFIG_MODULE_UNLOAD 1
#define CONFIG_PHYS_OFFSET 0
#define EPERM 1
#define EBUSY 16
#define ENODEV 19
#define EINVAL 22
#define EFAULT 14
#define __init
#define __exit
#define __user
#define loff_t long long
#define FMODE_READ 1u
#define FMODE_WRITE 2u
#define MISC_DYNAMIC_MINOR 255
#define module_param(name,type,mode) typedef int parameter_##name
#define MODULE_PARM_DESC(name,text) typedef int description_##name
#define module_init(name) typedef int init_##name
#define module_exit(name) typedef int exit_##name
#define MODULE_LICENSE(value) typedef int license
#define MODULE_DESCRIPTION(value) typedef int description
enum module_state { MODULE_STATE_LIVE, MODULE_STATE_COMING, MODULE_STATE_GOING, MODULE_STATE_UNFORMED };
struct module { enum module_state state; int refs; const char *name; };
static struct module self, logger, driver;
#define THIS_MODULE (&self)
struct mutex { int locked; };
struct mutex module_mutex;
struct inode { int unused; };
struct file { unsigned int f_mode; };
struct file_operations {
	struct module *owner;
	int (*open)(struct inode *, struct file *);
	ssize_t (*read)(struct file *, char *, size_t, loff_t *);
};
struct miscdevice { int minor; const char *name; const struct file_operations *fops; unsigned int mode; };
static void mutex_lock(struct mutex *lock);
static void mutex_unlock(struct mutex *lock);
static struct module *find_module(const char *name);
static bool try_module_get(struct module *module);
static void module_put(struct module *module);
static int misc_register(struct miscdevice *device);
static int misc_deregister(struct miscdevice *device);
static int scnprintf(char *buffer, size_t bytes, const char *format, ...);
static ssize_t simple_read_from_buffer(void *to, size_t count, loff_t *position,
	const void *from, size_t available);
static int open_fd(struct file *file);
#include "owner_trial_lease.c"

static struct {
	unsigned int finds, target_gets, target_puts, registrations, deregistrations;
	int missing, get_failure, register_error, early_open;
	bool node;
} model;
static unsigned int cases;

static void mutex_lock(struct mutex *lock) { assert(lock == &module_mutex && !lock->locked); lock->locked = 1; }
static void mutex_unlock(struct mutex *lock) { assert(lock == &module_mutex && lock->locked); lock->locked = 0; }
static struct module *find_module(const char *name)
{
	assert(module_mutex.locked);
	++model.finds;
	assert(!strcmp(name, model.finds == 1 ? "ram_log_probe" : "mtk_mod"));
	return model.missing == (int)model.finds ? NULL : model.finds == 1 ? &logger : &driver;
}
static bool try_module_get(struct module *module)
{
	/* Stock accepts COMING here; the production callback must reject it. */
	if (module == &self) {
		if (module->state == MODULE_STATE_GOING) return false;
		++module->refs; return true;
	}
	assert(module_mutex.locked && module->state == MODULE_STATE_LIVE);
	++model.target_gets;
	if (model.get_failure == (module == &logger ? 1 : 2)) return false;
	++module->refs; return true;
}
static void module_put(struct module *module)
{
	assert(!module_mutex.locked && module->refs > 0);
	--module->refs;
	if (module != &self) {
		assert(!model.node); /* Node withdrawn before exit releases its targets. */
		++model.target_puts;
	}
}
static int misc_register(struct miscdevice *device)
{
	struct file file = { FMODE_READ };
	assert(!module_mutex.locked && logger.refs == 1 && driver.refs == 1);
	assert(device->minor == MISC_DYNAMIC_MINOR && device->mode == 0600);
	assert(!strcmp(device->name, "owner_trial_lease") && device->fops->owner == &self);
	++model.registrations;
	model.early_open = open_fd(&file);
	assert(model.early_open == -ENODEV && self.refs == 0);
	if (model.register_error) return model.register_error;
	model.node = true; return 0;
}
static int misc_deregister(struct miscdevice *device)
{
	assert(device == &lease_device && model.node && self.refs == 0 && !module_mutex.locked);
	assert(logger.refs == 1 && driver.refs == 1);
	model.node = false; ++model.deregistrations; return 0;
}
static int scnprintf(char *buffer, size_t bytes, const char *format, ...)
{
	int n; va_list args; va_start(args, format); n = vsnprintf(buffer, bytes, format, args); va_end(args);
	assert(n >= 0 && (size_t)n < bytes); return n;
}
static ssize_t simple_read_from_buffer(void *to, size_t count, loff_t *position,
	const void *from, size_t available)
{
	size_t n;
	if (*position < 0) return -EINVAL;
	if ((unsigned long long)*position >= available || !count) return 0;
	if (!to) return -EFAULT;
	n = available - (size_t)*position; if (n > count) n = count;
	memcpy(to, (const char *)from + (size_t)*position, n); *position += (loff_t)n; return (ssize_t)n;
}
static int open_fd(struct file *file)
{
	int rc;
	if (!try_module_get(lease_operations.owner)) return -ENODEV;
	rc = lease_operations.open(NULL, file);
	if (rc) module_put(lease_operations.owner);
	return rc;
}
static int normal_remove(struct module *module)
{
	if (module->refs) return -EBUSY;
	module->state = MODULE_STATE_GOING;
	if (module == &self) owner_trial_lease_exit();
	return 0;
}
static void reset(void)
{
	assert(!held[0] && !held[1] && !registered && !module_mutex.locked);
	memset(&model, 0, sizeof(model));
	self = (struct module){MODULE_STATE_COMING, 0, "owner_trial_lease"};
	logger = (struct module){MODULE_STATE_LIVE, 0, "ram_log_probe"};
	driver = (struct module){MODULE_STATE_LIVE, 0, "mtk_mod"};
	arm = true; profile = TRIAL_LEASE_PROFILE; run = "0123456789abcdef0123456789abcdef";
	receipt_bytes = 0; ++cases;
}
static void failed(int expected)
{
	assert(owner_trial_lease_init() == expected);
	assert(!held[0] && !held[1] && !registered && !model.node && !module_mutex.locked);
	assert(logger.refs == 0 && driver.refs == 0 && self.refs == 0);
}

int main(void)
{
	unsigned int target, state, mode;
	struct file file = { FMODE_READ };
	char buffer[160], expected[160]; loff_t position; ssize_t n;
	reset(); arm = false; failed(-EPERM); assert(model.finds == 0);
	reset(); profile = "wrong"; failed(-EINVAL); assert(model.finds == 0);
	reset(); profile = NULL; failed(-EINVAL);
	reset(); run = NULL; failed(-EINVAL);
	reset(); run = "short"; failed(-EINVAL);
	reset(); run = "0123456789ABCDEF0123456789ABCDEF"; failed(-EINVAL);
	reset(); run = "0123456789abcdef0123456789abcdef0"; failed(-EINVAL);
	for (target = 1; target <= 2; ++target) {
		reset(); model.missing = (int)target; failed(-ENODEV);
		assert(model.target_puts == target-1);
		reset(); model.get_failure = (int)target; failed(-EBUSY);
		assert(model.target_puts == target-1);
		for (state = MODULE_STATE_COMING; state <= MODULE_STATE_UNFORMED; ++state) {
			reset(); (target == 1 ? &logger : &driver)->state = (enum module_state)state;
			failed(-ENODEV); assert(model.target_puts == target-1);
		}
	}
	reset(); model.register_error = -EBUSY; failed(-EBUSY);
	assert(model.target_puts == 2 && model.deregistrations == 0);
	reset(); assert(owner_trial_lease_init() == 0); self.state = MODULE_STATE_LIVE;
	assert(owner_trial_lease_init() == -EBUSY && model.registrations == 1);
	assert(normal_remove(&logger) == -EBUSY && normal_remove(&driver) == -EBUSY);
	assert(open_fd(&file) == 0 && self.refs == 1);
	assert(normal_remove(&self) == -EBUSY && normal_remove(&logger) == -EBUSY);
	position = 0; memset(buffer, 0, sizeof(buffer));
	n = lease_read(&file, buffer, 7, &position); assert(n == 7 && position == 7);
	n = lease_read(&file, buffer+7, sizeof(buffer)-8, &position); assert(n > 0);
	snprintf(expected, sizeof(expected), "profile=%s\nrun=%s\ntargets=ram_log_probe,mtk_mod\n", TRIAL_LEASE_PROFILE, run);
	assert(!strcmp(buffer, expected) && position == (loff_t)strlen(expected));
	assert(lease_read(&file, buffer, sizeof(buffer), &position) == 0);
	position = -1; assert(lease_read(&file, buffer, 1, &position) == -EINVAL);
	position = 0; assert(lease_read(&file, NULL, 1, &position) == -EFAULT && position == 0);
	assert(lease_read(&file, buffer, 0, &position) == 0 && position == 0);
	/* Multiple FDs hold independent keeper refs; target refs belong to the keeper. */
	assert(open_fd(&file) == 0 && self.refs == 2 && logger.refs == 1);
	module_put(&self); assert(normal_remove(&self) == -EBUSY);
	module_put(&self); assert(normal_remove(&self) == 0);
	assert(!registered && logger.refs == 0 && driver.refs == 0 && model.deregistrations == 1);
	assert(normal_remove(&logger) == 0 && normal_remove(&driver) == 0);
	for (mode = 0; mode <= 3; ++mode) {
		if (mode == FMODE_READ) continue;
		reset(); assert(owner_trial_lease_init() == 0); self.state = MODULE_STATE_LIVE;
		file.f_mode = mode; assert(open_fd(&file) == -EPERM && self.refs == 0);
		assert(normal_remove(&self) == 0);
	}
	reset(); assert(owner_trial_lease_init() == 0); self.state = MODULE_STATE_LIVE;
	assert(normal_remove(&self) == 0); /* Loaded keeper without an FD is unloadable. */
	printf("PASS %u keeper source-model cases; normal-unload/VFS behavior modeled, no TV\n", cases);
	return 0;
}
