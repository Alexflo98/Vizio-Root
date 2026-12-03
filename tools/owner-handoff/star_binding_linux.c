/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/sched.h>
#include <linux/ktime.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/percpu.h>
#include <linux/string.h>
#include "star_binding_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_MAC5886_MII) || !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || CONFIG_PHYS_OFFSET != 0
#error "Star binding requires the reviewed stock MG186 ARM32 profile"
#endif

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(offsetof(struct platform_device, dev) != 0x10);
    BUILD_BUG_ON(offsetof(struct platform_device, name) != 0);
    BUILD_BUG_ON(offsetof(struct platform_device, id) != 4);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct device, bus) != 0x4c);
    BUILD_BUG_ON(offsetof(struct device, driver) != 0x50);
    BUILD_BUG_ON(offsetof(struct device, driver_data) != 0x58);
    BUILD_BUG_ON(offsetof(struct device, parent) != 0);
    BUILD_BUG_ON(offsetof(struct mutex, owner) != 0x10);
    BUILD_BUG_ON(offsetof(struct device_driver, bus) != 4);
    BUILD_BUG_ON(offsetof(struct device_driver, owner) != 8);
    BUILD_BUG_ON(offsetof(struct platform_driver, driver) != 0x14);
    BUILD_BUG_ON(sizeof(struct net_device) != 0x480);
    BUILD_BUG_ON(offsetof(struct net_device, netdev_ops) != 0x118);
    BUILD_BUG_ON(offsetof(struct net_device, pcpu_refcnt) != 0x25c);
    /* reg_state is an eight-bit bitfield: byte 0x278 is grounded in stock
     * instructions and the separately compiled getter, not offsetof. */
    BUILD_BUG_ON(offsetof(struct net_device, dev) != 0x290);
    BUILD_BUG_ON(NETREG_REGISTERED != 1);
}

static int services(void)
{
    check_layout();
    return (unsigned long)&platform_bus_type == 0xc05dd198UL &&
        (unsigned long)bus_find_device_by_name == 0xc01fa330UL &&
        (unsigned long)mutex_trylock == 0xc040b310UL &&
        (unsigned long)mutex_unlock == 0xc040b39cUL &&
        (unsigned long)put_device == 0xc01f8430UL &&
        (unsigned long)rtnl_trylock == 0xc030f8ccUL &&
        (unsigned long)probe_kernel_read == 0xc009ed30UL &&
        (unsigned long)ktime_get == 0xc006cd58UL &&
        (unsigned long)__per_cpu_offset == 0xc05ca7d0UL;
}

static int range(unsigned long p, unsigned long bytes)
{
    return p && !(p & 3) && bytes && p <= ~0UL - (bytes - 1);
}

static int word(unsigned long p, unsigned long offset, unsigned long *out)
{
    if (!range(p, offset + 4)) return -EINVAL;
    return probe_kernel_read(out, (void *)(p + offset), 4) ? -EFAULT : 0;
}

static int own_mutex(unsigned long mutex, struct task_struct *owner)
{
    unsigned long found;
    int rc = word(mutex, offsetof(struct mutex, owner), &found);
    return rc ? rc : (found == (unsigned long)owner ? 0 : -EPERM);
}

static int scheduling_context(void)
{
    unsigned long flags;
    asm volatile("mrs %0, cpsr" : "=r" (flags));
    return (flags & 0x80) || preempt_count() || in_interrupt() ||
        current->rcu_read_lock_nesting || current->state != TASK_RUNNING ? -EWOULDBLOCK : 0;
}

static int owners(struct owner_star_binding *s)
{
    int rc;
    if (current != s->owner) return -EPERM;
    rc = own_mutex(0xc05d29a8UL, current);
    if (rc) return rc;
    if (s->device_locked) {
        rc = own_mutex((unsigned long)&s->device->mutex, current);
        if (rc) return rc;
    }
    if (s->rtnl_locked) return own_mutex(s->profile.rtnl_mutex, current);
    return 0;
}

static int deadline(const struct owner_star_worker_limits *limits)
{
    s64 now = ktime_to_ns(ktime_get());
    return now < 0 || (uint64_t)now >= limits->deadline_ns ? -ETIME : 0;
}

