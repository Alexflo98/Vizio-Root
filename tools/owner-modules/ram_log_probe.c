// SPDX-License-Identifier: MIT
/* Bounded owned-page search for the new stock low-window logger profile.
 * Never maps caller-supplied physical memory, changes old trial bounds, or
 * performs handoff/MMIO. Physical retention still needs a fresh owner trial. */
#include <linux/module.h>
#include <linux/mm.h>
#include <linux/highmem.h>
#include <linux/timekeeping.h>
#include <linux/string.h>
#include <linux/errno.h>
#include <asm/cacheflush.h>

#if !defined(CONFIG_ARM) || !defined(CONFIG_ARCH_MT5886) || \
    !defined(CONFIG_MACH_MT5886) || !defined(CONFIG_ZONE_DMA) || \
    defined(CONFIG_ARM_LPAE) || CONFIG_PHYS_OFFSET != 0
#error "ram_log_probe requires the audited stock ARM32 MT5886 physical-zero ABI"
#endif

#define RAM_LOG_PROFILE "mg186-stock-low-log-v1"
#define RAM_LOG_FIRST 0x10000000UL
#define RAM_LOG_END 0x1f000000UL /* exclusive, also the observed stock DMA end */
#define RAM_LOG_ORDER 4u
#define RAM_LOG_BYTES 65536UL
#define RAM_LOG_ATTEMPTS 32u
#define RAM_LOG_TIMEOUT_NS 100000000ULL
#define RAM_LOG_FLAGS (GFP_NOWAIT | GFP_DMA | __GFP_NORETRY | __GFP_NOWARN | \
	__GFP_NOMEMALLOC | __GFP_NO_KSWAPD)

static bool arm;
static char *profile;
static char *tag;
module_param(arm, bool, 0);
module_param(profile, charp, 0444);
module_param(tag, charp, 0444);
MODULE_PARM_DESC(arm, "Explicitly allow this bounded allocation attempt");
MODULE_PARM_DESC(profile, "Required exact profile mg186-stock-low-log-v1");
MODULE_PARM_DESC(tag, "Fresh32 lowercase hexadecimal characters, never a stale trial tag");

static unsigned long retained_physical, retained_length;
static bool retained_ready;
static unsigned int attempts;
module_param_named(physical, retained_physical, ulong, 0444);
module_param_named(length, retained_length, ulong, 0444);
module_param_named(retained, retained_ready, bool, 0444);
module_param(attempts, uint, 0444);

static struct page *candidates[RAM_LOG_ATTEMPTS];
static struct page *retained_page;

static int expired(unsigned long long started)
{
	return ktime_get_ns() - started >= RAM_LOG_TIMEOUT_NS;
}

static void free_candidates(void)
{
	unsigned int i;
	for (i = 0; i < RAM_LOG_ATTEMPTS; ++i) {
		if (!candidates[i]) continue;
		__free_pages(candidates[i], RAM_LOG_ORDER);
		candidates[i] = NULL;
	}
}

static int valid_tag(const char *value)
{
	unsigned int i;
	if (!value || strnlen(value, 33) != 32) return 0;
	for (i = 0; i < 32; ++i)
		if (!((value[i] >= '0' && value[i] <= '9') ||
		      (value[i] >= 'a' && value[i] <= 'f'))) return 0;
	return 1;
}

/* No candidate memory is touched here. Check every owned page's direct map,
 * full-block physical containment, and the runtime high_memory boundary. */
static int eligible(struct page *head, void **mappings)
{
	unsigned long physical = (unsigned long)page_to_phys(head);
	unsigned long limit = (unsigned long)high_memory;
	unsigned int i;
	if (PageHighMem(head) || (physical & (RAM_LOG_BYTES-1)) ||
	    physical < RAM_LOG_FIRST || physical > RAM_LOG_END-RAM_LOG_BYTES ||
	    limit < RAM_LOG_BYTES) return 0;
	for (i = 0; i < (1u << RAM_LOG_ORDER); ++i) {
		struct page *page = nth_page(head, i);
		unsigned long address;
		if (PageHighMem(page)) return 0;
		mappings[i] = page_address(page);
		address = (unsigned long)mappings[i];
		if (!address || (address & (PAGE_SIZE-1)) || address > limit-PAGE_SIZE ||
		    (unsigned long)page_to_phys(page) != physical+i*PAGE_SIZE ||
		    (unsigned long)virt_to_phys(mappings[i]) != physical+i*PAGE_SIZE)
			return 0;
		if (i && address != (unsigned long)mappings[0]+i*PAGE_SIZE) return 0;
	}
	return 1;
}

