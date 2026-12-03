#include "aproc_memory.h"

typedef char owner_memory_u32[sizeof(unsigned int) == 4 ? 1 : -1];

static int valid_window(const struct owner_aproc_window *w)
{
	return w && w->bytes && !((w->physical | w->virtual_base | w->bytes) & 4095u) &&
		w->bytes <= ~0u - w->physical && w->bytes <= ~0u - w->virtual_base;
}

int owner_aproc_resolve(const struct owner_aproc_window *w,
	unsigned int physical, unsigned int bytes, struct owner_aproc_span *result)
{
	struct owner_aproc_span span;
	unsigned int offset;
	if (!valid_window(w) || !result || !bytes)
		return OWNER_MEMORY_INVALID;
	if (physical < w->physical)
		return OWNER_MEMORY_RANGE;
	offset = physical - w->physical;
	if (offset > w->bytes || bytes > w->bytes - offset)
		return OWNER_MEMORY_RANGE;
	span.physical = physical;
	span.virtual_base = w->virtual_base + offset;
	span.bytes = bytes;
	*result = span;
	return OWNER_MEMORY_OK;
}

int owner_aproc_cache_span(const struct owner_aproc_window *w,
	unsigned int physical, unsigned int bytes, struct owner_aproc_span *result)
{
	struct owner_aproc_span span;
	unsigned int begin, end;
	int rc;
	if (!result)
		return OWNER_MEMORY_INVALID;
	rc = owner_aproc_resolve(w, physical, bytes, &span);
	if (rc)
		return rc;
	begin = (physical - w->physical) & ~63u;
	/* The page-aligned window's checked end leaves room for this rounding. */
	end = (physical - w->physical + bytes + 63u) & ~63u;
	return owner_aproc_resolve(w, w->physical + begin, end - begin, result);
}

int owner_aproc_shared_word(const struct owner_aproc_window *w,
	unsigned int word, struct owner_aproc_span *result)
{
	unsigned int offset;
	if (!valid_window(w) || !result || word >= OWNER_APROC_SHARED_WORDS)
		return OWNER_MEMORY_INVALID;
	offset = OWNER_APROC_WORK_OFFSET + OWNER_APROC_REGMAP_OFFSET + word*4;
	if (offset > w->bytes || 4u > w->bytes - offset)
		return OWNER_MEMORY_RANGE;
	return owner_aproc_resolve(w, w->physical + offset, 4, result);
}

int owner_aproc_plan_memory(const struct owner_aproc_window *w,
	unsigned int image_bytes, unsigned int dram_buffer3,
	unsigned int component_buffer3, struct owner_aproc_memory_plan *result)
{
	struct owner_aproc_memory_plan plan;
	struct owner_aproc_span anchor;
	unsigned int base, cpu;
	if (!valid_window(w) || !result || !image_bytes || (image_bytes & 63u) ||
	    ((dram_buffer3 | component_buffer3) & 3u))
		return OWNER_MEMORY_INVALID;
	if (image_bytes > OWNER_APROC_DATAPORT_OFFSET - OWNER_APROC_CACHE_LINE ||
	    w->bytes < OWNER_APROC_WORK_OFFSET + OWNER_APROC_AQ_OFFSET + 4u)
		return OWNER_MEMORY_RANGE;
	base = w->physical + OWNER_APROC_WORK_OFFSET;
	cpu = w->virtual_base + OWNER_APROC_WORK_OFFSET;
	if (dram_buffer3 < base || component_buffer3 < base ||
	    owner_aproc_resolve(w, dram_buffer3, 4, &anchor) ||
	    owner_aproc_resolve(w, component_buffer3, 4, &anchor) ||
	    owner_aproc_shared_word(w, OWNER_APROC_SHARED_WORDS-1, &anchor) ||
	    owner_aproc_resolve(w, base, image_bytes, &plan.image) ||
	    owner_aproc_cache_span(w, base, image_bytes + OWNER_APROC_CACHE_LINE,
				  &plan.image_sync))
		return OWNER_MEMORY_RANGE;
	plan.map[0] = cpu;
	plan.map[1] = base;
	plan.map[2] = cpu + OWNER_APROC_REGMAP_OFFSET;
	plan.map[3] = cpu + OWNER_APROC_DATAPORT_OFFSET;
	plan.map[4] = dram_buffer3 - base;
	plan.map[5] = component_buffer3 - base;
	plan.map[6] = cpu + OWNER_APROC_AQ_OFFSET;
	*result = plan;
	return OWNER_MEMORY_OK;
}
