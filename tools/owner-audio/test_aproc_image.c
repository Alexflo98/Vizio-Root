#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_image.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Inverse, destination-to-input map from the archived factory code. The ARM
 * comparison additionally executes the factory loader as an independent oracle.
 */
static const unsigned char input_word[2][16] = {
	{ 0, 14, 1, 3, 5, 2, 11, 15, 6, 7, 12, 8, 4, 9, 10, 13 },
	{ 0, 15, 7, 6, 3, 13, 11, 8, 1, 4, 5, 9, 2, 10, 12, 14 }
};
static unsigned char src[64*129+128], saved[sizeof(src)];
static unsigned char dst[sizeof(src)], expected[sizeof(src)];
static unsigned int random_state = 0x28a9b731;
static unsigned char next_byte(void)
{
	random_state ^= random_state << 13;
	random_state ^= random_state >> 17;
	random_state ^= random_state << 5;
	return (unsigned char)random_state;
}

int main(void)
{
	unsigned int cases = 0, parity_counts[2] = {0, 0};
	unsigned int length, a, b, i, block, word, byte;
	const unsigned int lengths[] = {64, 128, 192, 1024, 64*129};
	for (length = 0; length < sizeof(lengths)/sizeof(lengths[0]); ++length)
	for (a = 0; a < 4; ++a) for (b = 0; b < 4; ++b) {
		unsigned int n = lengths[length], start = 32+b;
		for (i = 0; i < sizeof(src); ++i) src[i] = next_byte();
		memcpy(saved, src, sizeof(src));
		memset(dst, 0xa5, sizeof(dst));
		memset(expected, 0xa5, sizeof(expected));
		for (block = 0; block < n; block += 64) {
			/* XORing the first four bytes preserves the word's bit parity. */
			unsigned int p = 0, bits = 0x78 ^ 0x45 ^ 0x08 ^ 0xa2;
			for (i = 0; i < 4; ++i) bits ^= src[32+a+block+i];
			while (bits) { p ^= bits & 1; bits >>= 1; }
			++parity_counts[p];
			for (word = 0; word < 16; ++word) for (byte = 0; byte < 4; ++byte)
				expected[start+block+word*4+byte] = src[32+a+block+input_word[p][word]*4+byte];
		}
		assert(owner_aproc_prepare_image(dst+start, n+16, src+32+a, n) == 0);
		assert(!memcmp(dst, expected, sizeof(dst)));
		assert(!memcmp(src, saved, sizeof(src)));
		++cases;
	}
	/* Every incomplete block is rejected, with no prefix partially copied. */
	for (i = 0; i < 128; ++i) if (i != 64) {
		assert(owner_aproc_prepare_image(dst, sizeof(dst), src, i) == OWNER_IMAGE_INVALID);
		assert(!memcmp(dst, expected, sizeof(dst))); ++cases;
	}
	for (i = 0; i < 64; ++i) {
		assert(owner_aproc_prepare_image(dst, i, src, 64) == OWNER_IMAGE_TOO_SMALL);
		assert(!memcmp(dst, expected, sizeof(dst))); ++cases;
	}
	for (i = 0; i < 64; ++i) {
		assert(owner_aproc_prepare_image(src+i, 64, src, 64) == OWNER_IMAGE_OVERLAP);
		assert(owner_aproc_prepare_image(src, 64, src+i, 64) == OWNER_IMAGE_OVERLAP);
		assert(!memcmp(src, saved, sizeof(src))); cases += 2;
	}
	assert(owner_aproc_prepare_image(NULL, 64, src, 64) == OWNER_IMAGE_INVALID);
	assert(owner_aproc_prepare_image(dst, 64, NULL, 64) == OWNER_IMAGE_INVALID);
	assert(owner_aproc_prepare_image((void *)(uintptr_t)(UINTPTR_MAX-31), 64, src, 64) == OWNER_IMAGE_INVALID);
	assert(owner_aproc_prepare_image(dst, 64, (void *)(uintptr_t)(UINTPTR_MAX-31), 64) == OWNER_IMAGE_INVALID);
	assert(!memcmp(src, saved, sizeof(src)) && !memcmp(dst, expected, sizeof(dst)));
	cases += 4;
	/* Adjacent ranges are legal; source data is still preserved. */
	assert(owner_aproc_prepare_image(src+64, 64, src, 64) == 0);
	assert(!memcmp(src, saved, 64)); ++cases;
	assert(parity_counts[0] && parity_counts[1]);
	printf("PASS: %u image cases, %u even and %u odd blocks; guards, overlap, lengths, unaligned buffers\n",
	       cases, parity_counts[0], parity_counts[1]);
	return 0;
}
