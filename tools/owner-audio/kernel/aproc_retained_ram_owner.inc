/* Appended to pinned of_reserved_mem.c; distinct from the cold arena APIs. */
#ifndef OWNER_APROC_RETAINED_RAM_TEST
#include <linux/owner_aproc_retained_ram.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/mutex.h>
#include <linux/export.h>
#if !defined(CONFIG_ARM) || !defined(CONFIG_CPU_V7) || PAGE_SHIFT != 12 || defined(CONFIG_PHYS_ADDR_T_64BIT)
#error "Retained APROC RAM requires the pinned ARMv7 4-KiB-page kernel"
#endif
#if defined(CONFIG_ARCH_DISCARD_MEMBLOCK) || defined(CONFIG_OF_DYNAMIC) || defined(CONFIG_MEMORY_HOTPLUG)
#error "Retained APROC RAM requires retained memblock and static memory/DT"
#endif
#endif

/* Empty ops prevent generic DMA association or initialization. */
static const struct reserved_mem_ops owner_aproc_retained_ram_ops;
static DEFINE_MUTEX(owner_aproc_retained_ram_lock);
struct owner_retained_boot {
	unsigned int phandle, physical, raw_bytes, cover_bytes;
};
struct owner_retained_claim {
	struct device *dev;
	const void *owner;
	struct owner_aproc_retained_ram_view view;
};
/* Written only by __init setup. phandle == 0 means not registered. */
static struct owner_retained_boot owner_retained_boots[MAX_RESERVED_REGIONS];
static struct owner_retained_claim owner_retained_claims[MAX_RESERVED_REGIONS];
static unsigned int owner_retained_generation;

static int owner_retained_index(struct reserved_mem *rmem)
{
	unsigned int i;
	for (i = 0; i < reserved_mem_count; ++i)
		if (&reserved_mem[i] == rmem)
			return i;
	return -EINVAL;
}

static const void *__init owner_retained_boot_prop(void *context,
	const char *name, int *length)
{
	struct reserved_mem *rmem = context;
	return of_get_flat_dt_prop(rmem->fdt_node, name, length);
}

static const void *owner_retained_live_prop(void *context,
	const char *name, int *length)
{
	return of_get_property(context, name, length);
}

static int owner_retained_props(const void *(*property)(void *, const char *, int *),
	void *context, struct owner_retained_boot *tuple)
{
	const __be32 *p;
	const char *compatible;
	unsigned int physical, cover, raw;
	int length;
	compatible = property(context, "compatible", &length);
	if (!compatible || length != (int)sizeof(OWNER_APROC_RETAINED_RAM_COMPAT) ||
	    memcmp(compatible, OWNER_APROC_RETAINED_RAM_COMPAT, length))
		return -EINVAL;
	if (!property(context, "no-map", &length) || length ||
	    property(context, "size", NULL) || property(context, "alignment", NULL) ||
	    property(context, "alloc-ranges", NULL) || property(context, "reusable", NULL))
		return -EINVAL;
	p = property(context, "reg", &length);
	if (!p || length != 8)
		return -EINVAL;
	physical = be32_to_cpup(p);
	cover = be32_to_cpup(p + 1);
	p = property(context, "owner,raw-bytes", &length);
	if (!p || length != 4)
		return -EINVAL;
	raw = be32_to_cpup(p);
	if (physical < 0x01000000u || physical >= 0x80000000u ||
	    (physical & (PAGE_SIZE - 1)) || (raw & 3) ||
	    raw < OWNER_APROC_RETAINED_RAM_MIN_BYTES ||
	    raw > 0x80000000u - physical)
		return -EINVAL;
	/* raw <= 0x7f000000 makes the rounding addition nonwrapping. */
	if (cover != ((raw + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1)) ||
	    cover > 0x80000000u - physical)
		return -EINVAL;
	tuple->physical = physical;
	tuple->raw_bytes = raw;
	tuple->cover_bytes = cover;
	return 0;
}

