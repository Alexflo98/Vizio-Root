/* Appended to the pinned of_reserved_mem.c; use its real private table. */
#ifndef OWNER_APROC_RAM_TEST
#include <linux/owner_aproc_ram.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/mutex.h>
#include <linux/export.h>
#if !defined(CONFIG_ARM) || !defined(CONFIG_CPU_V7) || PAGE_SHIFT != 12
#error "Owner APROC RAM requires the pinned ARMv7 4-KiB-page kernel"
#endif
#if defined(CONFIG_ARCH_DISCARD_MEMBLOCK) || defined(CONFIG_OF_DYNAMIC) || defined(CONFIG_MEMORY_HOTPLUG)
#error "Owner APROC RAM requires retained memblock and static boot memory/DT"
#endif
#endif

/* No generic device_init/release: this arena cannot become a shared DMA pool.
 * Only our explicit APIs manage its runtime metadata and mapping. */
static const struct reserved_mem_ops owner_aproc_ram_ops;
static DEFINE_MUTEX(owner_aproc_ram_lock);
struct owner_aproc_ram_claim {
	struct device *dev;
	const void *owner;
	struct owner_aproc_ram_view view;
};
static struct owner_aproc_ram_claim owner_aproc_ram_claims[MAX_RESERVED_REGIONS];
static unsigned int owner_aproc_ram_generation;

static const void *__init owner_ram_boot_prop(void *context,
	const char *name, int *length)
{
	struct reserved_mem *rmem = context;
	return of_get_flat_dt_prop(rmem->fdt_node, name, length);
}

static const void *owner_ram_live_prop(void *context,
	const char *name, int *length)
{
	return of_get_property(context, name, length);
}

/* Keep the boot-only FDT reader out of runtime text. Only __init setup passes
 * owner_ram_boot_prop; runtime claim uses the unflattened live-node reader. */
static int owner_ram_props(const void *(*property)(void *context,
	const char *name, int *length), void *context)
{
	const __be32 *p;
	const char *compatible;
	int length = 0;
	compatible = property(context, "compatible", &length);
	if (!compatible || length != (int)sizeof(OWNER_APROC_RAM_COMPAT) ||
	    memcmp(compatible, OWNER_APROC_RAM_COMPAT, length))
		return -EINVAL;
	if (!property(context, "no-map", &length) || length ||
	    property(context, "reg", NULL) || property(context, "reusable", NULL))
		return -EINVAL;
	p = property(context, "size", &length);
	if (!p || length != 4 || be32_to_cpup(p) != OWNER_APROC_RAM_BYTES)
		return -EINVAL;
	p = property(context, "alignment", &length);
	if (!p || length != 4 || be32_to_cpup(p) != OWNER_APROC_RAM_ALIGNMENT)
		return -EINVAL;
	p = property(context, "alloc-ranges", &length);
	if (!p || length != 8 || be32_to_cpup(p) != 0x01000000u ||
	    be32_to_cpup(p + 1) != 0x7f000000u)
		return -EINVAL;
	return 0;
}

static int owner_ram_descriptor(struct reserved_mem *rmem)
{
	struct memblock_region *region;
	phys_addr_t offset;
	int covered = 0;
	if (!rmem->phandle || rmem->phandle == ~0u ||
	    rmem->size != OWNER_APROC_RAM_BYTES ||
	    rmem->base < 0x01000000u || rmem->base > 0x80000000u - rmem->size ||
	    (rmem->base & (OWNER_APROC_RAM_ALIGNMENT - 1)))
		return -EINVAL;
	/* memblock_is_region_reserved tests ANY overlap, not full coverage. */
	for_each_memblock(reserved, region)
		if (region->base <= rmem->base &&
		    rmem->base - region->base <= region->size &&
		    rmem->size <= region->size - (rmem->base - region->base)) {
			covered = 1;
			break;
		}
	if (!covered)
		return -EINVAL;
	for (offset = 0; offset < rmem->size; offset += PAGE_SIZE)
		if (pfn_valid((rmem->base + offset) >> PAGE_SHIFT))
			return -EINVAL;
	return 0;
}

int __init owner_aproc_ram_setup(struct reserved_mem *rmem)
{
	int rc = owner_ram_props(owner_ram_boot_prop, rmem);
	if (!rc)
		rc = owner_ram_descriptor(rmem);
	if (rc)
		return rc;
	rmem->ops = &owner_aproc_ram_ops;
	return 0;
}
/* Registration is in a separate translation unit: putting a section with the
 * same name as __reservedmem_of_table in this table-walker's unit makes this
 * toolchain resolve its start reference to the local section, skipping earlier
 * handlers. Keep that section name out of this source file entirely. */

static int owner_ram_context(void)
{
	return !in_interrupt() && !irqs_disabled();
}

