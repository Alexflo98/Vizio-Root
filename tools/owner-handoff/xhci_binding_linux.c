/* SPDX-License-Identifier: MIT */
#include <linux/module.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/usb.h>
#include <linux/usb/hcd.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/ioport.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "xhci_binding_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_OF) || !defined(CONFIG_OF_ADDRESS) || defined(CONFIG_OF_DYNAMIC) || \
    !defined(CONFIG_USB_XHCI_MTK_UPS) || defined(CONFIG_USB_XHCI_MTK_UPS_MODULE) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || CONFIG_PHYS_OFFSET != 0
#error "xHCI binding requires the reviewed built-in stock MG186 ARM32/static-OF profile"
#endif

#define STOCK_PRIVATE_BYTES 0xac4UL
#define STOCK_MTK_HCD_OFFSET 4UL
#define STOCK_XHCI_PREFIX_BYTES 16UL
#define STOCK_PHYSICAL 0xf00d4000UL
#define STOCK_BYTES 0x1000UL

/* Only the four independently instruction-bound prefix words are used. The
 * source-family full xhci_hcd sizeof differs from the archived stock override;
 * never infer later offsets or allocation size from a vendor-header sizeof. */
struct owner_xhci_prefix {
    unsigned long main, shared, caps, ops;
};

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(struct device) != 0x108);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct device, bus) != 0x4c);
    BUILD_BUG_ON(offsetof(struct device, driver) != 0x50);
    BUILD_BUG_ON(offsetof(struct device, driver_data) != 0x58);
    BUILD_BUG_ON(offsetof(struct device, of_node) != 0xc8);
    BUILD_BUG_ON(offsetof(struct device_driver, owner) != 8);
    BUILD_BUG_ON(offsetof(struct platform_driver, driver) != 0x14);
    BUILD_BUG_ON(sizeof(struct usb_hcd) != 0x158);
    BUILD_BUG_ON(offsetof(struct usb_hcd, self.controller) != 0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, driver) != 0xc0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, hcd_priv) != 0x158);
    BUILD_BUG_ON(offsetof(struct usb_hcd, regs) != 0xd8);
    BUILD_BUG_ON(offsetof(struct usb_hcd, rsrc_start) != 0xdc);
    BUILD_BUG_ON(offsetof(struct usb_hcd, rsrc_len) != 0xe0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, shared_hcd) != 0x13c);
    BUILD_BUG_ON(offsetof(struct usb_hcd, primary_hcd) != 0x140);
    BUILD_BUG_ON(offsetof(struct hc_driver, hcd_priv_size) != 8);
    BUILD_BUG_ON(sizeof(resource_size_t) != 4 || sizeof(struct resource) != 0x1c);
    BUILD_BUG_ON(offsetof(struct resource, start) != 0);
    BUILD_BUG_ON(offsetof(struct resource, end) != 4);
    BUILD_BUG_ON(offsetof(struct resource, flags) != 0xc);
    BUILD_BUG_ON(sizeof(struct owner_xhci_prefix) != STOCK_XHCI_PREFIX_BYTES);
    BUILD_BUG_ON(offsetof(struct owner_xhci_prefix, main) != 0);
    BUILD_BUG_ON(offsetof(struct owner_xhci_prefix, shared) != 4);
    BUILD_BUG_ON(offsetof(struct owner_xhci_prefix, caps) != 8);
    BUILD_BUG_ON(offsetof(struct owner_xhci_prefix, ops) != 12);
    BUILD_BUG_ON(IORESOURCE_TYPE_BITS != 0x1f00 || IORESOURCE_MEM != 0x200);
}

static int stock_services(void)
{
    check_layout();
    return (unsigned long)&platform_bus_type == 0xc05dd198UL &&
        (unsigned long)bus_find_device_by_name == 0xc01fa330UL &&
        (unsigned long)mutex_trylock == 0xc040b310UL &&
        (unsigned long)mutex_unlock == 0xc040b39cUL &&
        (unsigned long)put_device == 0xc01f8430UL &&
        (unsigned long)usb_get_hcd == 0xc0237868UL &&
        (unsigned long)usb_put_hcd == 0xc02375acUL &&
        (unsigned long)of_device_is_compatible == 0xc029ef48UL &&
        (unsigned long)of_address_to_resource == 0xc02a193cUL &&
        (unsigned long)probe_kernel_read == 0xc009ed30UL &&
        (unsigned long)memcpy == 0xc01c0680UL;
}

static int read_at(void *out, unsigned long base, unsigned long offset,
    unsigned long bytes)
{
    unsigned long address;
    if (!base || !bytes || base > ~0UL - offset) return -EINVAL;
    address = base + offset;
    if (address > ~0UL - (bytes - 1)) return -EINVAL;
    return probe_kernel_read(out, (const void *)address, bytes) ? -EFAULT : 0;
}

static int read_word(unsigned long base, unsigned long offset, unsigned long *out)
{
    return read_at(out, base, offset, sizeof(*out));
}

static int object_range(unsigned long address, unsigned long alignment,
    unsigned long bytes)
{
    return address && !(address & (alignment - 1)) && bytes &&
        address <= ~0UL - (bytes - 1);
}

