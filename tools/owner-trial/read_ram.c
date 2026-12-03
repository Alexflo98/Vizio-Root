/* SPDX-License-Identifier: MIT
 * Read one owner logger allocation. Build each cache mode explicitly.
 * Worker supplies the deadline. No inherited-FD changes or memory writes.
 */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include <sys/types.h>
#include <sys/mman.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#ifndef OWNER_READ_RAM_UNCACHED
#error "Build with OWNER_READ_RAM_UNCACHED=0 or1"
#elif OWNER_READ_RAM_UNCACHED != 0 && OWNER_READ_RAM_UNCACHED != 1
#error "OWNER_READ_RAM_UNCACHED must be0 or1"
#endif
#define RAM_BYTES 65536u
#define RAM_BEGIN UINT32_C(0x10000000)
#define RAM_END UINT32_C(0x1f000000)
typedef char ram_requires_64_bit_off_t[(sizeof(off_t) == 8) ? 1 : -1];

static int address_number(const char *text, uint32_t *value)
{
	uint32_t parsed = 0;
	if (!text || text[0] != '0' || (text[1] != 'x' && text[1] != 'X') || !text[2]) return -1;
	for (text += 2; *text; ++text) {
		unsigned char c = (unsigned char)*text;
		uint32_t digit;
		if (c >= '0' && c <= '9') digit = c - '0';
		else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
		else return -1;
		if (parsed > (UINT32_MAX - digit) / 16u) return -1;
		parsed = parsed * 16u + digit;
	}
	*value = parsed;
	return 0;
}

static int write_all(const unsigned char *data, size_t bytes)
{
	size_t done = 0;
	while (done < bytes) {
		ssize_t n = write(STDOUT_FILENO, data + done, bytes - done);
		if (n < 0 && errno == EINTR) continue;
		if (n <= 0 || (size_t)n > bytes - done) return -1;
		done += (size_t)n;
	}
	return 0;
}

int main(int argc, char **argv)
{
	unsigned char bytes[RAM_BYTES];
	uint32_t address;
	void *mapped;
	int fd, unmapped, closed;
	if (argc != 2 || address_number(argv[1], &address) || (address & 4095u) ||
	    address < RAM_BEGIN || address > RAM_END - RAM_BYTES) return 2;
	fd = open("/dev/mem", O_RDONLY | O_CLOEXEC | (OWNER_READ_RAM_UNCACHED ? O_SYNC : 0));
	if (fd < 0) return 1;
	mapped = mmap(NULL, sizeof(bytes), PROT_READ, MAP_SHARED, fd, (off_t)address);
	if (mapped == MAP_FAILED) { (void)close(fd); return 1; }
	memcpy(bytes, mapped, sizeof(bytes));
	unmapped = munmap(mapped, sizeof(bytes));
	/* Do not retry a failed close: its descriptor may already be released. */
	closed = close(fd);
	if (unmapped || closed) return 1;
	return write_all(bytes, sizeof(bytes)) ? 1 : 0;
}