static int owner_retained_descriptor(struct reserved_mem *rmem,
	const struct owner_retained_boot *tuple)
{
	struct memblock_region *region;
	phys_addr_t offset;
	int covered = 0;
	if (!tuple->phandle || tuple->phandle == ~0u ||
	    rmem->phandle != tuple->phandle || rmem->base != tuple->physical ||
	    rmem->size != tuple->cover_bytes)
		return -EINVAL;
	/* Fixed no-map removes memory; the matching FDT reserve-map entry supplies
	 * the reservation first. Check the outcomes, including scanner failures. */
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

int __init owner_aproc_retained_ram_setup(struct reserved_mem *rmem)
{
	struct owner_retained_boot tuple;
	int index = owner_retained_index(rmem), rc;
	if (index < 0)
		return index;
	if (owner_retained_boots[index].phandle || rmem->ops || rmem->priv)
		return -EBUSY;
	rc = owner_retained_props(owner_retained_boot_prop, rmem, &tuple);
	if (rc)
		return rc;
	tuple.phandle = rmem->phandle;
	rc = owner_retained_descriptor(rmem, &tuple);
	if (rc)
		return rc;
	owner_retained_boots[index] = tuple;
	rmem->ops = &owner_aproc_retained_ram_ops;
	return 0;
}
/* Registration stays in a separate translation unit, as for the cold API. */

static int owner_retained_context(void)
{
	return !in_interrupt() && !irqs_disabled();
}

int owner_aproc_retained_ram_claim(struct device *dev, const void *owner,
	unsigned int expected_physical, unsigned int expected_raw_bytes,
	struct owner_aproc_retained_ram_view *result)
{
	struct device_node *np;
	struct reserved_mem *rmem;
	struct owner_retained_boot live, *boot;
	struct owner_retained_claim *claim;
	struct owner_aproc_retained_ram_view view;
	const char *compatible;
	unsigned int i;
	int length, rc, index;
	if (!dev || !owner || !result || !dev->of_node)
		return -EINVAL;
	if (!owner_retained_context())
		return -EWOULDBLOCK;
	compatible = of_get_property(dev->of_node, "compatible", &length);
	if (!compatible || length != (int)sizeof(OWNER_APROC_RETAINED_DEVICE_COMPAT) ||
	    memcmp(compatible, OWNER_APROC_RETAINED_DEVICE_COMPAT, length) ||
	    !dev->of_node->full_name ||
	    strcmp(dev->of_node->full_name, OWNER_APROC_RETAINED_DEVICE_PATH) ||
	    !of_device_is_available(dev->of_node) || dev->dma_mem)
		return -EINVAL;
	if (!of_get_property(dev->of_node, "memory-region", &length) || length != 4)
		return -EINVAL;
	np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!np)
		return -ENODEV;
	mutex_lock(&owner_aproc_retained_ram_lock);
	rmem = __find_rmem(np);
	index = owner_retained_index(rmem);
	rc = -EINVAL;
	if (index < 0 || rmem->ops != &owner_aproc_retained_ram_ops ||
	    !of_device_is_available(np) ||
	    owner_retained_props(owner_retained_live_prop, np, &live))
		goto unlock;
	boot = &owner_retained_boots[index];
	if (!boot->phandle || np->phandle != boot->phandle ||
	    live.physical != boot->physical || live.raw_bytes != boot->raw_bytes ||
	    live.cover_bytes != boot->cover_bytes ||
	    expected_physical != boot->physical || expected_raw_bytes != boot->raw_bytes)
		goto unlock;
	claim = &owner_retained_claims[index];
	rc = -EBUSY;
	if (rmem->priv || claim->dev)
		goto unlock;
	for (i = 0; i < MAX_RESERVED_REGIONS; ++i)
		if (owner_retained_claims[i].dev == dev)
			goto unlock;
	rc = owner_retained_descriptor(rmem, boot);
	if (rc)
		goto unlock;
	rc = -EOVERFLOW;
	if (owner_retained_generation == ~0u)
		goto unlock;
	rc = -EBUSY;
	if (!request_mem_region_exclusive(boot->physical, boot->cover_bytes,
					"owner-aproc-retained-ram"))
		goto unlock;
	view.cpu = ioremap_wc(boot->physical, boot->cover_bytes);
	rc = -ENOMEM;
	if (!view.cpu)
		goto release_region;
	rc = -ERANGE;
	if (((unsigned long)view.cpu & (PAGE_SIZE - 1)) ||
	    (unsigned long)view.cpu > ~0u - boot->cover_bytes)
		goto unmap;
	view.physical = boot->physical;
	view.bytes = boot->raw_bytes;
	view.generation = ++owner_retained_generation;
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
	release_mem_region(boot->physical, boot->cover_bytes);
unlock:
	mutex_unlock(&owner_aproc_retained_ram_lock);
	of_node_put(np);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_retained_ram_claim);

