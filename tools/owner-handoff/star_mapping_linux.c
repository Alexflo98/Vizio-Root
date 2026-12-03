/* SPDX-License-Identifier: MIT */
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/netdevice.h>
#include <linux/sched.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/kallsyms.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <asm/thread_info.h>
#include <asm/ptrace.h>
#include "star_mapping_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_MAC5886_MII) || !defined(CONFIG_OF_ADDRESS) || \
    !defined(CONFIG_KALLSYMS_ALL) || !defined(CONFIG_MUTEX_SPIN_ON_OWNER) || \
    defined(CONFIG_OF_DYNAMIC) || defined(CONFIG_ARM_LPAE) || \
    defined(CONFIG_CPU_BIG_ENDIAN) || defined(CONFIG_THUMB2_KERNEL) || \
    CONFIG_PHYS_OFFSET != 0
#error "Star mapping requires the reviewed static-OF MG186 ARM32 profile"
#endif

#define STATIC_LOOKUP 0xc001aed8UL
#define STATIC_BASE 0xf0000000UL
#define STATIC_BYTES 0x00200000UL
#define STATIC_FLAGS 0x40000001UL
#define PRIVATE_BASE 0x480UL

/* Source-family policy, checked against current OF metadata; not live evidence. */
static const struct {
    unsigned long physical, bytes, private_offset;
} expected[OWNER_STAR_MAPPING_WINDOWS] = {
    { 0xf0032000UL, 0x140, 4 },
    { 0xf000d400UL, 0x140, 8 },
    { 0xf000d000UL, 0x140, 24 },
    { 0xf0028000UL, 0x140, 12 },
    { 0xf0008000UL, 0x1000, 0 }
};

/* Same pinned retained observer used by the existing USB mapping adapters. */
static const unsigned char static_lookup_code[80] = {
    0x44,0x20,0x9f,0xe5,0x08,0x30,0xb2,0xe5,0x20,0x30,0x43,0xe2,0x20,0x10,0x83,0xe2,
    0x02,0x00,0x51,0xe1,0x08,0x00,0x00,0x0a,0x04,0x10,0x93,0xe5,0x00,0x00,0x51,0xe1,
    0x05,0x00,0x00,0x8a,0x08,0xc0,0x93,0xe5,0x0c,0x10,0x81,0xe0,0x01,0x00,0x50,0xe1,
    0x03,0x00,0x00,0x3a,0x20,0x30,0x93,0xe5,0xf2,0xff,0xff,0xea,0x00,0x00,0xa0,0xe3,
    0x1e,0xff,0x2f,0xe1,0x03,0x00,0xa0,0xe1,0x1e,0xff,0x2f,0xe1,0x64,0xf9,0x5c,0xc0
};