static int release_owned(struct owner_star_binding *s)
{
    int rc;
    if (s->device_locked || s->rtnl_locked || s->netdev_held) {
        rc = scheduling_context();
        if (!rc) rc = owners(s);
        if (rc) return rc; /* Preserve everything if cleanup ownership is unknown. */
    }
    if (s->netdev_held) { dev_put(s->netdev); s->netdev_held = 0; }
    if (s->rtnl_locked) {
        ((void (*)(void))s->profile.raw_rtnl_unlock)();
        s->rtnl_locked = 0;
    }
    if (s->device_locked) {
        mutex_unlock(&s->device->mutex);
        s->device_locked = 0;
    }
    if (s->device) { put_device(s->device); s->device = NULL; }
    s->netdev = NULL; s->pdev = NULL;
    return 0;
}

static int failed(struct owner_star_binding *s, int rc)
{
    s->result = rc;
    s->cleanup_error = release_owned(s);
    s->phase = s->cleanup_error ? OWNER_STAR_BINDING_RETAINED_FAILURE : OWNER_STAR_BINDING_FAILED;
    return rc;
}

static int platform_identity(struct owner_star_binding *s)
{
    unsigned long pdev = (unsigned long)s->pdev, dev = (unsigned long)s->device;
    unsigned long value, driver, name;
    char observed[9];
    int rc;
    if (!range(pdev, sizeof(*s->pdev))) return -EINVAL;
    rc = word(dev, offsetof(struct device, bus), &value);
    if (rc) return rc;
    if (value != (unsigned long)&platform_bus_type) return -ENODEV;
    rc = word(dev, offsetof(struct device, driver), &driver);
    if (rc) return rc;
    if (driver != s->profile.platform_driver + 0x14) return -ENODEV;
    rc = word(driver, offsetof(struct device_driver, owner), &value);
    if (rc) return rc;
    if (value) return -ENODEV;
    rc = word(driver, offsetof(struct device_driver, bus), &value);
    if (rc) return rc;
    if (value != (unsigned long)&platform_bus_type) return -ENODEV;
    rc = word(s->profile.saved_pdev, 0, &value);
    if (rc) return rc;
    if (value != pdev) return -ENODEV;
    rc = word(pdev, offsetof(struct platform_device, id), &value);
    if (rc) return rc;
    if (value != ~0UL) return -ENODEV;
    rc = word(pdev, offsetof(struct platform_device, name), &name);
    if (rc) return rc;
    if (!name || name > ~0UL - 8) return -EINVAL;
    if (probe_kernel_read(observed, (const void *)name, sizeof(observed))) return -EFAULT;
    if (memcmp(observed, "star-eth", sizeof(observed))) return -ENODEV;
    return 0;
}

static int netdev_identity_get(struct owner_star_binding *s)
{
    unsigned long netdev, value;
    unsigned char registration;
    int rc = word((unsigned long)s->device, offsetof(struct device, driver_data), &netdev);
    if (rc) return rc;
    if (!range(netdev, 0x480 + 0x140) || (netdev & 31)) return -EINVAL;
    if (probe_kernel_read(&registration,
            (void *)(netdev + 0x278), 1)) return -EFAULT;
    if (registration != NETREG_REGISTERED) return -ENODEV;
    rc = word(netdev, offsetof(struct net_device, netdev_ops), &value);
    if (rc) return rc;
    if (value != s->profile.netdev_ops) return -ENODEV;
    rc = word(netdev, offsetof(struct net_device, dev) + offsetof(struct device, parent), &value);
    if (rc) return rc;
    if (value != (unsigned long)s->device) return -ENODEV;
    /* Independently grounded private-prefix backlinks, not a vendor struct cast. */
    rc = word(netdev, 0x480 + 0xb4, &value);
    if (rc) return rc;
    if (value != (unsigned long)s->device) return -ENODEV;
    rc = word(netdev, 0x480 + 0xb8, &value);
    if (rc) return rc;
    if (value != netdev) return -ENODEV;
    rc = word(netdev, offsetof(struct net_device, pcpu_refcnt), &value);
    if (rc) return rc;
    if (!range(value, sizeof(int))) return -EINVAL;
    s->netdev = (struct net_device *)netdev;
    dev_hold(s->netdev);
    s->netdev_held = 1;
    return 0;
}

