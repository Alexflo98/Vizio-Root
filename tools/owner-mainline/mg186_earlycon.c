// SPDX-License-Identifier: GPL-2.0
/*
 * MG186 (Vizio V505-G9 / MT5886) Mainline Linux 6.x early bring-up support:
 *   1. earlycon=mg186,0xf000c000 : bounded-poll TX console for Renode & UART0
 *   2. ownerlog=0x<phys>         : 64 KiB DRAM ring-buffer console (OLOG magic,
 *      binary-compatible with collect_ram_log.py / read_ram_cached on stock)
 *   3. PDWNC hardware watchdog   : /sys/module/mg186_earlycon/parameters/action
 *      accepts "ping" (reload 45s WDT) or "reboot" (immediate reset to stock),
 *      plus Linux restart_handler so `reboot` returns cleanly to stock Vizio.
 *
 * Strictly zero flash/eMMC access. Never disables the PDWNC hardware watchdog.
 */

#include <linux/clockchips.h>
#include <linux/console.h>
#include <linux/delay.h>
#include <linux/init.h>
#ifdef CONFIG_INPUT
#include <linux/input.h>
#include <linux/jiffies.h>
#endif
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/memblock.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/reboot.h>
#include <linux/serial_core.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <asm/cacheflush.h>
#include <asm/smp.h>
#include <asm/smp_plat.h>

/* ---------------- 1. Bounded-poll MT5886 UART0 earlycon ---------------- */

#define MG186_UART_DATA   0x00
#define MG186_UART_STAT   0x04
#define MG186_UART_TXRDY  0x02

static void mg186_putc(struct uart_port *port, unsigned char c)
{
	unsigned int loops = 4096;

	while (loops-- && !(readl_relaxed(port->membase + MG186_UART_STAT) & MG186_UART_TXRDY))
		cpu_relax();
	writel_relaxed(c, port->membase + MG186_UART_DATA);
}

static void mg186_earlycon_write(struct console *con, const char *s, unsigned int n)
{
	struct earlycon_device *dev = con->data;

	uart_console_write(&dev->port, s, n, mg186_putc);
}

static int __init mg186_earlycon_setup(struct earlycon_device *dev, const char *opt)
{
	(void)opt;
	if (!dev->port.membase)
		return -ENODEV;
	dev->con->write = mg186_earlycon_write;
	return 0;
}
EARLYCON_DECLARE(mg186, mg186_earlycon_setup);
OF_EARLYCON_DECLARE(mg186, "mediatek,mg186-uart", mg186_earlycon_setup);

/* ---------------- 2. 64 KiB DRAM boot-log ring buffer ---------------- */

#define OWNER_LOG_SIZE   (64 * 1024)
#define OWNER_LOG_MAGIC  0x474f4c4fU /* 'OLOG' */

struct owner_log {
	u32 magic;
	u32 stage;
	u32 used;
	u32 wraps;
	char text[OWNER_LOG_SIZE - 16];
};

static unsigned long owner_log_phys;
static struct owner_log *owner_log_buf;
static DEFINE_SPINLOCK(owner_log_lock);

static void owner_log_flush(void *addr, size_t len)
{
	unsigned long p = (unsigned long)addr & ~31UL;
	unsigned long end = (unsigned long)addr + len;

	/* Clean & invalidate by MVA to PoC (proven required on MG186 Cortex-A53). */
	for (; p < end; p += 32UL)
		asm volatile("mcr p15, 0, %0, c7, c14, 1" : : "r"(p) : "memory");
	dsb(sy);
}

static int __init owner_log_param(char *value)
{
	char *end;
	unsigned long addr = memparse(value, &end);

	if (*end || addr < 0x00800000UL || addr >= 0x4af00000UL ||
	    (addr & (OWNER_LOG_SIZE - 1)))
		return -EINVAL;

	/* Reserve if inside System RAM so Linux never reuses the log buffer. */
	if (memblock_is_region_memory(addr, OWNER_LOG_SIZE))
		memblock_reserve(addr, OWNER_LOG_SIZE);

	owner_log_phys = addr;
	return 0;
}
early_param("ownerlog", owner_log_param);

static void owner_log_write(struct console *con, const char *text, unsigned int length)
{
	unsigned long flags;
	unsigned int i;

	(void)con;
	if (!owner_log_buf)
		return;

	spin_lock_irqsave(&owner_log_lock, flags);
	for (i = 0; i < length; ++i) {
		owner_log_buf->text[owner_log_buf->used++] = text[i];
		if (owner_log_buf->used >= sizeof(owner_log_buf->text)) {
			owner_log_buf->used = 0;
			owner_log_buf->wraps++;
		}
	}
	owner_log_flush(owner_log_buf, OWNER_LOG_SIZE);
	spin_unlock_irqrestore(&owner_log_lock, flags);
}

