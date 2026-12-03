/* SPDX-License-Identifier: MIT
 * Host-only models around the unmodified ram_log_probe.c implementation.
 * Run with test_ram_log_probe.py; its temporary kernel headers are empty.
 * No real buddy allocator, direct mapping, cache, module loader or TV is used.
 */
#define _POSIX_C_SOURCE 200809L
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#define CONFIG_ARM 1
#define CONFIG_ARCH_MT5886 1
#define CONFIG_MACH_MT5886 1
#define CONFIG_ZONE_DMA 1
#define CONFIG_PHYS_OFFSET 0
#define PAGE_SIZE 4096UL
#define GFP_NOWAIT 0u
#define GFP_DMA 0x1u
#define __GFP_NORETRY 0x10000u
#define __GFP_NOWARN 0x200u
#define __GFP_NOMEMALLOC 0x1000u
#define __GFP_NO_KSWAPD 0x400000u
#define EPERM 1
#define ENOMEM 12
#define EBUSY 16
#define EINVAL 22
#define ENOSPC 28
#define ETIMEDOUT 110
#define __init
#define __exit
#define BUILD_BUG_ON(expression) _Static_assert(!(expression), "build invariant")
#define module_param(name, type, mode) typedef int test_parameter_##name
#define module_param_named(name, value, type, mode) typedef int test_parameter_##name
#define MODULE_PARM_DESC(name, text) typedef int test_description_##name
#define module_init(name) typedef int test_init_##name
#define module_exit(name) typedef int test_exit_##name
#define MODULE_LICENSE(value) typedef int test_license
#define MODULE_DESCRIPTION(value) typedef int test_module_description
#define pr_info(...) test_log(__VA_ARGS__)

typedef unsigned long phys_addr_t;
typedef unsigned long long u64;
struct page { unsigned int block, index; };
static void *high_memory;
static struct page *alloc_pages(unsigned int flags, unsigned int order);
static void __free_pages(struct page *page, unsigned int order);
static struct page *nth_page(struct page *head, unsigned int index);
static int PageHighMem(struct page *page);
static phys_addr_t page_to_phys(struct page *page);
static void *page_address(struct page *page);
static phys_addr_t virt_to_phys(void *address);
static u64 ktime_get_ns(void);
static void flush_dcache_page(struct page *page);
static void smp_wmb(void);
static void test_log(const char *format, ...);

#include "ram_log_probe.c"

#define MODEL_BLOCKS 32u
#define MODEL_PAGES 16u
#define MODEL_BYTES 65536u
#define UNTOUCHED 0xccu
static char fresh_tag[] = "0123456789abcdef0123456789abcdef";
struct specification {
	unsigned long physical;
	unsigned int highmem_mask, null_mask, misaligned_mask;
	int physical_bad_page, translation_bad_page, noncontiguous_page;
	int limit_page, limit_extra;
};
struct block {
	struct page pages[MODEL_PAGES];
	unsigned char *data;
	unsigned int live, freed, flushed;
	unsigned int mapping_mask, translation_mask;
};
static struct {
	struct specification spec[MODEL_BLOCKS];
	struct block blocks[MODEL_BLOCKS];
	unsigned int allocation_calls, acquired, frees, live, peak, flushes;
	unsigned int fail_allocation, time_calls, trip_time_call, barriers, logs;
	u64 trip_time_value, now;
	int exiting;
} model;
static unsigned int cases;

static void test_log(const char *format, ...)
{
	assert(format && strstr(format, "ram_log_probe:"));
	model.logs++;
}

