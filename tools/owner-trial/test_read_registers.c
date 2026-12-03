/* SPDX-License-Identifier: MIT
 * Actual production source with syscall mocks; no device or real mapping.
 */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <sys/types.h>
#include <sys/mman.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int modeled_open(const char *, int, ...);
static void *modeled_mmap(void *, size_t, int, int, int, off_t);
static int modeled_munmap(void *, size_t);
static int modeled_close(int);
static ssize_t modeled_write(int, const void *, size_t);
#define open modeled_open
#define mmap modeled_mmap
#define munmap modeled_munmap
#define close modeled_close
#define write modeled_write
#define main production_main
#include "read_registers.c"
#undef main
#undef write
#undef close
#undef munmap
#undef mmap
#undef open

struct write_step { ssize_t result; int error; };
struct record { unsigned int maps, unmaps, closes; };
enum failure { NONE, OPEN_FAILURE, MAP_FAILURE, UNMAP_FAILURE, CLOSE_FAILURE };
static struct {
	uint32_t addresses[32];
	unsigned int count, opens, writes, fail_at;
	enum failure failure;
	int error, opened, mapped;
	struct record records[32];
	union { uint32_t words[1024]; unsigned char bytes[4096]; } memory;
	unsigned char output[576];
	char expected[577];
	size_t output_bytes, steps, next_step;
	struct write_step script[8];
} model;
static unsigned int cases;
static uint32_t sample(uint32_t address) { return address ^ UINT32_C(0xa51ce709); }
static int failed(enum failure stage) { return model.failure == stage && model.opens == model.fail_at; }

static void reset(const uint32_t *addresses, unsigned int count)
{
	unsigned int i;
	memset(&model, 0, sizeof(model)); model.count = count; model.error = EIO;
	assert(count <= 32);
	for (i = 0; i < count; ++i) {
		model.addresses[i] = addresses[i];
		assert(snprintf(model.expected + i * 18u, 19, "%08" PRIx32 " %08" PRIx32 "\n", addresses[i], sample(addresses[i])) == 18);
	}
}
static int modeled_open(const char *path, int flags, ...)
{
	uint32_t address;
	assert(!strcmp(path, "/dev/mem") && !model.opened && !model.mapped && !model.writes);
	assert(model.opens < model.count); address = model.addresses[model.opens];
	assert(flags == (O_RDONLY | O_CLOEXEC | (address >= UINT32_C(0xf0000000) ? O_SYNC : 0)));
	++model.opens;
	if (failed(OPEN_FAILURE)) { errno = model.error; return -1; }
	model.opened = 1; return (int)model.opens + 40;
}
static void *modeled_mmap(void *address, size_t bytes, int protection, int flags, int fd, off_t offset)
{
	unsigned int i;
	uint32_t page = model.addresses[model.opens - 1] & ~UINT32_C(4095);
	struct record *record = &model.records[model.opens - 1];
	assert(!address && bytes == 4096 && protection == PROT_READ && flags == MAP_SHARED);
	assert(model.opened && fd == (int)model.opens + 40 && !record->maps && !model.writes);
	assert(sizeof(off_t) == 8 && offset == (off_t)page);
	++record->maps;
	if (failed(MAP_FAILURE)) { errno = model.error; return MAP_FAILED; }
	for (i = 0; i < 1024; ++i) model.memory.words[i] = sample(page + i * 4u);
	model.mapped = 1; return model.memory.bytes;
}
static int modeled_munmap(void *address, size_t bytes)
{
	struct record *record = &model.records[model.opens - 1];
	assert(address == model.memory.bytes && bytes == 4096 && model.mapped && !record->unmaps && !model.writes);
	++record->unmaps;
	if (failed(UNMAP_FAILURE)) { errno = model.error; return -1; }
	model.mapped = 0;
	/* A deferred load after unmapping would observe different values. */
	memset(model.memory.bytes, 0xa5, sizeof(model.memory.bytes)); return 0;
}
static int modeled_close(int fd)
{
	struct record *record = &model.records[model.opens - 1];
	assert(fd == (int)model.opens + 40 && model.opened && record->maps == 1 && !record->closes && !model.writes);
	assert(failed(MAP_FAILURE) || record->unmaps == 1);
	++record->closes; model.opened = 0;
	if (failed(CLOSE_FAILURE)) { errno = model.error; return -1; }
	return 0;
}
static ssize_t modeled_write(int fd, const void *buffer, size_t bytes)
{
	struct write_step step;
	unsigned int i;
	assert(fd == STDOUT_FILENO && !model.opened && !model.mapped && model.failure == NONE);
	assert(model.opens == model.count && bytes == model.count * 18u - model.output_bytes && bytes > 0);
	for (i = 0; i < model.count; ++i)
		assert(model.records[i].maps == 1 && model.records[i].unmaps == 1 && model.records[i].closes == 1);
	assert(++model.writes < 32 && !memcmp(buffer, model.expected + model.output_bytes, bytes));
	step.result = (ssize_t)bytes; step.error = 0;
	if (model.next_step < model.steps) step = model.script[model.next_step++];
	if (step.result < 0) { errno = step.error; return -1; }
	assert((size_t)step.result <= bytes);
	memcpy(model.output + model.output_bytes, buffer, (size_t)step.result);
	model.output_bytes += (size_t)step.result; return step.result;
}
static int run_batch(void)
{
	char text[32][11], *argv[34];
	unsigned int i;
	argv[0] = (char *)"read_registers";
	for (i = 0; i < model.count; ++i) {
		assert(snprintf(text[i], sizeof(text[i]), "0x%08" PRIx32, model.addresses[i]) == 10);
		argv[i + 1] = text[i];
	}
	argv[model.count + 1] = NULL;
	++cases; return production_main((int)model.count + 1, argv);
}
static void complete(void)
{
	unsigned int i;
	assert(model.opens == model.count && model.output_bytes == model.count * 18u && model.writes > 0);
	assert(!model.opened && !model.mapped && !memcmp(model.output, model.expected, model.output_bytes));
	for (i = 0; i < model.count; ++i)
		assert(model.records[i].maps == 1 && model.records[i].unmaps == 1 && model.records[i].closes == 1);
}

