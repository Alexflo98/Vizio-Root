/* Owner-kernel 3.18 additions. No automatic registration or device action. */
#ifndef OWNER_IRQ_DRAIN_H
#define OWNER_IRQ_DRAIN_H
struct irq_data;

/* Process context, local IRQs enabled. Caller owns and serializes a successful
 * exclusive IRQF_NO_THREAD registration with exactly one disable, has closed
 * delivery and synchronized handlers, and keeps every hardware producer stopped
 * until the subsequent release. dev_id is the exact registered identity.
 *
 * The callback executes with local IRQs disabled and desc->lock held. It
 * must be bounded, non-sleeping, must not call genirq, and must clear/verify the
 * device and aggregate before invoking owner_gic_drain_pending(). Hardware and
 * descriptor lifetime/mapping/exclusion remain the caller's responsibility.
 * After ownership/state validation it explicitly masks through genirq: this
 * kernel's disable_irq can be lazy. The callback must verify the real mask.
 * Success cancels only this IRQ's Linux pending/replay and resend bitmap bit.
 * A running resend tasklet returns -EBUSY without waiting or invoking drain.
 * Other errors likewise leave software pending/replay untouched; callback
 * writes on a callback error cannot be rolled back. No enable or active clear.
 * This API does not prove that the device is held, muted or DMA-quiescent. */
int owner_irq_drain(unsigned int irq, void *dev_id,
	int (*drain)(struct irq_data *data, void *context), void *context);

/* Invoke only from the callback above, after source/aggregate are deasserted.
 * Uses the driver's own registered GIC and actual hwirq. Requires a disabled,
 * masked SPI whose GIC enable and active bits are clear. Clears only its pending
 * bit, then verifies pending/active/enable. Never clears an active interrupt.
 * -EAGAIN means pending reasserted/readback failed; no retry loop is hidden. */
int owner_gic_drain_pending(struct irq_data *data);
#endif
