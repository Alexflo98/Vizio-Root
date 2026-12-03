# MG186 cold-boot handoff

**Target** · Retail Vizio V505-G9, board family MG186, stock firmware `2.600.596.0-10`.

**Goal** · From a power-off start, have the physical TV select the owner-built kernel once and reach its `/init`, with a known way back to stock if it fails before userspace. The owner has a regular USB stick and local network access. Work with public sources without contacting Vizio or registering a partner account.

**Current result** · Only the factory kernel has been identified on the physical TV after power-on. The owner kernel reached `/init` in emulation. Retail USB image selection, acceptance of the owner kernel, and recovery from a pre-userspace hang remain unverified. The last test was an offline storage-error replay.

## What the evidence establishes

| Question | Observation | What it establishes |
| --- | --- | --- |
| Which kernel ran on the TV? | The live GNU build ID matched the archived factory kernel. Two distinct physical boots used the B root filesystem. | Both kernel partitions contain the same factory kernel component. Its build ID identifies the kernel but cannot distinguish slot A from slot B. The root filesystem label identifies a separate choice. |
| Is a stock kernel present in each slot? | On-device SHA-256 checks matched the complete 4,916,448-byte factory component in both slots. Across the full 30 MiB partitions, 703 bytes differ, all after that component. | Each slot retains the factory kernel payload. This establishes neither whole-system bootability nor automatic recovery. |
| What did the USB marker test prove? | The board emulator loaded the owner kernel independently of the stick, and reached PID 1 even with no stick attached. Separately, the same trial initramfs ran under a generic ARM test kernel against a synthetic FAT32 disk matching the physical stick’s layout. | On FAT32, a wrong ID caused zero writes. The correct ID produced the expected 76-byte `DONE.TXT`; a fresh VM verified it with zero writes. The marker alone cannot identify which kernel ran or which device supplied it. |
| Can the saved stock USB command find a kernel file on FAT32? | With an independently verified copy of the factory kernel in the root directory, the emulated command read the partition table and the volume header and reported `Unknown image type`. Removing the file produced identical reads. | This command never reached the file or signature verification. The test explicitly selected the command and says nothing about whether the retail TV selects it at power-on. |
| Is the owner image authorized by the stock signature? | The factory Linux signature verified offline. The owner package contains a legacy header and its distinct kernel payload. Its checksums passed. The factory signature does not authenticate it. | The stock signature cannot authorize this image on a path enforcing that check. The running TV exposed no explicit verdict about enforcement during its last boot. |

The physical USB stick has the 33-byte trial ID file. At staging, the completion file was absent and the TV was still in its original boot session. USB preparation did not trigger a boot.

## What happens if the selected kernel cannot be read?

The archived retail loader ran in an ARM emulator from its normal autoboot routine through its command parser and internal storage reader. The two cases used the compiled default selecting kernel A and the previously recorded environment selecting kernel B. In each failure run, the simulated storage device returned zero bytes on **one** request. A later request to either slot could have succeeded.

| Storage response | Kernel A selected | Kernel B selected |
| --- | --- | --- |
| Header and bulk reads succeed | Completed the factory-kernel bulk read | Completed the factory-kernel bulk read |
| Header read fails once | Read error, then console input | Read error, then console input |
| Header succeeds, bulk read fails once | Read error, then console input | Read error, then console input |

Across all four failures, the command returned an error and reached the first request for interactive console input. There was no second attempt at the failed read and no read from the other kernel slot before that point. The successful controls stopped after the bulk read, before kernel execution.

The emulator supplied device initialization, the partition inventory, console I/O, and the storage read responses. These results describe what the loader did **after the storage driver reported failure**. They do not cover retries inside the physical eMMC controller, a watchdog reset while the loader waits, slot selection on a later power cycle, or a kernel that hangs after handoff.

## Evidence that would advance the investigation

- **USB selection.** A documented one-time, non-installing boot procedure for this retail board, or a continuous physical boot record showing a stock image selected from removable media. The ordinary USB firmware updater installs an update and should not be treated as this test.
- **Kernel identity.** For a future successful trial, correlate a physical power cycle, the running owner kernel’s GNU build ID, and the execution of its `/init` in that same boot. The dashboard, a changed boot ID, and `DONE.TXT` each answer different questions.
- **Recovery.** A physical record of a failure before userspace followed by a known stock boot would establish recovery for that specific failure. Two intact kernel copies and a successful emulator read do not establish this.

The accompanying JSON lists the checked artifact hashes, measured write counts, and per-run storage outcomes. It can be read without access to the original Mac or TV. [Evidence data](evidence/mg186-cold-boot.json)
