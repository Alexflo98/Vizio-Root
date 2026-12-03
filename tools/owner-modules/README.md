# MG186 owner-module compatibility tools

The [retained logger allocation profile](../../docs/mg186-ram-log-allocation.md)
adds `ram_log_probe.c`, its host harness and `ram_log_receipt.py`. It replaces
neither the kernel nor existing trial scripts: it prepares one bounded, owned
64 KiB stock allocation for a newly bound diagnostic. The profile accounts for
the different stock and owner memory zones. All current checks are offline;
the allocation's physical retention still needs a new owner test window.

The [offline mute-package assembler](../owner-trial/README.md) now binds captured
receipts, the exact diagnostic Image and final DT. A separate generated loader
checks its own actual staging allocation before copying. The completed package
is a synthetic rehearsal, not a live trial; existing archived runners remain
unchanged.

`arm_veneers.py` prepares **copies** of ARM32 modules for the owner kernel whose
text starts at virtual `0xc1008000`. Some module-to-kernel calls exceed ARM's
direct branch range. The transform redirects external ARM calls and jumps
through local, full-address veneers, without changing the kernel module
structure or requiring a new kernel loader.

```sh
python3 tools/owner-modules/arm_veneers.py INPUT.ko OWNER-COPY.ko \
  --expect-sha256 SHA256
```

The input and output paths must differ; an existing output is rejected.
`SHA256` is the expected hash of the entire original input. For the archived
factory modules with Linux 3.18 signature trailers, explicitly add
`--strip-module-signature`. Modification cannot preserve that signature: the
output is an unsigned owner-kernel copy, and the original file stays intact.
Trailer parsing checks bounds but does not authenticate the original signature.
The current owner kernel already uses `CONFIG_MODULE_SIG=n` for its own modules.

