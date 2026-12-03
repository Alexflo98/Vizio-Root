#include "aproc_mute_linux.h"
#ifndef OWNER_APROC_MUTE_LINUX_TEST
#include <linux/cpu.h>
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/timekeeping.h>
#if !defined(CONFIG_ARM) || !defined(CONFIG_ARCH_MT5886) || \
    !defined(CONFIG_MACH_MT5886) || defined(CONFIG_MT53XX_EMI) || \
    defined(CC_SUPPORT_BL_DLYTIME_CUT)
#error "Mute diagnostic requires the audited ARM32 MT5886 owner profile"
#endif
extern spinlock_t mt53xx_bim_lock;
extern int MUC_aPwrGpio[4], MUC_aPwrPolarity[4];
extern int MUC_aOCGpio[4], MUC_aOCPolarity[4], MUC_aPortUsing[4];
#endif

#define MUTE_PHYSICAL 0xf0028640ul
#define MUTE_FIRST 0x28640u
#define MUTE_BYTES 0x4cu
#define MUTE_PINS ((1u << 5) | (1u << 11))

static DEFINE_MUTEX(mute_mutex);
static struct {
	const void *owner;
	struct module *client;
	void __iomem *io;
	unsigned int generation;
	int attempted, changed;
} mute_device;

struct mute_operation {
	unsigned long long started;
	unsigned int writes;
	int expired;
};

static int context_ok(void)
{
	return !in_atomic() && !irqs_disabled();
}

static int usb_profile_ok(void)
{
	static const int power[] = { -1, 213, -1, -1 };
	static const int power_polarity[] = { -1, 1, -1, -1 };
	static const int overcurrent[] = { -1, 404, -1, -1 };
	static const int oc_polarity[] = { -1, 0, -1, -1 };
	static const int ports[] = { 0, 1, 1, 0 };
	unsigned int i;
	if (num_online_cpus() != 1) return 0;
	for (i = 0; i < 4; ++i)
		if (MUC_aPwrGpio[i] != power[i] ||
		    MUC_aPwrPolarity[i] != power_polarity[i] ||
		    MUC_aOCGpio[i] != overcurrent[i] ||
		    MUC_aOCPolarity[i] != oc_polarity[i] ||
		    MUC_aPortUsing[i] != ports[i]) return 0;
	return 1;
}

static int profile_ok(void)
{
	struct device_node *chosen = of_find_node_by_path("/chosen");
	const char *value;
	int len, ok;
	if (!chosen) return 0;
	value = of_get_property(chosen, "owner,mute-profile", &len);
	ok = value && len == (int)sizeof(OWNER_MUTE_PROFILE) &&
		!memcmp(value, OWNER_MUTE_PROFILE, sizeof(OWNER_MUTE_PROFILE));
	of_node_put(chosen);
	return ok && usb_profile_ok();
}

static int lease_ok(const void *owner, const struct owner_aproc_mute_lease *lease)
{
	return mute_device.io && mute_device.owner == owner && lease->generation &&
		lease->generation == mute_device.generation;
}

static int deadline(struct mute_operation *op)
{
	if (ktime_get_ns() - op->started >= OWNER_MUTE_DEADLINE_NS) op->expired = 1;
	return op->expired ? -ETIMEDOUT : 0;
}

static int valid_offset(unsigned int offset, int write)
{
	return offset == 0x28640 || offset == 0x2864c ||
		(!write && offset == 0x28658) || offset == 0x28684 || offset == 0x28688;
}

static int mute_read(void *context, unsigned int offset, unsigned int *value)
{
	struct mute_operation *op = context;
	if (!valid_offset(offset, 0)) return -EINVAL;
	if (deadline(op)) return -ETIMEDOUT;
	*value = readl((unsigned char __iomem *)mute_device.io + offset - MUTE_FIRST);
	return deadline(op);
}

static int mute_write(void *context, unsigned int offset, unsigned int value)
{
	struct mute_operation *op = context;
	if (!valid_offset(offset, 1)) return -EINVAL;
	if (deadline(op)) return -ETIMEDOUT;
	++op->writes;
	mute_device.changed = 1;
	writel(value, (unsigned char __iomem *)mute_device.io + offset - MUTE_FIRST);
	return deadline(op);
}