static struct console owner_log_console = {
	.name  = "ownerlog",
	.write = owner_log_write,
	.flags = CON_PRINTBUFFER | CON_ENABLED | CON_ANYTIME,
	.index = -1,
};

static int __init mg186_owner_bootlog_init(void)
{
	if (!owner_log_phys)
		return 0;

	/*
	 * On ARM32, memremap/ioremap rejects pfn_valid() lowmem System RAM.
	 * Use the direct linear map __va() when inside lowmem System RAM (the
	 * real-TV case: 0x10000000..0x1f000000), and fall back to memremap()
	 * when outside System RAM (e.g. reserved outside /memory in Renode).
	 */
	if (memblock_is_region_memory(owner_log_phys, OWNER_LOG_SIZE) &&
	    owner_log_phys >= PHYS_OFFSET &&
	    owner_log_phys + OWNER_LOG_SIZE <= __pa(high_memory)) {
		owner_log_buf = __va(owner_log_phys);
	} else {
		owner_log_buf = memremap(owner_log_phys, OWNER_LOG_SIZE, MEMREMAP_WB);
	}
	if (!owner_log_buf) {
		pr_err("mg186_bootlog: failed to map 0x%08lx\n", owner_log_phys);
		return -ENOMEM;
	}

	memset(owner_log_buf, 0, OWNER_LOG_SIZE);
	owner_log_buf->magic = OWNER_LOG_MAGIC;
	owner_log_buf->stage = 60; /* Mainline 6.x kernel console active */
	owner_log_flush(owner_log_buf, OWNER_LOG_SIZE);

	register_console(&owner_log_console);
	pr_info("mg186_bootlog: mainline 6.x DRAM console active at 0x%08lx\n",
		owner_log_phys);
	return 0;
}
early_initcall(mg186_owner_bootlog_init);

/* ---------------- 3. Bounded PDWNC watchdog & stock reboot ---------------- */
/*
 * Verified live on MG186 (Vizio V505-G9 / MT5886):
 *   - PDWNC_WDT_CTRL  (+0x100): byte 0 = WDT0 enable, byte 1 = WDT1 enable.
 *   - PDWNC_WDT_COUNT (+0x104): 32-bit UP counter clocked at 24.000 MHz that
 *     triggers a full SoC reset upon overflowing 0xffffffff -> 0x00000000.
 *   - Updating +0x104 requires clearing WDT0 enable (+0x100 = 0) briefly,
 *     writing the new counter value, and immediately re-enabling (+0x100 = 1).
 *   - Stock mtk_mod leaves WDT0 near 0xf8000000 (~5.6s left); mg186_pdwnc_init
 *     immediately reloads it to a full bounded 45s window (never disabling WDT).
 */
#define PDWNC_PHYS_BASE    0xf0028000UL
#define PDWNC_MAP_SIZE     0x200UL
#define PDWNC_WDT_CTRL     0x100U
#define PDWNC_WDT_COUNT    0x104U
#define WDT_TICKS_PER_SEC  24000000U
#define WDT_REFRESH_SECS   45U
#define WDT_RELOAD_45S     (0xffffffffU - WDT_TICKS_PER_SEC * WDT_REFRESH_SECS)
#define WDT_IMMEDIATE      0xffff0000U

static void __iomem *pdwnc_wdt_map;
static DEFINE_SPINLOCK(pdwnc_wdt_lock);
static unsigned int wdt_pings;
static bool wdt_rebooting;

static void mg186_pdwnc_program_locked(u32 count)
{
	writel(0U, pdwnc_wdt_map + PDWNC_WDT_CTRL);
	wmb();
	writel(count, pdwnc_wdt_map + PDWNC_WDT_COUNT);
	wmb();
	writel(1U, pdwnc_wdt_map + PDWNC_WDT_CTRL);
	wmb();
}

module_param_named(pings, wdt_pings, uint, 0444);
MODULE_PARM_DESC(pings, "Number of PDWNC 45s watchdog refreshes accepted");

