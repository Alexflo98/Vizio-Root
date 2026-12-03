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
#include "usb_binding_linux.h"

#if !defined(CONFIG_ARM) || !defined(CONFIG_SMP) || \
    !defined(CONFIG_ARCH_MT5886) || !defined(CONFIG_MACH_MT5886) || \
    !defined(CONFIG_OF) || !defined(CONFIG_OF_ADDRESS) || defined(CONFIG_OF_DYNAMIC) || \
    !defined(CONFIG_MODULE_UNLOAD) || defined(CONFIG_MODULE_FORCE_UNLOAD) || \
    defined(CONFIG_ARM_LPAE) || defined(CONFIG_CPU_BIG_ENDIAN) || \
    defined(CONFIG_THUMB2_KERNEL) || CONFIG_PHYS_OFFSET != 0
#error "USB binding requires the reviewed stock MG186 ARM32/static-OF profile"
#endif

#define PLATFORM_ARRAY_OFFSET 0x30UL
#define PLATFORM_STRIDE 0x130UL
#define CONTROLLER_STRIDE 0x24UL
#define PRIVATE_BYTES 0x700UL
#define PRIVATE_REGS 0x190UL
#define PRIVATE_DMA_OWNER 0x188UL
#define PRIVATE_DMA_COUNT 0x18cUL
#define PRIVATE_TX_COUNT 0x672UL
#define PRIVATE_RX_COUNT 0x673UL
#define PRIVATE_QMU 0x678UL
#define PRIVATE_DEVICE 0x6f8UL
#define MAC_PHYSICAL 0xf0050000UL
#define MAC_BYTES 0x4000UL

static void check_layout(void)
{
    BUILD_BUG_ON(sizeof(void *) != 4 || sizeof(unsigned long) != 4);
    BUILD_BUG_ON(sizeof(struct device) != 0x108);
    BUILD_BUG_ON(offsetof(struct device, mutex) != 0x34);
    BUILD_BUG_ON(offsetof(struct device, bus) != 0x4c);
    BUILD_BUG_ON(offsetof(struct device, driver) != 0x50);
    BUILD_BUG_ON(offsetof(struct device, driver_data) != 0x58);
    BUILD_BUG_ON(sizeof(struct device_driver) != 0x3c);
    BUILD_BUG_ON(offsetof(struct device_driver, owner) != 8);
    BUILD_BUG_ON(sizeof(struct platform_device) != PLATFORM_STRIDE);
    BUILD_BUG_ON(offsetof(struct platform_device, id) != 4);
    BUILD_BUG_ON(offsetof(struct platform_device, dev) != 0x10);
    BUILD_BUG_ON(sizeof(struct usb_hcd) != 0x158);
    BUILD_BUG_ON(offsetof(struct usb_hcd, self) + offsetof(struct usb_bus, controller) != 0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, kref) != 0x60);
    BUILD_BUG_ON(offsetof(struct usb_hcd, driver) != 0xc0);
    BUILD_BUG_ON(offsetof(struct usb_hcd, hcd_priv) != 0x158);
    BUILD_BUG_ON(offsetof(struct hc_driver, hcd_priv_size) != 8);
    BUILD_BUG_ON(sizeof(resource_size_t) != 4 || sizeof(struct resource) != 0x1c);
    BUILD_BUG_ON(offsetof(struct resource, start) != 0);
    BUILD_BUG_ON(offsetof(struct resource, end) != 4);
    BUILD_BUG_ON(offsetof(struct resource, flags) != 0xc);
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
        (unsigned long)module_put == 0xc007a69cUL &&
        (unsigned long)of_find_compatible_node == 0xc029efbcUL &&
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

static int inside(unsigned long address, unsigned long bytes,
    unsigned long base, unsigned long total)
{
    return base && bytes && total && base <= ~0UL - (total - 1) &&
        address >= base && address - base < total && bytes <= total - (address - base);
}

static int platform_address(const struct owner_usb_binding_linux *s,
    unsigned int id, unsigned long *pdev)
{
    unsigned long bss = s->profile.sections[OWNER_USB_PROFILE_BSS];
    unsigned long offset;
    if (id > 1) return -EINVAL;
    offset = PLATFORM_ARRAY_OFFSET + PLATFORM_STRIDE * id;
    if (!bss || bss > ~0UL - offset) return -EINVAL;
    *pdev = bss + offset;
    return inside(*pdev, sizeof(struct platform_device), s->profile.core_start,
                  s->profile.core_bytes) ? 0 : -EINVAL;
}

static int pin_module(void *context, void **out)
{
    struct module *held = NULL;
    int rc;
    (void)context;
    *out = NULL;
    if (!stock_services()) return -EXDEV;
    rc = owner_usb_module_pin_stock(&held);
    *out = held;
    return rc;
}

static int verify_module(void *context, void *module)
{
    struct owner_usb_binding_linux *s = context;
    return owner_usb_module_verify_stock(module, &s->workspace, &s->profile);
}

