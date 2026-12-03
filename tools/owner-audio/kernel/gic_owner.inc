/* Included at the end of the pinned drivers/irqchip/irq-gic.c. Keep private
 * GIC layout and controller locking here, never copied into the audio driver. */
#ifndef OWNER_DRAIN_TEST
#include <linux/owner_irq_drain.h>
#endif

int owner_gic_drain_pending(struct irq_data *data)
{
	struct gic_chip_data *gic = NULL;
	void __iomem *base;
	unsigned int i, hw, word;
	unsigned long flags;
	u32 bit;
	int rc;
	if (!data || !irqd_irq_disabled(data) || !irqd_irq_masked(data))
		return -EINVAL;
	/* Validate provenance before dereferencing chip_data. MTK replaces the
	 * chip callbacks but preserves this GIC mapping and irq_data.hwirq. */
	for (i = 0; i < MAX_GIC_NR; ++i)
		if (irq_data_get_irq_chip_data(data) == &gic_data[i]) {
			gic = &gic_data[i];
			break;
		}
	if (!gic || !gic->domain || data->domain != gic->domain)
		return -ENODEV;
	hw = gic_irq(data);
	if (hw < 32 || hw >= 1020 || hw >= gic->gic_irqs)
		return -EINVAL;
	base = gic_data_dist_base(gic);
	if (!base) return -ENODEV;
	word = (hw / 32) * 4;
	bit = 1u << (hw % 32);
	raw_spin_lock_irqsave(&irq_controller_lock, flags);
	if ((readl(base + GIC_DIST_ENABLE_SET + word) & bit) ||
	    (readl(base + GIC_DIST_ACTIVE_SET + word) & bit)) {
		rc = -EBUSY;
		goto out;
	}
	/* Ordered IO and readback, not an EOI or active clear. Source shutdown
	 * must precede this write; an asserted level can immediately repend. */
	writel(bit, base + GIC_DIST_PENDING_CLEAR + word);
	if ((readl(base + GIC_DIST_PENDING_SET + word) & bit) ||
	    (readl(base + GIC_DIST_ACTIVE_SET + word) & bit) ||
	    (readl(base + GIC_DIST_ENABLE_SET + word) & bit))
		rc = -EAGAIN;
	else
		rc = 0;
out:
	raw_spin_unlock_irqrestore(&irq_controller_lock, flags);
	return rc;
}
EXPORT_SYMBOL_GPL(owner_gic_drain_pending);
