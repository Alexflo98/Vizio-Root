/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <asm/memory.h>
#include "star_control_mapping_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_OF_ADDRESS) || defined(CONFIG_OF_DYNAMIC) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || CONFIG_PHYS_OFFSET != 0
#error "Star control resources require the reviewed static-OF MG186 ARM32 profile"
#endif

static const struct {
    const char *compatible;
    unsigned long start;
    unsigned int star_index;
} expected[OWNER_STAR_CONTROL_WINDOWS] = {
    { "Mediatek, CKGEN", 0xf000d000UL, OWNER_STAR_MAP_IPLL },
    { "Mediatek, PDWNC", 0xf0028000UL, OWNER_STAR_MAP_PDWNC }
};

static int contains(unsigned long base, unsigned long total,
    unsigned long address, unsigned long bytes)
{
    return base && total && bytes && base <= ~0UL - (total - 1) &&
        address >= base && address - base < total && bytes <= total - (address - base);
}

int owner_star_control_mapping_check_stock(const struct owner_star_binding *held,
    struct owner_star_control_mapping *out)
{
    struct owner_star_control_mapping result;
    struct owner_star_mapping again;
    struct device_node *node;
    struct resource res;
    unsigned long registers, offset;
    unsigned int i;
    int rc;
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(resource_size_t) != 4 || sizeof(struct resource) != 28);
    BUILD_BUG_ON(offsetof(struct resource, start) != 0);
    BUILD_BUG_ON(offsetof(struct resource, end) != 4);
    BUILD_BUG_ON(offsetof(struct resource, flags) != 12);
    if (!held || !out) return -EINVAL;
    if ((unsigned long)of_find_compatible_node != 0xc029efbcUL ||
        (unsigned long)of_address_to_resource != 0xc02a193cUL)
        return -ENOSYS;
    memset(&result, 0, sizeof(result));
    rc = owner_star_mapping_check_stock(held, &result.star);
    if (rc) return rc;
    for (i = 0; i < OWNER_STAR_CONTROL_WINDOWS; ++i) {
        node = of_find_compatible_node(NULL, NULL, expected[i].compatible);
        if (!node) return -ENODEV;
        /* Static OF get/put are identity/no-op. No reference is acquired or
         * leaked by the second lookup, which advances beyond this node. */
        if ((unsigned long)node < PAGE_OFFSET || ((unsigned long)node & 3) ||
            (unsigned long)node >= 0xf0000000UL ||
            sizeof(*node) > 0xf0000000UL - (unsigned long)node)
            return -EINVAL;
        if (of_find_compatible_node(node, NULL, expected[i].compatible))
            return -ENODEV;
        memset(&res, 0, sizeof(res));
        rc = of_address_to_resource(node, 0, &res);
        if (rc) return rc < 0 ? rc : -EIO;
        if ((res.flags & IORESOURCE_TYPE_BITS) != IORESOURCE_MEM ||
            res.start != expected[i].start || res.end < res.start ||
            res.end - res.start != 0xfffUL) return -EXDEV;
        registers = result.star.window[expected[i].star_index].registers;
        if (registers != res.start ||
            !contains(result.star.mapped_virtual, result.star.mapped_bytes,
                registers, 0x1000)) return -EXDEV;
        offset = registers - result.star.mapped_virtual;
        if (result.star.mapped_physical > ~0UL - offset ||
            result.star.mapped_physical + offset != res.start) return -EXDEV;
        result.control[i].node = (unsigned long)node;
        result.control[i].registers = registers;
        result.control[i].resource_start = res.start;
        result.control[i].resource_bytes = 0x1000;
        result.control[i].resource_flags = res.flags;
    }
    /* This repeats actual owner/context/pointer/resource/map observations.
     * No resource was added to the original binding; no unwind is needed. */
    rc = owner_star_mapping_check_stock(held, &again);
    if (rc) return rc;
    if (memcmp(&again, &result.star, sizeof(again))) return -EXDEV;
    *out = result;
    return 0;
}