static int pdwnc_action_set(const char *val, const struct kernel_param *kp)
{
	unsigned long flags;
	size_t len;

	(void)kp;
	if (!pdwnc_wdt_map || !val)
		return -ENODEV;

	len = strlen(val);
	while (len > 0 && (val[len - 1] == '\n' || val[len - 1] == '\r'))
		--len;

	if (len == 4 && memcmp(val, "ping", 4) == 0) {
		spin_lock_irqsave(&pdwnc_wdt_lock, flags);
		if (!wdt_rebooting) {
			mg186_pdwnc_program_locked(WDT_RELOAD_45S);
			++wdt_pings;
		}
		spin_unlock_irqrestore(&pdwnc_wdt_lock, flags);
		return 0;
	}

	if (len == 6 && memcmp(val, "reboot", 6) == 0) {
		pr_emerg("mg186_pdwnc: immediate watchdog reset back to stock requested\n");
		spin_lock_irqsave(&pdwnc_wdt_lock, flags);
		wdt_rebooting = true;
		mg186_pdwnc_program_locked(WDT_IMMEDIATE);
		spin_unlock_irqrestore(&pdwnc_wdt_lock, flags);
		return 0;
	}

	return -EINVAL;
}

static int pdwnc_action_get(char *buffer, const struct kernel_param *kp)
{
	(void)kp;
	return scnprintf(buffer, PAGE_SIZE, "%s\n",
			 wdt_rebooting ? "rebooting" : "armed");
}

static const struct kernel_param_ops pdwnc_action_ops = {
	.set = pdwnc_action_set,
	.get = pdwnc_action_get,
};
module_param_cb(action, &pdwnc_action_ops, NULL, 0600);
MODULE_PARM_DESC(action, "Write 'ping' (reload 45s WDT) or 'reboot' (return to stock)");

static int mg186_pdwnc_restart(struct notifier_block *nb, unsigned long mode, void *cmd)
{
	(void)nb;
	(void)mode;
	(void)cmd;
	if (pdwnc_wdt_map)
		mg186_pdwnc_program_locked(WDT_IMMEDIATE);
	return NOTIFY_DONE;
}

static struct notifier_block mg186_restart_nb = {
	.notifier_call = mg186_pdwnc_restart,
	.priority = 200,
};

static int __init mg186_pdwnc_init(void)
{
	unsigned long flags;
	u32 before, after, ctl;

	if (!of_machine_is_compatible("mediatek,mt5886") &&
	    !of_machine_is_compatible("mediatek,mt53xx"))
		return 0;

	pdwnc_wdt_map = ioremap(PDWNC_PHYS_BASE, PDWNC_MAP_SIZE);
	if (!pdwnc_wdt_map)
		return -ENOMEM;

	before = readl_relaxed(pdwnc_wdt_map + PDWNC_WDT_COUNT);
	if (owner_log_phys) {
		/*
		 * Reload WDT0 to a clean 45s window immediately after boot
		 * (stock mtk_mod leaves ~5.6s on WDT0 across warm handoff).
		 */
		spin_lock_irqsave(&pdwnc_wdt_lock, flags);
		mg186_pdwnc_program_locked(WDT_RELOAD_45S);
		spin_unlock_irqrestore(&pdwnc_wdt_lock, flags);
	}
	after = readl_relaxed(pdwnc_wdt_map + PDWNC_WDT_COUNT);
	ctl = readl_relaxed(pdwnc_wdt_map + PDWNC_WDT_CTRL);

	register_restart_handler(&mg186_restart_nb);
	pr_info("mg186_pdwnc: watchdog ready (0x%08lx ctl=0x%08x wdt0 0x%08x->0x%08x)\n",
		PDWNC_PHYS_BASE, ctl, before, after);
	return 0;
}
arch_initcall(mg186_pdwnc_init);

/* ---------------- 4. MT53xx / MG186 BIM Timer 0 clockevent ---------------- */
/*
 * Matches stock MT5886 hardware and Renode Mg186Timer (0xf0008000, SPI 75, 24 MHz):
 *   +0x60 : compare value
 *   +0x64 : free-running 24 MHz counter low 32 bits
 *   +0x78 : control (bit 0 = enable oneshot)
 *   +0x84 : interrupt mask
 *   +0x88 : BIM IRQ clear (bit 11 = Timer 0)
 *   +0x1b8: Timer 0 IRQ clear (bit 0)
 */
#define MT53XX_TMR_CMP    0x60
#define MT53XX_TMR_CNT    0x64
#define MT53XX_TMR_CTRL   0x78
#define MT53XX_TMR_IMSK   0x84
#define MT53XX_TMR_ICLR   0x88
#define MT53XX_TMR_T0CLR  0x1b8

static void __iomem *mt53xx_tmr_base;

static int mt53xx_tmr_set_next_event(unsigned long delta,
				     struct clock_event_device *evt)
{
	u32 now;