static void release_owned(struct owner_xhci_binding *s)
{
    if (s->shared) { usb_put_hcd(s->shared); s->shared = NULL; }
    if (s->primary) { usb_put_hcd(s->primary); s->primary = NULL; }
    if (s->device_locked) {
        mutex_unlock(&s->device->mutex);
        s->device_locked = 0;
    }
    if (s->device) { put_device(s->device); s->device = NULL; }
    /* Built-in profile and permanent mapping metadata own no extra resource. */
}

static enum owner_xhci_binding_result failed(struct owner_xhci_binding *s, int rc)
{
    s->error = rc;
    s->result = OWNER_XHCI_BINDING_ERROR;
    release_owned(s);
    s->phase = OWNER_XHCI_BINDING_FAILED;
    return s->result;
}

static int generic_hcd(struct owner_xhci_binding *s, unsigned long hcd)
{
    unsigned long word;
    int rc;
    if (!object_range(hcd, __alignof__(struct usb_hcd),
            sizeof(struct usb_hcd) + STOCK_PRIVATE_BYTES)) return -EINVAL;
    rc = read_word(hcd, offsetof(struct usb_hcd, self.controller), &word);
    if (rc) return rc;
    if (word != (unsigned long)s->device) return -ENODEV;
    rc = read_word(hcd, offsetof(struct usb_hcd, driver), &word);
    if (rc) return rc;
    if (word != s->profile.hc_driver) return -ENODEV;
    return 0;
}

static int bind_primary(struct owner_xhci_binding *s)
{
    unsigned long dev = (unsigned long)s->device;
    unsigned long word, driver, hcd;
    int rc;
    rc = read_word(dev, offsetof(struct device, bus), &word);
    if (rc) return rc;
    if (word != (unsigned long)&platform_bus_type) return -ENODEV;
    rc = read_word(dev, offsetof(struct device, driver), &driver);
    if (rc) return rc;
    if (driver != s->profile.platform_driver +
                  offsetof(struct platform_driver, driver)) return -ENODEV;
    rc = read_word(driver, offsetof(struct device_driver, owner), &word);
    if (rc) return rc;
    if (word) return -ENODEV; /* Reviewed driver is built into the kernel. */
    rc = read_word(dev, offsetof(struct device, driver_data), &s->wrapper);
    if (rc) return rc;
    if (!object_range(s->wrapper, 4, STOCK_MTK_HCD_OFFSET + 4)) return -EINVAL;
    rc = read_word(s->wrapper, STOCK_MTK_HCD_OFFSET, &hcd);
    if (rc) return rc;
    rc = generic_hcd(s, hcd);
    if (rc) return rc;
    /* Allocation/reference semantics come from actual typed generic services;
     * any returned reference is tracked immediately, including a bad alias. */
    s->primary = usb_get_hcd((struct usb_hcd *)hcd);
    if (!s->primary || (unsigned long)s->primary != hcd) return -ENODEV;
    rc = read_word(hcd, offsetof(struct usb_hcd, primary_hcd), &word);
    if (rc) return rc;
    if (word != hcd) return -ENODEV; /* Shared pair is already registered. */
    s->xhci = hcd + offsetof(struct usb_hcd, hcd_priv);
    return 0;
}

static int bind_shared(struct owner_xhci_binding *s)
{
    struct owner_xhci_prefix prefix;
    unsigned long primary = (unsigned long)s->primary, shared, word;
    int rc;
    rc = read_at(&prefix, s->xhci, 0, sizeof(prefix));
    if (rc) return rc;
    if (prefix.main != primary || !prefix.shared || prefix.shared == primary)
        return -ENODEV;
    shared = prefix.shared;
    rc = read_word(primary, offsetof(struct usb_hcd, shared_hcd), &word);
    if (rc) return rc;
    if (word != shared) return -ENODEV;
    rc = generic_hcd(s, shared);
    if (rc) return rc;
    s->shared = usb_get_hcd((struct usb_hcd *)shared);
    if (!s->shared || (unsigned long)s->shared != shared) return -ENODEV;
    rc = read_word(shared, offsetof(struct usb_hcd, primary_hcd), &word);
    if (rc) return rc;
    if (word != primary) return -ENODEV;
    rc = read_word(shared, offsetof(struct usb_hcd, shared_hcd), &word);
    if (rc) return rc;
    if (word != primary) return -ENODEV;
    rc = read_word(shared, offsetof(struct usb_hcd, hcd_priv), &word);
    if (rc) return rc;
    if (word != s->xhci) return -ENODEV;
    rc = read_word(primary, offsetof(struct usb_hcd, regs), &s->registers);
    if (rc) return rc;
    if (!object_range(s->registers, 4, STOCK_BYTES) ||
        prefix.caps != s->registers) return -ENODEV;
    /* A bounded numeric relationship, not a read of CAPLENGTH or current power.
     * The retained setup profile derives op_regs from the capability length. */
    if ((prefix.ops & 3) || prefix.ops < s->registers ||
        prefix.ops - s->registers < 0x1c ||
        prefix.ops - s->registers > 0xfc) return -ERANGE;
    s->operational = prefix.ops;
    return 0;
}

