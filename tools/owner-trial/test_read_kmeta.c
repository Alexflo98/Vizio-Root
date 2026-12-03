/* SPDX-License-Identifier: MIT
 * Real production source with explicit syscall mocks. Never opens a device.
 * These tests establish parsing, IO and FD control flow, not kernel behavior.
 */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <sys/types.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int modeled_open(const char *path, int flags, ...);
static ssize_t modeled_pread(int fd, void *buffer, size_t bytes, off_t offset);
static int modeled_close(int fd);
static ssize_t modeled_write(int fd, const void *buffer, size_t bytes);
#define open modeled_open
#define pread modeled_pread
#define close modeled_close
#define write modeled_write
#define main production_main
#include "read_kmeta.c"
#undef main
#undef write
#undef close
#undef pread
#undef open

struct write_step { ssize_t result; int error; };
static struct {
	int own_fd, open_error, read_error, close_error, opened;
	ssize_t read_count;
	unsigned int opens, reads, closes, writes;
	off_t offset;
	size_t size, output_bytes, steps, next_step;
	struct write_step script[8];
	unsigned char output[8192];
} model;
static unsigned int cases;

static unsigned char sample(size_t index)
{
	return (unsigned char)(index * 73u + 19u);
}

static void reset(void)
{
	memset(&model, 0, sizeof(model));
	model.own_fd = 9; /* An inherited keeper at another FD must be untouched. */
	model.read_count = -2; /* Return the exact requested size by default. */
}

static int modeled_open(const char *path, int flags, ...)
{
	assert(!strcmp(path, "/dev/kmem"));
	assert(flags == (O_RDONLY | O_CLOEXEC));
	assert(!model.opens && !model.reads && !model.closes && !model.writes);
	++model.opens;
	if (model.open_error) { errno = model.open_error; return -1; }
	model.opened = 1;
	return model.own_fd;
}

static ssize_t modeled_pread(int fd, void *buffer, size_t bytes, off_t offset)
{
	size_t i;
	assert(fd == model.own_fd && model.opened && !model.reads);
	assert(!model.closes && !model.writes && bytes > 0 && bytes <= sizeof(model.output));
	assert(sizeof(off_t) == 8 && offset >= (off_t)UINT32_C(0xbee00000));
	++model.reads; model.offset = offset; model.size = bytes;
	for (i = 0; i < bytes; ++i) ((unsigned char *)buffer)[i] = sample(i);
	if (model.read_error) { errno = model.read_error; return -1; }
	return model.read_count == -2 ? (ssize_t)bytes : model.read_count;
}

static int modeled_close(int fd)
{
	/* Any close of stdout or an inherited FD fails this explicit model. */
	assert(fd == model.own_fd && model.opened && model.reads == 1);
	assert(!model.closes && !model.writes);
	model.opened = 0; ++model.closes;
	if (model.close_error) { errno = model.close_error; return -1; }
	return 0;
}

static ssize_t modeled_write(int fd, const void *buffer, size_t bytes)
{
	struct write_step step;
	size_t i;
	assert(fd == STDOUT_FILENO && model.closes == 1 && !model.opened);
	assert(!model.close_error && !model.read_error);
	assert(model.read_count == -2 || model.read_count == (ssize_t)model.size);
	assert(bytes == model.size - model.output_bytes && bytes > 0);
	assert(++model.writes < 32);
	for (i = 0; i < bytes; ++i)
		assert(((const unsigned char *)buffer)[i] == sample(model.output_bytes + i));
	step.result = (ssize_t)bytes; step.error = 0;
	if (model.next_step < model.steps) step = model.script[model.next_step++];
	if (step.result < 0) { errno = step.error; return -1; }
	assert((size_t)step.result <= bytes);
	memcpy(model.output + model.output_bytes, buffer, (size_t)step.result);
	model.output_bytes += (size_t)step.result;
	return step.result;
}

static int run(int argc, const char *address, const char *size)
{
	char *argv[] = { (char *)"read_kmeta", (char *)address, (char *)size, (char *)"extra", NULL };
	++cases;
	return production_main(argc, argv);
}

static void complete(uint32_t address, size_t size)
{
	size_t i;
	assert(model.opens == 1 && model.reads == 1 && model.closes == 1);
	assert(!model.opened && model.output_bytes == size && model.writes > 0);
	assert(model.offset == (off_t)address && model.size == size);
	for (i = 0; i < size; ++i) assert(model.output[i] == sample(i));
}

static void invalid(const char *address, const char *size)
{
	reset(); assert(run(3, address, size) == 2);
	assert(!model.opens && !model.reads && !model.closes && !model.writes && !model.output_bytes);
}

