/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/kallsyms.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/platform_device.h>
#include <linux/netdevice.h>
#include <linux/string.h>
#include "star_profile_linux.h"
#include "star_profile_data.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_MAC5886_MII) || !defined(CONFIG_KALLSYMS_ALL) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || CONFIG_PHYS_OFFSET != 0
#error "Star profile requires the reviewed built-in stock MG186 ARM32 kernel"
#endif
#ifndef OWNER_STAR_PROFILE_DATA
#error "Generate the private Star profile include from pinned archived inputs"
#endif
#include OWNER_STAR_PROFILE_DATA

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(struct platform_driver) != 0x58);
    BUILD_BUG_ON(offsetof(struct platform_driver, probe) != 0);
    BUILD_BUG_ON(offsetof(struct platform_driver, remove) != 4);
    BUILD_BUG_ON(offsetof(struct platform_driver, shutdown) != 8);
    BUILD_BUG_ON(offsetof(struct platform_driver, suspend) != 12);
    BUILD_BUG_ON(offsetof(struct platform_driver, resume) != 16);
    BUILD_BUG_ON(offsetof(struct platform_driver, driver) != 20);
    BUILD_BUG_ON(offsetof(struct device_driver, name) != 0);
    BUILD_BUG_ON(offsetof(struct device_driver, owner) != 8);
    BUILD_BUG_ON(offsetof(struct device_driver, of_match_table) != 20);
    BUILD_BUG_ON(offsetof(struct device_driver, pm) != 52);
    BUILD_BUG_ON(sizeof(struct net_device_ops) != 208);
    BUILD_BUG_ON(ARRAY_SIZE(owner_star_profile_symbols) != 11);
    BUILD_BUG_ON(ARRAY_SIZE(owner_star_profile_rows) != 8);
    BUILD_BUG_ON(ARRAY_SIZE(owner_star_profile_fields) != 9);
}

static int compare_row(const struct owner_star_profile_row *row)
{
    unsigned char observed[64];
    unsigned int at = 0, count, i;
    if (!row->address || !row->size || row->address > ~0u - (row->size - 1))
        return -EINVAL;
    while (at < row->size) {
        count = min_t(unsigned int, sizeof(observed), row->size - at);
        if (probe_kernel_read(observed,
            (const void *)(unsigned long)(row->address + at), count)) return -EFAULT;
        for (i = 0; i < count; ++i)
            if (observed[i] != row->bytes[at + i]) return -EXDEV;
        at += count;
    }
    return 0;
}

int owner_star_profile_check(struct owner_star_profile *out)
{
    struct owner_star_profile result;
    uint32_t value;
    unsigned int i;
    int rc;
    check_layout();
    if (!out || ((unsigned long)out & 3) ||
        (unsigned long)out > ~0UL - (sizeof(*out) - 1)) return -EINVAL;
    if ((unsigned long)kallsyms_lookup_name != 0xc007e1ccUL ||
        (unsigned long)probe_kernel_read != 0xc009ed30UL ||
        (unsigned long)memcpy != 0xc01c0680UL) return -EXDEV;
    for (i = 0; i < ARRAY_SIZE(owner_star_profile_symbols); ++i)
        if (kallsyms_lookup_name(owner_star_profile_symbols[i].name) !=
            owner_star_profile_symbols[i].address) return -EXDEV;
    for (i = 0; i < ARRAY_SIZE(owner_star_profile_rows); ++i) {
        rc = compare_row(&owner_star_profile_rows[i]);
        if (rc) return rc;
    }
    for (i = 0; i < ARRAY_SIZE(owner_star_profile_fields); ++i) {
        if (probe_kernel_read(&value,
            (const void *)(unsigned long)owner_star_profile_fields[i].address,
            sizeof(value))) return -EFAULT;
        if (value != owner_star_profile_fields[i].value) return -EXDEV;
    }
    result.platform_driver = owner_star_profile_symbols[0].address;
    result.netdev_ops = owner_star_profile_symbols[1].address;
    result.raw_rtnl_unlock = owner_star_profile_symbols[7].address;
    result.rtnl_mutex = owner_star_profile_symbols[8].address;
    result.pm_mutex = owner_star_profile_symbols[9].address;
    result.saved_pdev = owner_star_profile_symbols[10].address;
    *out = result;
    return 0;
}