int owner_aproc_mute_claim_linux(const void *owner, struct module *client,
	struct owner_aproc_mute_lease *lease)
{
	void __iomem *io;
	int rc = 0;
	if (!owner || !lease) return -EINVAL;
	if (!context_ok()) return -EWOULDBLOCK;
	if (!mutex_trylock(&mute_mutex)) return -EBUSY;
	if (mute_device.io) { rc = -EBUSY; goto done; }
	if (mute_device.generation == ~0u) { rc = -EOVERFLOW; goto done; }
	if (!profile_ok()) { rc = -EPERM; goto done; }
	if (client && !try_module_get(client)) { rc = -ENODEV; goto done; }
	if (!request_mem_region_exclusive(MUTE_PHYSICAL, MUTE_BYTES, "owner-mute-diagnostic")) {
		rc = -EBUSY; goto unpin;
	}
	io = ioremap(MUTE_PHYSICAL, MUTE_BYTES);
	if (!io) {
		release_mem_region(MUTE_PHYSICAL, MUTE_BYTES);
		rc = -ENOMEM; goto unpin;
	}
	mute_device.owner = owner;
	mute_device.client = client;
	mute_device.io = io;
	mute_device.attempted = mute_device.changed = 0;
	lease->generation = ++mute_device.generation;
	goto done;
unpin:
	if (client) module_put(client);
done:
	mutex_unlock(&mute_mutex);
	return rc;
}

int owner_aproc_mute_assert_linux(const void *owner,
	const struct owner_aproc_mute_lease *lease,
	struct owner_aproc_mute_linux_report *report)
{
	static const unsigned int offsets[] = { 0x28640, 0x2864c, 0x28658, 0x28684, 0x28688 };
	struct owner_aproc_mute_linux_report r = { 0 };
	struct mute_operation op = { 0, 0, 0 };
	struct owner_aproc_register_io io = { &op, mute_read, mute_write };
	unsigned long flags;
	unsigned int i;
	int rc;
	if (!owner || !lease || !report) return -EINVAL;
	if (!context_ok()) return -EWOULDBLOCK;
	if (!mutex_trylock(&mute_mutex)) return -EBUSY;
	if (!lease_ok(owner, lease)) { rc = -EPERM; goto done; }
	if (mute_device.attempted) { rc = -EALREADY; goto done; }
	if (!usb_profile_ok()) { rc = -EPERM; goto done; }
	op.started = ktime_get_ns();
	if (!spin_trylock_irqsave(&mt53xx_bim_lock, flags)) { rc = -EBUSY; goto done; }
	mute_device.attempted = 1;
	for (i = 0; i < 5; ++i) {
		rc = mute_read(&op, offsets[i], &r.preflight[i]);
		if (rc) goto unlock;
		r.preflight_valid |= 1u << i;
	}
	if ((r.preflight[1] & MUTE_PINS) != MUTE_PINS ||
	    (r.preflight[3] & (7u << 15)) || (r.preflight[4] & (7u << 6))) {
		rc = -EPERM; goto unlock;
	}
	r.core_ran = 1;
	r.core_result = owner_aproc_assert_mute(&io, &r.pins);
	rc = r.core_result ? -EIO : 0;
unlock:
	r.writes_attempted = op.writes;
	r.deadline_expired = op.expired;
	if (op.expired) rc = -ETIMEDOUT;
	spin_unlock_irqrestore(&mt53xx_bim_lock, flags);
	*report = r;
done:
	mutex_unlock(&mute_mutex);
	return rc;
}

int owner_aproc_mute_release_linux(const void *owner,
	const struct owner_aproc_mute_lease *lease)
{
	struct module *client;
	int rc = 0;
	if (!owner || !lease) return -EINVAL;
	if (!context_ok()) return -EWOULDBLOCK;
	if (!mutex_trylock(&mute_mutex)) return -EBUSY;
	if (!lease_ok(owner, lease)) { rc = -EPERM; goto done; }
	if (mute_device.changed) { rc = -EBUSY; goto done; }
	client = mute_device.client;
	iounmap(mute_device.io);
	release_mem_region(MUTE_PHYSICAL, MUTE_BYTES);
	mute_device.io = NULL;
	mute_device.owner = NULL;
	mute_device.client = NULL;
	if (client) module_put(client);
done:
	mutex_unlock(&mute_mutex);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_mute_claim_linux);
EXPORT_SYMBOL_GPL(owner_aproc_mute_assert_linux);
EXPORT_SYMBOL_GPL(owner_aproc_mute_release_linux);
