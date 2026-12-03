#include "aproc_stage.h"
#include "aproc_image.h"

typedef char owner_stage_pointer_fits_ulong[
	sizeof(void *) <= sizeof(unsigned long) ? 1 : -1];

static int range_ok(const void *p, size_t bytes)
{
	return p && bytes <= ~0ul - (unsigned long)p;
}

static int overlaps(const void *a, size_t na, const void *b, size_t nb)
{
	unsigned long aa = (unsigned long)a, bb = (unsigned long)b;
	return na && nb && aa < bb+nb && bb < aa+na;
}

int owner_aproc_stage_image(void *arena, size_t arena_capacity,
	const struct owner_aproc_window *window, const void *archive, size_t archive_bytes,
	unsigned int dram_buffer3, unsigned int component_buffer3,
	struct owner_aproc_staged *result)
{
	struct owner_aproc_staged staged;
	struct owner_aproc_window w;
	if (!range_ok(window, sizeof(*window)) || !range_ok(result, sizeof(*result)) ||
	    !range_ok(archive, archive_bytes))
		return OWNER_STAGE_INVALID;
	w = *window;
	if (arena_capacity < w.bytes || !range_ok(arena, w.bytes))
		return OWNER_STAGE_INVALID;
	if (overlaps(arena, w.bytes, archive, archive_bytes) ||
	    overlaps(arena, w.bytes, result, sizeof(*result)) ||
	    overlaps(arena, w.bytes, window, sizeof(*window)) ||
	    overlaps(archive, archive_bytes, result, sizeof(*result)) ||
	    overlaps(archive, archive_bytes, window, sizeof(*window)) ||
	    overlaps(window, sizeof(*window), result, sizeof(*result)))
		return OWNER_STAGE_OVERLAP;
	if (owner_aproc_find_payload(archive, archive_bytes, &staged.payload))
		return OWNER_STAGE_CONTAINER_ERROR;
	if (owner_aproc_plan_memory(&w, staged.payload.bytes, dram_buffer3,
				    component_buffer3, &staged.memory))
		return OWNER_STAGE_MEMORY_ERROR;
	if (owner_aproc_prepare_image((unsigned char *)arena+OWNER_APROC_WORK_OFFSET,
		w.bytes-OWNER_APROC_WORK_OFFSET,
		(const unsigned char *)archive+staged.payload.offset, staged.payload.bytes))
		return OWNER_STAGE_IMAGE_ERROR;
	*result = staged;
	return OWNER_STAGE_OK;
}