static struct page *alloc_pages(unsigned int flags, unsigned int order)
{
	unsigned int i, n = model.allocation_calls++;
	struct block *block;
	struct specification *spec;
	assert(flags == 0x411201u && order == 4u);
	/* Keeping rejects prevents allocator recycling from defeating the scan. */
	assert(model.frees == 0 && n < MODEL_BLOCKS);
	if (model.fail_allocation == n + 1)
		return NULL;
	block = &model.blocks[n]; spec = &model.spec[n];
	assert(!block->data && !block->live);
	assert(posix_memalign((void **)&block->data, PAGE_SIZE, MODEL_BYTES) == 0);
	memset(block->data, UNTOUCHED, MODEL_BYTES);
	for (i = 0; i < MODEL_PAGES; i++)
		block->pages[i] = (struct page){ n, i };
	block->live = 1; model.acquired++; model.live++;
	if (model.live > model.peak) model.peak = model.live;
	if (spec->limit_page == -2)
		high_memory = (void *)1UL;
	else if (spec->limit_page >= 0)
		high_memory = block->data + spec->limit_page * PAGE_SIZE + spec->limit_extra;
	else
		high_memory = (void *)(ULONG_MAX - PAGE_SIZE);
	return block->pages;
}

static void inspect_contents(const struct block *block)
{
	unsigned int i;
	for (i = 0; i < MODEL_BYTES; i++) {
		unsigned char expected = i < block->flushed * PAGE_SIZE ?
			(unsigned char)fresh_tag[i % 32] : UNTOUCHED;
		assert(block->data[i] == expected);
	}
}

static void __free_pages(struct page *page, unsigned int order)
{
	struct block *block;
	assert(page && page->block < MODEL_BLOCKS && page->index == 0 && order == 4);
	block = &model.blocks[page->block];
	assert(block->live && !block->freed && block->data);
	assert(!retained_ready); /* A published receipt must be withdrawn first. */
	inspect_contents(block);
	free(block->data); block->data = NULL;
	block->live = 0; block->freed = 1; model.frees++; model.live--;
}

static struct page *nth_page(struct page *head, unsigned int index)
{
	assert(head && head->index == 0 && index < MODEL_PAGES);
	return head + index;
}

static int PageHighMem(struct page *page)
{
	assert(model.blocks[page->block].live);
	return !!(model.spec[page->block].highmem_mask & (1u << page->index));
}

static phys_addr_t page_to_phys(struct page *page)
{
	struct specification *spec = &model.spec[page->block];
	assert(model.blocks[page->block].live);
	return spec->physical + page->index * PAGE_SIZE +
		(spec->physical_bad_page == (int)page->index ? PAGE_SIZE : 0);
}

static void *page_address(struct page *page)
{
	struct block *block = &model.blocks[page->block];
	struct specification *spec = &model.spec[page->block];
	unsigned long offset = page->index * PAGE_SIZE;
	assert(block->live);
	block->mapping_mask |= 1u << page->index;
	if (spec->null_mask & (1u << page->index)) return NULL;
	if (spec->misaligned_mask & (1u << page->index)) offset++;
	if (spec->noncontiguous_page == (int)page->index) offset += PAGE_SIZE;
	return block->data + offset;
}

static phys_addr_t virt_to_phys(void *address)
{
	unsigned int i;
	for (i = 0; i < MODEL_BLOCKS; i++) {
		struct block *block = &model.blocks[i];
		uintptr_t delta = (uintptr_t)address - (uintptr_t)block->data;
		if (block->live && delta < MODEL_BYTES) {
			unsigned int page = (unsigned int)(delta / PAGE_SIZE);
			block->translation_mask |= 1u << page;
			return model.spec[i].physical + delta +
				(model.spec[i].translation_bad_page == (int)page ? PAGE_SIZE : 0);
		}
	}
	return ULONG_MAX;
}

static u64 ktime_get_ns(void)
{
	model.time_calls++;
	if (model.time_calls == model.trip_time_call)
		model.now = model.trip_time_value;
	return model.now;
}

static void flush_dcache_page(struct page *page)
{
	struct block *block = &model.blocks[page->block];
	unsigned int i;
	assert(block->live && page->index == block->flushed);
	assert(block->mapping_mask == 0xffffu && block->translation_mask == 0xffffu);
	/* The complete page is filled before flushing; no later page is touched. */
	for (i = 0; i < PAGE_SIZE; i++)
		assert(block->data[page->index * PAGE_SIZE + i] == (unsigned char)fresh_tag[i % 32]);
	block->flushed++; model.flushes++;
	inspect_contents(block);
}