	(void)evt;
	if (!mt53xx_tmr_base)
		return -ENODEV;
	if (delta < 24)
		delta = 24;
	writel_relaxed(0, mt53xx_tmr_base + MT53XX_TMR_CTRL);
	now = readl_relaxed(mt53xx_tmr_base + MT53XX_TMR_CNT);
	writel_relaxed(now + (u32)delta, mt53xx_tmr_base + MT53XX_TMR_CMP);
	writel_relaxed(1, mt53xx_tmr_base + MT53XX_TMR_CTRL);
	return 0;
}

static int mt53xx_tmr_shutdown(struct clock_event_device *evt)
{
	(void)evt;
	if (mt53xx_tmr_base)
		writel_relaxed(0, mt53xx_tmr_base + MT53XX_TMR_CTRL);
	return 0;
}

static struct clock_event_device mt53xx_tmr_evt = {
	.name               = "mt53xx_timer0",
	.features           = CLOCK_EVT_FEAT_ONESHOT,
	.rating             = 350,
	.set_next_event     = mt53xx_tmr_set_next_event,
	.set_state_shutdown = mt53xx_tmr_shutdown,
	.set_state_oneshot  = mt53xx_tmr_shutdown,
};

static irqreturn_t mt53xx_tmr_irq(int irq, void *dev_id)
{
	struct clock_event_device *evt = dev_id;

	(void)irq;
	writel_relaxed(0, mt53xx_tmr_base + MT53XX_TMR_CTRL);
	writel_relaxed(1U << 11, mt53xx_tmr_base + MT53XX_TMR_ICLR);
	writel_relaxed(1U, mt53xx_tmr_base + MT53XX_TMR_T0CLR);
	if (evt->event_handler)
		evt->event_handler(evt);
	return IRQ_HANDLED;
}

static int __init mt53xx_timer_of_init(struct device_node *np)
{
	u32 freq = 24000000;
	int irq, ret;

	mt53xx_tmr_base = of_iomap(np, 0);
	if (!mt53xx_tmr_base)
		return -ENOMEM;

	of_property_read_u32(np, "clock-frequency", &freq);
	irq = irq_of_parse_and_map(np, 0);
	if (!irq) {
		pr_err("mt53xx_timer0: failed to map IRQ\n");
		return -EINVAL;
	}

	writel_relaxed(0, mt53xx_tmr_base + MT53XX_TMR_CTRL);
	writel_relaxed(1U << 11, mt53xx_tmr_base + MT53XX_TMR_ICLR);
	writel_relaxed(1U, mt53xx_tmr_base + MT53XX_TMR_T0CLR);
	writel_relaxed(readl_relaxed(mt53xx_tmr_base + MT53XX_TMR_IMSK) | (1U << 11),
		       mt53xx_tmr_base + MT53XX_TMR_IMSK);

	ret = request_irq(irq, mt53xx_tmr_irq, IRQF_TIMER | IRQF_IRQPOLL,
			  "mt53xx_timer0", &mt53xx_tmr_evt);
	if (ret) {
		pr_err("mt53xx_timer0: request_irq(%d) failed: %d\n", irq, ret);
		return ret;
	}

	mt53xx_tmr_evt.cpumask = cpumask_of(0);
	mt53xx_tmr_evt.irq = irq;
	clockevents_config_and_register(&mt53xx_tmr_evt, freq, 24, 0x7fffffffUL);
	pr_info("mt53xx_timer0: registered @ %u Hz (irq=%d)\n", freq, irq);
	return 0;
}
TIMER_OF_DECLARE(mg186_mt53xx_timer, "mediatek,mt53xx-system-timer",
		 mt53xx_timer_of_init);

/* ---------------- 5. Hardware Backlight PWM (0xf0029100/0xf0029110) ---------------- */
/*
 * Decoded from stock DRVCUST_SetBLPwmDuty_C (0xbfb07798):
 *   ch0 = 0xf0029100, ch1 = 0xf0029110
 *   value = ((duty << 4) | 0x40000001U), duty in 0..1025 (0 = off, 1025 = 100%).
 * Read-only at boot; hardware is only written when the owner explicitly writes
 * /sys/module/mg186_earlycon/parameters/backlight.
 */
#define MG186_PWM_PHYS_BASE  0xf0029100UL
#define MG186_PWM_MAP_SIZE   0x100UL
#define MG186_PWM_CH0        0x00U
#define MG186_PWM_CH1        0x10U
#define MG186_PWM_ENABLE     0x40000001U

static void __iomem *mg186_pwm_map;

