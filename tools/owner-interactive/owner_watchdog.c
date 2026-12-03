// SPDX-License-Identifier: GPL-2.0
/* MG186 owner-kernel-only watchdog control module.
 *
 * Provides two strictly bounded operations for interactive owner-kernel
 * sessions via /sys/module/owner_watchdog/parameters/action:
 *   - "ping"   : refresh the verified PDWNC hardware watchdog to 45 seconds
 *                (never disables the watchdog; unattended sessions still reset)
 *   - "reboot" : trigger immediate PDWNC hardware watchdog reset back to stock
 *
 * No flash/eMMC, clock, power, or display writes are performed. Refuses to load
 * unless running on the zero-base owner kernel with /chosen/owner,display-test.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/spinlock.h>
#include <linux/string.h>

#if CONFIG_PHYS_OFFSET != 0
#error Build only against the zero-base owner kernel with relocated text
#endif

#define PDWNC_PHYS_BASE    0xf0028000UL
#define PDWNC_MAP_SIZE     0x200UL
#define PDWNC_WDT_CTRL     0x100U
#define PDWNC_WDT_COUNT    0x104U
#define WDT_TICKS_PER_SEC  0x01b00000U
#define WDT_REFRESH_SECS   45U
#define WDT_RELOAD_45S     (0x7fffffffU - WDT_TICKS_PER_SEC * WDT_REFRESH_SECS)
#define WDT_IMMEDIATE      0x7fff0000U

static void __iomem *wdt_map;
static DEFINE_SPINLOCK(wdt_lock);
static unsigned int ping_count;
static bool reboot_requested;

module_param_named(pings, ping_count, uint, 0444);
MODULE_PARM_DESC(pings, "Number of interactive watchdog refreshes accepted");

static int action_set(const char *val, const struct kernel_param *kp)
{
	unsigned long flags;
	size_t len;

	(void)kp;
	if (!wdt_map || !val)
		return -ENODEV;

	len = strlen(val);
	while (len > 0 && (val[len - 1] == '\n' || val[len - 1] == '\r'))
		--len;

	if (len == 4 && memcmp(val, "ping", 4) == 0) {
		spin_lock_irqsave(&wdt_lock, flags);
		if (!reboot_requested) {
			writel(WDT_RELOAD_45S, wdt_map + PDWNC_WDT_COUNT);
			writel(1U, wdt_map + PDWNC_WDT_CTRL);
			wmb();
			++ping_count;
		}
		spin_unlock_irqrestore(&wdt_lock, flags);
		return 0;
	}

	if (len == 6 && memcmp(val, "reboot", 6) == 0) {
		pr_emerg("owner_watchdog: controlled exit requested; resetting to stock\n");
		spin_lock_irqsave(&wdt_lock, flags);
		reboot_requested = true;
		writel(WDT_IMMEDIATE, wdt_map + PDWNC_WDT_COUNT);
		writel(1U, wdt_map + PDWNC_WDT_CTRL);
		wmb();
		spin_unlock_irqrestore(&wdt_lock, flags);
		return 0;
	}

	return -EINVAL;
}

static int action_get(char *buffer, const struct kernel_param *kp)
{
	(void)kp;
	return scnprintf(buffer, PAGE_SIZE, "%s\n",
			 reboot_requested ? "rebooting" : "armed");
}

static const struct kernel_param_ops action_ops = {
	.set = action_set,
	.get = action_get,
};
module_param_cb(action, &action_ops, NULL, 0600);
MODULE_PARM_DESC(action, "Write 'ping' (refresh 45s WDT) or 'reboot' (return to stock)");

static int __init owner_watchdog_init(void)
{
	struct device_node *chosen;

	chosen = of_find_node_by_path("/chosen");
	if (!chosen)
		return -ENODEV;
	if (!of_property_read_bool(chosen, "owner,display-test")) {
		of_node_put(chosen);
		pr_err("owner_watchdog: refusing to load outside owner kernel\n");
		return -EPERM;
	}
	of_node_put(chosen);

	wdt_map = ioremap(PDWNC_PHYS_BASE, PDWNC_MAP_SIZE);
	if (!wdt_map)
		return -ENOMEM;

	pr_info("owner_watchdog: ready (PDWNC 0x%08lx; hardware WDT remains armed)\n",
		PDWNC_PHYS_BASE);
	return 0;
}

static void __exit owner_watchdog_exit(void)
{
	if (wdt_map) {
		iounmap(wdt_map);
		wdt_map = NULL;
	}
}

module_init(owner_watchdog_init);
module_exit(owner_watchdog_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MG186 owner-kernel bounded watchdog keepalive and stock-return trigger");
