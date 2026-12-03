/* MG186 audio-processor image preparation; ordinary CPU memory only. */
#ifndef OWNER_APROC_IMAGE_H
#define OWNER_APROC_IMAGE_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#endif

enum owner_aproc_image_result {
	OWNER_IMAGE_OK = 0,
	OWNER_IMAGE_INVALID = -1,
	OWNER_IMAGE_TOO_SMALL = -2,
	OWNER_IMAGE_OVERLAP = -3
};

/*
 * Reproduce the normal u4AudAprocLoadCode block/word permutation for the
 * archived MG186 firmware. bytes must be nonzero and a multiple of 64.
 * Source and destination may be unaligned but must be separate, valid CPU
 * memory ranges. All validation precedes writing; errors leave both unchanged.
 * Only bytes bytes of destination are written, regardless of its capacity.
 *
 * This is NOT image authentication, firmware discovery or DSP startup. The
 * caller must supply the exact matching firmware payload, know its length,
 * own the destination reservation and keep the processor stopped and physical
 * output muted. It must perform cache synchronization before releasing reset.
 * No firmware payload, MMIO, cache operations, allocation or raw override path
 * is provided here. Never treat this return value as processor readiness.
 */
int owner_aproc_prepare_image(void *destination, size_t capacity,
			      const void *source, size_t bytes);
#endif
