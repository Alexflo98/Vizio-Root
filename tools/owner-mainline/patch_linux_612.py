#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Patch a clean Linux 6.12 LTS source tree for Vizio V505-G9 (MT5886 / MG186).

Applies strictly bounded, idempotent changes with exact anchor checks:
  1. Installs drivers/tty/serial/mg186_earlycon.c (bounded UART0 earlycon,
     64 KiB DRAM ownerlog ring buffer, PDWNC watchdog & stock-return reboot).
  2. Patches arch/arm/boot/compressed/head.S to:
     - Pin ZRELADDR to 0x01008000 (above MG186's 16 MiB protected low RAM,
       yielding PHYS_OFFSET = 0x01000000 via CONFIG_ARM_PATCH_PHYS_VIRT=y).
     - Clean & invalidate the decompressed kernel by MVA to PoC before
       disabling caches (proven necessary on MG186 Cortex-A53).
     - Embed the position-independent OWNDCFG1 runtime log-binding header.
  3. Copies mg186-mainline.dts into arch/arm/boot/dts/mediatek/ (optional convenience).
"""
import argparse
from pathlib import Path
import re
import shutil
import sys


def replace_regex_once(path: Path, pattern: str, repl: str, label: str, flags: int = re.M):
    text = path.read_text(encoding="utf-8")
    matches = list(re.finditer(pattern, text, flags))
    if len(matches) != 1:
        raise RuntimeError(
            f"{path}: expected 1 match for {label}, found {len(matches)}"
        )
    new_text = text[: matches[0].start()] + matches[0].expand(repl) + text[matches[0].end() :]
    path.write_text(new_text, encoding="utf-8")
    print(f"Patched {path.name}: {label}")


def install_mg186_earlycon(tree: Path, mainline_dir: Path):
    serial_dir = tree / "drivers/tty/serial"
    dst = serial_dir / "mg186_earlycon.c"
    shutil.copy2(mainline_dir / "mg186_earlycon.c", dst)
    print(f"Installed {dst.relative_to(tree)}")

    kconfig = serial_dir / "Kconfig"
    ktext = kconfig.read_text(encoding="utf-8")
    if "SERIAL_MG186_EARLYCON" not in ktext:
        snippet = (
            '\nconfig SERIAL_MG186_EARLYCON\n'
            '\tbool "MG186 (MT5886) earlycon, DRAM bootlog, and PDWNC watchdog"\n'
            '\tdepends on ARM && OF\n'
            '\tselect SERIAL_CORE\n'
            '\tselect SERIAL_CORE_CONSOLE\n'
            '\tselect SERIAL_EARLYCON\n'
            '\thelp\n'
            '\t  Minimal early console, 64 KiB DRAM bootlog (ownerlog=), and\n'
            '\t  PDWNC watchdog/reboot support for Vizio V505-G9 (MG186).\n'
        )
        replace_regex_once(
            kconfig,
            r"\nendmenu\n\nconfig SERIAL_MCTRL_GPIO\b",
            snippet + "\nendmenu\n\nconfig SERIAL_MCTRL_GPIO",
            "add SERIAL_MG186_EARLYCON Kconfig entry",
        )

    makefile = serial_dir / "Makefile"
    mtext = makefile.read_text(encoding="utf-8")
    if "mg186_earlycon.o" not in mtext:
        makefile.write_text(
            mtext.rstrip() + "\nobj-$(CONFIG_SERIAL_MG186_EARLYCON) += mg186_earlycon.o\n",
            encoding="utf-8",
        )
        print("Patched drivers/tty/serial/Makefile: add mg186_earlycon.o")


def patch_decompressor_head(tree: Path):
    head_s = tree / "arch/arm/boot/compressed/head.S"
    text = head_s.read_text(encoding="utf-8")
    if "MG186_MAINLINE_FIXED_ZRELADDR" in text:
        print("head.S already patched for MG186 mainline")
        return

    # 1. Pin r4 (zreladdr) to 0x01008000 right after AUTO_ZRELADDR computes it.
    replace_regex_once(
        head_s,
        r"(\t\t/\* Determine final kernel image address\. \*/\n\t\tadd\tr4, r0, #TEXT_OFFSET\n#else\n\t\tldr\tr4, =zreladdr\n#endif)",
        r"""\1
		/* MG186_MAINLINE_FIXED_ZRELADDR: keep decompressed kernel at
		 * physical 0x01008000 (above protected 0..16 MiB low RAM)
		 * regardless of whether owner_handoff staged zImage in Lowmem,
		 * HighMem, or Renode 0x02000000. CONFIG_ARM_PATCH_PHYS_VIRT then
		 * sets PHYS_OFFSET = 0x01000000 automatically.
		 */
		mov	r4, #0x01000000
		orr	r4, r4, #0x00008000""",
        "pin ZRELADDR to 0x01008000",
    )

    # 2. Clean & invalidate decompressed Image [r0, r1) by MVA to PoC right
    #    after decompress_kernel returns (Cortex-A53 coherency before MMU off).
    replace_regex_once(
        head_s,
        r"(\t\tmov\tr0, r4\t\t\t@ start of inflated image\n\t\tadd\tr1, r1, r0\t\t@ end of inflated image\n\t\tbl\tcache_clean_flush\n\t\tbl\tcache_off)",
        r"""		mov	r0, r4			@ start of inflated image
		add	r1, r1, r0		@ end of inflated image
		/* MG186 Cortex-A53: explicit MVA clean+invalidate to PoC over [r0, r1) */
		mov	r2, r0
mg186_mva_clean_loop:
		mcr	p15, 0, r2, c7, c14, 1
		add	r2, r2, #32
		cmp	r2, r1
		blo	mg186_mva_clean_loop
		dsb	sy
		bl	cache_clean_flush
		bl	cache_off""",
        "add Cortex-A53 MVA clean-to-PoC after decompress_kernel",
    )

    # 3. Embed the position-independent OWNDCFG1 header right before LC0
    #    (data-only area, never executed) so bind_mainline.py can bind log_phys.
    cfg_block = """		.align	3
		.global	owner_decomp_cfg
owner_decomp_cfg:
		.word	0x444e574f	/* 'OWND' */
		.word	0x31474643	/* 'CFG1' */
		.word	0x00000000	/* runtime log_phys patched by bind_mainline.py */
		.word	0x00000000	/* reserved */

"""
    replace_regex_once(
        head_s,
        r"(\t\t\.align\t2\n\t\t\.type\tLC0, #object\nLC0:)",
        cfg_block + r"\1",
        "embed OWNDCFG1 runtime header before LC0 in head.S",
    )


