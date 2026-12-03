/* SPDX-License-Identifier: MIT */
#ifndef OWNER_SEALED_READERS_H
#define OWNER_SEALED_READERS_H
#include <stddef.h>

#define SEALED_READER_MAX_BYTES (4u * 1024u * 1024u)
#define SEALED_READER_MAX_LOAD_BYTES (16u * 1024u * 1024u)
#define SEALED_READER_MAX_PHDRS 128u

struct sealed_reader {
	int fd;
	char path[193];
	char sha256[65];
	size_t bytes;
};

/* Supply a fresh/unowned row; never reopen a row that still owns an FD.
 * Success transfers one non-CLOEXEC, fully sealed executable memfd to row.
 * Failure initializes row.fd=-1. Non-Linux returns ENOSYS. No execution here.
 * Static little-endian ET_EXEC: ARM ELF32 or native ELF64; <=128 program
 * headers, <=16MiB total PT_LOAD memory, checked file/virtual extents and entry.
 */
int sealed_reader_open(struct sealed_reader *row, const char *path, const char *expected_sha256);
void sealed_reader_close(struct sealed_reader *row);

/* Canonical metadata digest in cached, uncached, metadata, registers order.
 * Validates metadata and distinct paths; does not reacquire or execute files.
 */
int sealed_readers_bundle(const struct sealed_reader rows[4], char outhex[65]);
#endif
