#include "aproc_drain_linux.h"
#include "aproc_irq_linux.h"
#ifdef OWNER_AUDIO_IRQ_TEST
#include "tests/drain_platform.h"
#else
#include <linux/errno.h>
#include <linux/irq.h>
#include <linux/owner_irq_drain.h>
/* Exported by the exact MG186 platform core. Same exclusion as kernel BIM
 * enable/mask/ack paths; never substitute a driver-private lock. */
extern spinlock_t mt53xx_bim_lock;
#endif

static int held(struct owner_aproc_drain_linux *d)
{
	unsigned int control;
	int rc = d->quiescence.verify(d->quiescence.context);
	if (rc) return rc < 0 ? rc : -EBUSY;
	if (d->io.read(d->io.context, 0x8908, &control)) return -EIO;
	return (control & 3u) == 2u ? 0 : -EBUSY;
}

static int aggregate(struct owner_aproc_drain_linux *d, int clear)
{
	unsigned long flags;
	unsigned int pending;
	int rc = 0;
	spin_lock_irqsave(&mt53xx_bim_lock, flags);
	/* Target-only W1C, never a read/modify/write of the clear register. */
	if (clear && d->io.write(d->io.context, 0x8088, 1u << 26))
		rc = -EIO;
	else if (d->io.read(d->io.context, 0x8080, &pending))
		rc = -EIO;
	else if (pending & (1u << 26))
		rc = -EAGAIN;
	spin_unlock_irqrestore(&mt53xx_bim_lock, flags);
	return rc;
}

static int hardware_drain(struct irq_data *data, void *context)
{
	struct owner_aproc_drain_linux *d = context;
	int rc;
	if (!data || data->irq != OWNER_APROC_IRQ0) return -EINVAL;
	rc = held(d);
	if (rc) return rc;
	if (d->io.write(d->io.context, 0x81b8, 0x80)) return -EIO;
	rc = aggregate(d, 1);
	if (rc) return rc;
	rc = owner_gic_drain_pending(data);
	if (rc) return rc;
	/* Reassertion after controller clear invalidates this boundary. */
	rc = aggregate(d, 0);
	return rc ? rc : held(d);
}

int owner_aproc_drain_linux_init(struct owner_aproc_drain_linux *d,
	void *irq_dev_id, const struct owner_aproc_register_io *io,
	const struct owner_aproc_quiescence *quiescence)
{
	if (!d || !irq_dev_id || !io || !io->read || !io->write ||
	    !quiescence || !quiescence->verify) return -EINVAL;
	d->irq_dev_id = irq_dev_id;
	d->io = *io;
	d->quiescence = *quiescence;
	return 0;
}

int owner_aproc_drain_linux_run(void *context)
{
	struct owner_aproc_drain_linux *d = context;
	if (!d || !d->irq_dev_id || !d->io.read || !d->io.write ||
	    !d->quiescence.verify) return -EINVAL;
	return owner_irq_drain(OWNER_APROC_IRQ0, d->irq_dev_id, hardware_drain, d);
}
