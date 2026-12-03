#include "mix_transport.h"

/* Linux ARM32 and the macOS test host both represent pointers in unsigned long. */
typedef char owner_pointer_fits_ulong[
	sizeof(void *) <= sizeof(unsigned long) ? 1 : -1];

static int valid_range(const void *p, size_t bytes)
{
	return bytes <= ~0ul - (unsigned long)p;
}

static int overlap(const void *a, size_t na, const void *b, size_t nb)
{
	unsigned long aa = (unsigned long)a, bb = (unsigned long)b;
	return na && nb && aa < bb + nb && bb < aa + na;
}

int owner_pcm_stage(void *destination, size_t destination_bytes,
		    const void *source, size_t source_bytes,
		    struct owner_pcm_cursor cursor,
		    struct owner_pcm_plan *result)
{
	struct owner_pcm_plan plan = { .segment_count = 0 };
	unsigned char *out = destination;
	const unsigned char *in = source;
	unsigned int remaining, consumed = 0, k;

	if (!out || !in || !result || cursor.bank >= OWNER_PCM_BANKS ||
	    cursor.frame >= OWNER_PCM_BANK_FRAMES || (source_bytes & 3) ||
	    source_bytes > OWNER_PCM_BANK_BYTES ||
	    !valid_range(out, OWNER_PCM_BUFFER_BYTES) ||
	    !valid_range(in, source_bytes) || !valid_range(result, sizeof(*result)))
		return OWNER_PCM_INVALID;
	if (destination_bytes < OWNER_PCM_BUFFER_BYTES)
		return OWNER_PCM_TOO_SMALL;
	if (overlap(out, OWNER_PCM_BUFFER_BYTES, in, source_bytes) ||
	    overlap(out, OWNER_PCM_BUFFER_BYTES, result, sizeof(*result)) ||
	    overlap(in, source_bytes, result, sizeof(*result)))
		return OWNER_PCM_OVERLAP;

	remaining = (unsigned int)source_bytes / 4;
	plan.next = cursor;
	while (remaining) {
		struct owner_pcm_segment *segment = &plan.segments[plan.segment_count++];
		unsigned int frames = OWNER_PCM_BANK_FRAMES - plan.next.frame;
		if (frames > remaining)
			frames = remaining;
		segment->source_offset = consumed * 4;
		segment->left_offset = plan.next.bank * OWNER_PCM_BANK_BYTES +
			plan.next.frame * 4;
		segment->right_offset = segment->left_offset + OWNER_PCM_PLANE_BYTES;
		segment->bytes = frames * 4;
		segment->bank = plan.next.bank;
		plan.next.frame += frames;
		if (plan.next.frame == OWNER_PCM_BANK_FRAMES) {
			segment->completes_bank = 1;
			plan.next.frame = 0;
			if (++plan.next.bank == OWNER_PCM_BANKS)
				plan.next.bank = 0;
		}
		remaining -= frames;
		consumed += frames;
	}
	for (k = 0; k < plan.segment_count; ++k) {
		const struct owner_pcm_segment *segment = &plan.segments[k];
		unsigned int j;
		for (j = 0; j < segment->bytes; j += 4) {
			const unsigned char *sample = in + segment->source_offset + j;
			unsigned char *left = out + segment->left_offset + j;
			unsigned char *right = out + segment->right_offset + j;
			left[0] = left[1] = right[0] = right[1] = 0;
			left[2] = sample[0];
			left[3] = sample[1];
			right[2] = sample[2];
			right[3] = sample[3];
		}
	}
	*result = plan;
	return OWNER_PCM_OK;
}