static int mg186_backlight_set(const char *val, const struct kernel_param *kp)
{
	unsigned int duty;
	u32 regval;
	int ret;

	(void)kp;
	if (!mg186_pwm_map || !val)
		return -ENODEV;
	ret = kstrtouint(val, 0, &duty);
	if (ret)
		return ret;
	if (duty > 1025U)
		duty = 1025U;

	regval = (duty << 4) | MG186_PWM_ENABLE;
	writel(regval, mg186_pwm_map + MG186_PWM_CH0);
	writel(regval, mg186_pwm_map + MG186_PWM_CH1);
	wmb();
	pr_info("mg186_bl: set hardware backlight PWM duty=%u (reg=0x%08x)\n",
		duty, regval);
	return 0;
}

static int mg186_backlight_get(char *buffer, const struct kernel_param *kp)
{
	u32 ch0;

	(void)kp;
	if (!mg186_pwm_map)
		return scnprintf(buffer, PAGE_SIZE, "unmapped\n");
	ch0 = readl(mg186_pwm_map + MG186_PWM_CH0);
	return scnprintf(buffer, PAGE_SIZE, "%u (raw=0x%08x)\n",
			 (ch0 >> 4) & 0x7ffU, ch0);
}

static const struct kernel_param_ops mg186_backlight_ops = {
	.set = mg186_backlight_set,
	.get = mg186_backlight_get,
};
module_param_cb(backlight, &mg186_backlight_ops, NULL, 0600);
MODULE_PARM_DESC(backlight, "Hardware LED backlight PWM duty (0..1025; 0=off, 1025=100%)");

static int __init mg186_backlight_init(void)
{
	if (!of_machine_is_compatible("mediatek,mt5886") &&
	    !of_machine_is_compatible("mediatek,mt53xx"))
		return 0;

	mg186_pwm_map = ioremap(MG186_PWM_PHYS_BASE, MG186_PWM_MAP_SIZE);
	if (!mg186_pwm_map)
		return -ENOMEM;

	pr_info("mg186_bl: hardware backlight PWM ready (0x%08lx, ch0=0x%08x)\n",
		MG186_PWM_PHYS_BASE, readl(mg186_pwm_map + MG186_PWM_CH0));
	return 0;
}
arch_initcall(mg186_backlight_init);

/* ---------------- 5b. Mali-450 MP4 GPU clock & warm-handoff MMU reset ---------------- */
/*
 * Verified live on Vizio V505-G9 (MT5886 / MG186):
 *   - 0xf000d3d4 = 0x1 enables the CKGEN Mali-450 clock (already 1 on warm handoff).
 *   - 0xf010006c reads 0x0d070000 (ARM Mali-450 r0p0).
 *   - Stock mali.ko leaves gpmmu (0xf0103000) and ppmmu0..3 (0xf0104000..0xf0107000)
 *     in PAGING_ENABLED state (STATUS=0x80000019), which locks DTE_ADDR read-only
 *     and causes upstream lima's initial DTE write test (0xCAFEBABE -> 0xCAFEB000)
 *     to fail with -EIO. Issuing LIMA_MMU_COMMAND_HARD_RESET (0x06 -> +0x08) to
 *     each MMU clears paging and restores DTE_ADDR=0 cleanly before lima probes.
 * Runs only when /soc/gpu@f0100000 is enabled in DT (--enable-mali).
 */
#define MG186_MALI_PHYS_BASE    0xf0100000UL
#define MG186_MALI_MAP_SIZE     0x18000UL
#define MG186_MALI_GP_VERSION   0x0006cU
#define MG186_MALI_MMU_DTE      0x0000U
#define MG186_MALI_MMU_STATUS   0x0004U
#define MG186_MALI_MMU_CMD      0x0008U
#define MG186_MALI_MMU_INT_MASK 0x001cU
#define MG186_MALI_MMU_RESET    0x0006U

