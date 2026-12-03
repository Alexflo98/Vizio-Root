/* Test-only declarations; the production translation unit uses kernel APIs. */
#ifndef OWNER_DRAIN_TEST_PLATFORM_H
#define OWNER_DRAIN_TEST_PLATFORM_H
#include "irq_platform.h"
extern spinlock_t mt53xx_bim_lock;
int owner_irq_drain(unsigned int irq, void *dev_id,
	int (*drain)(struct irq_data *, void *), void *context);
int owner_gic_drain_pending(struct irq_data *data);
#endif
