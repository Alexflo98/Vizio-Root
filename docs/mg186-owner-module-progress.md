# MG186 owner module compatibility, November 28, 2026

**Verified on the TV:** the new candidate supplies six previously missing
factory interfaces and handles out-of-range module calls through nearby
veneers. The owner probe loaded, called all six interfaces and reported PASS.
All 51 display pixel checks also passed. Independent RAM and USB logs preserve
the result; the watchdog restored stock SSH in 87.631 seconds. This establishes
the probe's software interfaces and call path, not full factory-driver operation.

## Six interfaces implemented

The [kernel patch](../patches/linux-3.18-mg186-factory-interfaces.patch) is applied
only to the isolated `/var/tmp/mg-compat-build/linux-3.18` tree. It includes:

- `MtkIommuGetIova` and `MtkIommuGetCpuAddr`, with their actual backing arrays,
  device-name lookup and setters from the previously examined MediaTek source.
  The separate scatter-gather writer and its ARM32 DMA call site are included;
  scatter-gather updates do not populate the paired CPU/DMA arrays.
- `dump_backtrace`, exposing the existing ARM unwind wrapper for this board.
- `disable_uart0` and `restore_uart0`, exposing and enabling the existing UART
  suppression feature. Disabling updates the software flag and timer expiry;
  the source's timer-arming call remains commented out, matching stock behavior.
- `set_kernel_loglevel`, which clamps a signed input to `0..7`, matching the
  stock ARM `usat #3` instruction.

