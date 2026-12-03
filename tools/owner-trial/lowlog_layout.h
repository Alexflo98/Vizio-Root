/* SPDX-License-Identifier: GPL-2.0 */
/* Arithmetic gates only. Captured spans are not an ownership certificate. */
#ifndef OWNER_LOWLOG_LAYOUT_H
#define OWNER_LOWLOG_LAYOUT_H

#define OWNER_LOWLOG_PROFILE "mg186-mute-lowlog-v1"
#define OWNER_LOWLOG_FIRST 0x10000000u
#define OWNER_LOWLOG_END 0x1f000000u
#define OWNER_LOWLOG_SIZE 65536u
#define OWNER_LOWLOG_STAGE_SIZE 0x00400000u
#define OWNER_LOWLOG_STAGE_ORDER 10u
#define OWNER_LOWLOG_MAX_WORDS 32u

static inline int owner_lowlog_overlap(unsigned int a, unsigned int n,
	unsigned int b, unsigned int m)
{
	/* Call only after each exclusive end has been checked for overflow. */
	return a < b + m && b < a + n;
}

static inline int owner_lowlog_inputs(unsigned int log,
	unsigned int footprint, const unsigned int *spans, unsigned int words)
{
	unsigned int i, previous_end = 0;
	if ((log & (OWNER_LOWLOG_SIZE - 1)) || log < OWNER_LOWLOG_FIRST ||
	    log > OWNER_LOWLOG_END - OWNER_LOWLOG_SIZE ||
	    !footprint || footprint > OWNER_LOWLOG_STAGE_SIZE ||
	    !spans || !words || (words & 1) || words > OWNER_LOWLOG_MAX_WORDS)
		return -1;
	for (i = 0; i < words; i += 2) {
		unsigned int start = spans[i], length = spans[i+1];
		if (!length || ((start | length) & 4095u) || length > ~0u - start ||
		    (i && start <= previous_end) ||
		    owner_lowlog_overlap(log, OWNER_LOWLOG_SIZE, start, length))
			return -1;
		previous_end = start + length;
	}
	return 0;
}

static inline int owner_lowlog_image(unsigned int bytes, unsigned int footprint)
{
	unsigned int shim;
	if (!bytes || bytes > OWNER_LOWLOG_STAGE_SIZE - 4096u ||
	    footprint < bytes || footprint > OWNER_LOWLOG_STAGE_SIZE)
		return -1;
	shim = (bytes + 4095u) & ~4095u;
	return shim <= OWNER_LOWLOG_STAGE_SIZE - 128u ? 0 : -1;
}

static inline int owner_lowlog_stage(unsigned int start, unsigned int order,
	unsigned int lowmem_end, unsigned int log, unsigned int footprint,
	const unsigned int *spans, unsigned int words)
{
	unsigned int i;
	if (owner_lowlog_inputs(log, footprint, spans, words) ||
	    order != OWNER_LOWLOG_STAGE_ORDER ||
	    (start & (OWNER_LOWLOG_STAGE_SIZE - 1)) || start < OWNER_LOWLOG_FIRST ||
	    start > OWNER_LOWLOG_END - OWNER_LOWLOG_STAGE_SIZE ||
	    lowmem_end < OWNER_LOWLOG_STAGE_SIZE ||
	    start > lowmem_end - OWNER_LOWLOG_STAGE_SIZE ||
	    owner_lowlog_overlap(start, OWNER_LOWLOG_STAGE_SIZE, log, OWNER_LOWLOG_SIZE))
		return -1;
	for (i = 0; i < words; i += 2)
		if (owner_lowlog_overlap(start, OWNER_LOWLOG_STAGE_SIZE, spans[i], spans[i+1]))
			return -1;
	return 0;
}
#endif
