#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_memory.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static unsigned int cases;
static const unsigned int bases[] = {0, 0x1000000, 0x65000000, 0xfe000000};
static const unsigned int cpus[] = {0, 0xc3000000, 0xe3000000, 0xfe000000};

int main(void)
{
	struct owner_aproc_window w = {0x65000000, 0xe3000000, 0x1000000};
	struct owner_aproc_memory_plan plan, saved;
	struct owner_aproc_span span, before;
	unsigned int p, v, i, offset, n;
	const unsigned int sizes[] = {64, 578048, 0x4913c0};
	const unsigned int expected[] = {0xe3041000, 0x65041000, 0xe34d4400,
		0xe34d2400, 0xae1800, 0xb01800, 0xe34d7400};
	/* Archived addresses are a fixture only, not a current reservation. */
	assert(owner_aproc_plan_memory(&w, 578048, 0x65b22800, 0x65b42800, &plan) == 0);
	assert(!memcmp(plan.map, expected, sizeof(expected)));
	assert(plan.image.physical == 0x65041000 && plan.image.virtual_base == 0xe3041000 && plan.image.bytes == 578048);
	assert(plan.image_sync.physical == plan.image.physical && plan.image_sync.bytes == 578048+64); ++cases;
	for (p = 0; p < 4; ++p) for (v = 0; v < 4; ++v) for (i = 0; i < 3; ++i) {
		w.physical = bases[p]; w.virtual_base = cpus[v];
		assert(owner_aproc_plan_memory(&w, sizes[i], w.physical+0xb22800, w.physical+0xb42800, &plan) == 0);
		assert(plan.map[1] == w.physical+0x41000 && plan.map[0] == w.virtual_base+0x41000);
		assert(plan.map[2]-plan.map[0] == 0x493400 && plan.map[3]-plan.map[0] == 0x491400);
		assert(plan.map[4] == 0xae1800 && plan.map[5] == 0xb01800 && plan.map[6]-plan.map[0] == 0x496400);
		assert(plan.image_sync.bytes == sizes[i]+64); ++cases;
	}
	w.physical = 0x65000000; w.virtual_base = 0xe3000000;
	for (i = 0; i < OWNER_APROC_SHARED_WORDS; ++i) {
		assert(owner_aproc_shared_word(&w, i, &span) == 0);
		assert(span.physical == 0x654d4400+i*4 && span.virtual_base == 0xe34d4400+i*4 && span.bytes == 4); ++cases;
	}
	/* Independent interval arithmetic checks every alignment at both pool edges. */
	for (p = 0; p < 2; ++p) for (offset = 0; offset < 128; ++offset) for (n = 1; n <= 128; ++n) {
		unsigned int start = p ? w.bytes-128+offset : offset;
		unsigned long long end = (unsigned long long)start+n;
		int rc = owner_aproc_cache_span(&w, w.physical+start, n, &span);
		if (end > w.bytes) assert(rc == OWNER_MEMORY_RANGE);
		else {
			unsigned int lo = start/64*64, hi = (unsigned int)((end+63)/64*64);
			assert(rc == 0 && span.physical == w.physical+lo && span.virtual_base == w.virtual_base+lo && span.bytes == hi-lo);
		}
		++cases;
	}
	memset(&plan, 0xa5, sizeof(plan)); saved = plan;
	for (i = 1; i < 4096; ++i) {
		struct owner_aproc_window bad = w; bad.physical += i;
		assert(owner_aproc_plan_memory(&bad, 578048, 0x65b22800, 0x65b42800, &plan) == OWNER_MEMORY_INVALID);
		bad = w; bad.virtual_base += i;
		assert(owner_aproc_plan_memory(&bad, 578048, 0x65b22800, 0x65b42800, &plan) == OWNER_MEMORY_INVALID);
		bad = w; bad.bytes += i;
		assert(owner_aproc_plan_memory(&bad, 578048, 0x65b22800, 0x65b42800, &plan) == OWNER_MEMORY_INVALID);
		assert(!memcmp(&plan, &saved, sizeof(plan))); cases += 3;
	}
	for (i = 0; i < 9; ++i) {
		struct owner_aproc_window bad = w;
		unsigned int image = 578048, dram = 0x65b22800, component = 0x65b42800;
		if (i == 0) bad.physical = 0xff000000;
		if (i == 1) bad.virtual_base = 0xff000000;
		if (i == 2) bad.bytes = 0;
		if (i == 3) bad.bytes = 0x4d7000;
		if (i == 4) image = 0x491400;
		if (i == 5) image = 65;
		if (i == 6) dram = 0x65040000;
		if (i == 7) component = 0x66000000;
		if (i == 8) component = 0x65b42801;
		assert(owner_aproc_plan_memory(&bad, image, dram, component, &plan) != 0);
		assert(!memcmp(&plan, &saved, sizeof(plan))); ++cases;
	}
	memset(&span, 0x5a, sizeof(span)); before = span;
	assert(owner_aproc_resolve(&w, w.physical-1, 1, &span) == OWNER_MEMORY_RANGE);
	assert(owner_aproc_resolve(&w, w.physical+w.bytes, 1, &span) == OWNER_MEMORY_RANGE);
	assert(owner_aproc_resolve(&w, w.physical, UINT_MAX, &span) == OWNER_MEMORY_RANGE);
	assert(owner_aproc_resolve(&w, w.physical, 0, &span) == OWNER_MEMORY_INVALID);
	assert(owner_aproc_shared_word(&w, OWNER_APROC_SHARED_WORDS, &span) == OWNER_MEMORY_INVALID);
	assert(owner_aproc_shared_word(&w, UINT_MAX, &span) == OWNER_MEMORY_INVALID);
	assert(owner_aproc_cache_span(NULL, 0, 64, &span) == OWNER_MEMORY_INVALID);
	assert(owner_aproc_cache_span(&w, w.physical, 64, NULL) == OWNER_MEMORY_INVALID);
	assert(owner_aproc_plan_memory(&w, 578048, 0x65b22800, 0x65b42800, NULL) == OWNER_MEMORY_INVALID);
	assert(!memcmp(&span, &before, sizeof(span))); cases += 9;
	/* Largest aligned nonwrapping window, including cache rounding at its end. */
	w.physical = 0; w.virtual_base = 0; w.bytes = 0xfffff000;
	assert(owner_aproc_cache_span(&w, 0xffffefff, 1, &span) == 0);
	assert(span.physical == 0xffffefc0 && span.bytes == 64); ++cases;
	printf("PASS: %u memory cases; native map fixture, all shared words, cache edges, overflow and rejected-output preservation\n", cases);
	return 0;
}
