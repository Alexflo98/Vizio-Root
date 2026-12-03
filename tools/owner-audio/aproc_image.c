#include "aproc_image.h"

typedef char owner_image_pointer_fits_ulong[
	sizeof(void *) <= sizeof(unsigned long) ? 1 : -1];
typedef char owner_image_u32[sizeof(unsigned int) == 4 ? 1 : -1];

/* Destination word index for each input word, selected by header parity. */
static const unsigned char word_order[2][16] = {
	{ 0, 2, 5, 3, 12, 4, 8, 9, 11, 13, 14, 6, 10, 15, 1, 7 },
	{ 0, 8, 12, 4, 9, 10, 3, 2, 7, 11, 13, 6, 14, 5, 15, 1 }
};

int owner_aproc_prepare_image(void *destination, size_t capacity,
			      const void *source, size_t bytes)
{
	unsigned char *out = destination;
	const unsigned char *in = source;
	unsigned long dst = (unsigned long)out, src = (unsigned long)in;
	size_t block;
	if (!out || !in || !bytes || (bytes & 63) ||
	    bytes > ~0ul - dst || bytes > ~0ul - src)
		return OWNER_IMAGE_INVALID;
	if (capacity < bytes)
		return OWNER_IMAGE_TOO_SMALL;
	if (dst < src + bytes && src < dst + bytes)
		return OWNER_IMAGE_OVERLAP;
	for (block = 0; block < bytes; block += 64) {
		unsigned int header = ((unsigned int)in[block] << 24) |
			((unsigned int)in[block+1] << 16) |
			((unsigned int)in[block+2] << 8) | in[block+3];
		unsigned int parity = 0, i, j;
		header ^= 0x784508a2u;
		for (i = 0; i < 32; ++i) {
			parity ^= header & 1u;
			header >>= 1;
		}
		for (i = 0; i < 16; ++i)
			for (j = 0; j < 4; ++j)
				out[block + word_order[parity][i]*4 + j] =
					in[block + i*4 + j];
	}
	return OWNER_IMAGE_OK;
}