def patch_xhci_mt5886_quirk(tree: Path):
    """Add MediaTek MT5886 xHCI 0.96 quirks to xhci-plat.c.

    Verified on physical Vizio V505-G9: f00d4000.usb reports hci_version=0x96
    and rejects Setup TRBs with 'TRB error for slot 1 ep 0' unless XHCI_MTK_HOST
    (xHCI 1.0 TRB_TX_TYPE) and XHCI_SPURIOUS_SUCCESS are enabled.
    """
    plat_c = tree / "drivers/usb/host/xhci-plat.c"
    text = plat_c.read_text(encoding="utf-8")
    if "mediatek,mt5886-xhci" in text:
        print("xhci-plat.c already patched for mediatek,mt5886-xhci")
        return

    replace_regex_once(
        plat_c,
        r"(static const struct of_device_id usb_xhci_of_match\[\] = \{\n)",
        r"""static const struct xhci_plat_priv xhci_plat_mg186 = {
	.quirks = XHCI_MTK_HOST | XHCI_SPURIOUS_SUCCESS |
		  XHCI_HW_LPM_DISABLE | XHCI_BROKEN_STREAMS,
};

\1	{
		.compatible = "mediatek,mt5886-xhci",
		.data = &xhci_plat_mg186,
	},
""",
        "add mediatek,mt5886-xhci XHCI_MTK_HOST quirk entry",
    )


