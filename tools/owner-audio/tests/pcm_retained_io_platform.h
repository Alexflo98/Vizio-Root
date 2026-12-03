/* Test-only retained-access/IO boundary; production uses real Linux APIs. */
#ifndef OWNER_PCM_RETAINED_IO_TEST_PLATFORM_H
#define OWNER_PCM_RETAINED_IO_TEST_PLATFORM_H
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#define __iomem
#define OWNER_APROC_RETAINED_RAM_TEST 1
#include "../kernel/owner_aproc_retained_ram.h"
struct device { unsigned int tag; };
int in_interrupt(void);
int irqs_disabled(void);
void owner_test_pcm_write(unsigned int value, void *address);
unsigned int owner_test_pcm_read(const void *address);
void owner_test_pcm_wmb(void);
void owner_test_pcm_rmb(void);
#define writel_relaxed(value,address) owner_test_pcm_write((value),(address))
#define readl_relaxed(address) owner_test_pcm_read((address))
#define wmb() owner_test_pcm_wmb()
#define rmb() owner_test_pcm_rmb()
#endif