int owner_aproc_ram_claim(struct device *dev, const void *owner,
	struct owner_aproc_ram_view *result)
{
	struct device_node *np = NULL;
	struct reserved_mem *rmem;
	struct owner_aproc_ram_claim *claim;
	struct owner_aproc_ram_view view;
	const char *compatible;
	unsigned int i;
	int length, rc;
	if (!dev || !owner || !result || !dev->of_node)
		return -EINVAL;
	if (!owner_ram_context())
		return -EWOULDBLOCK;
	compatible = of_get_property(dev->of_node, "compatible", &length);
	if (!compatible || length != (int)sizeof("owner,mg186-aproc") ||
	    memcmp(compatible, "owner,mg186-aproc", length) ||
	    !of_device_is_available(dev->of_node) || dev->dma_mem)
		return -EINVAL;
	if (!of_get_property(dev->of_node, "memory-region", &length) || length != 4)
		return -EINVAL;
	np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!np)
		return -ENODEV;
	mutex_lock(&owner_aproc_ram_lock);
	rmem = __find_rmem(np);
	rc = -EINVAL;
	if (!rmem || rmem->ops != &owner_aproc_ram_ops ||
	    !of_device_is_available(np) || owner_ram_props(owner_ram_live_prop, np))
		goto unlock;
	claim = &owner_aproc_ram_claims[rmem - reserved_mem];
	rc = -EBUSY;
	if (rmem->priv || claim->dev)
		goto unlock;
	for (i = 0; i < MAX_RESERVED_REGIONS; ++i)
		if (owner_aproc_ram_claims[i].dev == dev)
			goto unlock;
	rc = owner_ram_descriptor(rmem);
	if (rc)
		goto unlock;
	rc = -EOVERFLOW;
	if (owner_aproc_ram_generation == ~0u)
		goto unlock;
	rc = -EBUSY;
	if (!request_mem_region_exclusive(rmem->base, rmem->size, "owner-aproc-ram"))
		goto unlock;
	view.cpu = ioremap_wc(rmem->base, rmem->size);
	rc = -ENOMEM;
	if (!view.cpu)
		goto release_region;
	rc = -ERANGE;
	if (((unsigned long)view.cpu & (PAGE_SIZE - 1)) ||
	    (unsigned long)view.cpu > ~0u - rmem->size)
		goto unmap;
	view.physical = rmem->base;
	view.bytes = rmem->size;
	view.generation = ++owner_aproc_ram_generation;
	get_device(dev);
	claim->dev = dev;
	claim->owner = owner;
	claim->view = view;
	rmem->priv = claim;
	*result = view;
	rc = 0;
	goto unlock;
unmap:
	iounmap(view.cpu);
release_region:
	release_mem_region(rmem->base, rmem->size);
unlock:
	mutex_unlock(&owner_aproc_ram_lock);
	of_node_put(np);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_ram_claim);

/* Caller holds owner_aproc_ram_lock. Do not dereference dev: release/access
 * can reject a stale identity without consulting a potentially retired node. */
static int owner_ram_find_claim(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view, struct owner_aproc_ram_claim **result)
{
	struct owner_aproc_ram_claim *claim = NULL;
	struct reserved_mem *rmem;
	unsigned int i;
	for (i = 0; i < MAX_RESERVED_REGIONS; ++i)
		if (owner_aproc_ram_claims[i].dev == dev &&
		    owner_aproc_ram_claims[i].owner == owner) {
			claim = &owner_aproc_ram_claims[i];
			break;
		}
	if (!claim)
		return -ENOENT;
	rmem = &reserved_mem[i];
	if (rmem->priv != claim || rmem->ops != &owner_aproc_ram_ops ||
	    view->cpu != claim->view.cpu || view->physical != claim->view.physical ||
	    view->bytes != claim->view.bytes || view->generation != claim->view.generation)
		return -ESTALE;
	*result = claim;
	return 0;
}

int owner_aproc_ram_access(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view,
	int (*access)(const struct owner_aproc_ram_view *live, void *context),
	void *context)
{
	struct owner_aproc_ram_claim *claim;
	struct owner_aproc_ram_view live;
	int rc;
	if (!dev || !owner || !view || !access)
		return -EINVAL;
	if (!owner_ram_context())
		return -EWOULDBLOCK;
	mutex_lock(&owner_aproc_ram_lock);
	rc = owner_ram_find_claim(dev, owner, view, &claim);
	if (!rc) {
		live = claim->view;
		rc = access(&live, context);
	}
	mutex_unlock(&owner_aproc_ram_lock);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_ram_access);

int owner_aproc_ram_release(struct device *dev, const void *owner,
	const struct owner_aproc_ram_view *view,
	int (*verify_stopped)(void *context), void *context)
{
	struct owner_aproc_ram_claim *claim;
	struct reserved_mem *rmem;
	int rc;
	if (!dev || !owner || !view || !verify_stopped)
		return -EINVAL;
	if (!owner_ram_context())
		return -EWOULDBLOCK;
	mutex_lock(&owner_aproc_ram_lock);
	rc = owner_ram_find_claim(dev, owner, view, &claim);
	if (rc)
		goto unlock;
	rmem = &reserved_mem[claim - owner_aproc_ram_claims];
	rc = verify_stopped(context);
	if (rc)
		goto unlock;
	iounmap(claim->view.cpu);
	release_mem_region(claim->view.physical, claim->view.bytes);
	rmem->priv = NULL;
	memset(claim, 0, sizeof(*claim));
unlock:
	mutex_unlock(&owner_aproc_ram_lock);
	if (!rc)
		put_device(dev);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_ram_release);
