/* Offline tests; never open a device or access a physical address. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mix_transport.h"

static unsigned char actual[OWNER_PCM_BUFFER_BYTES + 128];
static unsigned char expected[sizeof(actual)];
static unsigned char samples[OWNER_PCM_BANK_BYTES + 8];
static unsigned char seen[65536];
static struct owner_pcm_plan plan;
static unsigned int sequence, cases;

static void sample32(unsigned char *dst, const unsigned char *src)
{
	/* Independent arithmetic reference: signed S16 multiplied by 65536. */
	int32_t sample = (int32_t)src[0] + (int32_t)src[1] * 256;
	uint32_t value;
	unsigned int j;
	if (sample >= 32768)
		sample -= 65536;
	value = (uint32_t)(sample * 65536);
	for (j = 0; j < 4; ++j)
		dst[j] = (unsigned char)(value >> (8 * j));
}

static void valid(unsigned int bank, unsigned int frame, unsigned int count)
{
	struct owner_pcm_cursor cursor = {bank, frame};
	unsigned int i, total = 0;
	memset(actual, 0xa5, sizeof(actual));
	memset(expected, 0xa5, sizeof(expected));
	for (i = 0; i < count; ++i) {
		unsigned int value = sequence++ & 65535;
		unsigned int right = value ^ 65535;
		unsigned int offset = ((bank * 768 + frame + i) % (3 * 768)) * 4;
		seen[value] = 1;
		samples[i*4] = (unsigned char)value;
		samples[i*4+1] = (unsigned char)(value >> 8);
		samples[i*4+2] = (unsigned char)right;
		samples[i*4+3] = (unsigned char)(right >> 8);
		sample32(expected+64+offset, samples+i*4);
		sample32(expected+64+9216+offset, samples+i*4+2);
	}
	assert(owner_pcm_stage(actual+64, OWNER_PCM_BUFFER_BYTES, samples,
		count*4, cursor, &plan) == OWNER_PCM_OK);
	assert(!memcmp(actual, expected, sizeof(actual)));
	assert(plan.next.bank == (bank+(frame+count)/768)%3);
	assert(plan.next.frame == (frame+count)%768);
	assert(plan.segment_count == (!count ? 0u : (frame+count>768 ? 2u : 1u)));
	for (i = 0; i < plan.segment_count; ++i) {
		struct owner_pcm_segment *seg = &plan.segments[i];
		assert(seg->source_offset == total);
		assert(seg->left_offset/3072 == seg->bank);
		assert(seg->left_offset+seg->bytes <= (seg->bank+1)*3072);
		assert(seg->right_offset == seg->left_offset+9216);
		assert(seg->completes_bank == (seg->left_offset+seg->bytes == (seg->bank+1)*3072));
		total += seg->bytes;
	}
	assert(total == count*4);
	++cases;
}

static void bad(void *dest, size_t capacity, const void *src, size_t bytes,
		struct owner_pcm_cursor cursor, struct owner_pcm_plan *result, int rc)
{
	struct owner_pcm_plan saved;
	unsigned char saved_samples[sizeof(samples)];
	memset(actual, 0xa5, sizeof(actual));
	memcpy(expected, actual, sizeof(actual));
	memset(&plan, 0xcc, sizeof(plan));
	memcpy(&saved, &plan, sizeof(plan));
	memcpy(saved_samples, samples, sizeof(samples));
	assert(owner_pcm_stage(dest, capacity, src, bytes, cursor, result) == rc);
	assert(!memcmp(actual, expected, sizeof(actual)));
	assert(!memcmp(&plan, &saved, sizeof(plan)));
	assert(!memcmp(samples, saved_samples, sizeof(samples)));
	++cases;
}

int main(void)
{
	unsigned int bank, frame, i;
	struct owner_pcm_cursor cursor = {0, 0}, badbank = {3, 0}, badframe = {0, 768};
	for (bank = 0; bank < 3; ++bank)
		for (frame = 0; frame < 768; ++frame) {
			unsigned int counts[] = {0, 1, 2, 767, 768, 768-frame};
			for (i = 0; i < sizeof(counts)/sizeof(counts[0]); ++i)
				valid(bank, frame, counts[i]);
		}
	for (i = 0; i < sizeof(seen); ++i)
		assert(seen[i]);
	bad(NULL, 18432, samples, 4, cursor, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, NULL, 4, cursor, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, samples, 4, cursor, NULL, OWNER_PCM_INVALID);
	bad(actual+64, 18431, samples, 4, cursor, &plan, OWNER_PCM_TOO_SMALL);
	bad(actual+64, 18432, samples, 3, cursor, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, samples, 3076, cursor, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, samples, 4, badbank, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, samples, 4, badframe, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, actual+65, 4, cursor, &plan, OWNER_PCM_OVERLAP);
	bad(actual+64, 18432, samples, 4, cursor, (void *)(actual+68), OWNER_PCM_OVERLAP);
	bad(actual+64, 18432, &plan, 4, cursor, &plan, OWNER_PCM_OVERLAP);
	bad((void *)(ULONG_MAX-8), 18432, samples, 4, cursor, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, (void *)(ULONG_MAX-2), 4, cursor, &plan, OWNER_PCM_INVALID);
	bad(actual+64, 18432, samples, 4, cursor, (void *)(ULONG_MAX-8), OWNER_PCM_INVALID);
	/* Unaligned PCM input and arena are supported by the byte-based packing. */
	memset(samples, 0xff, sizeof(samples));
	assert(owner_pcm_stage(actual+65, 18432, samples+1, 4, cursor, &plan) == 0);
	assert(!memcmp(actual+65, "\0\0\xff\xff", 4));
	assert(!memcmp(actual+65+9216, "\0\0\xff\xff", 4));
	printf("PASS: %u staging cases, all 65536 S16 patterns, guards, rejected requests unchanged, unaligned buffers\n", cases+1);
	return 0;
}
