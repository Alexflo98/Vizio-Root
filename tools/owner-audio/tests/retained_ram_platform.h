/* Test-only kernel model; production uses real types, APIs and reserved table. */
#ifndef OWNER_RETAINED_RAM_TEST_PLATFORM_H
#define OWNER_RETAINED_RAM_TEST_PLATFORM_H
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#define __iomem
#define __init
#define EXPORT_SYMBOL_GPL(x)
#define RESERVEDMEM_OF_DECLARE(a,b,c)
#define PAGE_SHIFT 12
#define PAGE_SIZE 4096u
#define MAX_RESERVED_REGIONS 16
typedef unsigned int phys_addr_t;
typedef unsigned int __be32;
static unsigned int be32_to_cpup(const __be32 *p) {
	const unsigned char *s = (const unsigned char *)p;
	return (unsigned int)s[0]<<24 | (unsigned int)s[1]<<16 | (unsigned int)s[2]<<8 | s[3];
}
struct mutex { pthread_mutex_t native; };
#define DEFINE_MUTEX(n) struct mutex n = { PTHREAD_MUTEX_INITIALIZER }
static __thread unsigned int ram_lock_depth;
static void mutex_lock(struct mutex *m) { assert(!ram_lock_depth);assert(!pthread_mutex_lock(&m->native));++ram_lock_depth; }
static void mutex_unlock(struct mutex *m) { assert(ram_lock_depth==1);--ram_lock_depth;assert(!pthread_mutex_unlock(&m->native)); }
struct property { const char *name; const void *value; int length; };
struct device_node { const char *full_name; unsigned int phandle; int available, refs;struct property props[8];unsigned int count; };
struct device { struct device_node *of_node, *region;void *dma_mem;int refs; };
struct reserved_mem_ops { void *device_init, *device_release; };
struct reserved_mem { const char *name;unsigned long fdt_node,phandle;const struct reserved_mem_ops *ops;phys_addr_t base,size;void *priv; };
static struct reserved_mem reserved_mem[MAX_RESERVED_REGIONS];
static unsigned int reserved_mem_count;
struct memblock_region { phys_addr_t base,size; };
static struct memblock_region reserved_regions[16];
static unsigned int reserved_count;
#define for_each_memblock(kind, p) for ((p)=reserved_regions;(p)<reserved_regions+reserved_count;++(p))
static int in_interrupt(void);
static int irqs_disabled(void);
static const void *of_get_property(const struct device_node *,const char *,int *);
static const void *of_get_flat_dt_prop(unsigned long,const char *,int *);
static int of_device_is_available(struct device_node *);
static struct device_node *of_parse_phandle(struct device_node *,const char *,int);
static void of_node_put(struct device_node *);
static struct reserved_mem *__find_rmem(struct device_node *);
static int pfn_valid(unsigned long);
static void *request_mem_region_exclusive(phys_addr_t,phys_addr_t,const char *);
static void release_mem_region(phys_addr_t,phys_addr_t);
static void *ioremap_wc(phys_addr_t,phys_addr_t);
static void iounmap(void *);
static struct device *get_device(struct device *);
static void put_device(struct device *);
#endif
