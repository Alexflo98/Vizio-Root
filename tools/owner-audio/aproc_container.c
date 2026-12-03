#include "aproc_container.h"

typedef char owner_container_pointer_fits_ulong[
	sizeof(void *) <= sizeof(unsigned long) ? 1 : -1];
typedef char owner_container_u32[sizeof(unsigned int) == 4 ? 1 : -1];

static unsigned int read_le32(const unsigned char *p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
		((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static int equal_name(const unsigned char *p, const char name[32])
{
	unsigned int i;
	for (i = 0; i < 32; ++i)
		if (p[i] != (unsigned char)name[i])
			return 0;
	return 1;
}

int owner_aproc_find_payload(const void *blob, size_t bytes,
			     struct owner_aproc_payload *result)
{
	static const char magic[32] = "adspbin";
	static const char target[32] = "mcd_ms12b_aarm_full.bin";
	const unsigned char *p = blob;
	unsigned long start = (unsigned long)blob, end = (unsigned long)result;
	struct owner_aproc_payload selected = {0, 0};
	unsigned int count, total, offset = 40, i;
	if (!blob || !result || bytes > ~0ul - start ||
	    sizeof(*result) > ~0ul - end ||
	    (start < end + sizeof(*result) && end < start + bytes))
		return OWNER_CONTAINER_INVALID;
	if (bytes < 40 || !equal_name(p, magic))
		return OWNER_CONTAINER_MALFORMED;
	count = read_le32(p+32);
	total = read_le32(p+36);
	if (total < 40 || total > bytes || count > (total-40)/40)
		return OWNER_CONTAINER_MALFORMED;
	for (i = 0; i < count; ++i) {
		unsigned int span, size;
		if (total-offset < 40)
			return OWNER_CONTAINER_MALFORMED;
		span = read_le32(p+offset+32);
		size = read_le32(p+offset+36);
		if (span < 40 || span > total-offset || size > span-40)
			return OWNER_CONTAINER_MALFORMED;
		if (equal_name(p+offset, target)) {
			if (selected.bytes)
				return OWNER_CONTAINER_DUPLICATE;
			if (!size || (size & 63))
				return OWNER_CONTAINER_MALFORMED;
			selected.offset = offset+40;
			selected.bytes = size;
		}
		offset += span;
	}
	if (offset != total)
		return OWNER_CONTAINER_MALFORMED;
	if (!selected.bytes)
		return OWNER_CONTAINER_NOT_FOUND;
	*result = selected;
	return OWNER_CONTAINER_OK;
}