static int lookup_device(void *context, unsigned int id, void **out)
{
    static const char *const names[] = { "MtkUsbHcd.0", "MtkUsbHcd.1" };
    struct owner_usb_binding_linux *s = context;
    struct device *device;
    unsigned long pdev;
    int rc;
    *out = NULL;
    rc = platform_address(s, id, &pdev);
    if (rc) return rc;
    device = bus_find_device_by_name(&platform_bus_type, NULL, names[id]);
    *out = device; /* Lookup's reference transfers even if its address mismatches. */
    if (!device) return -ENODEV;
    return (unsigned long)device == pdev + offsetof(struct platform_device, dev) ? 0 : -EXDEV;
}

static int trylock_device(void *context, void *device)
{
    struct device *dev = device;
    (void)context;
    return mutex_trylock(&dev->mutex) ? 0 : -EBUSY;
}

static int bind_hcd(void *context, void *module, void *device, unsigned int id,
    void **out, struct owner_usb_binding_observation *observed)
{
    struct owner_usb_binding_linux *s = context;
    struct device *dev = device, *back;
    struct device_driver *driver;
    const struct hc_driver *hcd_driver;
    struct bus_type *bus;
    struct module *owner;
    struct usb_hcd *hcd, *held;
    unsigned long pdev, private, table, stock_mac, regs, table_regs, table_private, dma_owner;
    unsigned char port, channels, tx, rx, qmu, table_tx, table_rx, table_qmu;
    size_t private_bytes;
    int actual_id, rc;

    *out = NULL;
    rc = platform_address(s, id, &pdev);
    if (rc) return rc;
    if (s->profile.module != module || (unsigned long)dev != pdev + offsetof(struct platform_device, dev))
        return -EXDEV;
    /* Coordinator reached this callback only after its real device trylock. */
    rc = read_at(&actual_id, pdev, offsetof(struct platform_device, id), sizeof(actual_id));
    if (!rc) rc = read_at(&bus, (unsigned long)dev, offsetof(struct device, bus), sizeof(bus));
    if (!rc) rc = read_at(&driver, (unsigned long)dev, offsetof(struct device, driver), sizeof(driver));
    if (rc) return rc;
    if (actual_id != (int)id || bus != &platform_bus_type ||
        (unsigned long)driver != s->profile.platform_driver) return -EXDEV;
    rc = read_at(&owner, (unsigned long)driver, offsetof(struct device_driver, owner), sizeof(owner));
    if (rc) return rc;
    if (owner != module) return -EXDEV;
    rc = read_at(&hcd, (unsigned long)dev, offsetof(struct device, driver_data), sizeof(hcd));
    if (rc) return rc;
    if (!hcd || ((unsigned long)hcd & (__alignof__(struct usb_hcd) - 1)) ||
        (unsigned long)hcd > ~0UL - sizeof(*hcd) - PRIVATE_BYTES) return -EINVAL;
    rc = read_at(&back, (unsigned long)hcd,
        offsetof(struct usb_hcd, self) + offsetof(struct usb_bus, controller), sizeof(back));
    if (!rc) rc = read_at(&hcd_driver, (unsigned long)hcd,
        offsetof(struct usb_hcd, driver), sizeof(hcd_driver));
    if (rc) return rc;
    if (back != dev || (unsigned long)hcd_driver != s->profile.hc_driver) return -EXDEV;
    rc = read_at(&private_bytes, (unsigned long)hcd_driver,
        offsetof(struct hc_driver, hcd_priv_size), sizeof(private_bytes));
    if (rc) return rc;
    if (private_bytes != PRIVATE_BYTES) return -EXDEV;
    held = usb_get_hcd(hcd);
    *out = held; /* Any later error transfers this ref to coordinator cleanup. */
    if (!held) return -ENODEV;
    if (held != hcd) return -EXDEV;

    private = (unsigned long)hcd + offsetof(struct usb_hcd, hcd_priv);
    if (s->profile.controllers > ~0UL - CONTROLLER_STRIDE * id) return -EINVAL;
    table = s->profile.controllers + CONTROLLER_STRIDE * id;
    if (!inside(table, CONTROLLER_STRIDE, s->profile.core_start, s->profile.core_bytes))
        return -EINVAL;
    rc = read_at(&stock_mac, s->profile.usb_mac_map, 0, sizeof(stock_mac));
    if (!rc) rc = read_at(&port, private, 0, sizeof(port));
    if (!rc) rc = read_at(&regs, private, PRIVATE_REGS, sizeof(regs));
    if (!rc) rc = read_at(&dma_owner, private, PRIVATE_DMA_OWNER, sizeof(dma_owner));
    if (!rc) rc = read_at(&channels, private, PRIVATE_DMA_COUNT, sizeof(channels));
    if (!rc) rc = read_at(&tx, private, PRIVATE_TX_COUNT, sizeof(tx));
    if (!rc) rc = read_at(&rx, private, PRIVATE_RX_COUNT, sizeof(rx));
    if (!rc) rc = read_at(&qmu, private, PRIVATE_QMU, sizeof(qmu));
    if (!rc) rc = read_at(&back, private, PRIVATE_DEVICE, sizeof(back));
    if (!rc) rc = read_at(&table_regs, table, 0, sizeof(table_regs));
    if (!rc) rc = read_at(&table_tx, table, 0x11, sizeof(table_tx));
    if (!rc) rc = read_at(&table_rx, table, 0x12, sizeof(table_rx));
    if (!rc) rc = read_at(&table_qmu, table, 0x14, sizeof(table_qmu));
    if (!rc) rc = read_at(&table_private, table, 0x20, sizeof(table_private));
    if (rc) return rc;
    if (!stock_mac || (stock_mac & 0xfff) || stock_mac > ~0UL - id * 0x1000UL ||
        port != id || regs != stock_mac + id * 0x1000UL || table_regs != regs ||
        back != dev || table_private != private || dma_owner != private ||
        qmu > 1 || table_qmu != qmu || tx != 9 || rx != 9 || table_tx != tx || table_rx != rx ||
        channels != (qmu ? 7 : 8)) return -EXDEV;
    observed->id = id;
    observed->ordinary_channels = channels;
    observed->tx_endpoints = tx;
    observed->rx_endpoints = rx;
    observed->qmu_supported = qmu;
    observed->controller = (void *)private;
    observed->stock_regs = (void *)regs;
    return 0;
}

