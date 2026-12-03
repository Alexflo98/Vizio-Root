/* Read-only MG186 clock-meter observations; no calibration or audio startup. */
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>

#if !defined(CONFIG_ARM) || !defined(CONFIG_ARCH_MT5886) || \
    !defined(CONFIG_MACH_MT5886) || defined(CONFIG_MT53XX_EMI)
#error "This diagnostic requires the pinned ARM32 MT5886 physical IO layout"
#endif

#define OWNER_METER_PHYSICAL 0xf000d0c0ul
#define OWNER_METER_BYTES 16u
#define OWNER_METER_COUNT_OFFSET 12u
#define OWNER_METER_SAMPLES 3u

static int __init owner_clock_status_init(void)
{
	void __iomem *meter;
	u32 before, count, after;
	unsigned int i;

	if (in_interrupt() || irqs_disabled())
		return -EWOULDBLOCK;
	meter = ioremap(OWNER_METER_PHYSICAL, OWNER_METER_BYTES);
	if (!meter)
		return -ENOMEM;
	pr_info("owner-clock-status: BEGIN read-only; no fresh measurement\n");
	for (i = 0; i < OWNER_METER_SAMPLES; ++i) {
		before = readl(meter);
		count = readl((u8 __iomem *)meter + OWNER_METER_COUNT_OFFSET);
		after = readl(meter);
		/* Other users may change the meter between reads. Equal control
		 * values do not establish atomicity or a newly measured count. */
		pr_info("owner-clock-status: sample=%u control_before=%08x counter=%u control_after=%08x\n",
			i, before, count, after);
	}
	iounmap(meter);
	pr_info("owner-clock-status: END 3 observations; no frequency/readiness claim\n");
	return 0;
}

static void __exit owner_clock_status_exit(void)
{
	/* The temporary mapping was already released by init. */
}

module_init(owner_clock_status_init);
module_exit(owner_clock_status_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Owner MG186 read-only clock-meter status diagnostic");