static int __init mg186_mali_clk_init(void)
{
	static const u32 mmu_offs[] = {
		0x03000U, 0x04000U, 0x05000U, 0x06000U, 0x07000U,
	};
	struct device_node *np;
	void __iomem *ckgen, *mali;
	u32 gp_ver, dte_before, stat_before, dte_after, stat_after;
	unsigned int i, t;

	np = of_find_compatible_node(NULL, NULL, "mediatek,mt5886-mali");
	if (!np)
		return 0;
	if (!of_device_is_available(np)) {
		of_node_put(np);
		return 0;
	}
	of_node_put(np);

	ckgen = ioremap(0xf000d3d4UL, 4);
	mali = ioremap(MG186_MALI_PHYS_BASE, MG186_MALI_MAP_SIZE);
	if (!ckgen || !mali) {
		if (ckgen)
			iounmap(ckgen);
		if (mali)
			iounmap(mali);
		return -ENOMEM;
	}

	if (!(readl(ckgen) & 1U)) {
		writel(1U, ckgen);
		dsb(st);
		udelay(50);
	}

	gp_ver = readl(mali + MG186_MALI_GP_VERSION);
	dte_before = readl(mali + 0x03000U + MG186_MALI_MMU_DTE);
	stat_before = readl(mali + 0x03000U + MG186_MALI_MMU_STATUS);

	for (i = 0; i < ARRAY_SIZE(mmu_offs); ++i) {
		void __iomem *mmu = mali + mmu_offs[i];

		writel(0U, mmu + MG186_MALI_MMU_INT_MASK);
		writel(MG186_MALI_MMU_RESET, mmu + MG186_MALI_MMU_CMD);
		writel(MG186_MALI_MMU_RESET, mmu + MG186_MALI_MMU_CMD);
		for (t = 0; t < 100U; ++t) {
			if (readl(mmu + MG186_MALI_MMU_DTE) == 0U)
				break;
			udelay(2);
		}
	}

	dte_after = readl(mali + 0x03000U + MG186_MALI_MMU_DTE);
	stat_after = readl(mali + 0x03000U + MG186_MALI_MMU_STATUS);

	iounmap(ckgen);
	iounmap(mali);
	pr_info("mg186_mali: gp_ver=0x%08x gpmmu dte 0x%08x->0x%08x stat 0x%08x->0x%08x\n",
		gp_ver, dte_before, dte_after, stat_before, stat_after);
	return 0;
}
arch_initcall(mg186_mali_clk_init);

/* ---------------- 6. 4-Core Cortex-A53 SMP (BIM 0xf0008000) ---------------- */
#ifdef CONFIG_SMP
#define MG186_BIM_PHYS_BASE   0xf0008000UL
#define MG186_BIM_MAP_SIZE    0x1000UL
#define MG186_BIM_BOOT_MAGIC  0x068U
#define MG186_BIM_BOOT_ADDR   0x188U
#define MG186_BOOT_KEY        0xffffb007U

static void __iomem *mg186_bim_smp_base;

static void mg186_bim_set(u32 off, u32 bits)
{
	u32 v = readl_relaxed(mg186_bim_smp_base + off);

	writel_relaxed(v | bits, mg186_bim_smp_base + off);
}

static void mg186_bim_clr(u32 off, u32 bits)
{
	u32 v = readl_relaxed(mg186_bim_smp_base + off);

	writel_relaxed(v & ~bits, mg186_bim_smp_base + off);
}

static bool mg186_bim_wait_set(u32 off, u32 bits)
{
	unsigned int i;

	for (i = 0; i < 5000U; ++i) {
		if (readl_relaxed(mg186_bim_smp_base + off) & bits)
			return true;
		udelay(2);
	}
	return false;
}

static bool mg186_bim_wait_clr(u32 off, u32 bits)
{
	unsigned int i;

	for (i = 0; i < 5000U; ++i) {
		if (!(readl_relaxed(mg186_bim_smp_base + off) & bits))
			return true;
		udelay(2);
	}
	return false;
}

static u32 mg186_read_ca53_cpuectlr_lo(void)
{
	u32 midr, lo = 0, hi = 0;

	asm volatile("mrc p15, 0, %0, c0, c0, 0" : "=r"(midr));
	if ((midr & 0xff00fff0U) == 0x4100d030U)
		asm volatile("mrrc p15, 1, %0, %1, c15" : "=r"(lo), "=r"(hi));
	return lo;
}

static void __init mg186_smp_prepare_cpus(unsigned int max_cpus)
{
	(void)max_cpus;
	mg186_bim_smp_base = ioremap(MG186_BIM_PHYS_BASE, MG186_BIM_MAP_SIZE);
	if (!mg186_bim_smp_base) {
		pr_err("mg186_smp: failed to ioremap BIM 0x%08lx\n",
		       MG186_BIM_PHYS_BASE);
		return;
	}

	/*
	 * Do NOT write MG186_BOOT_KEY (0xffffb007) here: secondary_data is not
	 * populated yet, and any core parked in the BootROM pen would jump
	 * prematurely before smp_boot_secondary() sets up its stack/pgdir.
	 */
	pr_info("mg186_smp: BIM mapped at 0x%08lx (entry=0x%08x cpu0_ectlr=0x%08x)\n",
		MG186_BIM_PHYS_BASE, (u32)__pa_symbol(secondary_startup_arm),
		mg186_read_ca53_cpuectlr_lo());
}

static void mg186_smp_secondary_init(unsigned int cpu)
{
	pr_info("mg186_smp: CPU%u secondary_init ectlr=0x%08x\n",
		cpu, mg186_read_ca53_cpuectlr_lo());
}