static int bind_resource(struct owner_xhci_binding *s)
{
    struct device_node *node;
    struct resource resource;
    unsigned long word;
    int rc;
    rc = read_word((unsigned long)s->device, offsetof(struct device, of_node), &word);
    if (rc) return rc;
    if (!object_range(word, 4, sizeof(struct device_node))) return -ENODEV;
    /* Check the actual device node, not an unrelated first compatible match.
     * Stock OF_DYNAMIC=n makes the explicit get/put a paired static no-op. */
    node = of_node_get((struct device_node *)word);
    if (!of_device_is_compatible(node, "mediatek,mt53xx-xhci")) {
        of_node_put(node);
        return -ENODEV;
    }
    rc = of_address_to_resource(node, 0, &resource);
    of_node_put(node);
    if (rc) return rc;
    if ((resource.flags & IORESOURCE_TYPE_BITS) != IORESOURCE_MEM ||
        resource.start != STOCK_PHYSICAL || resource.end < resource.start ||
        resource.end - resource.start != STOCK_BYTES - 1) return -ENODEV;
    rc = read_word((unsigned long)s->primary, offsetof(struct usb_hcd, rsrc_start), &word);
    if (rc) return rc;
    if (word != resource.start) return -ENODEV;
    rc = read_word((unsigned long)s->primary, offsetof(struct usb_hcd, rsrc_len), &word);
    if (rc) return rc;
    if (word != STOCK_BYTES) return -ENODEV;
    s->resource_start = resource.start;
    s->resource_bytes = STOCK_BYTES;
    return 0;
}

enum owner_xhci_binding_result owner_xhci_binding_prepare_stock(
    struct owner_xhci_binding *s)
{
    int rc;
    if (!s) return OWNER_XHCI_BINDING_INVALID;
    if (s->phase != OWNER_XHCI_BINDING_FRESH) return OWNER_XHCI_BINDING_SPENT;
    s->phase = OWNER_XHCI_BINDING_PREPARING;
    s->stage = OWNER_XHCI_BINDING_SERVICES;
    if (!stock_services()) return failed(s, -ENOSYS);
    s->stage = OWNER_XHCI_BINDING_PROFILE;
    rc = owner_xhci_profile_check(&s->profile);
    if (rc) return failed(s, rc);
    if (s->profile.platform_driver != 0xc05ded28UL ||
        s->profile.hc_driver != 0xc05cb128UL ||
        s->profile.hcd_private_bytes != STOCK_PRIVATE_BYTES)
        return failed(s, -ENODEV);
    s->stage = OWNER_XHCI_BINDING_DEVICE_LOOKUP;
    s->device = bus_find_device_by_name(&platform_bus_type, NULL, "f00d4000.ssub1");
    if (!s->device) return failed(s, -ENODEV);
    s->stage = OWNER_XHCI_BINDING_DEVICE_LOCK;
    if (!mutex_trylock(&s->device->mutex)) return failed(s, -EBUSY);
    s->device_locked = 1;
    s->stage = OWNER_XHCI_BINDING_PRIMARY;
    rc = bind_primary(s);
    if (rc) return failed(s, rc);
    s->stage = OWNER_XHCI_BINDING_SHARED;
    rc = bind_shared(s);
    if (rc) return failed(s, rc);
    s->stage = OWNER_XHCI_BINDING_RESOURCE;
    rc = bind_resource(s);
    if (rc) return failed(s, rc);
    s->stage = OWNER_XHCI_BINDING_MAPPING;
    rc = owner_xhci_static_mapping_check(s->registers, &s->mapping);
    if (rc) return failed(s, rc);
    if (s->mapping.registers != s->registers ||
        s->mapping.resource_start != s->resource_start ||
        s->mapping.resource_bytes != s->resource_bytes) return failed(s, -ENODEV);
    s->result = OWNER_XHCI_BINDING_OK;
    s->phase = OWNER_XHCI_BINDING_HELD;
    return s->result;
}

enum owner_xhci_binding_result owner_xhci_binding_release_preterminal_stock(
    struct owner_xhci_binding *s)
{
    if (!s) return OWNER_XHCI_BINDING_INVALID;
    if (s->phase == OWNER_XHCI_BINDING_TERMINAL) return OWNER_XHCI_BINDING_TERMINAL_REFUSED;
    if (s->phase != OWNER_XHCI_BINDING_HELD) return OWNER_XHCI_BINDING_SPENT;
    release_owned(s);
    s->phase = OWNER_XHCI_BINDING_RELEASED;
    return OWNER_XHCI_BINDING_OK;
}

enum owner_xhci_binding_result owner_xhci_binding_retain_for_terminal_stock(
    struct owner_xhci_binding *s)
{
    if (!s) return OWNER_XHCI_BINDING_INVALID;
    if (s->phase != OWNER_XHCI_BINDING_HELD) return OWNER_XHCI_BINDING_SPENT;
    s->phase = OWNER_XHCI_BINDING_TERMINAL;
    return OWNER_XHCI_BINDING_OK;
}
