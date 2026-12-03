/* CPU-side DSP image staging. Does not release reset or access hardware. */
#ifndef OWNER_APROC_STAGE_H
#define OWNER_APROC_STAGE_H
#include "aproc_container.h"
#include "aproc_memory.h"

struct owner_aproc_staged {
	struct owner_aproc_payload payload;
	struct owner_aproc_memory_plan memory;
};

enum owner_aproc_stage_result {
	OWNER_STAGE_OK = 0,
	OWNER_STAGE_INVALID = -1,
	OWNER_STAGE_OVERLAP = -2,
	OWNER_STAGE_CONTAINER_ERROR = -3,
	OWNER_STAGE_MEMORY_ERROR = -4,
	OWNER_STAGE_IMAGE_ERROR = -5
};

/*
 * Connect validated container selection, memory planning and image preparation.
 * arena must be the exclusive CPU mapping of the WHOLE supplied window, with
 * arena_capacity >= window->bytes. The caller establishes that correspondence;
 * this helper cannot verify that a pointer maps a particular physical address.
 * The archive must be immutable, from the matching verified firmware set, and
 * outside the reservation. window, result, archive and arena must not overlap.
 *
 * All checks precede copying. Failure leaves arena and result unchanged; success
 * changes only the image bytes at arena + OWNER_APROC_WORK_OFFSET and result.
 * Result includes the physical/virtual image span and native padded cache span.
 * Padding is not zeroed or copied. No cache maintenance, device mapping,
 * processor stop/start, IRQ handling, firmware authentication or mute occurs.
 * Before using this with real DSP memory, establish ownership, physical mute
 * and processor reset; after staging, synchronize caches before startup.
 */
int owner_aproc_stage_image(void *arena, size_t arena_capacity,
	const struct owner_aproc_window *window, const void *archive, size_t archive_bytes,
	unsigned int dram_buffer3, unsigned int component_buffer3,
	struct owner_aproc_staged *result);
#endif
