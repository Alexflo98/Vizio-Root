/* SPDX-License-Identifier: MIT */
#include <linux/module.h>
#include <linux/kallsyms.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "xhci_static_mapping_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_KALLSYMS_ALL) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || defined(CONFIG_THUMB2_KERNEL) || \
    CONFIG_PHYS_OFFSET != 0
#error "xHCI static mapping requires the reviewed MG186 ARM32 profile"
#endif

#define STATIC_LOOKUP 0xc001aed8UL
#define STATIC_BASE 0xf0000000UL
#define STATIC_BYTES 0x00200000UL
#define STATIC_FLAGS 0x40000001UL
#define XHCI_BASE 0xf00d4000UL
#define XHCI_BYTES 0x1000UL

/* Exact retained observer from the pinned stock Image, including list literal.
 * Same permanent map as the separately verified MUSB adapter. */
static const unsigned char static_lookup_code[80] = {
    0x44,0x20,0x9f,0xe5,0x08,0x30,0xb2,0xe5,0x20,0x30,0x43,0xe2,0x20,0x10,0x83,0xe2,
    0x02,0x00,0x51,0xe1,0x08,0x00,0x00,0x0a,0x04,0x10,0x93,0xe5,0x00,0x00,0x51,0xe1,
    0x05,0x00,0x00,0x8a,0x08,0xc0,0x93,0xe5,0x0c,0x10,0x81,0xe0,0x01,0x00,0x50,0xe1,
    0x03,0x00,0x00,0x3a,0x20,0x30,0x93,0xe5,0xf2,0xff,0xff,0xea,0x00,0x00,0xa0,0xe3,
    0x1e,0xff,0x2f,0xe1,0x03,0x00,0xa0,0xe1,0x1e,0xff,0x2f,0xe1,0x64,0xf9,0x5c,0xc0
};

static int read_target(void *to, unsigned long address, unsigned long bytes)
{
    if (!address || !bytes || address > ~0UL - (bytes - 1)) return -EINVAL;
    return probe_kernel_read(to, (const void *)address, bytes) ? -EFAULT : 0;
}

int owner_xhci_static_mapping_check(unsigned long registers,
    struct owner_xhci_static_mapping *out)
{
    typedef struct vm_struct *(*lookup_fn)(void *);
    struct owner_xhci_static_mapping result;
    struct vm_struct vm, *metadata;
    unsigned char code[sizeof(static_lookup_code)];
    unsigned long helper, offset;
    unsigned int i;
    int rc;

    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(phys_addr_t) != 4 || sizeof(struct vm_struct) != 32);
    BUILD_BUG_ON(offsetof(struct vm_struct, addr) != 4);
    BUILD_BUG_ON(offsetof(struct vm_struct, size) != 8);
    BUILD_BUG_ON(offsetof(struct vm_struct, flags) != 12);
    BUILD_BUG_ON(offsetof(struct vm_struct, phys_addr) != 24);
    if (!out || registers != XHCI_BASE) return -EINVAL;
    if ((unsigned long)probe_kernel_read != 0xc009ed30UL ||
        (unsigned long)kallsyms_lookup_name != 0xc007e1ccUL ||
        (unsigned long)memcpy != 0xc01c0680UL) return -EXDEV;
    helper = kallsyms_lookup_name("find_static_vm_vaddr");
    if (helper != STATIC_LOOKUP) return -EXDEV;
    rc = read_target(code, helper, sizeof(code));
    if (rc) return rc;
    for (i = 0; i < sizeof(code); ++i)
        if (code[i] != static_lookup_code[i]) return -EXDEV;
    metadata = ((lookup_fn)helper)((void *)registers);
    if (!metadata) return -ENODEV;
    if ((unsigned long)metadata & 3) return -EINVAL;
    rc = read_target(&vm, (unsigned long)metadata, sizeof(vm));
    if (rc) return rc;
    if ((unsigned long)vm.addr != STATIC_BASE || vm.phys_addr != STATIC_BASE ||
        vm.size != STATIC_BYTES || vm.flags != STATIC_FLAGS) return -EXDEV;
    offset = registers - STATIC_BASE;
    if (offset >= vm.size || XHCI_BYTES > vm.size - offset ||
        vm.phys_addr > ~0UL - offset || vm.phys_addr + offset != XHCI_BASE)
        return -EXDEV;
    result.registers = registers;
    result.metadata = (unsigned long)metadata;
    result.mapped_virtual = (unsigned long)vm.addr;
    result.mapped_physical = vm.phys_addr;
    result.mapped_bytes = vm.size;
    result.mapped_flags = vm.flags;
    result.resource_start = XHCI_BASE;
    result.resource_bytes = XHCI_BYTES;
    *out = result;
    return 0;
}