static int object_range(unsigned long p, unsigned long bytes)
{
    return p >= PAGE_OFFSET && !(p & 3) && bytes &&
        p < STATIC_BASE && bytes <= STATIC_BASE - p;
}
static int read_object(void *out, unsigned long p, unsigned long bytes)
{
    if (!object_range(p, bytes)) return -EINVAL;
    return probe_kernel_read(out, (const void *)p, bytes) ? -EFAULT : 0;
}
static int owner_word(unsigned long mutex, const struct task_struct *owner)
{
    unsigned long observed;
    int rc;
    if (!object_range(mutex, 20)) return -EINVAL;
    rc = read_object(&observed, mutex + 16, sizeof(observed));
    return rc ? rc : (observed == (unsigned long)owner ? 0 : -EPERM);
}
static int held_now(const struct owner_star_binding *s)
{
    unsigned long cpsr;
    int rc;
    asm volatile("mrs %0, cpsr" : "=r" (cpsr) : : "memory");
    if ((cpsr & (MODE_MASK | PSR_T_BIT | PSR_E_BIT | PSR_I_BIT)) != SVC_MODE ||
        preempt_count() || current->rcu_read_lock_nesting ||
        current->state != TASK_RUNNING) return -EWOULDBLOCK;
    if (s->phase != OWNER_STAR_BINDING_HELD || s->stage != OWNER_STAR_BINDING_COMPLETE ||
        s->result || s->cleanup_error || current != s->owner ||
        s->device_locked != 1 || s->rtnl_locked != 1 || s->netdev_held != 1 ||
        !object_range((unsigned long)s->pdev, sizeof(*s->pdev)) ||
        s->device != &s->pdev->dev ||
        !object_range((unsigned long)s->netdev, PRIVATE_BASE + 0x140) ||
        ((unsigned long)s->netdev & 31) ||
        s->profile.rtnl_mutex != 0xc05e5f98UL) return -EINVAL;
    rc = owner_word(0xc05d29a8UL, current);
    if (!rc) rc = owner_word((unsigned long)&s->device->mutex, current);
    if (!rc) rc = owner_word(s->profile.rtnl_mutex, current);
    return rc;
}
static int layout_and_services(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(phys_addr_t) != 4 || sizeof(resource_size_t) != 4);
    BUILD_BUG_ON(offsetof(struct platform_device, dev) != 0x10);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct mutex, owner) != 16);
    BUILD_BUG_ON(sizeof(struct net_device) != PRIVATE_BASE);
    BUILD_BUG_ON(offsetof(struct net_device, base_addr) != 0x24);
    BUILD_BUG_ON(sizeof(struct resource) != 28);
    BUILD_BUG_ON(offsetof(struct resource, start) != 0);
    BUILD_BUG_ON(offsetof(struct resource, end) != 4);
    BUILD_BUG_ON(offsetof(struct resource, flags) != 12);
    BUILD_BUG_ON(sizeof(struct vm_struct) != 32);
    BUILD_BUG_ON(offsetof(struct vm_struct, addr) != 4);
    BUILD_BUG_ON(offsetof(struct vm_struct, size) != 8);
    BUILD_BUG_ON(offsetof(struct vm_struct, flags) != 12);
    BUILD_BUG_ON(offsetof(struct vm_struct, phys_addr) != 24);
    return (unsigned long)probe_kernel_read == 0xc009ed30UL &&
        (unsigned long)kallsyms_lookup_name == 0xc007e1ccUL &&
        (unsigned long)of_find_compatible_node == 0xc029efbcUL &&
        (unsigned long)of_address_to_resource == 0xc02a193cUL &&
        (unsigned long)memcpy == 0xc01c0680UL;
}
static int mapping_words(const struct owner_star_binding *s,
    unsigned long words[OWNER_STAR_MAPPING_WINDOWS])
{
    unsigned long base;
    unsigned int i;
    int rc;
    for (i = 0; i < OWNER_STAR_MAPPING_WINDOWS; ++i) {
        rc = read_object(&words[i], (unsigned long)s->netdev + PRIVATE_BASE +
            expected[i].private_offset, sizeof(words[i]));
        if (rc) return rc;
        if (words[i] != expected[i].physical) return -EXDEV;
    }
    rc = read_object(&base, (unsigned long)s->netdev + 0x24, sizeof(base));
    if (rc) return rc;
    return base == words[OWNER_STAR_MAP_MAC] ? 0 : -EXDEV;
}
int owner_star_mapping_check_stock(const struct owner_star_binding *s,
    struct owner_star_mapping *out)
{
    typedef struct vm_struct *(*lookup_fn)(void *);
    struct owner_star_mapping result;
    struct device_node *node, *extra;
    struct resource res;
    struct vm_struct vm, *metadata;
    unsigned long words[OWNER_STAR_MAPPING_WINDOWS], again[OWNER_STAR_MAPPING_WINDOWS];
    unsigned long helper, offset;
    unsigned char code[sizeof(static_lookup_code)];
    unsigned int i;
    int rc;
    if (!s || !out) return -EINVAL;
    if (!layout_and_services()) return -ENOSYS;
    rc = held_now(s);
    if (rc) return rc;
    rc = mapping_words(s, words);
    if (rc) return rc;
    helper = kallsyms_lookup_name("find_static_vm_vaddr");
    if (helper != STATIC_LOOKUP) return -EXDEV;
    rc = read_object(code, helper, sizeof(code));
    if (rc) return rc;
    if (memcmp(code, static_lookup_code, sizeof(code))) return -EXDEV;
    node = of_find_compatible_node(NULL, NULL, "Mediatek, MAC");
    if (!node) return -ENODEV;
    if (!object_range((unsigned long)node, sizeof(*node))) return -EINVAL;
    /* CONFIG_OF_DYNAMIC is excluded: node get/put are no-ops. Do not borrow
     * a dynamic reference or assume the first of multiple nodes is unique. */
    extra = of_find_compatible_node(node, NULL, "Mediatek, MAC");
    if (extra) return -ENODEV;
    memset(&result, 0, sizeof(result));
    result.node = (unsigned long)node;
    for (i = 0; i < OWNER_STAR_MAPPING_WINDOWS; ++i) {
        memset(&res, 0, sizeof(res));
        rc = of_address_to_resource(node, i, &res);
        if (rc) return rc < 0 ? rc : -EIO;
        if ((res.flags & IORESOURCE_TYPE_BITS) != IORESOURCE_MEM ||
            res.start != expected[i].physical || res.end < res.start ||
            res.end - res.start != expected[i].bytes - 1) return -EXDEV;
        metadata = ((lookup_fn)helper)((void *)words[i]);
        if (!metadata) return -ENODEV;
        rc = read_object(&vm, (unsigned long)metadata, sizeof(vm));
        if (rc) return rc;
        if ((unsigned long)vm.addr != STATIC_BASE || vm.phys_addr != STATIC_BASE ||
            vm.size != STATIC_BYTES || vm.flags != STATIC_FLAGS) return -EXDEV;
        offset = words[i] - STATIC_BASE;
        if (offset >= vm.size || expected[i].bytes > vm.size - offset ||
            vm.phys_addr > ~0UL - offset || vm.phys_addr + offset != res.start)
            return -EXDEV;
        result.window[i].registers = words[i];
        result.window[i].resource_start = res.start;
        result.window[i].resource_bytes = expected[i].bytes;
        result.window[i].resource_flags = res.flags;
        result.window[i].metadata = (unsigned long)metadata;
    }
    rc = mapping_words(s, again);
    if (!rc) rc = held_now(s);
    if (rc) return rc;
    for (i = 0; i < OWNER_STAR_MAPPING_WINDOWS; ++i)
        if (again[i] != words[i]) return -EXDEV;
    result.mapped_virtual = STATIC_BASE;
    result.mapped_physical = STATIC_BASE;
    result.mapped_bytes = STATIC_BYTES;
    result.mapped_flags = STATIC_FLAGS;
    *out = result;
    return 0;
}
