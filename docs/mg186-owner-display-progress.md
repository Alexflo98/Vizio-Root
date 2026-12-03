# MG186 owner display work, November 28, 2026

**Latest confirmed result:** the owner watched the physical TV display color
bars and `OWNER KERNEL` text during trial 4. The retained kernel log also confirms
three 1920×1080 framebuffers and all 51 pixel checks. Stock SSH recovered
automatically with all four CPUs online. HDMI operation, audio, and independent
cold boot remain unverified.

A later [zero-base layout variant](mg186-zero-base-layout.md) also passed all
51 pixel checks on the TV and recovered automatically. It resolves the
factory-driver address-conversion mismatch while retaining the protected
physical kernel entry. Panel visibility was not separately observed in that
later trial.

This adds an inherited framebuffer interface without loading the factory TV
driver or changing panel timings. The earlier USB-only kernel and evidence are
preserved separately.

## Display layout established on stock

The stock framebuffer ioctl describes a 1280×720 graphics pool with base
`0x471f5000`, length `0x07ccb000`, and end `0x4eec0000`. It does not identify the
active scanout. Bounded metadata reads instead identified three active planes:

| Plane | MMIO base | Bitmap at the first trial | Extent |
| --- | --- | --- | --- |
| 0 | `0xf0021100` | `0x4d705000` | 8,294,400 bytes |
| 1 | `0xf0021200` | `0x4e6d7000` | 8,294,400 bytes |
| 2 | `0xf0021300` | `0x4af78000` | 8,294,400 bytes |

All three use 1920×1080, stride 7680, color mode 14, and channel selectors
A/R/G/B = 3/2/1/0. Compression, mirror, and vertical flip are disabled. The OSD
address-translation enable bits are clear. Each extent lies wholly within the
graphics pool and outside the kernel's System RAM ranges; the three do not
overlap.

The live metadata getters were matched byte-for-byte, including relocated
literal pointers, to factory `dtv_driver.ko` SHA256
`6b957cdc00c1830879b99fbafc554e2cd4b91bf756759d0d7f9b3532fff12047`.
The actual ARM getters were also executed offline on the captured descriptors,
including a compression-bit mutation to check the decoder. This validates the
descriptor interpretation; it does not emulate display hardware.

The descriptor table moves between boots. Each image must reserve two pages
covering the current table and use a fresh RAM-log binding for the same boot.
The runtime adapter checks `PageReserved` and re-reads the live hardware header
and bitmap addresses before registering any framebuffer.

## Diagnostic implementation

[`tools/owner-display`](../tools/owner-display/README.md) contains the adapter,
PID 1 program, initramfs packer, and device-tree preparation tool. The generic
`simplefb.c` is copied unmodified from the same owner kernel tree at build time.
Both modules' imports resolve against that kernel. The new PID 1 draws a labeled
test pattern only after all three regions pass strict validation; it then checks
17 pixels per plane and resumes the original USB diagnostic.

The kernel retains the previously proven relocation, Trusty exclusions, MMC
disablement, and 45-second recovery watchdog. `clk_ignore_unused` preserves
inherited clock enables. The display adapter never writes hardware control
registers. No firmware storage is changed.

## Trial 1: syscall argument issue, automatic recovery confirmed

The new image booted to the display PID 1. `init_module` returned `EFAULT` before
any framebuffer registration or pixel write. In ARM musl, `off_t` is 64-bit;
passing it directly through the variadic `syscall` interface placed its high
word where the kernel expected the module-parameter string pointer. The fix
casts this bounded module size to `unsigned long`.

An offline ARM execution check captured the syscall registers at SVC. The old
call passed argument pointer zero; the fixed call passed a valid empty string.
No real syscall was issued in that check.

The first trial recovered stock SSH automatically after 91 seconds, with all
four CPUs online. Its retained 54,516-byte kernel log had no wraps, and cached
and uncached reads agreed. Trial evidence is in
`private/display-2026-11-28/trial1/`.

## Trial 2: dynamic status bit, validation stopped pixel writes

The corrected syscall loaded `simplefb.ko` successfully. The adapter found valid
descriptors on planes 0 and 1, including newly selected buffers within the known
pool. Plane 2's control word was `0x0120c001` rather than the earlier
`0x0020c001`, so the strict control-word check rejected it before any framebuffer
was registered or pixels were written. Stock SSH recovered automatically after
135 seconds. The retained log was 55,304 bytes with matching cached/uncached
reads and no wraps.