The IOMMU source comes from the pinned Hisense MediaTek release, SHA256
`2703d6221f8a2f4c0c6b94b2d2db2191ba52001176a8d33409840c85ef9a3383`.
The corresponding ARM32 DMA change adds only the scatter-gather bookkeeping
call. [IOMMU source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/drivers/iommu/mtk_yong-v7_iommu.c)
· [ARM32 DMA source](https://github.com/opensource-hisense/SmartTV-Series9/blob/edaaef15095a3cca91f96268777b24ecf34cc379/kernel/linux-3.18/arch/arm/mm/dma-mapping.c)

The linked image retains every previous export. Besides the six required names,
the donor code also exports `MtkIommuGetSgIova`. All imports of the two display
modules and the test module resolve. The kernel configuration differs from the
successful zero-base build only in the initramfs source path; MMC stays disabled.

Actual stock and owner ARM code agreed in 112 offline executions covering signed
log-level boundaries, UART flag restoration, timer-expiry wraparound, paired
IOMMU state, separate scatter-gather state, and unknown devices. The IOMMU
device-index lookup was stubbed with controlled indices. The backtrace wrapper
was also verified as a direct branch to the existing unwinder.

## Module call ranges

[`arm_veneers.py`](../tools/owner-modules/arm_veneers.py) preserves the original
module metadata and adds nearby leaf veneers and unwind entries. The earlier
unmodified `simplefb.ko` fails in the actual compiled kernel relocator, while
the transformed copy passes. The following factory copies also passed offline:

| Module | Redirected external calls | Veneers | Added executable bytes |
| --- | ---: | ---: | ---: |
| `dtv_driver.ko` | 12,089 | 203 | 1,624 |
| `driver_cli.ko` | 15,188 | 2,265 | 18,120 |
| `mtkdolby.ko` | 379 | 21 | 168 |
| `sym_reader.ko` | 311 | 44 | 352 |

Validation used the kernel's compiled relocation routine, checked the generated
branch destinations and ordered unwind tables, and executed representative
branches while checking register, condition-flag and stack preservation. Missing
and peer symbols used synthetic addresses only inside the emulator. None of the
factory copies was loaded on the TV.

The factory modules and the owner probe have identical version-magic strings,
344-byte module structures, and matching initialization/cleanup field offsets.
None has a `.pv_table`. These checks cover module metadata only; they do not
prove all driver-facing structures or hardware initialization paths compatible.

## Hardware trials 1 and 2: logs unavailable

The watchdog restored stock SSH in 94.272 seconds with all four CPUs online and
all diagnostic modules absent. The selected buffer at `0x265d0000` contained
neither a recognized log header nor its original nonce; cached and uncached
readbacks differed. A stock-startup overwrite is a plausible explanation, but
the data cannot establish whether the owner interface probe passed.

The second trial used the same uncompressed kernel and a fresh allocation at
`0x24900000`. Stock recovered in 94.336 seconds, but that buffer was also reused;
the returned bytes included stock application data. Neither trial proves that
the owner probe passed or failed. Exact inputs and readbacks are saved in
`private/driver-compat-2026-11-28/trial1-log-unavailable/` and
`trial2-log-unavailable/`.

## Hardware trial 3: interfaces and veneers passed

The next image adds USB log snapshots to PID 1. The helper discovers only
USB-backed VFAT volumes, requires a unique matching `MG186.ID`, checks it again
after mounting read-only, and creates a unique log with `O_EXCL`. It drains
`/dev/kmsg` without blocking, flushes snapshots around module loads, then closes
and unmounts the volume. It preserves existing files, including `DONE.TXT`.
The logger passed ARM execution with controlled syscalls for wrong, duplicate
and non-USB identities, existing files, short writes, interrupted writes, 600
initial records, advancing snapshots, lost records and cleanup.

On hardware, USB setup succeeded at 3.295 seconds; all three framebuffers passed
by 3.377 seconds. The transformed probe then loaded with 11 external calls
through eight veneers. It exercised the UART flag setters, log-level clamp,
unknown-device IOMMU getters and actual backtrace wrapper, restored the changed
software state, and reported PASS at 3.413 seconds. The USB log was closed and
unmounted at 3.457 seconds. No factory module was inserted into the owner kernel.

The selected RAM log at `0x21860000` also survived this trial: 58,696 text bytes,
zero wraps, identical cached/uncached reads. The USB copy contains 60,393 bytes
with its unique run ID and final-snapshot marker. Both record the layout guard,
all pixel checks and interface PASS, with no panic, Oops or unresolved-symbol
failure. The panel was not separately observed during this trial.

Stock SSH recovered with boot ID `42cc8ef8-3111-47c1-90ef-917848b4cedd`, CPUs
`0-3`, and all five diagnostic modules absent. The prior display and zero-base
build trees remain unchanged. No persistent firmware was written; the only new
USB file is `OWNER-8d5c9954336f4352864710acc0dc5dad.LOG` on the selected diagnostic
drive.

| Artifact | SHA-256 |
| --- | --- |
| Owner Image with USB logging | `f558d39aa9f77fea8c0022f63353b91bf362539faeb774a93d37f0c6815c6c27` |
| Bound zImage + DTB | `448786c56b97360c63efca608ba959e228a393692e486a0fab9ada71805d8779` |
| USB log | `bca7686a902858d003cabc1cccda0d47bc3414ebf4fe08d7e436375f023cbb04` |

Sources, build inputs, transformed modules, offline checks, both logs and stock
recovery proof are archived in
`private/driver-compat-2026-11-28/trial3-success/`. The bound image contains an
expired RAM allocation and OSD reservation; a new run needs fresh metadata and
binding. USB logging also requires a new run ID and rebuild because it refuses
to replace an existing log file.

## Remaining native-driver work

The TV driver's 218 strong imports now have 197 kernel providers and 18 peer
providers. Three names remain unresolved: `boolEmmcResumeFinished`,
`msdc_partread`, and `msdc_partwrite`. These have not been replaced by dummy
success routines or enabled through a writable eMMC driver.

The resume flag is referenced from `_mt53xx_STR_resume`. The partition routines
are called by `MSDCPART_Read`, `MSDCPART_Read64`, `MSDCPART_Write`, and
`MSDCPART_Write64`. The published storage API uses an integer partition number,
64-bit offset, 64-bit length and buffer pointer. Providing appropriate partition
data and storage semantics is the next compatibility step, followed by further
ABI and initialization checks. HDMI, audio and full TV controls remain untested.

Subsequent [audio work](mg186-owner-audio-progress.md) prepares the ALSA module,
checks its PCM callbacks offline and verifies stock-kernel registration. Actual
audio playback under the owner kernel remains unverified.

Private build sources, input hashes, transformed copies and validation reports
are in `private/driver-compat-2026-11-28/`.
