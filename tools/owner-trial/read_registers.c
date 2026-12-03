/* SPDX-License-Identifier: MIT
 * Bounded physical/MMIO read batch. Caller reviews the specific addresses;
 * worker supplies the deadline. No memory writes or inherited-FD changes.
 */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include <sys/types.h>
#include <sys/mman.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
#include <unistd.h>

#define REGISTER_MAX 32u
#define PAGE_BYTES 4096u
#define MMIO_BEGIN UINT32_C(0xf0000000)
#define MMIO_END UINT32_C(0xf0080000)
#define RAM_END UINT32_C(0x27000000)
typedef char registers_require_64_bit_off_t[(sizeof(off_t) == 8) ? 1 : -1];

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

static void hex8(unsigned char *text, uint32_t value)
{
	static const char digits[] = "0123456789abcdef";
	unsigned int i;
	for (i = 0; i < 8; ++i) text[i] = (unsigned char)digits[(value >> (28u - 4u * i)) & 15u];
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
	uint32_t addresses[REGISTER_MAX], values[REGISTER_MAX];
	unsigned char output[REGISTER_MAX * 18u];
	unsigned int i, count;
	if (argc < 2 || argc > (int)REGISTER_MAX + 1) return 2;
	count = (unsigned int)argc - 1u;
	/* Validate the entire batch before the first device access. */
	for (i = 0; i < count; ++i) {
		uint32_t address;
		if (address_number(argv[i + 1u], &address) || (address & 3u) ||
		    !(address < RAM_END || (address >= MMIO_BEGIN && address < MMIO_END))) return 2;
		addresses[i] = address;
	}
	for (i = 0; i < count; ++i) {
		uint32_t address = addresses[i];
		int unmapped, closed;
		int fd = open("/dev/mem", O_RDONLY | O_CLOEXEC | (address >= MMIO_BEGIN ? O_SYNC : 0));
		void *mapped;
		if (fd < 0) return 1;
		mapped = mmap(NULL, PAGE_BYTES, PROT_READ, MAP_SHARED, fd, (off_t)(address & ~UINT32_C(4095)));
		if (mapped == MAP_FAILED) { (void)close(fd); return 1; }
		values[i] = *(volatile uint32_t *)((unsigned char *)mapped + (address & 4095u));
		unmapped = munmap(mapped, PAGE_BYTES);
		closed = close(fd);
		if (unmapped || closed) return 1;
	}
	for (i = 0; i < count; ++i) {
		hex8(output + i * 18u, addresses[i]);
		output[i * 18u + 8u] = ' ';
		hex8(output + i * 18u + 9u, values[i]);
		output[i * 18u + 17u] = '\n';
	}
	return write_all(output, (size_t)count * 18u) ? 1 : 0;
}
