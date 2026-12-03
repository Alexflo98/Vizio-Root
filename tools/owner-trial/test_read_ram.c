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
#include "read_ram.c"
#undef main
#undef write
#undef close
#undef munmap
#undef mmap
#undef open

struct write_step { ssize_t result; int error; };
static struct {
	int own_fd, opened, mapped, open_error, map_error, unmap_error, close_error;
	unsigned int opens, maps, unmaps, closes, writes;
	off_t offset;
	size_t output_bytes, steps, next_step;
	struct write_step script[8];
	unsigned char memory[65536], output[65536];
} model;
static unsigned int cases;

static unsigned char sample(size_t index) { return (unsigned char)(index * 73u + 19u); }
static void reset(void) { memset(&model, 0, sizeof(model)); model.own_fd = 9; }

static int modeled_open(const char *path, int flags, ...)
{
	assert(!strcmp(path, "/dev/mem"));
	assert(flags == (O_RDONLY | O_CLOEXEC | (OWNER_READ_RAM_UNCACHED ? O_SYNC : 0)));
	assert(!model.opens && !model.maps && !model.closes && !model.writes);
	++model.opens;
	if (model.open_error) { errno = model.open_error; return -1; }
	model.opened = 1; return model.own_fd;
}
static void *modeled_mmap(void *address, size_t bytes, int protection, int flags, int fd, off_t offset)
{
	size_t i;
	assert(!address && bytes == sizeof(model.memory) && protection == PROT_READ && flags == MAP_SHARED);
	assert(model.opened && fd == model.own_fd && !model.maps && !model.closes && !model.writes);
	assert(sizeof(off_t) == 8);
	++model.maps; model.offset = offset;
	if (model.map_error) { errno = model.map_error; return MAP_FAILED; }
	for (i = 0; i < bytes; ++i) model.memory[i] = sample(i);
	model.mapped = 1; return model.memory;
}
static int modeled_munmap(void *address, size_t bytes)
{
	assert(address == model.memory && bytes == sizeof(model.memory));
	assert(model.mapped && !model.unmaps && !model.closes && !model.writes);
	++model.unmaps;
	if (model.unmap_error) { errno = model.unmap_error; return -1; }
	model.mapped = 0;
	/* A copy after cleanup would read changed bytes and fail the output check. */
	memset(model.memory, 0xa5, sizeof(model.memory));
	return 0;
}
static int modeled_close(int fd)
{
	assert(fd == model.own_fd && model.opened && model.maps == 1);
	assert((model.map_error || model.unmaps == 1) && !model.closes && !model.writes);
	model.opened = 0; ++model.closes;
	if (model.close_error) { errno = model.close_error; return -1; }
	return 0;
}
static ssize_t modeled_write(int fd, const void *buffer, size_t bytes)
{
	struct write_step step;
	size_t i;
	assert(fd == STDOUT_FILENO && !model.opened && !model.mapped);
	assert(!model.close_error && !model.unmap_error && model.unmaps == 1 && model.closes == 1);
	assert(bytes == sizeof(model.output) - model.output_bytes && bytes > 0 && ++model.writes < 32);
	for (i = 0; i < bytes; ++i) assert(((const unsigned char *)buffer)[i] == sample(model.output_bytes + i));
	step.result = (ssize_t)bytes; step.error = 0;
	if (model.next_step < model.steps) step = model.script[model.next_step++];
	if (step.result < 0) { errno = step.error; return -1; }
	assert((size_t)step.result <= bytes);
	memcpy(model.output + model.output_bytes, buffer, (size_t)step.result);
	model.output_bytes += (size_t)step.result; return step.result;
}
static int run(int argc, const char *address)
{
	char *argv[] = { (char *)"read_ram", (char *)address, (char *)"extra", NULL };
	++cases; return production_main(argc, argv);
}
static void complete(uint32_t address)
{
	size_t i;
	assert(model.opens == 1 && model.maps == 1 && model.unmaps == 1 && model.closes == 1);
	assert(!model.opened && !model.mapped && model.offset == (off_t)address);
	assert(model.output_bytes == sizeof(model.output));
	for (i = 0; i < sizeof(model.output); ++i) assert(model.output[i] == sample(i));
}

int main(void)
{
	static const char *const invalid[] = {
		NULL, "", "0", "0x", "0X", "10000000", "0x1000000g", "0x10000000junk",
		" 0x10000000", "0x10000000 ", "0x10000000\n", "+0x10000000", "-0x10000000",
		"0x100000000", "0x110000000", "0xffffffffffffffffffff", "0xffffffff",
		"0x0ffff000", "0x1eff1000", "0x1efff000", "0x1f000000", "0x0", "0x10000001", "0x10000004", "0x\200"
	};
	size_t i;
	assert(sizeof(off_t) == 8);
	reset(); assert(run(2, "0x10000000") == 0); complete(UINT32_C(0x10000000));
	reset(); assert(run(2, "0x10001000") == 0); complete(UINT32_C(0x10001000));
	reset(); model.own_fd = 37; assert(run(2, "0X1EFF0000") == 0); complete(UINT32_C(0x1eff0000));
	for (i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
		reset(); assert(run(2, invalid[i]) == 2); assert(!model.opens && !model.maps && !model.closes && !model.writes);
	}
	for (i = 0; i <= 3; ++i) if (i != 2) {
		reset(); assert(run((int)i, "0x10000000") == 2); assert(!model.opens);
	}
	reset(); model.open_error = EACCES; assert(run(2, "0x10000000") == 1);
	assert(model.opens == 1 && !model.maps && !model.closes && !model.writes);
	for (i = 0; i < 2; ++i) {
		reset(); model.map_error = ENOMEM; model.close_error = i ? EINTR : 0;
		assert(run(2, "0x10000000") == 1);
		assert(model.maps == 1 && !model.unmaps && model.closes == 1 && !model.writes);
	}
	for (i = 0; i < 2; ++i) {
		reset(); model.unmap_error = EINVAL; model.close_error = i ? EIO : 0;
		assert(run(2, "0x10000000") == 1);
		assert(model.unmaps == 1 && model.closes == 1 && !model.opened && !model.writes);
	}
	for (i = 0; i < 2; ++i) {
		reset(); model.close_error = i ? EINTR : EIO;
		assert(run(2, "0x10000000") == 1);
		assert(model.unmaps == 1 && model.closes == 1 && !model.mapped && !model.writes);
	}
	reset(); model.steps = 4;
	model.script[0] = (struct write_step){ -1, EINTR };
	model.script[1] = (struct write_step){ 17, 0 };
	model.script[2] = (struct write_step){ -1, EINTR };
	model.script[3] = (struct write_step){ 4095, 0 };
	assert(run(2, "0x10000000") == 0); complete(UINT32_C(0x10000000)); assert(model.writes == 5);
	for (i = 0; i < 3; ++i) {
		reset(); model.steps = 1;
		model.script[0] = (struct write_step){ i == 2 ? 0 : -1, i ? EAGAIN : EIO };
		assert(run(2, "0x10000000") == 1); assert(model.writes == 1 && !model.output_bytes);
	}
	for (i = 0; i < 2; ++i) {
		reset(); model.steps = 2;
		model.script[0] = (struct write_step){ 17, 0 };
		model.script[1] = (struct write_step){ i ? 0 : -1, EIO };
		assert(run(2, "0x10000000") == 1); assert(model.writes == 2 && model.output_bytes == 17);
	}
	printf("PASS: %u RAM syscall-model cases; mode=%d,64KiB window, cleanup, binary IO and inherited-FD preservation\n", cases, OWNER_READ_RAM_UNCACHED);
	return 0;
}