int main(void)
{
	static const uint32_t edges[] = { 0, 0xffc, 0x4000, 0x7c00, 0x26fffffc, 0xf0000000, 0xf0068308, 0xf007fffc };
	static const char *const invalid[] = {
		NULL, "", "0", "0x", "0X", "4000", "0x400g", "0x4000junk", " 0x4000", "0x4000 ",
		"0x4000\n", "+0x4000", "-0x4000", "0x100000000", "0x100004000", "0xffffffffffffffffffff",
		"0xffffffff", "0x27000000", "0xeffffffc", "0xf0080000", "0x1", "0x4002", "0xf0000001", "0x\200"
	};
	uint32_t batch[32];
	unsigned int i, position, stage;
	assert(sizeof(off_t) == 8);
	for (i = 0; i < sizeof(edges)/sizeof(edges[0]); ++i) {
		reset(&edges[i], 1); assert(run_batch() == 0); complete();
	}
	for (i = 0; i < 32; ++i) batch[i] = i & 1u ? UINT32_C(0xf0068300) + i * 4u : UINT32_C(0x4000) + i * 4u;
	reset(batch, 32); assert(run_batch() == 0); complete();
	for (i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
		char *argv[] = { (char *)"read_registers", (char *)"0x4000", (char *)invalid[i], NULL };
		reset(NULL, 0); ++cases; assert(production_main(3, argv) == 2);
		assert(!model.opens && !model.writes); /* Valid first argument must not be accessed. */
	}
	for (i = 0; i < 3; ++i) {
		char *argv[] = { (char *)"read_registers", NULL };
		reset(NULL, 0); ++cases; assert(production_main(i == 2 ? 34 : (int)i, argv) == 2);
		assert(!model.opens && !model.writes);
	}
	{
		char *argv[] = { (char *)"read_registers", (char *)"0XF0068308", NULL };
		uint32_t address = UINT32_C(0xf0068308);
		reset(&address, 1); ++cases; assert(production_main(2, argv) == 0); complete();
	}
	for (stage = OPEN_FAILURE; stage <= CLOSE_FAILURE; ++stage) {
		for (position = 1; position <= 3; ++position) {
			reset(batch, 3); model.failure = (enum failure)stage; model.fail_at = position;
			assert(run_batch() == 1); assert(model.opens == position && !model.writes && !model.output_bytes && !model.opened);
			for (i = 0; i + 1 < position; ++i)
				assert(model.records[i].maps == 1 && model.records[i].unmaps == 1 && model.records[i].closes == 1);
			if (stage == OPEN_FAILURE) assert(!model.records[position - 1].maps && !model.records[position - 1].closes);
			else assert(model.records[position - 1].maps == 1 && model.records[position - 1].closes == 1);
			if (stage == MAP_FAILURE) assert(!model.records[position - 1].unmaps);
		}
	}
	reset(batch, 3); model.failure = CLOSE_FAILURE; model.fail_at = 2; model.error = EINTR;
	assert(run_batch() == 1); assert(model.records[1].closes == 1 && !model.writes);
	reset(batch, 32); model.steps = 4;
	model.script[0] = (struct write_step){ -1, EINTR };
	model.script[1] = (struct write_step){ 5, 0 };
	model.script[2] = (struct write_step){ -1, EINTR };
	model.script[3] = (struct write_step){ 16, 0 };
	assert(run_batch() == 0); complete(); assert(model.writes == 5);
	for (i = 0; i < 3; ++i) {
		reset(batch, 3); model.steps = 1;
		model.script[0] = (struct write_step){ i == 2 ? 0 : -1, i ? EAGAIN : EIO };
		assert(run_batch() == 1); assert(model.writes == 1 && !model.output_bytes);
	}
	for (i = 0; i < 2; ++i) {
		reset(batch, 3); model.steps = 2;
		model.script[0] = (struct write_step){ 17, 0 };
		model.script[1] = (struct write_step){ i ? 0 : -1, EIO };
		assert(run_batch() == 1); assert(model.writes == 2 && model.output_bytes == 17);
	}
	printf("PASS: %u register syscall-model cases;1..32 addresses, all-before-IO validation, cleanup, exact output and inherited-FD preservation\n", cases);
	return 0;
}