The tool appends veneers to the executable sections that contain the calls.
Each veneer is `ldr pc,[pc,#-4]` followed by a relocated full destination address.
It preserves registers, flags, SP and LR. The original call retains its condition
and link bit. Separate core, init, exit and hot/unlikely sections retain their
original lifetimes and placement. The factory audio module's legacy
`.devinit.text` and `.devexit.text` sections are also supported with their
matching unwind tables. These are ordinary ARM ELF relocations; see
the [Arm ELF ABI](https://github.com/ARM-software/abi-aa/blob/main/aaelf32/aaelf32.rst).

Existing EHABI tables gain sorted leaf-unwind records. New local function and
ARM/data mapping symbols are inserted before the global symbols; every original
relocation index, including debug records, is remapped accordingly. The original
symbols retain their metadata, section and offset, and `.gnu.linkonce.this_module`,
`.modinfo`, and `.ARM.attributes` retain their bytes. The transform rejects Thumb
branches, weak external branches, unexpected instructions, missing unwind tables,
unsupported ELF structures, and already-transformed inputs.

The private validation runs the **actual compiled owner-kernel `apply_relocate`**
in Unicorn. It reproduces the old `simplefb` range failure, loads the transformed
relocations, checks ordered unwind coverage, and executes representative branch
paths while verifying registers, flags and stack preservation. For factory
modules, missing and peer imports use synthetic addresses only inside the
emulator. Those addresses are never written into the output files. This test
does not run the factory driver's initialization or establish its full ABI.

`compat_probe.c` is a RAM-only test of six owner-kernel interfaces. It checks
UART suppression software state and restores it, checks and restores the log
level, verifies the two IOMMU getters on an unknown device, and calls the
backtrace wrapper. It performs no storage or display-control-register accesses.
Its compiled module is transformed with the same veneer tool before testing.

`clock_status_probe.c` is a separate read-only clock-meter diagnostic for the
pinned ARM32 MT5886 configuration. It maps only the 16-byte meter region at
`0xf000d0c0`, takes three control/count/control snapshots using ordered `readl`,
logs the raw values and unmaps before returning. It rejects interrupt context
or disabled IRQs before mapping and handles mapping failure without reads. It
has no parameters, register writes, calibration start, reset, audio controls,
background work or frequency/readiness claim. Other users may change the meter
between its reads; this probe does not claim exclusive ownership or atomicity.

The module builds with long calls against the current owner kernel. Ten cases
execute its actual compiled init/exit after relocation by that kernel's real
module loader, checking failed mapping, interrupt context, changing readings,
nine-read bounds and absence of MMIO writes. All four imports resolve to real
exports. IO mapping, register values and logging are modeled. Evidence:
`private/audio-clock-probe-2026-11-29/`. A later physical owner-kernel trial
successfully loaded this module and recorded three matching observations in
both retained RAM and USB logs. Automatic stock recovery took 94.323 seconds;
all four CPUs returned online. Evidence: `private/audio-clock-trial-2026-11-29/`.
The count remains stored state, not a freshly measured audio frequency.

`clock_status_init.c` supplies a dedicated PID 1 for this trial. It starts the
existing USB logger, loads only `owner_clock_status.ko`, closes the log, and
waits for the already-armed watchdog. It does not feed/disarm that watchdog,
request a software reboot, start audio or draw to framebuffers. A private
`usb-log-run.h` supplies the verified USB volume ID and a fresh run ID.
`pack_clock_status.py` produces an ARM32-only deterministic archive containing
that PID 1, the single module and required device/sys directories. Before a live
run, verify the exact embedded archive, module imports, decompressed Image,
protected layout and all fresh boot/log/display bindings. Completed per-boot
images are evidence, not reusable deployment packages.

`clock_diag_probe.c` is the separate, explicitly armed one-shot diagnostic for
the owner kernel's clock adapter. Parameters are `arm` (default false), `source`
(3 or 5) and `max_polls` (1..1024, default 128), with no writable sysfs parameters.
It claims the lease with `THIS_MODULE`, traces once, logs complete/partial raw
evidence and attempts read-only release once. After any successful claim it
returns init success, including on trace/release failure: this kernel frees a
module on init error even when it has an extra reference. Identity/lease storage
is permanent BSS. There is no exit function; the dedicated module stays loaded
until watchdog recovery even after clean release. Do not force-unload it.

`clock_diag_init.c` requires successful USB logger setup before loading this
module exactly once with `arm=1 source=3 max_polls=128`. It logs whether the
module loaded, not whether the clock is ready; the module's trace carries the
diagnostic result. Every failure leads to log completion and an indefinite
pause for the pre-armed watchdog. `pack_clock_diag.py` accepts a static ARM32
`clock-diag-init` and ARM32 `owner_clock_diag.ko`, validates their ELF ranges and
tables, and writes `clock-diag-initramfs.cpio` with only those two regular files
and fixed console/directories. It supplies no libraries or shell.

The exact final module passed 90 instruction-level cases, including the actual
kernel relocator, module init, adapter and diagnostic. All eight imports matched
real export entries. PID 1 passed 17 sanitizer scenarios and the packer six test
groups. The physical trial completed all five meter writes and 53 busy/idle
polls, returning raw APLL1 count 12,583. Bit 31 returned at completion; release
refused and retained ownership until automatic recovery in 93.829 seconds.
RAM and USB logs agree. These observations establish no frequency, reset
semantics, PLL lock or audio readiness. No audio start/unmute or storage flashing
occurred. Evidence: `private/audio-clock-diag-2026-11-29/`. All completed boot
bindings have expired; preserve them and prepare new bindings for another trial.

`usb_bootlog.h` gives the diagnostic PID 1 a second log destination. It discovers
only USB-backed VFAT volumes, mounts them read-only, and requires exactly one
matching `MG186.ID`. A second ID check precedes the writable remount. It creates
an exclusive `OWNER-<run>.LOG`, reads `/dev/kmsg` without blocking, and flushes
snapshots before unmounting. Existing files are never replaced. The caller
supplies separate 32-digit hexadecimal volume and run IDs; these are not built
into this public helper. ARM execution with mocked syscalls covers mismatched,
duplicate and non-USB devices, existing files, 600 initial records, short writes,
interruptions, advancing snapshots, lost records and cleanup.

See [compatibility progress](../../docs/mg186-owner-module-progress.md) for build,
offline checks, hardware evidence and remaining work.

## One-shot mute diagnostic

[`mute_diag_probe.c`](mute_diag_probe.c) is the explicit caller for the new
[Linux mute adapter](../owner-audio/aproc_mute_linux.h). Its only parameter is
`arm`, default false. An armed invocation claims once, asserts once, logs all
valid preflight/per-pin fields and attempts release once. It never starts
audio, programs a PLL or unmutes. Owner identity and lease live in BSS. After
successful claim, module init always succeeds, even when assertion or release
fails, so the loader cannot free storage that a retained lease references.
There is no module exit. A loaded module is not proof of digital or acoustic
mute; inspect the individual report fields.

[`mute_diag_init.c`](mute_diag_init.c) starts USB logging before loading only
`/owner_mute_diag.ko` with `arm=1`. It snapshots/closes the log and waits for
the pre-armed watchdog without unloading, feeding/disarming the watchdog,
rebooting or drawing. It needs a fresh private `usb-log-run.h`; no usable live
bindings are supplied in this repository.

[`pack_mute_diag.py`](pack_mute_diag.py) accepts a static ARM32
`mute-diag-init` and an ARM32 `owner_mute_diag.ko` in the supplied directory.
It validates their ELF structure and emits `mute-diag-initramfs.cpio` with
exactly those two regular files (PID 1 renamed to `init`), `dev`, `sys`,
`dev/console` and the trailer. ELF validation does not establish module ABI,
relocation support, watchdog configuration, profile ownership or physical
readiness. The private static compile used explicit placeholder bindings and
must never be deployed. No fresh full trial Image has been assembled.

From the repository root, reproduce the public control-flow/packaging tests:

```sh
clang -std=c11 -O1 -g -Wall -Wextra -Werror -pedantic \
  -fno-omit-frame-pointer -fsanitize=address,undefined \
  tools/owner-modules/test_mute_diag_init.c -o /tmp/test-mute-diag-init
/tmp/test-mute-diag-init
python3 tools/owner-modules/test_pack_mute_diag.py
```

The PID-1 test passes **17 scenarios** with modeled syscalls/USB behavior.
The packer passes **eight groups** with synthetic ELF inputs, including
malformed/static validation, bounds, fixed archive entries, deterministic
output and failure preservation. The static ARM PID 1 also compiles and passes
structural ELF checks. These tests do not mount a device or operate the TV.
See the [current evidence summary](../../docs/evidence/mg186-audio-mute-2026-11-29.json)
for the matching compiled module and backend evidence.

The module compiles against the exact 22-component mute kernel. An offline
proof executes **156 module/backend cases** after the actual kernel relocator
applies 22 relocations using seven genuine exports. It checks sole/default
parameter, permanent BSS owner/lease and null exit from the ELF, then executes
actual init, backend, pure core, locks, IRQ and MMIO instructions. All 62 MMIO
deadline boundaries preserve log/report parity and successful init after claim.
The surrounding module-loader lifecycle, resources and hardware are modeled.
This module has not been loaded on the TV.
