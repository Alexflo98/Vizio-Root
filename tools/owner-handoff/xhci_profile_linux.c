/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/kallsyms.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/platform_device.h>
#include <linux/usb.h>
#include <linux/usb/hcd.h>
#include <linux/string.h>
#include "xhci_profile_linux.h"
#include "xhci_profile_data.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_USB_XHCI_MTK_UPS) || !defined(CONFIG_KALLSYMS_ALL) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || CONFIG_PHYS_OFFSET != 0
#error "xHCI profile requires the reviewed initialized stock MG186 ARM32 kernel"
#endif
#ifndef OWNER_XHCI_PROFILE_DATA
#error "Generate the private xHCI profile include from pinned archived inputs"
#endif
#include OWNER_XHCI_PROFILE_DATA

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(struct platform_driver) != 0x58);
    BUILD_BUG_ON(offsetof(struct platform_driver, probe) != 0);
    BUILD_BUG_ON(offsetof(struct platform_driver, remove) != 4);
    BUILD_BUG_ON(offsetof(struct platform_driver, driver) != 0x14);
    BUILD_BUG_ON(offsetof(struct device_driver, name) != 0);
    BUILD_BUG_ON(offsetof(struct device_driver, owner) != 8);
    BUILD_BUG_ON(offsetof(struct device_driver, of_match_table) != 0x14);
    BUILD_BUG_ON(offsetof(struct device_driver, pm) != 0x34);
    BUILD_BUG_ON(sizeof(struct hc_driver) != 0xac);
    BUILD_BUG_ON(offsetof(struct hc_driver, description) != 0);
    BUILD_BUG_ON(offsetof(struct hc_driver, product_desc) != 4);
    BUILD_BUG_ON(offsetof(struct hc_driver, hcd_priv_size) != 8);
    BUILD_BUG_ON(offsetof(struct hc_driver, irq) != 0xc);
    BUILD_BUG_ON(offsetof(struct hc_driver, flags) != 0x10);
    BUILD_BUG_ON(offsetof(struct hc_driver, reset) != 0x14);
    BUILD_BUG_ON(offsetof(struct hc_driver, start) != 0x18);
    BUILD_BUG_ON(offsetof(struct hc_driver, stop) != 0x24);
    BUILD_BUG_ON(offsetof(struct hc_driver, shutdown) != 0x28);
    BUILD_BUG_ON(ARRAY_SIZE(owner_xhci_profile_symbols) != OWNER_XHCI_PROFILE_SYMBOL_COUNT);
    BUILD_BUG_ON(ARRAY_SIZE(owner_xhci_profile_rows) != OWNER_XHCI_PROFILE_ROW_COUNT);
    BUILD_BUG_ON(ARRAY_SIZE(owner_xhci_profile_fields) != OWNER_XHCI_PROFILE_FIELD_COUNT);
}

static int compare_row(const struct owner_xhci_profile_row *row)
{
    unsigned char observed[64];
    unsigned int at = 0, i, bytes;
    if (!row->address || !row->size || row->address > ~0u - (row->size - 1))
        return -EINVAL;
    while (at < row->size) {
        bytes = min_t(unsigned int, sizeof(observed), row->size - at);
        if (probe_kernel_read(observed, (const void *)(unsigned long)(row->address + at), bytes))
            return -EFAULT;
        for (i = 0; i < bytes; ++i)
            if (observed[i] != row->bytes[at + i]) return -EXDEV;
        at += bytes;
    }
    return 0;
}

int owner_xhci_profile_check(struct owner_xhci_profile *out)
{
    struct owner_xhci_profile result;
    unsigned int i;
    uint32_t value;
    int rc;

    check_layout();
    if (!out || ((unsigned long)out & 3) ||
        (unsigned long)out > ~0UL - (sizeof(*out) - 1)) return -EINVAL;
    if ((unsigned long)probe_kernel_read != 0xc009ed30UL ||
        (unsigned long)kallsyms_lookup_name != 0xc007e1ccUL ||
        (unsigned long)memcpy != 0xc01c0680UL) return -EXDEV;
    for (i = 0; i < OWNER_XHCI_PROFILE_SYMBOL_COUNT; ++i)
        if (kallsyms_lookup_name(owner_xhci_profile_symbols[i].name) !=
            owner_xhci_profile_symbols[i].address) return -EXDEV;
    for (i = 0; i < OWNER_XHCI_PROFILE_ROW_COUNT; ++i) {
        rc = compare_row(&owner_xhci_profile_rows[i]);
        if (rc) return rc;
    }
    for (i = 0; i < OWNER_XHCI_PROFILE_FIELD_COUNT; ++i) {
        if (probe_kernel_read(&value,
            (const void *)(unsigned long)owner_xhci_profile_fields[i].address, sizeof(value)))
            return -EFAULT;
        if (value != owner_xhci_profile_fields[i].value) return -EXDEV;
    }
    result.platform_driver = owner_xhci_profile_symbols[OWNER_XHCI_PROFILE_PLATFORM_SYMBOL].address;
    result.hc_driver = owner_xhci_profile_symbols[OWNER_XHCI_PROFILE_HC_SYMBOL].address;
    result.hcd_private_bytes = owner_xhci_profile_private_bytes;
    *out = result;
    return 0;
}