int main(void)
{
	static const char *const sizes[] = { "640", "5760", "8192" };
	static const size_t lengths[] = { 640, 5760, 8192 };
	static const char *const bad_addresses[] = {
		NULL, "", "0", "0x", "0X", "d0001000", "0xd000100g", "0xd0001000junk",
		" 0xd0001000", "0xd0001000 ", "0xd0001000\n", "+0xd0001000", "-0xd0001000",
		"0x100000000", "0x1d0001000", "0xffffffffffffffffffff", "0xffffffff",
		"0xbedfffff", "0xe8000000", "0", "0x0", "0x\200"
	};
	static const char *const bad_sizes[] = {
		NULL, "", "0", "-1", "+640", " 640", "640 ", "640\n", "640junk",
		"0x280", "6.4", "1e3", "4294967296", "8193", "999999999999999999999", "\200"
	};
	size_t i;
	assert(sizeof(off_t) == 8);
	for (i = 0; i < sizeof(sizes)/sizeof(sizes[0]); ++i) {
		reset(); assert(run(3, "0xd0001000", sizes[i]) == 0); complete(UINT32_C(0xd0001000), lengths[i]);
	}
	reset(); assert(run(3, "0xbee00000", "1") == 0); complete(UINT32_C(0xbee00000), 1);
	reset(); assert(run(3, "0xe7ffffff", "1") == 0); complete(UINT32_C(0xe7ffffff), 1);
	reset(); assert(run(3, "0xe7ffe000", "8192") == 0); complete(UINT32_C(0xe7ffe000), 8192);
	reset(); assert(run(3, "0XD0001000", "005760") == 0); complete(UINT32_C(0xd0001000), 5760);
	reset(); model.own_fd = 37; assert(run(3, "0xd0001001", "640") == 0); complete(UINT32_C(0xd0001001), 640);
	for (i = 0; i < sizeof(bad_addresses)/sizeof(bad_addresses[0]); ++i) invalid(bad_addresses[i], "640");
	for (i = 0; i < sizeof(bad_sizes)/sizeof(bad_sizes[0]); ++i) invalid("0xd0001000", bad_sizes[i]);
	invalid("0xe7ffffff", "2"); invalid("0xe7ffe001", "8192");
	for (i = 0; i <= 4; ++i) if (i != 3) {
		reset(); assert(run((int)i, "0xd0001000", "640") == 2); assert(!model.opens);
	}
	reset(); model.open_error = EACCES;
	assert(run(3, "0xd0001000", "640") == 1);
	assert(model.opens == 1 && !model.reads && !model.closes && !model.writes);
	for (i = 0; i < 2; ++i) {
		reset(); model.read_error = i ? EINTR : EIO;
		assert(run(3, "0xd0001000", "640") == 1);
		assert(model.reads == 1 && model.closes == 1 && !model.writes && !model.output_bytes);
	}
	for (i = 0; i < 3; ++i) {
		reset(); model.read_count = i == 0 ? 0 : i == 1 ? 639 : 641;
		assert(run(3, "0xd0001000", "640") == 1);
		assert(model.reads == 1 && model.closes == 1 && !model.writes && !model.output_bytes);
	}
	for (i = 0; i < 2; ++i) {
		reset(); model.close_error = i ? EINTR : EIO;
		assert(run(3, "0xd0001000", "640") == 1);
		assert(model.reads == 1 && model.closes == 1 && !model.writes && !model.output_bytes);
	}
	reset(); model.steps = 4;
	model.script[0] = (struct write_step){ -1, EINTR };
	model.script[1] = (struct write_step){ 17, 0 };
	model.script[2] = (struct write_step){ -1, EINTR };
	model.script[3] = (struct write_step){ 255, 0 };
	assert(run(3, "0xd0001000", "5760") == 0); complete(UINT32_C(0xd0001000), 5760);
	assert(model.writes == 5);
	for (i = 0; i < 3; ++i) {
		reset(); model.steps = 1;
		model.script[0] = (struct write_step){ i == 2 ? 0 : -1, i ? EAGAIN : EIO };
		assert(run(3, "0xd0001000", "640") == 1);
		assert(model.closes == 1 && model.writes == 1 && !model.output_bytes);
	}
	for (i = 0; i < 2; ++i) {
		reset(); model.steps = 2;
		model.script[0] = (struct write_step){ 17, 0 };
		model.script[1] = (struct write_step){ i ? 0 : -1, EIO };
		assert(run(3, "0xd0001000", "640") == 1);
		assert(model.closes == 1 && model.writes == 2 && model.output_bytes == 17);
	}
	printf("PASS: %u syscall-model cases; full5760/8192-byte reads, bounds, binary IO, failures and inherited-FD preservation\n", cases);
	return 0;
}
