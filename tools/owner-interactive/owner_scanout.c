// SPDX-License-Identifier: GPL-2.0
/* MG186 zero-base warm-handoff display adapter (supports 1..3 active OSD planes).
 * Reads display registers; never writes them. Registers every independently
 * validated, currently active 1920x1080 ARGB8888 OSD surface (3 planes when
 * launched from Bedroom Home, 2 planes when launched from a fullscreen webview).
 */
#include <linux/module.h>
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/platform_data/simplefb.h>
#include <linux/fb.h>
#include <asm/memory.h>

#if CONFIG_PHYS_OFFSET != 0
#error Build only against the zero-base owner kernel with relocated text
#endif

#define TABLE_BYTES 0x2000
#define FRAME_BYTES (1920UL * 1080 * 4)
#define POOL_BEGIN 0x471f5000UL
#define POOL_END 0x4eec0000UL
#define HDR_IRQ_STATUS 0x01000000U

static struct platform_device *devices[3];
static const u32 expected[12] = {
	0xe0000000, 0x40000000, 0xe4ff01e0, 0,
	0, 0x10001000, 0, 0, 0, 0x04380780, 0x00000438, 0x00000780
};

static void cleanup(void)
{
	int i;
	for (i = 2; i >= 0; --i)
		if (devices[i]) {
			platform_device_unregister(devices[i]);
			devices[i] = NULL;
		}
}

static int __init owner_scanout_init(void)
{
	struct device_node *chosen;
	void __iomem *osd = NULL, *mmu = NULL;
	struct simplefb_platform_data pd = {1920, 1080, 7680, "a8r8g8b8"};
	u32 table, page, header[3], bitmap[3], control[3];
	u32 desc[3][12];
	bool active[3] = {false, false, false};
	int i, j, active_count = 0, fb_idx = 0, ret = -EINVAL;

	chosen = of_find_node_by_path("/chosen");
	if (!chosen)
		return -ENODEV;
	if (!of_property_read_bool(chosen, "owner,display-test") ||
	    of_property_read_u32(chosen, "owner,osd-table", &table)) {
		of_node_put(chosen);
		return -ENODEV;
	}
	of_node_put(chosen);

	page = table & PAGE_MASK;
	if (table < 0x10000000 || table > 0x26ffe000 || (table & 15) ||
	    table - page + 120 * 48 > TABLE_BYTES ||
	    !pfn_valid(page >> PAGE_SHIFT) ||
	    !pfn_valid((page + TABLE_BYTES - 1) >> PAGE_SHIFT) ||
	    !PageReserved(pfn_to_page(page >> PAGE_SHIFT)) ||
	    !PageReserved(pfn_to_page((page + TABLE_BYTES - 1) >> PAGE_SHIFT))) {
		pr_err("owner-display: descriptor table is not safely reserved\n");
		return -EINVAL;
	}

	osd = ioremap(0xf0021000, 0x1000);
	mmu = ioremap(0xf0068000, 0x1000);
	if (!osd || !mmu) {
		ret = -ENOMEM;
		goto out;
	}
	if ((readl(mmu + 0x308) & 0x00010001) || (readl(mmu + 0x30c) & 1)) {
		pr_err("owner-display: OSD MMU is enabled; refusing physical mapping\n");
		goto out;
	}

	for (i = 0; i < 3; ++i) {
		void __iomem *plane = osd + 0x100 * (i + 1);
		control[i] = readl(plane);
		header[i] = readl(plane + 0x14) << 4;
		bitmap[i] = readl(plane + 0x24) << 4;
		pr_info("owner-display: plane%d control=%08x header=%08x bitmap=%08x\n",
			i, control[i], header[i], bitmap[i]);
		if ((control[i] & 1U) == 0) {
			pr_info("owner-display: plane%d disabled; skipping\n", i);
			continue;
		}
		if ((control[i] & ~HDR_IRQ_STATUS) != 0x0020c001 ||
		    header[i] < table || header[i] > table + 119 * 48 ||
		    (header[i] - table) % 48 || bitmap[i] < POOL_BEGIN ||
		    bitmap[i] > POOL_END - FRAME_BYTES || (bitmap[i] & 4095))
			goto out;
		memcpy(desc[i], phys_to_virt(header[i]), sizeof(desc[i]));
		for (j = 0; j < 12; ++j) {
			u32 mask = j == 1 ? 0xf0000000 : 0xffffffff;
			if ((desc[i][j] & mask) != expected[j]) {
				pr_err("owner-display: plane%d descriptor word%d=%08x differs\n",
					i, j, desc[i][j]);
				goto out;
			}
		}
		if ((desc[i][1] << 4) != bitmap[i])
			goto out;
		for (j = 0; j < i; ++j) {
			if (!active[j])
				continue;
			if (bitmap[i] < bitmap[j] + FRAME_BYTES &&
			    bitmap[j] < bitmap[i] + FRAME_BYTES)
				goto out;
		}
		active[i] = true;
		active_count++;
	}

	if (active_count < 1) {
		pr_err("owner-display: no active 1080p OSD planes found\n");
		goto out;
	}

	mb();
	for (i = 0; i < 3; ++i) {
		void __iomem *plane = osd + 0x100 * (i + 1);
		if (!active[i])
			continue;
		if ((readl(plane) & ~HDR_IRQ_STATUS) != (control[i] & ~HDR_IRQ_STATUS) ||
		    (readl(plane + 0x14) << 4) != header[i] ||
		    (readl(plane + 0x24) << 4) != bitmap[i] ||
		    memcmp(desc[i], phys_to_virt(header[i]), sizeof(desc[i])))
			goto out;
	}

	for (i = 0; i < 3; ++i) {
		struct resource res = {
			.start = bitmap[i],
			.end = bitmap[i] + FRAME_BYTES - 1,
			.flags = IORESOURCE_MEM,
		};
		struct fb_info *fb;
		if (!active[i])
			continue;
		devices[fb_idx] = platform_device_register_resndata(NULL,
			"simple-framebuffer", fb_idx, &res, 1, &pd, sizeof(pd));
		if (IS_ERR(devices[fb_idx])) {
			ret = PTR_ERR(devices[fb_idx]);
			devices[fb_idx] = NULL;
			goto out;
		}
		fb = platform_get_drvdata(devices[fb_idx]);
		if (!devices[fb_idx]->dev.driver || !fb || fb->node != fb_idx ||
		    fb->fix.smem_start != bitmap[i] ||
		    fb->fix.smem_len != FRAME_BYTES) {
			ret = -ENODEV;
			goto out;
		}
		fb_idx++;
	}

	pr_info("owner-display: READY %d validated 1920x1080 ARGB8888 surface(s)\n", fb_idx);
	ret = 0;
out:
	if (mmu) iounmap(mmu);
	if (osd) iounmap(osd);
	if (ret) {
		cleanup();
		pr_err("owner-display: validation failed (%d); no pixels written\n", ret);
	}
	return ret;
}

module_init(owner_scanout_init);
module_exit(cleanup);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MG186 validated inherited display surfaces (1..3 active planes) for zero-base owner RAM boot");