def patch_mt76x2u_warm_mcu(tree: Path):
    """Allow mt76x2u to reuse an already-running MT7612U E3 MCU on warm handoff.

    On Vizio V505-G9 (MG186), the internal MT7612U (0x76120044) stays powered
    across warm handoff from stock Linux 3.18 (no VBUS power-cycle GPIO on
    USB port 2). Stock mt7662u_sta.ko leaves both the E3 ROM patch
    (MT_MCU_CLOCK_CTL bit 0) and Andes MCU firmware (MT_MCU_COM_REG0 bit 0)
    running with code-protect active, so attempting to re-upload the ROM patch
    over EP8 bulk-out times out with -110 (-ETIMEDOUT). Mirroring mt76x0u's
    mt76x0_firmware_running() check and MediaTek's vendor driver lets mainline
    mt76x2u cleanly attach on warm handoff while preserving cold-boot uploads.
    """
    mcu_c = tree / "drivers/net/wireless/mediatek/mt76/mt76x2/usb_mcu.c"
    text = mcu_c.read_text(encoding="utf-8")
    if "MCU warm-state probe" in text:
        print("mt76x2/usb_mcu.c already patched for MG186 warm MCU handoff")
        return

    replace_regex_once(
        mcu_c,
        r"""int mt76x2u_mcu_fw_init\(struct mt76x02_dev \*dev\)\n\{\n\tint err;\n\n\terr = mt76x2u_mcu_load_rom_patch\(dev\);\n\tif \(err < 0\)\n\t\treturn err;\n\n\treturn mt76x2u_mcu_load_firmware\(dev\);\n\}""",
        r"""int mt76x2u_mcu_fw_init(struct mt76x02_dev *dev)
{
	u32 clk_ctl = mt76_rr(dev, MT_MCU_CLOCK_CTL);
	u32 com_reg0 = mt76_rr(dev, MT_MCU_COM_REG0);
	int err;

	dev_info(dev->mt76.dev,
		 "MCU warm-state probe: clock_ctl=0x%08x com_reg0=0x%08x\\n",
		 clk_ctl, com_reg0);

	if (mt76xx_rev(dev) >= MT76XX_REV_E3 &&
	    (clk_ctl & BIT(0)) && (com_reg0 & BIT(0))) {
		dev_info(dev->mt76.dev,
			 "ROM patch & MCU firmware already running; reusing warm MCU\\n");
		mt76_set(dev, MT_MCU_COM_REG0, BIT(1));
		mt76_wr(dev, MT_FCE_PSE_CTRL, 0x1);
		return 0;
	}

	err = mt76x2u_mcu_load_rom_patch(dev);
	if (err < 0)
		return err;

	return mt76x2u_mcu_load_firmware(dev);
}""",
        "add MG186 warm-handoff MCU state check to mt76x2u_mcu_fw_init",
    )


def patch_ca53_smpen(tree: Path):
    """Set Cortex-A53 CPUECTLR.SMPEN (bit 6) in proc-v7.S before enabling MMU.

    Verified against stock MT5886 __v7_ca53mp_setup (0xc001d664): when Linux
    powers on secondary Cortex-A53 cores directly via BIM (without PSCI/ATF),
    CPUECTLR.SMPEN resets to 0. Upstream Linux 6.12 ARM32 proc-v7.S omits
    __v7_ca53mp_setup, leaving secondary cores non-coherent on L1. Guarded by
    MIDR == 0x410fd03x (Cortex-A53) so Renode Cortex-A15 is untouched.
    """
    proc_s = tree / "arch/arm/mm/proc-v7.S"
    text = proc_s.read_text(encoding="utf-8")
    if "mg186_ca53_smpen" in text:
        print("proc-v7.S already patched for Cortex-A53 CPUECTLR.SMPEN")
        return

    replace_regex_once(
        proc_s,
        r"(__v7_setup:\n\tdo_invalidate_l1\n)",
        r"""\1#ifdef CONFIG_SMP
	/* mg186_ca53_smpen: enable CPUECTLR.SMPEN (bit 6) on Cortex-A53 (0x410fd03x) */
	and	r0, r9, #0xff000000
	teq	r0, #0x41000000
	bne	mg186_ca53_smpen_done
	ubfx	r0, r9, #4, #12
	ldr	r10, =0x00000d03
	teq	r0, r10
	bne	mg186_ca53_smpen_done
	mrrc	p15, 1, r0, r10, c15
	tst	r0, #(1 << 6)
	bne	mg186_ca53_smpen_done
	orr	r0, r0, #(1 << 6)
	mcrr	p15, 1, r0, r10, c15
	isb
mg186_ca53_smpen_done:
#endif
""",
        "set Cortex-A53 CPUECTLR.SMPEN in __v7_setup",
    )


