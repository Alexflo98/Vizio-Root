/* Included at the end of the pinned kernel/irq/resend.c, in genirq scope. */
#ifndef OWNER_DRAIN_TEST
#include <linux/owner_irq_drain.h>
#include <linux/errno.h>
#endif

int owner_irq_drain(unsigned int irq, void *dev_id,
	int (*drain)(struct irq_data *data, void *context), void *context)
{
	struct irq_desc *desc;
	struct irqaction *action;
	struct irq_chip *chip;
	unsigned long flags;
	int rc;
	if (!dev_id || !drain || in_interrupt() || irqs_disabled())
		return -EINVAL;
	if (irq >= nr_irqs || irq >= IRQ_BITMAP_BITS)
		return -EINVAL;
	desc = irq_to_desc(irq);
	if (!desc) return -ENODEV;
	/* IRQ-disabled process context excludes local tasklets even on UP, where
	 * the tasklet lock is a no-op. No BH-enable can run unrelated softirqs here.
	 * On SMP RUN covers even a replay dequeued before handle_irq is entered.
	 * Never tasklet_disable/kill: those can wait indefinitely for other IRQs. */
	raw_spin_lock_irqsave(&desc->lock, flags);
#ifdef CONFIG_HARDIRQS_SW_RESEND
	if (!tasklet_trylock(&resend_tasklet)) {
		raw_spin_unlock_irqrestore(&desc->lock, flags);
		return -EBUSY;
	}
#endif
	action = desc->action;
	chip = desc->irq_data.chip;
	if (!action || action->dev_id != dev_id || action->next ||
	    action->thread || action->thread_fn ||
	    (action->flags & IRQF_SHARED) || !(action->flags & IRQF_NO_THREAD) ||
	    !chip || !chip->irq_mask || chip->irq_bus_lock || chip->irq_bus_sync_unlock ||
	    desc->handle_irq != handle_level_irq ||
	    irqd_is_per_cpu(&desc->irq_data) || irq_settings_is_nested_thread(desc)) {
		rc = -EINVAL;
		goto out;
	}
	if (desc->depth != 1 || !irqd_irq_disabled(&desc->irq_data) ||
	    irqd_irq_inprogress(&desc->irq_data) ||
	    irqd_is_setaffinity_pending(&desc->irq_data) ||
	    irqd_is_wakeup_armed(&desc->irq_data) ||
	    atomic_read(&desc->threads_active) ||
	    (desc->istate & ~(IRQS_PENDING | IRQS_REPLAY))) {
		rc = -EBUSY;
		goto out;
	}
	/* In this 3.18 tree irq_disable is lazy when irq_disable is absent (the
	 * MTK chip has only irq_mask). Explicitly mask through genirq so both the
	 * hardware and IRQD_IRQ_MASKED state agree, without adding disable depth. */
	mask_irq(desc);
	rc = drain(&desc->irq_data, context);
	if (!rc) {
#ifdef CONFIG_HARDIRQS_SW_RESEND
		clear_bit(irq, irqs_resend);
#endif
		desc->istate &= ~(IRQS_PENDING | IRQS_REPLAY);
	}
out:
#ifdef CONFIG_HARDIRQS_SW_RESEND
	tasklet_unlock(&resend_tasklet);
#endif
	raw_spin_unlock_irqrestore(&desc->lock, flags);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_irq_drain);
