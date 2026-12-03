# MG186 factory drivers and the Linux 3.18.25 candidate

**November 28 update:** a later owner kernel now boots to PID 1 on the physical
TV; see [boot evidence](mg186-boot-log-progress.md). The comparisons below concern
the older archived candidate. Factory display/HDMI modules have still not been
loaded into the working owner kernel.

The earlier display RAM image used `CONFIG_PHYS_OFFSET=0x01000000` to avoid the
protected stock kernel text. This introduced a concrete compatibility issue: the
factory `dtv_driver.ko` functions `PHYSICAL` (text offset `0x5a3f0`) and `VIRTUAL`
(`0x5a478`) contain fixed fallback translations for a zero physical base. After
their registered-mapping lookup misses, they respectively add `0x40000000` and
`0xc0000000`. `BSP_AllocAlignedDmaMemory` calls `PHYSICAL` for its allocated
buffer. In the relocated owner kernel, the correct linear conversion differs
by 16 MiB. Resolving missing exports alone would therefore not establish safety
for DMA or display initialization. Saved disassembly is in
`private/display-2026-11-28/factory-address-conversion.txt` and
`factory-dma-allocation.txt`.

**Later November 28 result:** a separate owner kernel now uses physical base
zero and `TEXT_OFFSET=0x01008000`, preserving the protected physical entry while
restoring the factory linear-address conversion. It booted on the TV and passed
all 51 display pixel checks, with automatic stock recovery. Its source-built
display modules use full-address calls to handle the increased distance from
kernel text. That preserved diagnostic build still lacks nine required
interfaces. A subsequent isolated build adds six interfaces and a module
veneer transform; see [current module progress](mg186-owner-module-progress.md).
The factory drivers' full ABI and hardware initialization remain unverified. See
[layout fix and current dependency list](mg186-zero-base-layout.md).

The first display trial instead uses newly built owner-kernel modules and the
already-configured OSD surfaces. Its source and checks are in
[`tools/owner-display`](../tools/owner-display/README.md). HDMI input selection,
sound, and a complete factory-driver ABI remain separate work.

The archived GCC 4.8 candidate cannot load the V505-G9 factory `dtv_driver.ko` using the modules found in the extracted Linux root filesystem. Seven required symbols have no provider. The factory sound driver also needs twelve symbols exported only by `dtv_driver.ko` in this set. Both findings come from local ELF files. Physical TV behavior with this kernel remains untested.

## Builds compared