static int validate_resource(void *context, void *module,
    struct owner_usb_binding_resource *out)
{
    struct owner_usb_binding_linux *s = context;
    struct device_node *node;
    struct resource resource;
    unsigned int id;
    int rc;
    if (module != s->profile.module) return -EXDEV;
    node = of_find_compatible_node(NULL, NULL, "Mediatek, TVUSB20");
    if (!node) return -ENODEV;
    rc = of_address_to_resource(node, 1, &resource);
    /* CONFIG_OF_DYNAMIC=n: paired API, no fabricated runtime refcount. */
    of_node_put(node);
    if (rc) return rc;
    if ((resource.flags & IORESOURCE_TYPE_BITS) != IORESOURCE_MEM ||
        resource.start != MAC_PHYSICAL || resource.end < resource.start ||
        resource.end - resource.start != MAC_BYTES - 1) return -EXDEV;
    rc = owner_usb_static_mapping_check(&s->profile, &s->static_mapping);
    if (rc) return rc;
    if (s->static_mapping.expected_physical != resource.start ||
        s->static_mapping.aperture_bytes != MAC_BYTES) return -EXDEV;
    for (id = 0; id < 2; ++id) {
        if (!(s->binding.expected_mask & (1u << id))) continue;
        if ((unsigned long)s->binding.devices[id].observed.stock_regs !=
            s->static_mapping.mac_virtual + id * 0x1000UL) return -EXDEV;
    }
    out->start = resource.start;
    out->bytes = MAC_BYTES;
    return 0;
}

static int map_resource(void *context, const struct owner_usb_binding_resource *resource,
    void **out)
{
    struct owner_usb_binding_linux *s = context;
    *out = NULL;
    if (resource->start != MAC_PHYSICAL || resource->bytes != MAC_BYTES ||
        s->static_mapping.module != s->profile.module ||
        s->static_mapping.expected_physical != resource->start ||
        s->static_mapping.aperture_bytes != resource->bytes) return -EXDEV;
    s->static_handle.base = s->static_mapping.mac_virtual;
    s->static_handle.physical = s->static_mapping.expected_physical;
    s->static_handle.bytes = s->static_mapping.aperture_bytes;
    *out = &s->static_handle;
    return 0;
}

static void drop_static_handle(void *context, void *mapping)
{
    struct owner_usb_binding_static_handle *handle = mapping;
    (void)context;
    /* Only owner bookkeeping. Never iounmap the permanent kernel mapping. */
    handle->base = 0; handle->physical = 0; handle->bytes = 0;
}

static void put_hcd(void *context, void *hcd)
{
    (void)context;
    usb_put_hcd(hcd);
}

static void unlock_device(void *context, void *device)
{
    struct device *dev = device;
    (void)context;
    mutex_unlock(&dev->mutex);
}

static void release_device(void *context, void *device)
{
    (void)context;
    put_device(device);
}

static void unpin_module(void *context, void *module)
{
    (void)context;
    module_put(module);
}

enum owner_usb_binding_result owner_usb_binding_prepare_stock(
    struct owner_usb_binding_linux *state, unsigned int expected_mask)
{
    struct owner_usb_binding_ops ops = {
        state, pin_module, verify_module, lookup_device, trylock_device, bind_hcd,
        validate_resource, map_resource, drop_static_handle, put_hcd,
        unlock_device, release_device, unpin_module
    };
    return owner_usb_binding_prepare(state ? &state->binding : NULL, &ops, expected_mask);
}

enum owner_usb_binding_result owner_usb_binding_release_preterminal_stock(
    struct owner_usb_binding_linux *state)
{
    return owner_usb_binding_release_preterminal(state ? &state->binding : NULL);
}

enum owner_usb_binding_result owner_usb_binding_retain_for_terminal_stock(
    struct owner_usb_binding_linux *state)
{
    return owner_usb_binding_retain_for_terminal(state ? &state->binding : NULL);
}