/* Caller holds lock. Identity matching never dereferences a stale device. */
static int owner_retained_find(struct device *dev, const void *owner,
	const struct owner_aproc_retained_ram_view *view,
	struct owner_retained_claim **result)
{
	struct owner_retained_claim *claim;
	struct reserved_mem *rmem;
	const struct owner_retained_boot *boot;
	unsigned int i;
	for (i = 0; i < MAX_RESERVED_REGIONS; ++i) {
		claim = &owner_retained_claims[i];
		if (claim->dev != dev || claim->owner != owner)
			continue;
		rmem = &reserved_mem[i];
		boot = &owner_retained_boots[i];
		if (rmem->priv != claim || rmem->ops != &owner_aproc_retained_ram_ops ||
		    rmem->phandle != boot->phandle || rmem->base != boot->physical ||
		    rmem->size != boot->cover_bytes ||
		    view->cpu != claim->view.cpu || view->physical != claim->view.physical ||
		    view->bytes != claim->view.bytes || view->generation != claim->view.generation)
			return -ESTALE;
		*result = claim;
		return 0;
	}
	return -ENOENT;
}

int owner_aproc_retained_ram_access(struct device *dev, const void *owner,
	const struct owner_aproc_retained_ram_view *view,
	int (*access)(const struct owner_aproc_retained_ram_view *, void *), void *context)
{
	struct owner_retained_claim *claim;
	struct owner_aproc_retained_ram_view live;
	int rc;
	if (!dev || !owner || !view || !access)
		return -EINVAL;
	if (!owner_retained_context())
		return -EWOULDBLOCK;
	mutex_lock(&owner_aproc_retained_ram_lock);
	rc = owner_retained_find(dev, owner, view, &claim);
	if (!rc) {
		live = claim->view;
		rc = access(&live, context);
	}
	mutex_unlock(&owner_aproc_retained_ram_lock);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_retained_ram_access);

int owner_aproc_retained_ram_release(struct device *dev, const void *owner,
	const struct owner_aproc_retained_ram_view *view,
	int (*verify_stopped)(void *), void *context)
{
	struct owner_retained_claim *claim;
	const struct owner_retained_boot *boot;
	struct reserved_mem *rmem;
	int rc;
	if (!dev || !owner || !view || !verify_stopped)
		return -EINVAL;
	if (!owner_retained_context())
		return -EWOULDBLOCK;
	mutex_lock(&owner_aproc_retained_ram_lock);
	rc = owner_retained_find(dev, owner, view, &claim);
	if (rc)
		goto unlock;
	rc = verify_stopped(context);
	if (rc)
		goto unlock;
	boot = &owner_retained_boots[claim - owner_retained_claims];
	rmem = &reserved_mem[claim - owner_retained_claims];
	iounmap(claim->view.cpu);
	release_mem_region(boot->physical, boot->cover_bytes);
	rmem->priv = NULL;
	memset(claim, 0, sizeof(*claim));
unlock:
	mutex_unlock(&owner_aproc_retained_ram_lock);
	if (!rc)
		put_device(dev);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_aproc_retained_ram_release);