int owner_star_binding_prepare_stock(struct owner_star_binding *s,
    const struct owner_star_worker_limits *limits)
{
    int rc;
    if (!s || !limits || !limits->deadline_ns || limits->deadline_ns > 0x7fffffffffffffffULL ||
        !limits->scan_steps || limits->scan_steps > OWNER_STAR_MAX_SCAN_STEPS ||
        !limits->workers || limits->workers > OWNER_STAR_MAX_WORKERS ||
        !limits->exit_polls || limits->exit_polls > OWNER_STAR_MAX_EXIT_POLLS) return -EINVAL;
    if (s->phase != OWNER_STAR_BINDING_FRESH) return -EALREADY;
    s->phase = OWNER_STAR_BINDING_PREPARING; s->owner = current;
    if (!services()) return failed(s, -ENOSYS);
    rc = scheduling_context();
    if (!rc) rc = owners(s);
    if (!rc) rc = deadline(limits);
    if (rc) return failed(s, rc);
    s->stage = OWNER_STAR_BINDING_PROFILE;
    rc = owner_star_profile_check(&s->profile);
    if (rc) return failed(s, rc);
    rc = deadline(limits);
    if (rc) return failed(s, rc);
    s->stage = OWNER_STAR_BINDING_LOOKUP;
    s->device = bus_find_device_by_name(&platform_bus_type, NULL, "star-eth");
    if (!s->device) return failed(s, -ENODEV);
    s->pdev = to_platform_device(s->device);
    s->stage = OWNER_STAR_BINDING_DEVICE_LOCK;
    if (!mutex_trylock(&s->device->mutex)) return failed(s, -EBUSY);
    s->device_locked = 1;
    s->stage = OWNER_STAR_BINDING_DEVICE_IDENTITY;
    rc = owners(s);
    if (!rc) rc = platform_identity(s);
    if (!rc) rc = deadline(limits);
    if (rc) return failed(s, rc);
    s->stage = OWNER_STAR_BINDING_WORKERS;
    rc = owner_star_worker_observe_stock(&s->worker, s->pdev, limits, &s->worker_report);
    if (rc) return failed(s, rc);
    rc = owners(s);
    if (!rc) rc = deadline(limits);
    if (rc) return failed(s, rc);
    s->stage = OWNER_STAR_BINDING_RTNL;
    if (!rtnl_trylock()) return failed(s, -EBUSY);
    s->rtnl_locked = 1;
    s->stage = OWNER_STAR_BINDING_NETDEV;
    rc = owners(s);
    if (!rc) rc = platform_identity(s);
    if (!rc) rc = netdev_identity_get(s);
    if (!rc) rc = deadline(limits);
    if (rc) return failed(s, rc);
    s->stage = OWNER_STAR_BINDING_COMPLETE;
    s->phase = OWNER_STAR_BINDING_HELD;
    return s->result = 0;
}

int owner_star_binding_release_preterminal_stock(struct owner_star_binding *s)
{
    if (!s) return -EINVAL;
    if (s->phase != OWNER_STAR_BINDING_HELD) return -EALREADY;
    s->cleanup_error = release_owned(s);
    if (s->cleanup_error) {
        s->phase = OWNER_STAR_BINDING_RETAINED_FAILURE;
        return s->cleanup_error;
    }
    s->phase = OWNER_STAR_BINDING_RELEASED;
    return 0;
}

int owner_star_binding_retain_for_terminal_stock(struct owner_star_binding *s)
{
    int rc;
    if (!s) return -EINVAL;
    if (s->phase != OWNER_STAR_BINDING_HELD) return -EALREADY;
    rc = owners(s);
    if (rc) return rc;
    if (!s->device || !s->pdev || !s->netdev || !s->device_locked ||
        !s->rtnl_locked || !s->netdev_held) return -EINVAL;
    s->phase = OWNER_STAR_BINDING_TERMINAL;
    return 0;
}