def patch_musb_mt5886(tree: Path):
    """Adapt drivers/usb/musb/mediatek.c for MG186 warm handoff & 32-bit bus.

    On Vizio V505-G9 (MT5886), the side USB 2.0 host (0xf0051000, SPI 83) is
    register-identical to mediatek,mtk-musb (USB_L1INTS=+0xa0, USB_L1INTM=+0xa4,
    MTK_MUSB_TXFUNCADDR=+0x480), with three verified hardware requirements from
    stock mtk-hcd.ko disassembly (MUC_Irq / MGC_LoadFifo / MGC_UnloadFifo):
    1. Stock firmware leaves the USB20 PHY powered across warm handoff, so
       make DT PHY lookup optional (devm_phy_optional_get).
    2. MT5886 MUSB MMIO writes require 32-bit aligned writel() RMW (preserving
       adjacent W1C status fields in +0x00/+0x04/+0x08), and PIO FIFO access
       requires toggling FIFO_ACCESS_WIDTH (+0x690: 2=32b, 1=16b, 0=8b).
    3. In mtk_musb_init(), reset any stale session/IRQs left by stock mtk-hcd
       so hardware raises a fresh MUSB_INTR_CONNECT edge when musb_start()
       enables host session mode.
    """
    mtk_c = tree / "drivers/usb/musb/mediatek.c"
    text = mtk_c.read_text(encoding="utf-8")
    if "mg186_musb_32bit_io" in text:
        print("musb/mediatek.c already patched for MG186 32-bit MMIO & warm handoff")
        return

    if "devm_phy_optional_get" not in text:
        replace_regex_once(
            mtk_c,
            r"\tglue->phy = devm_of_phy_get_by_index\(dev, np, 0\);\n\tif \(IS_ERR\(glue->phy\)\)\n\t\treturn dev_err_probe\(dev, PTR_ERR\(glue->phy\),\n\t\t\t\t\"fail to getting phy\\n\"\);",
            r"""	glue->phy = devm_phy_optional_get(dev, NULL);
	if (IS_ERR(glue->phy))
		return dev_err_probe(dev, PTR_ERR(glue->phy),
				"fail to getting phy\\n");""",
            "make USB2 PHY optional in musb/mediatek.c for warm handoff",
        )

    replace_regex_once(
        mtk_c,
        r"static u8 mtk_musb_clearb\(void __iomem \*addr, unsigned int offset\)\n\{\n\tu8 data;\n\n\t/\* W1C \*/\n\tdata = musb_readb\(addr, offset\);\n\tmusb_writeb\(addr, offset, data\);\n\treturn data;\n\}\n\nstatic u16 mtk_musb_clearw\(void __iomem \*addr, unsigned int offset\)\n\{\n\tu16 data;\n\n\t/\* W1C \*/\n\tdata = musb_readw\(addr, offset\);\n\tmusb_writew\(addr, offset, data\);\n\treturn data;\n\}",
        r"""/* mg186_musb_32bit_io: MT5886 MUSB requires 32-bit aligned MMIO writes and
 * +0x690 FIFO access width selection (2=32-bit, 1=16-bit, 0=8-bit).
 */
#define MT5886_MUSB_FIFO_ACCESS	0x0690

static void mtk_musb_writeb(void __iomem *addr, u32 offset, u8 data)
{
	unsigned long full = (unsigned long)addr + offset;
	void __iomem *aligned = (void __iomem *)(full & ~3UL);
	u32 shift = (full & 3UL) * 8U;
	u32 val = readl(aligned);

	if (((unsigned long)addr & 0xfffUL) == 0UL) {
		u32 base_off = offset & ~3U;
		if (base_off == 0x00U)
			val &= 0x0000ffffU; /* preserve W1C INTRTX */
		else if (base_off == 0x04U)
			val &= 0xffff0000U; /* preserve W1C INTRRX */
		else if (base_off == 0x08U)
			val &= 0xff00ffffU; /* preserve W1C INTRUSB */
		else if (offset == MUSB_DEVCTL && !(data & MUSB_DEVCTL_SESSION) &&
			 ((val & (MUSB_DEVCTL_HM | MUSB_DEVCTL_SESSION)) ==
			  (MUSB_DEVCTL_HM | MUSB_DEVCTL_SESSION)))
			/* Keep active A-Host session when external VBUS is already 5V;
			 * dropping SESSION while VBUS=5V forces OTG FSM into B-Device.
			 */
			data |= MUSB_DEVCTL_SESSION;
	}
	val = (val & ~(0xffU << shift)) | ((u32)data << shift);
	writel(val, aligned);
}

static void mtk_musb_writew(void __iomem *addr, u32 offset, u16 data)
{
	unsigned long full = (unsigned long)addr + offset;
	void __iomem *aligned = (void __iomem *)(full & ~3UL);
	u32 shift = (full & 3UL) * 8U;
	u32 val = readl(aligned);

	if (((unsigned long)addr & 0xfffUL) == 0UL) {
		u32 base_off = offset & ~3U;
		if (base_off == 0x00U)
			val &= 0x0000ffffU;
		else if (base_off == 0x04U)
			val &= 0xffff0000U;
		else if (base_off == 0x08U)
			val &= 0xff00ffffU;
	}
	val = (val & ~(0xffffU << shift)) | ((u32)data << shift);
	writel(val, aligned);
}

static u8 mtk_musb_clearb(void __iomem *addr, unsigned int offset)
{
	u8 data = readb(addr + offset);

	if (data)
		mtk_musb_writeb(addr, offset, data);
	return data;
}

static u16 mtk_musb_clearw(void __iomem *addr, unsigned int offset)
{
	u16 data = readw(addr + offset);

	if (data)
		mtk_musb_writew(addr, offset, data);
	return data;
}

static void mtk_musb_write_fifo(struct musb_hw_ep *hw_ep, u16 len, const u8 *src)
{
	void __iomem *fifo = hw_ep->fifo;
	void __iomem *mregs = hw_ep->musb->mregs;

	if (unlikely(!len))
		return;

	writel(2, mregs + MT5886_MUSB_FIFO_ACCESS);
	while (len >= 4) {
		u32 v = get_unaligned_le32(src);

		writel(v, fifo);
		src += 4;
		len -= 4;
	}
	if (len >= 2) {
		u32 v = get_unaligned_le16(src);

		writel(1, mregs + MT5886_MUSB_FIFO_ACCESS);
		writel(v, fifo);
		src += 2;
		len -= 2;
	}
	if (len) {
		writel(0, mregs + MT5886_MUSB_FIFO_ACCESS);
		writel(*src, fifo);
	}
	writel(2, mregs + MT5886_MUSB_FIFO_ACCESS);
}

static void mtk_musb_read_fifo(struct musb_hw_ep *hw_ep, u16 len, u8 *dst)
{
	void __iomem *fifo = hw_ep->fifo;
	void __iomem *mregs = hw_ep->musb->mregs;

	if (unlikely(!len))
		return;

	writel(2, mregs + MT5886_MUSB_FIFO_ACCESS);
	while (len >= 4) {
		u32 v = readl(fifo);

		put_unaligned_le32(v, dst);
		dst += 4;
		len -= 4;
	}
	if (len >= 2) {
		u32 v;

		writel(1, mregs + MT5886_MUSB_FIFO_ACCESS);
		v = readl(fifo);
		put_unaligned_le16((u16)v, dst);
		dst += 2;
		len -= 2;
	}
	if (len) {
		writel(0, mregs + MT5886_MUSB_FIFO_ACCESS);
		*dst = (u8)readl(fifo);
	}
	writel(2, mregs + MT5886_MUSB_FIFO_ACCESS);
}""",
        "add MT5886 32-bit RMW MMIO and FIFO width helpers to musb/mediatek.c",
    )

    replace_regex_once(
        mtk_c,
        r"\t/\* Set TX/RX toggle enable \*/\n\tmusb_writew\(musb->mregs, MUSB_TXTOGEN, MTK_TOGGLE_EN\);\n\tmusb_writew\(musb->mregs, MUSB_RXTOGEN, MTK_TOGGLE_EN\);\n",
        r"""	/* Set TX/RX toggle enable (using 32-bit-safe writew before musb_io bind) */
	writel(2, musb->mregs + MT5886_MUSB_FIFO_ACCESS);
	mtk_musb_writew(musb->mregs, MUSB_TXTOGEN, MTK_TOGGLE_EN);
	mtk_musb_writew(musb->mregs, MUSB_RXTOGEN, MTK_TOGGLE_EN);

	/* mg186_musb_warm_reset: clear stale W1C IRQs left by stock mtk-hcd
	 * while preserving the active A-Host session (DEVCTL=0x5d) since VBUS
	 * is held at 5V by external GPIO across warm handoff.
	 */
	mtk_musb_clearb(musb->mregs, MUSB_INTRUSB);
	mtk_musb_clearw(musb->mregs, MUSB_INTRTX);
	mtk_musb_clearw(musb->mregs, MUSB_INTRRX);
""",
        "add 32-bit-safe warm-handoff session/IRQ reset in mtk_musb_init",
    )

    replace_regex_once(
        mtk_c,
        r"\tif \(glue->phy_mode == new_mode\)\n\t\treturn 0;",
        r"""	if (mode == MUSB_HOST && musb->port_mode == MUSB_HOST) {
		unsigned long flags;
		u8 devctl;

		musb_writel(musb->mregs, USB_L1INTM, 0x2f);
		musb_start(musb);
		mdelay(10);
		devctl = readb(musb->mregs + MUSB_DEVCTL);
		dev_info(glue->dev,
			 "mtk-musb: host ready devctl=0x%02x power=0x%02x intrusb=0x%02x l1ints=0x%x\\n",
			 devctl, readb(musb->mregs + MUSB_POWER),
			 readb(musb->mregs + MUSB_INTRUSB),
			 readl(musb->mregs + USB_L1INTS));
		/* Match stock mtk-hcd MGC_IsDevAttached(): if a USB device is
		 * already physically attached across warm handoff, synthesize
		 * MUSB_INTR_CONNECT after usb_add_hcd() so khubd enumerates it.
		 */
		if (devctl & (MUSB_DEVCTL_FSDEV | MUSB_DEVCTL_LSDEV)) {
			spin_lock_irqsave(&musb->lock, flags);
			musb->int_usb = MUSB_INTR_CONNECT;
			musb->int_tx = 0;
			musb->int_rx = 0;
			musb_interrupt(musb);
			spin_unlock_irqrestore(&musb->lock, flags);
		}
		return 0;
	}

	if (glue->phy_mode == new_mode)
		return 0;""",
        "synthesize MUSB_INTR_CONNECT for already-attached host device in mtk_musb_set_mode",
    )

    replace_regex_once(
        mtk_c,
        r"(\t\.clearb = mtk_musb_clearb,\n\t\.clearw = mtk_musb_clearw,\n)",
        r"""	.writeb = mtk_musb_writeb,
	.writew = mtk_musb_writew,
\1	.read_fifo = mtk_musb_read_fifo,
	.write_fifo = mtk_musb_write_fifo,
""",
        "wire MT5886 32-bit writeb/writew and FIFO ops into mtk_musb_ops",
    )

    replace_regex_once(
        mtk_c,
        r"(#include \"musb_dma\.h\"\n)",
        r"""\1#include <linux/unaligned.h>
""",
        "include linux/unaligned.h in musb/mediatek.c",
    )


