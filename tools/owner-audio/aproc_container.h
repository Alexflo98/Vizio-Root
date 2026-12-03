/* Read-only selection of the AARM image in an owner-supplied ADSP container. */
#ifndef OWNER_APROC_CONTAINER_H
#define OWNER_APROC_CONTAINER_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#endif

struct owner_aproc_payload {
	unsigned int offset;
	unsigned int bytes;
};

enum owner_aproc_container_result {
	OWNER_CONTAINER_OK = 0,
	OWNER_CONTAINER_INVALID = -1,
	OWNER_CONTAINER_MALFORMED = -2,
	OWNER_CONTAINER_NOT_FOUND = -3,
	OWNER_CONTAINER_DUPLICATE = -4
};

/*
 * Validate the entire declared adspbin container, then select its single
 * mcd_ms12b_aarm_full.bin record. Reject truncated/overflowing records,
 * duplicate targets, incomplete image blocks and unaccounted declared bytes.
 * Partition padding beyond the header's declared total is permitted.
 *
 * blob is immutable CPU memory. result must be a separate valid writable
 * range. It remains unchanged on every error. A successful structural check
 * is NOT authentication or board compatibility: verify provenance and the
 * exact matching archive digest separately before using the selected bytes.
 */
int owner_aproc_find_payload(const void *blob, size_t bytes,
			     struct owner_aproc_payload *result);
#endif
