/* Test-only IO/allocator boundary. Production uses the actual Linux headers. */
#ifndef OWNER_IO_TEST_PLATFORM_H
#define OWNER_IO_TEST_PLATFORM_H
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define __iomem
#define OWNER_APROC_RAM_TEST 1
#include "../kernel/owner_aproc_ram.h"
struct device { unsigned int tag; };
int in_interrupt(void);
int irqs_disabled(void);
void *vmalloc(size_t bytes);
void vfree(void *pointer);
int owner_test_io_sha256(const void *data, size_t bytes, unsigned char digest[32]);
void owner_test_io_write(unsigned int value, void *address);
unsigned int owner_test_io_read(const void *address);
void owner_test_io_wmb(void);
void owner_test_io_rmb(void);
int owner_test_io_resched(void);
#define writel_relaxed(v,p) owner_test_io_write((v),(p))
#define readl_relaxed(p) owner_test_io_read((p))
#define wmb() owner_test_io_wmb()
#define rmb() owner_test_io_rmb()
#define cond_resched() owner_test_io_resched()
#endif