static int __init ram_log_probe_init(void)
{
	void *mappings[1u << RAM_LOG_ORDER];
	unsigned long long started;
	unsigned int i, page_index, offset, selected = RAM_LOG_ATTEMPTS;
	int rc = -ENOSPC;
	BUILD_BUG_ON(PAGE_SIZE != 4096);
	BUILD_BUG_ON((PAGE_SIZE << RAM_LOG_ORDER) != RAM_LOG_BYTES);
	if (retained_page || retained_ready) return -EBUSY;
	if (!arm) return -EPERM;
	if (!profile || strcmp(profile, RAM_LOG_PROFILE) || !valid_tag(tag)) return -EINVAL;
	attempts = 0;
	pr_info("ram_log_probe: BEGIN profile=%s max_attempts=%u order=%u flags=0x%x checkpoint_ns=%llu\n",
		RAM_LOG_PROFILE, RAM_LOG_ATTEMPTS, RAM_LOG_ORDER,
		(unsigned int)RAM_LOG_FLAGS, RAM_LOG_TIMEOUT_NS);
	started = ktime_get_ns();
	for (i = 0; i < RAM_LOG_ATTEMPTS; ++i) {
		if (expired(started)) { rc = -ETIMEDOUT; goto failed; }
		++attempts;
		candidates[i] = alloc_pages(RAM_LOG_FLAGS, RAM_LOG_ORDER);
		/* Retain a returned page before any post-call deadline failure. */
		if (expired(started)) { rc = -ETIMEDOUT; goto failed; }
		if (!candidates[i]) { rc = -ENOMEM; goto failed; }
		if (eligible(candidates[i], mappings)) { selected = i; break; }
		/* Keep rejects until the scan ends; do not recycle the same page. */
	}
	if (selected == RAM_LOG_ATTEMPTS) goto failed;
	/* No more allocation after this point. Release rejects before filling. */
	for (i = 0; i < selected; ++i) {
		__free_pages(candidates[i], RAM_LOG_ORDER);
		candidates[i] = NULL;
	}
	for (page_index = 0; page_index < (1u << RAM_LOG_ORDER); ++page_index) {
		char *mapped = mappings[page_index];
		if (expired(started)) { rc = -ETIMEDOUT; goto failed; }
		for (offset = 0; offset < PAGE_SIZE; offset += 32)
			memcpy(mapped+offset, tag, 32);
		/* Fresh buddy pages have NULL mapping in the audited kernel and
		 * take flush_dcache_page's actual flush path, not its lazy branch. */
		flush_dcache_page(nth_page(candidates[selected], page_index));
		if (expired(started)) { rc = -ETIMEDOUT; goto failed; }
	}
	retained_page = candidates[selected];
	candidates[selected] = NULL;
	retained_physical = (unsigned long)page_to_phys(retained_page);
	retained_length = RAM_LOG_BYTES;
	/* sysfs receipts must observe retained=Y and stable fields, then still
	 * verify a fresh boot/layout/nonoverlap contract before any handoff. */
	smp_wmb();
	retained_ready = true;
	pr_info("ram_log_probe: HELD profile=%s physical=0x%08lx length=%lu tag=%s attempts=%u retained=Y\n",
		RAM_LOG_PROFILE, retained_physical, retained_length, tag, attempts);
	return 0;
failed:
	free_candidates();
	pr_info("ram_log_probe: FAILED rc=%d attempts=%u retained=N; no address selected\n", rc, attempts);
	return rc;
}

static void __exit ram_log_probe_exit(void)
{
	retained_ready = false;
	smp_wmb();
	if (retained_page) __free_pages(retained_page, RAM_LOG_ORDER);
	retained_page = NULL;
	retained_physical = retained_length = 0;
	free_candidates();
	pr_info("ram_log_probe: RELEASED; any previous receipt is invalid\n");
}

module_init(ram_log_probe_init);
module_exit(ram_log_probe_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner bounded stock low-window RAM logger allocation; no handoff");
