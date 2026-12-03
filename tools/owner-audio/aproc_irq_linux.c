#include "aproc_irq_linux.h"
#ifndef OWNER_AUDIO_IRQ_TEST
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdesc.h>
#endif

/* Called under lock. Each successful registration has at most one disable
 * owned by this adapter. Handler and process cleanup share this accounting.
 * This kernel can disable lazily; the mandatory board drain must explicitly
 * mask hardware before source cleanup (owner_irq_drain supplies that step). */
static void mask_locked(struct owner_aproc_irq_linux *a)
{
	if (!a->mask_held) {
		disable_irq_nosync(OWNER_APROC_IRQ0);
		a->mask_held = 1;
	}
}
static void fault_locked(struct owner_aproc_irq_linux *a,
	unsigned int faults, int error)
{
	a->faults |= faults;
	if (!a->last_error) a->last_error = error;
	a->delivery_open = 0;
	if (a->events.epoch && a->events.state != OWNER_EVENTS_CLOSED)
		owner_aproc_events_fail(&a->events, a->events.epoch,
			(faults & 15u) ? faults & 15u : OWNER_EVENTS_BACKEND_FAILED);
}
static irqreturn_t irq0_handler(int number, void *context)
{
	struct owner_aproc_irq_linux *a = context;
	unsigned long flags;
	int rc;
	if (number != OWNER_APROC_IRQ0 || !a) return IRQ_NONE;
	spin_lock_irqsave(&a->lock, flags);
	if (a->delivery_open) {
		rc = owner_aproc_events_capture_irq0(&a->events, a->events.epoch, &a->io);
		if (rc < 0) {
			fault_locked(a, a->events.faults ? a->events.faults : OWNER_EVENTS_BACKEND_FAILED, -EIO);
			mask_locked(a);
		}
	} else {
		if (a->early_irqs != ~0u) ++a->early_irqs;
		if (a->io.write(a->io.context, 0x81b8, 0x80))
			fault_locked(a, OWNER_IRQ_EARLY_ACK_FAILED, -EIO);
		/* Also valid before request_irq returns: the kernel has installed
		 * this handler by the time it can call it. No registered test here. */
		mask_locked(a);
	}
	spin_unlock_irqrestore(&a->lock, flags);
	return IRQ_HANDLED;
}
int owner_aproc_irq_init(struct owner_aproc_irq_linux *a,
	const struct owner_aproc_register_io *io, const struct owner_aproc_irq_board *board)
{
	if (!a || !io || !io->read || !io->write || !board || !board->drain) return -EINVAL;
	mutex_init(&a->control);
	spin_lock_init(&a->lock);
	owner_aproc_events_init(&a->events);
	a->io = *io;
	a->board = *board;
	a->registered = a->mask_held = a->delivery_open = a->faults = a->early_irqs = 0;
	a->last_error = 0;
	return 0;
}
int owner_aproc_irq_attach(struct owner_aproc_irq_linux *a)
{
	struct irq_desc *desc;
	struct irq_data *data;
	unsigned long flags, desc_flags;
	int rc;
	if (!a) return -EINVAL;
	mutex_lock(&a->control);
	if (a->registered) { rc = -EBUSY; goto out; }
	desc = irq_to_desc(OWNER_APROC_IRQ0);
	if (!desc || !desc->irq_data.chip) { rc = -ENODEV; goto out; }
	data = &desc->irq_data;
	if (data->chip->irq_bus_lock || data->chip->irq_bus_sync_unlock) {
		rc = -EOPNOTSUPP; goto out;
	}
	spin_lock_irqsave(&a->lock, flags);
	owner_aproc_events_close(&a->events);
	a->mask_held = a->delivery_open = a->faults = a->early_irqs = 0;
	a->last_error = 0;
	spin_unlock_irqrestore(&a->lock, flags);
	rc = request_irq(OWNER_APROC_IRQ0, irq0_handler, IRQF_NO_THREAD, "owner-aproc-irq0", a);
	spin_lock_irqsave(&a->lock, flags);
	if (rc) {
		fault_locked(a, OWNER_IRQ_REQUEST_FAILED, rc);
		spin_unlock_irqrestore(&a->lock, flags);
		goto out; /* request failure owns no IRQ; do not free or disable it. */
	}
	a->registered = 1;
	/* IRQ_NOAUTOEN may already have supplied the initial depth of one. Adopt
	 * it only after successful exclusive registration; never add a second
	 * disable or change descriptor flags. IRQ entry never takes our lock while
	 * holding desc->lock (the pinned handle_level_irq drops it for the action). */
	if (!a->mask_held) {
		raw_spin_lock_irqsave(&desc->lock, desc_flags);
		if (irqd_irq_disabled(data)) {
			if (desc->depth == 1) a->mask_held = 1;
			else fault_locked(a, OWNER_EVENTS_BACKEND_FAILED, -EIO);
		}
		raw_spin_unlock_irqrestore(&desc->lock, desc_flags);
		if (!a->faults) mask_locked(a);
	}
	rc = a->faults ? -EIO : 0;
	spin_unlock_irqrestore(&a->lock, flags);
	synchronize_irq(OWNER_APROC_IRQ0);
	/* A handler already in flight can finish after the first fault sample. */
	spin_lock_irqsave(&a->lock, flags);
	if (a->faults) rc = -EIO;
	spin_unlock_irqrestore(&a->lock, flags);
	if (rc) {
		free_irq(OWNER_APROC_IRQ0, a);
		spin_lock_irqsave(&a->lock, flags);
		a->registered = a->mask_held = 0;
		spin_unlock_irqrestore(&a->lock, flags);
	}
out:
	mutex_unlock(&a->control);
	return rc;
}
int owner_aproc_irq_arm(struct owner_aproc_irq_linux *a, unsigned int epoch)
{
	unsigned long flags;
	int rc;
	if (!a || !epoch) return -EINVAL;
	mutex_lock(&a->control);
	spin_lock_irqsave(&a->lock, flags);
	if (!a->registered) { rc = -ENODEV; goto unlock; }
	if (a->events.state != OWNER_EVENTS_CLOSED || epoch <= a->events.epoch) {
		rc = -EINVAL; goto unlock;
	}
	mask_locked(a);
	spin_unlock_irqrestore(&a->lock, flags);
	synchronize_irq(OWNER_APROC_IRQ0);
	rc = a->board.drain(a->board.context);
	spin_lock_irqsave(&a->lock, flags);
	if (rc) {
		fault_locked(a, OWNER_IRQ_DRAIN_FAILED, -EIO);
		rc = -EIO;
	} else {
		rc = owner_aproc_events_arm(&a->events, epoch);
		if (!rc) { a->faults = 0; a->last_error = 0; }
	}
unlock:
	spin_unlock_irqrestore(&a->lock, flags);
	mutex_unlock(&a->control);
	return rc;
}
int owner_aproc_irq_start(struct owner_aproc_irq_linux *a, unsigned int epoch)
{
	unsigned long flags;
	int rc;
	if (!a || !epoch) return -EINVAL;
	mutex_lock(&a->control);
	spin_lock_irqsave(&a->lock, flags);
	if (!a->registered) { rc = -ENODEV; goto unlock; }
	if (!a->mask_held || a->events.state != OWNER_EVENTS_ARMED || epoch != a->events.epoch) {
		rc = -EINVAL; goto unlock;
	}
	spin_unlock_irqrestore(&a->lock, flags);
	/* No producers may run while drain establishes the final boundary. */
	rc = a->board.drain(a->board.context);
	spin_lock_irqsave(&a->lock, flags);
	if (rc) {
		fault_locked(a, OWNER_IRQ_DRAIN_FAILED, -EIO);
		rc = -EIO; goto unlock;
	}
	rc = owner_aproc_events_begin(&a->events, epoch);
	if (!rc) {
		rc = owner_aproc_register_release(&a->io);
		rc = owner_aproc_events_finish(&a->events, epoch, rc);
	}
	if (rc) {
		fault_locked(a, a->events.faults ? a->events.faults : OWNER_EVENTS_BACKEND_FAILED, -EIO);
		rc = -EIO; goto unlock;
	}
	a->delivery_open = 1;
	a->mask_held = 0;
	spin_unlock_irqrestore(&a->lock, flags);
	/* No old handler remains in flight. The single disable is released here;
	 * a newly delivered handler may acquire its own disable before return. */
	enable_irq(OWNER_APROC_IRQ0);
	spin_lock_irqsave(&a->lock, flags);
	rc = a->faults ? -EIO : 0;
unlock:
	spin_unlock_irqrestore(&a->lock, flags);
	mutex_unlock(&a->control);
	return rc;
}
int owner_aproc_irq_next(struct owner_aproc_irq_linux *a, struct owner_aproc_boot_event *event)
{
	unsigned long flags;
	int rc;
	if (!a || !event) return -EINVAL;
	spin_lock_irqsave(&a->lock, flags);
	if (!a->registered) rc = -ENODEV;
	else if (a->faults) rc = -EIO;
	else if (a->events.state != OWNER_EVENTS_LIVE) rc = -EAGAIN;
	else rc = owner_aproc_events_next(&a->events, event);
	spin_unlock_irqrestore(&a->lock, flags);
	return rc;
}
int owner_aproc_irq_status(struct owner_aproc_irq_linux *a, struct owner_aproc_irq_status *s)
{
	unsigned long flags;
	if (!a || !s) return -EINVAL;
	spin_lock_irqsave(&a->lock, flags);
	s->registered = a->registered; s->mask_held = a->mask_held;
	s->delivery_open = a->delivery_open; s->epoch = a->events.epoch;
	s->state = a->events.state; s->queued = a->events.count;
	s->faults = a->faults; s->early_irqs = a->early_irqs;
	s->last_error = a->last_error;
	spin_unlock_irqrestore(&a->lock, flags);
	return 0;
}
/* Control mutex held. synchronize/free run without the IRQ-shared lock. */
static int quiesce(struct owner_aproc_irq_linux *a, int detach)
{
	unsigned long flags;
	int rc;
	spin_lock_irqsave(&a->lock, flags);
	a->delivery_open = 0;
	owner_aproc_events_close(&a->events);
	if (!a->registered) { spin_unlock_irqrestore(&a->lock, flags); return 0; }
	mask_locked(a);
	spin_unlock_irqrestore(&a->lock, flags);
	synchronize_irq(OWNER_APROC_IRQ0);
	rc = a->board.drain(a->board.context);
	if (detach) free_irq(OWNER_APROC_IRQ0, a);
	spin_lock_irqsave(&a->lock, flags);
	if (rc) fault_locked(a, OWNER_IRQ_DRAIN_FAILED, -EIO);
	if (detach) a->registered = a->mask_held = 0;
	spin_unlock_irqrestore(&a->lock, flags);
	return rc ? -EIO : 0;
}
int owner_aproc_irq_disarm(struct owner_aproc_irq_linux *a)
{
	int rc;
	if (!a) return -EINVAL;
	mutex_lock(&a->control); rc = quiesce(a, 0); mutex_unlock(&a->control);
	return rc;
}
int owner_aproc_irq_detach(struct owner_aproc_irq_linux *a)
{
	int rc;
	if (!a) return -EINVAL;
	mutex_lock(&a->control); rc = quiesce(a, 1); mutex_unlock(&a->control);
	return rc;
}