static void smp_wmb(void)
{
	assert(!retained_ready);
	if (!model.exiting) {
		assert(retained_page && retained_length == MODEL_BYTES);
		assert(retained_physical == model.spec[retained_page->block].physical);
		assert(model.blocks[retained_page->block].flushed == MODEL_PAGES);
	}
	model.barriers++;
}

static void fresh(void)
{
	unsigned int i;
	assert(!model.live && !retained_page && !retained_ready);
	for (i = 0; i < RAM_LOG_ATTEMPTS; i++) assert(!candidates[i]);
	memset(&model, 0, sizeof(model));
	for (i = 0; i < MODEL_BLOCKS; i++) {
		model.spec[i].physical = 0x14000000UL + i * MODEL_BYTES;
		model.spec[i].physical_bad_page = -1;
		model.spec[i].translation_bad_page = -1;
		model.spec[i].noncontiguous_page = -1;
		model.spec[i].limit_page = -1;
	}
	model.trip_time_value = 100000000ULL;
	arm = true; profile = RAM_LOG_PROFILE; tag = fresh_tag;
	retained_physical = retained_length = attempts = 0;
}

static void check_failure(int expected)
{
	unsigned int i;
	assert(ram_log_probe_init() == expected);
	assert(!retained_page && !retained_ready && !retained_physical && !retained_length);
	assert(model.live == 0 && model.frees == model.acquired && model.peak <= 32);
	assert(model.barriers == 0);
	for (i = 0; i < RAM_LOG_ATTEMPTS; i++) assert(!candidates[i]);
	cases++;
}

static void check_success(unsigned int selected)
{
	unsigned int i, allocations, times, flushes;
	assert(ram_log_probe_init() == 0);
	assert(retained_ready && retained_page == model.blocks[selected].pages);
	assert(retained_physical == model.spec[selected].physical && retained_length == MODEL_BYTES);
	assert(model.live == 1 && model.acquired == selected + 1 && model.frees == selected);
	assert(model.allocation_calls == selected + 1 && attempts == selected + 1);
	assert(model.flushes == 16 && model.barriers == 1);
	for (i = 0; i < RAM_LOG_ATTEMPTS; i++) assert(!candidates[i]);
	inspect_contents(&model.blocks[selected]);
	allocations = model.allocation_calls; times = model.time_calls; flushes = model.flushes;
	assert(ram_log_probe_init() == -EBUSY);
	assert(model.allocation_calls == allocations && model.time_calls == times && model.flushes == flushes);
	model.exiting = 1;
	ram_log_probe_exit();
	assert(!model.live && model.frees == model.acquired);
	assert(!retained_ready && !retained_page && !retained_physical && !retained_length);
	assert(model.barriers == 2 && model.flushes == flushes);
	cases++;
}

static void test_parameters(void)
{
	char *invalid[] = { NULL, "", "0123456789abcdef0123456789abcdeff",
		"0123456789abcdef0123456789abcdeffff", "0123456789abcdef0123456789abcdegff",
		"0123456789abcdef0123456789abcdefF", "                                " };
	unsigned int i;
	fresh(); arm = false; check_failure(-EPERM);
	assert(!model.allocation_calls && !model.time_calls && !model.logs);
	fresh(); profile = NULL; check_failure(-EINVAL);
	fresh(); profile = "old-or-unsupported-profile"; check_failure(-EINVAL);
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		fresh(); tag = invalid[i]; check_failure(-EINVAL);
		assert(!model.allocation_calls && !model.time_calls && !model.flushes);
	}
	fresh(); check_success(0);
}