static int mg186_smp_boot_secondary(unsigned int cpu, struct task_struct *idle)
{
	unsigned int phys_cpu = cpu_logical_map(cpu);
	u32 off, before, after;
	bool ok1 = true, ok2 = true, ok3 = true;

	(void)idle;
	if (!mg186_bim_smp_base || phys_cpu == 0 || phys_cpu > 3)
		return -EINVAL;

	/*
	 * Power-on sequence decoded from stock mt53xx_cpu_boot (0xc04027b8)
	 * -> 0xc0020650: per-core BIM power register at (phys_cpu + 0x101) << 2
	 * (CPU1=0x408, CPU2=0x40c, CPU3=0x410). Skip power-on if PWR_ACK
	 * bits (0x300) are already asserted.
	 */
	off = (phys_cpu + 0x101U) << 2;
	before = readl_relaxed(mg186_bim_smp_base + off);

	writel_relaxed((u32)__pa_symbol(secondary_startup_arm),
		       mg186_bim_smp_base + MG186_BIM_BOOT_ADDR);
	dsb(sy);

	if ((before & 0x300U) != 0x300U) {
		mg186_bim_set(off, 0x40U);
		udelay(50);
		ok1 = mg186_bim_wait_set(off, 0x100U);

		mg186_bim_set(off, 0x80U);
		udelay(50);
		ok2 = mg186_bim_wait_set(off, 0x200U);

		mg186_bim_clr(off, 0xc00U);
		udelay(50);

		mg186_bim_clr(off, 0x01U);
		udelay(50);
		ok3 = mg186_bim_wait_clr(off, 0x08U);

		mg186_bim_clr(off, 0x04U);
		udelay(50);

		mg186_bim_clr(off, 0x10U);
		udelay(50);

		mg186_bim_clr(off, 0x20U);
		dsb(sy);
	}

	writel_relaxed(MG186_BOOT_KEY,
		       mg186_bim_smp_base + MG186_BIM_BOOT_MAGIC);
	dsb(sy);

	after = readl_relaxed(mg186_bim_smp_base + off);
	pr_info("mg186_smp: CPU%u (phys=%u) bim+0x%03x 0x%08x->0x%08x ack=%d/%d/%d\n",
		cpu, phys_cpu, off, before, after, ok1, ok2, ok3);

	sev();
	arch_send_wakeup_ipi_mask(cpumask_of(cpu));
	return 0;
}

static const struct smp_operations mg186_smp_ops __initconst = {
	.smp_prepare_cpus   = mg186_smp_prepare_cpus,
	.smp_secondary_init = mg186_smp_secondary_init,
	.smp_boot_secondary = mg186_smp_boot_secondary,
};
CPU_METHOD_OF_DECLARE(mg186_smp, "mediatek,mt5886-smp", &mg186_smp_ops);
#endif /* CONFIG_SMP */

/* ---------------- 7. Native Vizio NEC IR Remote (/dev/input/event0) ---------------- */
#ifdef CONFIG_INPUT
#define MG186_PDWNC_INTSTA   0x040U
#define MG186_PDWNC_INTEN    0x044U
#define MG186_PDWNC_INTCLR   0x048U
#define MG186_PDWNC_IR_BIT   0x2000U
#define MG186_IR_CNT         0x000U
#define MG186_IR_DATA0       0x004U
#define MG186_IR_CLR         0x018U

struct mg186_ir_keymap {
	u8 cmd;
	u16 keycode;
};

static const struct mg186_ir_keymap mg186_vizio_keys[] = {
	{ 0x08, KEY_POWER },
	{ 0x45, KEY_UP },
	{ 0x46, KEY_DOWN },
	{ 0x47, KEY_LEFT },
	{ 0x48, KEY_RIGHT },
	{ 0x44, KEY_ENTER },
	{ 0x28, KEY_BACK },
	{ 0x2f, KEY_ESC },
	{ 0x43, KEY_HOMEPAGE },
	{ 0x00, KEY_CHANNELUP },
	{ 0x01, KEY_CHANNELDOWN },
	{ 0x02, KEY_VOLUMEUP },
	{ 0x03, KEY_VOLUMEDOWN },
	{ 0x09, KEY_MUTE },
	{ 0xaa, KEY_INFO },
};

static void __iomem *mg186_ir_base;
static void __iomem *mg186_ir_int_base;
static struct input_dev *mg186_ir_dev;
static unsigned long mg186_ir_last_jiffies;