def patch_mtk_star_mt5886(tree: Path):
    """Add mediatek,mt5886-eth support to upstream mtk_star_emac.c.

    Verified live on Vizio V505-G9: 0xf0032000 (GIC SPI 80, internal Vitesse PHY
    at MDIO addr 0) matches mtk_star_emac.c registers bit-for-bit, including
    MY_MAC_H (+0x14) and MY_MAC_L (+0x18). Stock configures pinmux/MII before
    warm handoff, so mediatek,mt5886-eth omits pericfg and preserves the
    hardware MAC already programmed in MY_MAC_H/MY_MAC_L.
    """
    emac_c = tree / "drivers/net/ethernet/mediatek/mtk_star_emac.c"
    text = emac_c.read_text(encoding="utf-8")
    if "mediatek,mt5886-eth" in text:
        print("mtk_star_emac.c already patched for mediatek,mt5886-eth")
        return

    replace_regex_once(
        emac_c,
        r"\tpriv->pericfg = syscon_regmap_lookup_by_phandle\(of_node,\n\s+\"mediatek,pericfg\"\);\n\tif \(IS_ERR\(priv->pericfg\)\) \{\n\t\tdev_err\(dev, \"Failed to lookup the PERICFG syscon\\n\"\);\n\t\treturn PTR_ERR\(priv->pericfg\);\n\t\}",
        r"""	if (priv->compat_data->set_interface_mode) {
		priv->pericfg = syscon_regmap_lookup_by_phandle(of_node,
								"mediatek,pericfg");
		if (IS_ERR(priv->pericfg)) {
			dev_err(dev, "Failed to lookup the PERICFG syscon\\n");
			return PTR_ERR(priv->pericfg);
		}
	}""",
        "make pericfg optional when set_interface_mode is NULL in mtk_star_emac.c",
    )

    replace_regex_once(
        emac_c,
        r"\tret = platform_get_ethdev_address\(dev, ndev\);\n\tif \(ret \|\| !is_valid_ether_addr\(ndev->dev_addr\)\)\n\t\teth_hw_addr_random\(ndev\);",
        """\tret = platform_get_ethdev_address(dev, ndev);
\tif (ret || !is_valid_ether_addr(ndev->dev_addr)) {
\t\tunsigned int mac_h = 0, mac_l = 0;
\t\tu8 hw_mac[ETH_ALEN];

\t\tregmap_read(priv->regs, MTK_STAR_REG_MY_MAC_H, &mac_h);
\t\tregmap_read(priv->regs, MTK_STAR_REG_MY_MAC_L, &mac_l);
\t\thw_mac[0] = (mac_h >> 8) & 0xff;
\t\thw_mac[1] = mac_h & 0xff;
\t\thw_mac[2] = (mac_l >> 24) & 0xff;
\t\thw_mac[3] = (mac_l >> 16) & 0xff;
\t\thw_mac[4] = (mac_l >> 8) & 0xff;
\t\thw_mac[5] = mac_l & 0xff;
\t\tif (is_valid_ether_addr(hw_mac))
\t\t\teth_hw_addr_set(ndev, hw_mac);
\t\telse
\t\t\teth_hw_addr_random(ndev);
\t}""",
        "preserve pre-programmed MY_MAC_H/MY_MAC_L hardware MAC in mtk_star_emac.c",
    )

    replace_regex_once(
        emac_c,
        r"(static const struct of_device_id mtk_star_of_match\[\] = \{\n)",
        r"""static const struct mtk_star_compat mtk_star_mt5886_compat = {
	.set_interface_mode = NULL,
	.bit_clk_div = MTK_STAR_BIT_CLK_DIV_10,
};

\1	{ .compatible = "mediatek,mt5886-eth",
	  .data = &mtk_star_mt5886_compat },
""",
        "add mediatek,mt5886-eth compat entry to mtk_star_emac.c",
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tree", required=True, type=Path, help="Extracted Linux 6.12 source tree")
    ap.add_argument(
        "--mainline-dir",
        type=Path,
        default=Path(__file__).resolve().parent,
        help="Path to tools/owner-mainline directory",
    )
    args = ap.parse_args()

    tree = args.tree.resolve()
    if not (tree / "arch/arm/boot/compressed/head.S").is_file():
        sys.stderr.write(f"ERROR: {tree} does not look like a Linux kernel tree\n")
        return 1

    install_mg186_earlycon(tree, args.mainline_dir.resolve())
    patch_decompressor_head(tree)
    patch_xhci_mt5886_quirk(tree)
    patch_mt76x2u_warm_mcu(tree)
    patch_ca53_smpen(tree)
    patch_musb_mt5886(tree)
    patch_mtk_star_mt5886(tree)
    print("Linux 6.12 LTS source tree ready for MG186 mainline build.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