static void test_ranges_and_mapping(void)
{
	unsigned int kind;
	for (kind = 0; kind < 18; kind++) {
		struct specification *s;
		fresh(); s = &model.spec[0];
		switch (kind) {
		case 0: s->physical = 0x0fff0000; break;
		case 1: s->physical = 0x0ffff000; break; /* partial lower overlap */
		case 2: s->physical = 0x1f000000; break;
		case 3: s->physical = 0x1eff1000; break; /* partial upper overlap */
		case 4: s->physical = 0x10001000; break;
		case 5: s->physical = 0xffff0000; break;
		case 6: s->highmem_mask = 1; break;
		case 7: s->highmem_mask = 1u << 15; break;
		case 8: s->null_mask = 1; break;
		case 9: s->null_mask = 1u << 7; break;
		case 10: s->misaligned_mask = 1u << 4; break;
		case 11: s->noncontiguous_page = 5; break;
		case 12: s->physical_bad_page = 15; break;
		case 13: s->translation_bad_page = 8; break;
		case 14: s->limit_page = -2; break;
		case 15: s->limit_page = 15; s->limit_extra = 2048; break;
		case 16: s->limit_page = 15; break;
		default: s->physical = ULONG_MAX - 65535; break;
		}
		check_success(1);
		assert(model.blocks[0].freed && !model.blocks[0].flushed);
	}
	fresh(); model.spec[0].physical = 0x10000000; check_success(0);
	fresh(); model.spec[0].physical = 0x1eff0000; check_success(0);
	fresh(); model.spec[0].limit_page = 16; check_success(0);
}

static void reject_prefix(unsigned int count)
{
	unsigned int i;
	for (i = 0; i < count; i++) model.spec[i].physical = 0x08000000 + i * MODEL_BYTES;
}

static void test_bounded_scan_cleanup(void)
{
	const unsigned int failures[] = { 1, 2, 8, 32 };
	unsigned int i;
	for (i = 0; i < sizeof(failures) / sizeof(failures[0]); i++) {
		fresh(); reject_prefix(32); model.fail_allocation = failures[i];
		check_failure(-ENOMEM);
		assert(model.allocation_calls == failures[i] && model.acquired == failures[i] - 1);
		assert(attempts == failures[i] && !model.flushes);
	}
	fresh(); reject_prefix(32); check_failure(-ENOSPC);
	assert(model.allocation_calls == 32 && model.peak == 32 && model.frees == 32);
	assert(model.peak * MODEL_BYTES == 2u * 1024u * 1024u && !model.flushes);
	fresh(); reject_prefix(31); check_success(31);
	assert(model.peak == 32 && model.allocation_calls == 32);
}

static void test_deadline_checkpoints(void)
{
	/* Start, before/after allocation, before/after first fill, middle fill,
	 * and after final flush. A checkpoint cannot interrupt a stuck helper. */
	const unsigned int trips[] = { 2, 3, 4, 5, 20, 35 };
	unsigned int i;
	for (i = 0; i < sizeof(trips) / sizeof(trips[0]); i++) {
		fresh(); model.trip_time_call = trips[i]; check_failure(-ETIMEDOUT);
		assert(model.time_calls == trips[i]);
		assert(model.allocation_calls == (trips[i] == 2 ? 0u : 1u));
	}
	fresh(); model.trip_time_call = 2; model.trip_time_value = 99999999; check_success(0);
	fresh(); reject_prefix(32); model.trip_time_call = 16; check_failure(-ETIMEDOUT);
	assert(model.acquired == 7 && model.frees == 7 && !model.flushes);
	fresh(); model.fail_allocation = 1; model.trip_time_call = 3; check_failure(-ETIMEDOUT);
	assert(model.acquired == 0 && model.allocation_calls == 1);
}

int main(void)
{
	assert(!strcmp(RAM_LOG_PROFILE, "mg186-stock-low-log-v1"));
	assert(RAM_LOG_FIRST == 0x10000000UL && RAM_LOG_END == 0x1f000000UL);
	assert(RAM_LOG_BYTES == MODEL_BYTES && RAM_LOG_ATTEMPTS == MODEL_BLOCKS);
	assert(RAM_LOG_TIMEOUT_NS == 100000000ULL && strlen(fresh_tag) == 32);
	test_parameters();
	test_ranges_and_mapping();
	test_bounded_scan_cleanup();
	test_deadline_checkpoints();
	printf("ram_log_probe: %u host-shim cases passed; no physical allocator/cache/retention proof\n", cases);
	return 0;
}
