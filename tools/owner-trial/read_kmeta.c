/* SPDX-License-Identifier: MIT
 * Bounded owner metadata reader: read_kmeta VIRTUAL_HEX DECIMAL_SIZE.
 * Worker supplies the deadline. No daemonization or inherited-FD changes.
 * Only the newly opened /dev/kmem FD is closed. No memory writes or handoff.
 */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include <sys/types.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>

#define KMETA_BEGIN UINT32_C(0xbee00000)
#define KMETA_END UINT32_C(0xe8000000)
#define KMETA_LIMIT 8192u
typedef char kmeta_requires_64_bit_off_t[(sizeof(off_t) == 8) ? 1 : -1];

/* No signs, whitespace, separators, trailing junk or integer wrap. */
static int unsigned_number(const char *text, unsigned int base, uint32_t *value)
{
	uint32_t parsed = 0;
	if (!text || !*text) return -1;
	for (; *text; ++text) {
		unsigned char c = (unsigned char)*text;
		uint32_t digit;
		if (c >= '0' && c <= '9') digit = c - '0';
		else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
		else return -1;
		if (digit >= base || parsed > (UINT32_MAX - digit) / base) return -1;
		parsed = parsed * base + digit;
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
	unsigned char data[KMETA_LIMIT];
	uint32_t address, size;
	ssize_t got;
	int fd, closed;
	if (argc != 3 || !argv[1] || argv[1][0] != '0' ||
	    (argv[1][1] != 'x' && argv[1][1] != 'X') ||
	    unsigned_number(argv[1] + 2, 16, &address) ||
	    unsigned_number(argv[2], 10, &size) ||
	    address < KMETA_BEGIN || address >= KMETA_END ||
	    !size || size > KMETA_LIMIT || size > KMETA_END - address) return 2;
	fd = open("/dev/kmem", O_RDONLY | O_CLOEXEC);
	if (fd < 0) return 1;
	/* A single complete snapshot: do not stitch short reads or retry pread. */
	got = pread(fd, data, (size_t)size, (off_t)address);
	/* Never retry close: its descriptor may already have been released. */
	closed = close(fd);
	if (got != (ssize_t)size || closed) return 1;
	return write_all(data, (size_t)size) ? 1 : 0;
}