Factory `_OSD_PLA_GetHdrIrqStatus` decodes byte 3, bit 0 of the cached control
word: precisely the differing bit 24. The live getter's instructions were again
matched to the archived binary. The adapter now masks only this changing
interrupt-status flag in its control and snapshot comparisons. Enable, layout,
address translation, descriptors, bounds, and overlap checks remain unchanged.
Trial evidence is in `private/display-2026-11-28/trial2/`.

## Trial 3: framebuffer registration and pixel readback passed

Both modules loaded successfully. Runtime checks accepted the reserved descriptor
table at `0x13c18000` and the three then-active surfaces:

| Framebuffer | Physical base | Result |
| --- | --- | --- |
| `fb0` | `0x4c733000` | Registered; 17/17 sample reads matched |
| `fb1` | `0x4e6d7000` | Registered; 17/17 sample reads matched |
| `fb2` | `0x4af78000` | Registered; 17/17 sample reads matched |

The drawing program wrote color bars and `OWNER KERNEL / RAM BOOT / DISPLAY TEST`
into each surface. It completed all three by 0.759 seconds after kernel entry
and then executed the original USB diagnostic. The retained log reports:

```text
owner-display: READY three validated 1920x1080 ARGB8888 surfaces
owner-display-init: RESULT 3/3 framebuffer writes verified; no visual confirmation
```

The 57,160-byte console log had no wraps; cached and uncached RAM reads agreed.
Stock SSH returned after 92.251 seconds. The recovered boot ID was
`2ee76329-c948-48a9-acea-14f0dd5073c5`, CPUs were `0-3`, and none of the diagnostic
modules remained loaded. No eMMC or firmware storage was written.

| Artifact | SHA-256 |
| --- | --- |
| Owner Image | `615629c1ad9569ca18c749036732155e7869ef536bdf3948d30c8374b0b95bee` |
| Bound zImage + DTB | `e2a022a687886b650125f25a5b8ea46446f56b4616aaafd8e21a4fc0c5b2a09e` |

Exact sources, modules, initramfs, kernel, device tree, log binding, raw logs,
recovery evidence, and `proof.json` are archived in
`private/display-2026-11-28/trial3/`. The bound image is specific to that completed
stock boot and must not be reused directly.

At the end of trial 3, the next display checkpoint was an owner-observed trial to confirm that the
physical panel shows the pattern. Pixel readback establishes the CPU framebuffer
path, not final panel scanning or backlight behavior. HDMI selection and audio
still require a compatible hardware-control path; see the concrete address
translation issue in [factory-driver compatibility](mg186-factory-driver-compatibility.md).

## Trial 4: physical panel confirmed by the owner

After returning home, the owner confirmed they were watching the TV. The same
kernel and display modules used in successful trial 3 were verified by hash;
only the per-boot log binding and descriptor reservation were refreshed.
During the test, the owner reported: **"Color bars and OWNER KERNEL text."**
This is direct owner observation of the physical panel, rather than a software
preview or an inference from framebuffer memory. No screenshot was captured.

The retained log confirms successful module loading, framebuffer registration,
drawing, and all 51 pixel checks. The surfaces were `0x4c733000`, `0x4deee000`,
and `0x4af78000`; the descriptor table reservation began at `0x14e88000`.
Stock SSH recovered automatically after 98.983 seconds with boot ID
`e6d1e421-b180-4e26-a9c6-6f975ceb6f95`, CPUs `0-3`, and no diagnostic modules
remaining loaded. The 57,159-byte log had zero wraps and identical cached and
uncached reads. No flash/eMMC changes were made.

The appended image SHA256 was
`e4fe622f4485d99b73ce082c12d7cc529b42b43946744c2c6119369bca1ce9e7`;
the uncompressed Image SHA256 remains the trial-3 value above. Exact inputs,
logs, recovery checks, `observation.json`, and `proof.json` are archived in
`private/display-2026-11-28/trial4-observed/`. That completed boot's bound image
must not be reused without a fresh reservation and log allocation.

The inherited display path is now visibly established. HDMI input selection,
audio, ongoing user controls, and a persistent boot arrangement are subsequent
work; the test remains a temporary RAM boot with automatic recovery.
