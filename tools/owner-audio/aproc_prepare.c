#include "aproc_prepare.h"
#include "aproc_image.h"

#define DRAM3 0xb22800u
#define COMPONENT3 0xb42800u
#define INFO (DRAM3 + 0x136a0u)
#define PTS (COMPONENT3 + 0x1427c0u)
#define SHARED (OWNER_APROC_WORK_OFFSET + OWNER_APROC_REGMAP_OFFSET)

typedef char owner_prepare_pointer_fits_ulong[sizeof(void *) <= sizeof(unsigned long) ? 1 : -1];

static int span_at(const struct owner_aproc_window *w, unsigned int offset,
	unsigned int bytes, struct owner_aproc_span *span)
{
	if (offset > w->bytes || bytes > w->bytes-offset)
		return OWNER_PREPARE_RANGE;
	return owner_aproc_resolve(w, w->physical+offset, bytes, span);
}

int owner_aproc_plan_boot(const struct owner_aproc_window *w,
	unsigned int image_bytes, unsigned int chip_version,
	struct owner_aproc_boot_plan *result)
{
	static const unsigned int fifo_offsets[4] = {0xe6dc00u, 0xefdc00u, 0xf45c00u, 0xf8dc00u};
	static const unsigned int word_ids[OWNER_APROC_BOOT_WORDS] = {1, 0x113, 0x114, 0x115, 0x116, 0x117, 0x11e, 0x8c};
	struct owner_aproc_boot_plan plan;
	struct owner_aproc_span checked;
	unsigned int i;
	if (!result || owner_aproc_resolve(w, w ? w->physical : 0, 4, &checked))
		return OWNER_PREPARE_INVALID;
	if (w->bytes < OWNER_APROC_PRIMARY_RESERVATION_BYTES ||
	    (w->physical >> 24) > 0x7fu)
		return OWNER_PREPARE_RANGE;
	if (owner_aproc_plan_memory(w, image_bytes, w->physical+DRAM3,
		w->physical+COMPONENT3, &plan.memory) ||
	    span_at(w, SHARED, OWNER_APROC_SHARED_WORDS*4, &plan.shared) ||
	    owner_aproc_cache_span(w, w->physical+SHARED,
		OWNER_APROC_SHARED_WORDS*4+OWNER_APROC_CACHE_LINE, &plan.shared_sync) ||
	    span_at(w, INFO, 4, &plan.info) || span_at(w, PTS, 0x10000, &plan.pts))
		return OWNER_PREPARE_RANGE;
	plan.dram_bank = w->physical >> 24;
	if (span_at(w, 0, OWNER_APROC_PRIMARY_POOL_BYTES, &plan.pool))
		return OWNER_PREPARE_RANGE;
	for (i = 0; i < 4; ++i)
		if (span_at(w, 0x1007c00u+i*0x10000u, 0x10000u, &plan.software_mix[i]))
			return OWNER_PREPARE_RANGE;
	for (i = 0; i < 3; ++i) {
		if (span_at(w, fifo_offsets[i], fifo_offsets[i+1]-fifo_offsets[i], &plan.fifo[i]) ||
		    (plan.fifo[i].physical >> 24) != plan.dram_bank ||
		    ((plan.fifo[i].physical+plan.fifo[i].bytes-1) >> 24) != plan.dram_bank)
			return OWNER_PREPARE_RANGE;
	}
	for (i = 0; i < OWNER_APROC_BOOT_WORDS; ++i) plan.words[i].word = word_ids[i];
	plan.words[0].value = plan.memory.image.physical;
	plan.words[1].value = INFO-OWNER_APROC_WORK_OFFSET;
	plan.words[2].value = PTS-OWNER_APROC_WORK_OFFSET;
	plan.words[3].value = plan.pts.bytes;
	for (i = 0; i < 3; ++i) plan.words[4+i].value = plan.fifo[i].physical & 0xffffffu;
	plan.words[7].value = chip_version == 0x58900001u ? 0u : 1u;
	*result = plan;
	return OWNER_PREPARE_OK;
}

static int range_ok(const void *p, size_t bytes)
{
	return p && bytes <= ~0ul-(unsigned long)p;
}
static int overlaps(const void *a, size_t na, const void *b, size_t nb)
{
	unsigned long aa = (unsigned long)a, bb = (unsigned long)b;
	return na && nb && aa < bb+nb && bb < aa+na;
}

int owner_aproc_prepare(void *arena, size_t capacity,
	const struct owner_aproc_window *window, const void *archive, size_t archive_bytes,
	unsigned int chip_version, struct owner_aproc_prepared *result)
{
	struct owner_aproc_prepared prepared;
	struct owner_aproc_window w;
	unsigned char *shared;
	unsigned int i, j;
	if (!range_ok(window, sizeof(*window)) || !range_ok(result, sizeof(*result)) ||
	    !range_ok(archive, archive_bytes)) return OWNER_PREPARE_INVALID;
	w = *window;
	if (capacity < w.bytes || !range_ok(arena, w.bytes)) return OWNER_PREPARE_INVALID;
	if (overlaps(arena, w.bytes, archive, archive_bytes) ||
	    overlaps(arena, w.bytes, result, sizeof(*result)) ||
	    overlaps(arena, w.bytes, window, sizeof(*window)) ||
	    overlaps(archive, archive_bytes, result, sizeof(*result)) ||
	    overlaps(archive, archive_bytes, window, sizeof(*window)) ||
	    overlaps(window, sizeof(*window), result, sizeof(*result))) return OWNER_PREPARE_OVERLAP;
	if (owner_aproc_find_payload(archive, archive_bytes, &prepared.payload)) return OWNER_PREPARE_CONTAINER;
	if (owner_aproc_plan_boot(&w, prepared.payload.bytes, chip_version, &prepared.boot)) return OWNER_PREPARE_RANGE;
	if (owner_aproc_prepare_image((unsigned char *)arena+OWNER_APROC_WORK_OFFSET,
		w.bytes-OWNER_APROC_WORK_OFFSET, (const unsigned char *)archive+prepared.payload.offset,
		prepared.payload.bytes)) return OWNER_PREPARE_IMAGE;
	shared = (unsigned char *)arena+SHARED;
	for (i = 0; i < OWNER_APROC_SHARED_WORDS*4; ++i) shared[i] = 0;
	for (i = 0; i < OWNER_APROC_BOOT_WORDS; ++i)
		for (j = 0; j < 4; ++j)
			shared[prepared.boot.words[i].word*4+j] = (unsigned char)(prepared.boot.words[i].value >> (j*8));
	*result = prepared;
	return OWNER_PREPARE_OK;
}
