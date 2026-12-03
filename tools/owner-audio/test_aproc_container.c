#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_container.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char blob[512], saved[512];
static unsigned int cases;
static struct owner_aproc_payload out;

static void put(unsigned int at, unsigned int value)
{
	unsigned int i;
	for (i = 0; i < 4; ++i) blob[at+i] = (unsigned char)(value >> (i*8));
}

static void fixture(void)
{
	memset(blob, 0, sizeof(blob));
	memcpy(blob, "adspbin", 7); put(32, 3); put(36, 308);
	memcpy(blob+40, "other.bin", 9); put(72, 44); put(76, 4);
	memcpy(blob+84, "mcd_ms12b_aarm_full.bin", sizeof("mcd_ms12b_aarm_full.bin")); put(116, 168); put(120, 128);
	memcpy(blob+252, "tail.bin", 8); put(284, 56); put(288, 12);
	out.offset = 0x12345678; out.bytes = 0xaabbccdd;
}

static void rejected(size_t length, int expected)
{
	struct owner_aproc_payload before = out;
	memcpy(saved, blob, sizeof(blob));
	assert(owner_aproc_find_payload(blob, length, &out) == expected);
	assert(!memcmp(&before, &out, sizeof(out)));
	assert(!memcmp(blob, saved, sizeof(blob)));
	++cases;
}

int main(int argc, char **argv)
{
	unsigned int i, j, values[] = {0, 1, 39, 40, 41, 307, 308, 309, 511, 512, 0x7fffffff, 0xffffffff};
	fixture(); memcpy(saved, blob, sizeof(blob));
	assert(owner_aproc_find_payload(blob, 308, &out) == 0 && out.offset == 124 && out.bytes == 128); ++cases;
	assert(owner_aproc_find_payload(blob, sizeof(blob), &out) == 0 && out.offset == 124 && out.bytes == 128); ++cases;
	assert(!memcmp(blob, saved, sizeof(blob)));
	for (i = 0; i < 308; ++i) { fixture(); rejected(i, OWNER_CONTAINER_MALFORMED); }
	for (i = 0; i < 32; ++i) { fixture(); blob[i] ^= 0xff; rejected(308, OWNER_CONTAINER_MALFORMED); }
	for (i = 0; i < sizeof(values)/sizeof(values[0]); ++i) {
		fixture(); put(32, values[i]); rejected(308, OWNER_CONTAINER_MALFORMED);
		if (values[i] != 308) { fixture(); put(36, values[i]); rejected(308, OWNER_CONTAINER_MALFORMED); }
	}
	/* Invalid spans in each record, including a malformed tail AFTER selection. */
	for (j = 0; j < 3; ++j) for (i = 0; i < 4; ++i) {
		unsigned int fields[] = {72, 116, 284}, spans[] = {0, 39, 512, 0xffffffff};
		fixture(); put(fields[j], spans[i]); rejected(308, OWNER_CONTAINER_MALFORMED);
		fixture(); put(fields[j]+4, 0xffffffff); rejected(308, OWNER_CONTAINER_MALFORMED);
	}
	for (i = 0; i <= 128; ++i) if (i != 64 && i != 128) {
		fixture(); put(120, i); rejected(308, OWNER_CONTAINER_MALFORMED);
	}
	fixture(); blob[84] = 'x'; rejected(308, OWNER_CONTAINER_NOT_FOUND);
	fixture(); put(32, 0); put(36, 40); rejected(40, OWNER_CONTAINER_NOT_FOUND);
	fixture(); memcpy(blob+252, blob+84, 32); put(284, 104); put(288, 64); put(36, 356);
	rejected(356, OWNER_CONTAINER_DUPLICATE);
	fixture(); assert(owner_aproc_find_payload(blob, 308, (void *)(blob+84)) == OWNER_CONTAINER_INVALID); ++cases;
	fixture(); assert(owner_aproc_find_payload(NULL, 308, &out) == OWNER_CONTAINER_INVALID); ++cases;
	assert(owner_aproc_find_payload(blob, 308, NULL) == OWNER_CONTAINER_INVALID); ++cases;
	assert(owner_aproc_find_payload((void *)(uintptr_t)(UINTPTR_MAX-31), 64, &out) == OWNER_CONTAINER_INVALID); ++cases;
	assert(owner_aproc_find_payload(blob, 308, (void *)(uintptr_t)(UINTPTR_MAX-3)) == OWNER_CONTAINER_INVALID); ++cases;
	printf("PASS: %u container cases; full-chain bounds, truncation, duplicate targets, padding, immutable failures\n", cases);
	if (argc == 2) {
		FILE *f = fopen(argv[1], "rb"); long length; unsigned char *data;
		assert(f && !fseek(f, 0, SEEK_END)); length = ftell(f); assert(length > 0 && length < 16*1024*1024);
		assert(!fseek(f, 0, SEEK_SET)); data = malloc((size_t)length); assert(data);
		assert(fread(data, 1, (size_t)length, f) == (size_t)length); assert(!fclose(f));
		assert(owner_aproc_find_payload(data, (size_t)length, &out) == 0);
		assert(out.offset == 0x162eb4 && out.bytes == 578048);
		printf("PASS: archived payload offset=0x%x bytes=%u\n", out.offset, out.bytes); free(data);
	}
	return 0;
}
