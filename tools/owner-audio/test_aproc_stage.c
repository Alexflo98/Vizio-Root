#ifdef NDEBUG
#undef NDEBUG
#endif
#include "aproc_stage.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POOL_BYTES 0x1000000u
static unsigned char arena[POOL_BYTES+128];
static unsigned char archive[144];
static struct owner_aproc_window window = {0x65000000, 0xe3000000, POOL_BYTES};
static struct owner_aproc_staged result, saved;
static unsigned int cases;

static void put(unsigned int at, unsigned int value)
{
	unsigned int i;
	for (i = 0; i < 4; ++i) archive[at+i] = (unsigned char)(value >> (i*8));
}

static void unchanged(void)
{
	unsigned int i;
	assert(!memcmp(&result, &saved, sizeof(result)));
	for (i = 0; i < sizeof(arena); ++i) assert(arena[i] == 0xa5);
	++cases;
}

static unsigned char *load(const char *path, size_t *bytes)
{
	FILE *f = fopen(path, "rb"); long length; unsigned char *p;
	assert(f && !fseek(f, 0, SEEK_END)); length = ftell(f);
	assert(length > 0 && length < 16*1024*1024 && !fseek(f, 0, SEEK_SET));
	p = malloc((size_t)length); assert(p);
	assert(fread(p, 1, (size_t)length, f) == (size_t)length && !fclose(f));
	*bytes = (size_t)length; return p;
}

int main(int argc, char **argv)
{
	unsigned int i;
	struct owner_aproc_window bad;
	memcpy(archive, "adspbin", 7); put(32, 1); put(36, 144);
	memcpy(archive+40, "mcd_ms12b_aarm_full.bin", sizeof("mcd_ms12b_aarm_full.bin"));
	put(72, 104); put(76, 64);
	/* Every word is identical: permutation must preserve all bytes. */
	for (i = 80; i < sizeof(archive); ++i) archive[i] = (unsigned char)(i%4+1);
	memset(arena, 0xa5, sizeof(arena));
	memset(&result, 0x5a, sizeof(result)); saved = result;
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, archive, 143,
		0x65b22800, 0x65b42800, &result) == OWNER_STAGE_CONTAINER_ERROR); unchanged();
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES-1, &window, archive, 144,
		0x65b22800, 0x65b42800, &result) == OWNER_STAGE_INVALID); unchanged();
	bad = window; bad.virtual_base = 0xff000000;
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &bad, archive, 144,
		0x65b22800, 0x65b42800, &result) == OWNER_STAGE_MEMORY_ERROR); unchanged();
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, archive, 144,
		0x64000000, 0x65b42800, &result) == OWNER_STAGE_MEMORY_ERROR); unchanged();
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, arena+128, 144,
		0x65b22800, 0x65b42800, &result) == OWNER_STAGE_OVERLAP); unchanged();
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, archive, 144,
		0x65b22800, 0x65b42800, (void *)(arena+128)) == OWNER_STAGE_OVERLAP); unchanged();
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, archive, 144,
		0x65b22800, 0x65b42800, (void *)(archive+80)) == OWNER_STAGE_OVERLAP); unchanged();
	assert(owner_aproc_stage_image(NULL, POOL_BYTES, &window, archive, 144,
		0x65b22800, 0x65b42800, &result) == OWNER_STAGE_INVALID); unchanged();
	assert(owner_aproc_stage_image((void *)(uintptr_t)(UINTPTR_MAX-31), POOL_BYTES,
		&window, archive, 144, 0x65b22800, 0x65b42800, &result) == OWNER_STAGE_INVALID); unchanged();
	assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, archive, 144,
		0x65b22800, 0x65b42800, &result) == 0);
	assert(result.payload.offset == 80 && result.payload.bytes == 64);
	assert(result.memory.image.physical == 0x65041000 && result.memory.image.virtual_base == 0xe3041000);
	assert(result.memory.image.bytes == 64 && result.memory.image_sync.bytes == 128);
	for (i = 0; i < sizeof(arena); ++i) {
		unsigned char expected = 0xa5;
		if (i >= 64+0x41000 && i < 64+0x41000+64) expected = (unsigned char)(i%4+1);
		assert(arena[i] == expected);
	}
	++cases;
	printf("PASS: %u staging cases; failed preflight leaves whole arena unchanged, exact destination, untouched padding\n", cases);
	if (argc == 3) {
		size_t bytes, expected_bytes;
		unsigned char *real = load(argv[1], &bytes), *expected = load(argv[2], &expected_bytes);
		assert(expected_bytes == 578048);
		memset(arena, 0xa5, sizeof(arena));
		assert(owner_aproc_stage_image(arena+64, POOL_BYTES, &window, real, bytes,
			0x65b22800, 0x65b42800, &result) == 0);
		assert(result.payload.offset == 0x162eb4 && result.payload.bytes == expected_bytes);
		assert(!memcmp(arena+64+0x41000, expected, expected_bytes));
		for (i = 0; i < sizeof(arena); ++i)
			if (i < 64+0x41000 || i >= 64+0x41000+expected_bytes) assert(arena[i] == 0xa5);
		printf("PASS: entire archived payload staged at +0x41000; remainder of 16 MiB arena unchanged\n");
		free(real); free(expected);
	}
	return 0;
}