The saved November 21 stock boot log identifies Linux 3.18.25, 32-bit ARM, SMP and PREEMPT, built with Linaro GCC 4.8.2. The owner build used GCC 4.8.5 and the Linux 3.18 source published for Panasonic GX-series TVs. This comparison applies to the specific unstripped candidate below. [Panasonic source release](https://ospo.panasonic.com/oss/tv/EUIDTV19M.html)

| Artifact | SHA-256 |
| --- | --- |
| Panasonic `linux-3.18.tgz` | `73a6b541cf18ef97d02e7da37dc6519198bc98ea0dade117081b12ed1c4a2c02` |
| Candidate `gcc48-candidate/vmlinux` | `94c18e4d8ad6256b29993aa73aa7cccd8592b9483e4796281659c7b10aa27792` |
| Factory `lrfs/basic/dtv_driver.ko` | `6b957cdc00c1830879b99fbafc554e2cd4b91bf756759d0d7f9b3532fff12047` |

## Where the factory driver stops

The comparison covered 5,727 exports from the linked kernel and 20 ELF modules under the extracted `lrfs`. Of the TV driver's 218 distinct required imports, the kernel supplies 193, `mtkdolby.ko` supplies 17, and `sym_reader.ko` supplies one. A separate relocation-table check on the TV driver confirms that it references each of the seven missing names.

| Missing exports | Evidence from Panasonic's archived source |
| --- | --- |
| `MtkIommuGetCpuAddr`, `MtkIommuGetIova` | The names appear as declarations in `include/linux/mtk_iommu.h`. The source scan found no definitions. The candidate already has `CONFIG_MTK_IOMMU=y`. |
| `disable_uart0`, `restore_uart0` | The serial driver defines file-local functions with these names in `drivers/tty/serial/mt53xx_uart.c`. Their presence in source does not establish a compatible external interface. |
| `dump_backtrace` | The ARM implementation in `arch/arm/kernel/traps.c` exports this name conditionally. The linked candidate lacks the export. |
| `boolEmmcResumeFinished`, `set_kernel_loglevel` | Neither name appeared in the 41,054 C, header, assembly and include files scanned in this archive. |

The factory sound module `snd-mtk.ko` resolves 36 of its 48 imports directly from the candidate. Its other twelve depend on the TV driver. USB HID and USB storage resolve all their required names directly from the candidate. Runtime behavior, ABI details such as structure layout, and hardware operation remain untested. Three other modules have direct gaps in this extracted set. They are `uvcvideo.ko` (14), `v4l2-common.ko` (3), and `videodev.ko` (2). A fuller module bundle could change the provider counts.

## Repeat the comparison

From the repository root, point the checker at an unstripped candidate and the extracted Linux root filesystem. It uses Python 3 and an ARM ELF-capable `nm`. On macOS the Xcode command-line tools supplied `nm` for this run.

```sh
python3 tools/check_module_exports.py /path/to/vmlinux /path/to/extracted/lrfs
```

The checker reports strong undefined imports, matches in the kernel, matches supplied by peers, and unresolved names. It identifies exports by their Linux `__ksymtab_` records. A name match is a prerequisite for module loading. Type signatures, successful module initialization, and the loadability of peer providers require separate checks.

## MediaTek source for the two IOMMU functions

Hisense published a MediaTek-authored driver in its SmartTV-Series9 Linux 3.18.25 tree. Commit `edaaef15095a3cca91f96268777b24ecf34cc379` includes the MT5886 machine target. Its IOMMU header, IOMMU Makefile and MT5886 reference DTS are byte-identical to those in the archived Panasonic release. The driver C file differs. The Hisense copy has SHA-256 `2703d6221f8a2f4c0c6b94b2d2db2191ba52001176a8d33409840c85ef9a3383` and contains both missing implementations. The saved Vizio config enables `CONFIG_MACH_MT5886` and `CONFIG_MTK_IOMMU`. The stock boot log also identifies the vendor build family as `MT5597_CAST`. I found no public release identified as V505-G9 firmware `2.600.596.0-10` in the Vizio repositories I checked. [Hisense driver](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/iommu/mtk_yong-v7_iommu.c#L39-L155) · [Board target](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm/mach-mt53xx/Kconfig#L85-L96) · [Vizio repository catalog](https://github.com/orgs/opensource-vizio/repositories)

| Factory import | Coverage in the Hisense kernel tree |
| --- | --- |
| `MtkIommuGetIova` | Defined and exported under `CONFIG_MTK_IOMMU`. Returns the device's saved DMA address. [Source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/iommu/mtk_yong-v7_iommu.c#L117-L128) |
| `MtkIommuGetCpuAddr` | Defined and exported under the same option. Returns the saved CPU-side address. [Source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/iommu/mtk_yong-v7_iommu.c#L136-L147) |
| `dump_backtrace` | Implemented for ARM. Exported only if `CC_S_PLATFORM` or `SIG_TRACER_ENABLED` is defined. The ARM source file is byte-identical to Panasonic's. [Source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm/kernel/traps.c#L187-L238) |
| `disable_uart0`, `restore_uart0` | Both functions exist under `CC_KERNEL_NO_LOG`, with file-local linkage and no module export. This serial driver is also byte-identical to Panasonic's. [Source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/tty/serial/mt53xx_uart.c#L1404-L1424) |
| `boolEmmcResumeFinished`, `set_kernel_loglevel` | An exact-name search across the checked-out kernel tree found neither identifier. [Tree searched](https://github.com/opensource-hisense/SmartTV-Series9/tree/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18) |

### Comparison with the factory binary

I verified the decompressed stock kernel against the saved SHA-256 `5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883`. All seven names have records in its ordered kernel export table. For the two getters, I followed the function pointers and compared their ARM instructions with the published source. Both stock functions call the same lookup helper, return zero on a lookup result of −1, and otherwise read an indexed 32-bit value. They read different tables. This agrees with the Hisense implementations at the level of observable getter behavior. The provenance of Vizio's exact source revision remains unknown.

In the Hisense tree, the only direct call I found to `MtkIommuSaveAddr`, which fills both tables, is in ARM64 DMA allocation code. The ARM32 scatter-gather path calls `MtkIommuSaveSgIova`. The following comparison checks which path exists in the Vizio binary. [Address storage](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/iommu/mtk_yong-v7_iommu.c#L48-L103) · [ARM64 caller](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm64/mm/dma-mapping.c#L615-L617) · [ARM32 caller](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm/mm/dma-mapping.c#L1504-L1508)

### Who fills the tables on the 32-bit Vizio?

The stock kernel contains `MtkIommuSaveAddr`. For a recognized device, it stores the DMA address in `mtk_dma_addr` and the CPU-side address in `mtk_cpu_addr`, using the same slot the two getters read. Both tables start zero-initialized. The stock image and the 20 archived factory modules yielded **no identified caller** of that writer.

| Factory evidence | Observation |
| --- | --- |
| Stock kernel symbol table and ARM instructions | The symbol table contains the writer, both getters and both arrays. Scanning the hash-verified image, including initialization code, found no direct ARM branch or call to the paired writer. Its only aligned absolute pointer in the image was in the kernel symbol table. It has no kernel module export. |
| Stock 32-bit DMA paths | `arm_iommu_alloc_attrs` has no direct call to the paired writer. The scatter-gather mapper `__map_sg_chunk` does call `MtkIommuSaveSgIova`. That routine updates a third array, `mtk_sg_iova`. Neither of the two getters reads it. |
| Factory modules and boot log | In `dtv_driver.ko`, the graphics wrappers `GFX_Get_IOMMU_IOVA` and `GFX_Get_IOMMU_CPU_Addr` reference the corresponding getters. None of the archived modules contained the paired writer's name. The saved physical boot log records graphics and image-resizer device registration. It contains no measurement of either getter's return value. |

**Offline comparison.** I executed the factory ARM getter and setter routines in an emulator and compiled the corresponding Hisense C function bodies for comparison. Both used the same controlled device-index lookup and synthetic values. They agreed with empty tables, after a scatter-gather save, after a paired save, when overwriting one slot, when writing another device's slot, and on an unknown device. In particular, a scatter-gather save left both getters at zero. A paired save made each getter return its own saved value for just that device.

**Compatibility conclusion.** The Hisense getters can reproduce the factory accessor behavior in these tests. Adding their exports would address two link dependencies. A nonzero result on the physical TV would still require evidence of a runtime writer. The factory evidence gives no basis for importing the ARM64 allocation hook into the ARM32 kernel as a stock behavior. Indirect or externally supplied writes remain outside what this offline trace can establish.

### Live observation on the V505-G9

At 10:20–10:22 p.m. Pacific on November 21, 2026, both getter tables were zero in every sample while the TV was on and its graphics hardware was active. The live GNU kernel build ID matched the archived factory build, `c2a34e54fbdbd5b649981fab6af5695db32f3481`. The monitor checked three entries per getter and recorded zero/nonzero counts. It also checked the adjacent device-registration flags as a control.

| Measurement | Result |
| --- | --- |
| Observation window | 120.013 seconds, 2,397 successful snapshots, zero failed reads. The longest interval between samples was 77 ms. |
| `MtkIommuGetIova` backing table | All three slots were zero in all 2,397 snapshots. |
| `MtkIommuGetCpuAddr` backing table | All three slots were zero in all 2,397 snapshots. |
| Device registration | Graphics and image-resizer slots stayed registered in every snapshot. |
| Independent activity check | During 80 seconds inside the window, the GFX interrupt count rose by 29, Mali GP by 40, and the on-screen display interrupt count by 4,808. The VDEC count stayed flat. The workload establishes graphics activity. The content and playback mode were unverified. |

The stock getter code would have returned zero for any device at the sampled instants. The kernel declined hardware counting at the getter entries, and its configuration disables kprobes and ftrace. Individual calls and brief changes between snapshots remain unmeasured. The monitor ran from RAM-backed temporary storage, used read-only access for the graphics state, and its removal was verified. The test made no firmware changes.

### Offline ARM32 build of the graphics changes

I compiled the Panasonic IOMMU driver and ARM32 DMA mapping code twice, first from the archived source, then with the two corresponding files from the pinned Hisense release. Each pair was linked into a single relocatable ARM object. Both builds used the archived candidate configuration and board flags, the same GCC 4.8.5 compiler archive as the earlier candidate, and GNU binutils 2.40 in a fresh Debian build environment. The final configuration matched the archived candidate byte for byte. [IOMMU source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/iommu/mtk_yong-v7_iommu.c) · [ARM32 DMA source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm/mm/dma-mapping.c)

The revised object supplies two of the factory driver's seven missing names, `MtkIommuGetIova` and `MtkIommuGetCpuAddr`. It also exports `MtkIommuGetSgIova`. It retains every baseline export. Its one additional external reference, `strcmp`, is present in the archived candidate kernel. Relocations confirm that the revised ARM32 mapper calls the scatter-gather writer once and has no direct call to the paired-address writer, consistent with the observed stock call pattern.

Five factory imports remain unresolved in this object-level comparison: `boolEmmcResumeFinished`, `disable_uart0`, `dump_backtrace`, `restore_uart0`, and `set_kernel_loglevel`. GCC reported a const-qualification warning in the donor scatter-gather call and a pointer conversion warning in the page-table code that also appears in the baseline. This comparison establishes what the rebuilt graphics objects provide. A full revised kernel link and a factory-driver load remain unverified.

### ARM32 backtrace export

The stock V505-G9 kernel exports `dump_backtrace` as a single ARM branch to `unwind_backtrace`. The factory `dtv_driver.ko` has four call relocations to that symbol. The Panasonic and Hisense trees already contain the same wrapper in `arch/arm/kernel/traps.c`. The patch `linux-3.18-mt5886-dump-backtrace.patch` exposes that wrapper for MT5886 with `CONFIG_ARM_UNWIND=y`. It preserves the existing behavior of the vendor tracing flags and the frame-pointer implementation. A preprocessor check covered all 16 combinations of the four relevant definitions. [Reference source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm/kernel/traps.c#L187-L238)

The baseline and patched `traps.o` compiled offline with GCC 4.8.5 and a byte-for-byte match to the archived configuration. The patched object adds exactly one export, `dump_backtrace`, and keeps the same undefined references. The new function is four bytes long and has a single branch relocation to `unwind_backtrace`, which the archived candidate kernel already defines.

The graphics and backtrace objects now account for three of the seven missing factory imports. Four remain: `boolEmmcResumeFinished`, `disable_uart0`, `restore_uart0`, and `set_kernel_loglevel`. Verification covered individual objects. A complete kernel link, a factory-driver load, and a custom kernel boot remain unverified.