static irqreturn_t mg186_ir_irq(int irq, void *dev_id)
{
	u32 intsta, cnt, raw;
	u8 addr, naddr, cmd, ncmd;
	unsigned int i;

	(void)irq;
	(void)dev_id;
	if (!mg186_ir_base || !mg186_ir_int_base)
		return IRQ_NONE;

	intsta = readl_relaxed(mg186_ir_int_base + MG186_PDWNC_INTSTA);
	if (!(intsta & MG186_PDWNC_IR_BIT))
		return IRQ_NONE;

	cnt = readl_relaxed(mg186_ir_base + MG186_IR_CNT) & 0xffU;
	raw = readl_relaxed(mg186_ir_base + MG186_IR_DATA0);
	writel_relaxed(1U, mg186_ir_base + MG186_IR_CLR);
	writel_relaxed(MG186_PDWNC_IR_BIT, mg186_ir_int_base + MG186_PDWNC_INTCLR);

	if (cnt < 32U || raw == 0U)
		return IRQ_HANDLED;
	if (time_before(jiffies, mg186_ir_last_jiffies + msecs_to_jiffies(200)))
		return IRQ_HANDLED;

	addr  = raw & 0xffU;
	naddr = (raw >> 8) & 0xffU;
	cmd   = (raw >> 16) & 0xffU;
	ncmd  = (raw >> 24) & 0xffU;
	if (((addr ^ naddr) != 0xffU) || ((cmd ^ ncmd) != 0xffU) || addr != 0x04U)
		return IRQ_HANDLED;

	mg186_ir_last_jiffies = jiffies;
	for (i = 0; i < ARRAY_SIZE(mg186_vizio_keys); ++i) {
		if (mg186_vizio_keys[i].cmd == cmd) {
			u16 kc = mg186_vizio_keys[i].keycode;

			input_report_key(mg186_ir_dev, kc, 1);
			input_sync(mg186_ir_dev);
			input_report_key(mg186_ir_dev, kc, 0);
			input_sync(mg186_ir_dev);
			pr_info("mg186_ir: Vizio NEC cmd=0x%02x -> key=%u\n", cmd, kc);
			break;
		}
	}
	return IRQ_HANDLED;
}

static int __init mg186_ir_init(void)
{
	struct device_node *np;
	unsigned int i;
	int irq, ret;

	np = of_find_compatible_node(NULL, NULL, "mediatek,mt5886-ir");
	if (!np)
		return 0;
	if (!of_device_is_available(np)) {
		of_node_put(np);
		return 0;
	}

	mg186_ir_base = of_iomap(np, 0);
	mg186_ir_int_base = of_iomap(np, 1);
	irq = irq_of_parse_and_map(np, 0);
	of_node_put(np);
	if (!mg186_ir_base || !mg186_ir_int_base || !irq) {
		pr_err("mg186_ir: failed to map MMIO or IRQ\n");
		return -ENODEV;
	}

	mg186_ir_dev = input_allocate_device();
	if (!mg186_ir_dev)
		return -ENOMEM;

	mg186_ir_dev->name = "Vizio MG186 IR Remote";
	mg186_ir_dev->phys = "pdwnc-irrx/input0";
	mg186_ir_dev->id.bustype = BUS_HOST;
	set_bit(EV_KEY, mg186_ir_dev->evbit);
	for (i = 0; i < ARRAY_SIZE(mg186_vizio_keys); ++i)
		set_bit(mg186_vizio_keys[i].keycode, mg186_ir_dev->keybit);

	ret = input_register_device(mg186_ir_dev);
	if (ret) {
		input_free_device(mg186_ir_dev);
		mg186_ir_dev = NULL;
		return ret;
	}

	/* Clear any stale latch & unmask only PDWNC IRRX bit 13 (no spurious IRQs). */
	writel_relaxed(1U, mg186_ir_base + MG186_IR_CLR);
	writel_relaxed(MG186_PDWNC_IR_BIT, mg186_ir_int_base + MG186_PDWNC_INTCLR);
	writel_relaxed(MG186_PDWNC_IR_BIT, mg186_ir_int_base + MG186_PDWNC_INTEN);
	wmb();

	ret = request_irq(irq, mg186_ir_irq, IRQF_SHARED, "mg186-ir", mg186_ir_dev);
	if (ret) {
		pr_err("mg186_ir: request_irq(%d) failed: %d\n", irq, ret);
		input_unregister_device(mg186_ir_dev);
		mg186_ir_dev = NULL;
		return ret;
	}

	pr_info("mg186_ir: Vizio NEC IR remote ready (/dev/input/event0, irq=%d)\n", irq);
	return 0;
}
device_initcall(mg186_ir_init);
#endif /* CONFIG_INPUT */
