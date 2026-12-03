/* SPDX-License-Identifier: MIT */
#include <linux/module.h>
#include <linux/kallsyms.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "usb_static_mapping_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_KALLSYMS_ALL) || !defined(CONFIG_MODULE_UNLOAD) || \
    defined(CONFIG_MODULE_FORCE_UNLOAD) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || defined(CONFIG_THUMB2_KERNEL) || \
    CONFIG_PHYS_OFFSET != 0
#error "Static USB mapping check requires the reviewed stock MG186 ARM32 profile"
#endif

#define STOCK_STATIC_LOOKUP 0xc001aed8UL
#define STOCK_MAP_BASE 0xf0000000UL
#define STOCK_MAP_BYTES 0x00200000UL
#define STOCK_MAP_FLAGS 0x40000001UL
#define MAC_PHYSICAL 0xf0050000UL
#define MAC_BYTES 0x4000UL
#define MAC_VARIABLE_OFFSET 0x18UL

/* Archived Image 5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883.
 * Exact retained observer includes its literal pointing to static_vmlist. */
static const unsigned char static_lookup_code[80] = {
    0x44,0x20,0x9f,0xe5,0x08,0x30,0xb2,0xe5,0x20,0x30,0x43,0xe2,0x20,0x10,0x83,0xe2,
    0x02,0x00,0x51,0xe1,0x08,0x00,0x00,0x0a,0x04,0x10,0x93,0xe5,0x00,0x00,0x51,0xe1,
    0x05,0x00,0x00,0x8a,0x08,0xc0,0x93,0xe5,0x0c,0x10,0x81,0xe0,0x01,0x00,0x50,0xe1,
    0x03,0x00,0x00,0x3a,0x20,0x30,0x93,0xe5,0xf2,0xff,0xff,0xea,0x00,0x00,0xa0,0xe3,
    0x1e,0xff,0x2f,0xe1,0x03,0x00,0xa0,0xe1,0x1e,0xff,0x2f,0xe1,0x64,0xf9,0x5c,0xc0
};

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(phys_addr_t) != 4 || sizeof(struct vm_struct) != 32);
    BUILD_BUG_ON(offsetof(struct vm_struct, addr) != 4);
    BUILD_BUG_ON(offsetof(struct vm_struct, size) != 8);
    BUILD_BUG_ON(offsetof(struct vm_struct, flags) != 12);
    BUILD_BUG_ON(offsetof(struct vm_struct, phys_addr) != 24);
    BUILD_BUG_ON(offsetof(struct vm_struct, caller) != 28);
    BUILD_BUG_ON(VM_IOREMAP != 1);
}

static int read_target(void *to, unsigned long address, unsigned long bytes)
{
    if (!address || !bytes || address > ~0UL - (bytes - 1)) return -EINVAL;
    return probe_kernel_read(to, (const void *)address, bytes) ? -EFAULT : 0;
}

static int separate(unsigned long a, unsigned long a_bytes,
    unsigned long b, unsigned long b_bytes)
{
    if (!a || !b || a > ~0UL - (a_bytes - 1) || b > ~0UL - (b_bytes - 1)) return 0;
    return a >= b ? a - b >= b_bytes : b - a >= a_bytes;
}

static int inside(unsigned long address, unsigned long bytes,
    unsigned long base, unsigned long total)
{
    return base && bytes && total && base <= ~0UL - (total - 1) &&
        address >= base && address - base < total && bytes <= total - (address - base);
}

int owner_usb_static_mapping_check(const struct owner_usb_module_profile *p,
    struct owner_usb_static_mapping *out)
{
    typedef struct vm_struct *(*static_lookup_fn)(void *);
    struct owner_usb_static_mapping result;
    struct vm_struct vm, *metadata;
    unsigned char code[sizeof(static_lookup_code)];
    unsigned long helper, mac, again, offset;
    unsigned int i;
    int rc;

    check_layout();
    if (!p || !out || !separate((unsigned long)p, sizeof(*p),
                                (unsigned long)out, sizeof(*out))) return -EINVAL;
    if (!p->module || p->sections[OWNER_USB_PROFILE_THIS_MODULE] != (unsigned long)p->module ||
        !inside((unsigned long)p->module, sizeof(*p->module), p->core_start, p->core_bytes) ||
        !separate((unsigned long)out, sizeof(*out), p->core_start, p->core_bytes) ||
        !p->sections[OWNER_USB_PROFILE_BSS] ||
        p->sections[OWNER_USB_PROFILE_BSS] > ~0UL - MAC_VARIABLE_OFFSET ||
        p->usb_mac_map != p->sections[OWNER_USB_PROFILE_BSS] + MAC_VARIABLE_OFFSET ||
        (p->usb_mac_map & 3) ||
        !inside(p->usb_mac_map, sizeof(mac), p->core_start, p->core_bytes)) return -EINVAL;
    if ((unsigned long)probe_kernel_read != 0xc009ed30UL ||
        (unsigned long)kallsyms_lookup_name != 0xc007e1ccUL ||
        (unsigned long)memcpy != 0xc01c0680UL) return -EXDEV;
    helper = kallsyms_lookup_name("find_static_vm_vaddr");
    if (helper != STOCK_STATIC_LOOKUP) return -EXDEV;
    rc = read_target(code, helper, sizeof(code));
    if (rc) return rc;
    for (i = 0; i < sizeof(code); ++i)
        if (code[i] != static_lookup_code[i]) return -EXDEV;
    rc = read_target(&mac, p->usb_mac_map, sizeof(mac));
    if (rc) return rc;
    if (!mac || (mac & 0xfff) || !inside(mac, MAC_BYTES, STOCK_MAP_BASE, STOCK_MAP_BYTES))
        return -EXDEV;
    metadata = ((static_lookup_fn)helper)((void *)mac);
    if (!metadata) return -ENODEV;
    if ((unsigned long)metadata & 3) return -EINVAL;
    rc = read_target(&vm, (unsigned long)metadata, sizeof(vm));
    if (rc) return rc;
    if ((unsigned long)vm.addr != STOCK_MAP_BASE || vm.phys_addr != STOCK_MAP_BASE ||
        vm.size != STOCK_MAP_BYTES || vm.flags != STOCK_MAP_FLAGS ||
        !inside(mac, MAC_BYTES, (unsigned long)vm.addr, vm.size)) return -EXDEV;
    offset = mac - (unsigned long)vm.addr;
    if (vm.phys_addr > ~0UL - offset || vm.phys_addr + offset != MAC_PHYSICAL)
        return -EXDEV;
    rc = read_target(&again, p->usb_mac_map, sizeof(again));
    if (rc) return rc;
    if (again != mac) return -EXDEV;
    result.module = p->module;
    result.mac_variable = p->usb_mac_map;
    result.mac_virtual = mac;
    result.static_metadata = (unsigned long)metadata;
    result.mapped_virtual = (unsigned long)vm.addr;
    result.mapped_physical = vm.phys_addr;
    result.mapped_bytes = vm.size;
    result.mapped_flags = vm.flags;
    result.expected_physical = MAC_PHYSICAL;
    result.aperture_bytes = MAC_BYTES;
    *out = result;
    return 0;
}
