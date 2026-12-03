# MG186 inherited-display RAM diagnostic

**Verified on the TV:** the owner saw the color bars and `OWNER KERNEL` text on
the physical panel. All three 1080p framebuffers passed 51 pixel checks, and
stock SSH recovered automatically. HDMI and audio remain unverified.
See [trial evidence](../../docs/mg186-owner-display-progress.md).

The separate [zero-base variant](../../docs/mg186-zero-base-layout.md) has also
passed the hardware framebuffer test. Its patch changes the physical-base
guard and builds these modules with full-address calls. The source below and
the original DTB helper retain the earlier 16-MiB-base build assumptions;
use the variant's matching build and binding procedure for that layout.

This test adds a framebuffer interface to the owner kernel that already boots
on the V505-G9. It inherits display hardware configured by the running factory
driver. It is not a cold-boot display driver or an HDMI implementation.

`owner_scanout.c` reads three OSD planes and verifies their complete region
descriptors, disabled address translation, active addresses, dimensions, color
order, uncompressed format, non-overlapping pixel ranges, and stable state.
It requires the descriptor table's two pages to be reserved by the device tree.
Only then does it register three `simple-framebuffer` platform devices using the
unmodified `simplefb.c` from the exact owner kernel source tree. This follows the
[Linux simple framebuffer model](https://raw.githubusercontent.com/torvalds/linux/v3.18/Documentation/devicetree/bindings/video/simple-framebuffer.txt),
where hardware is already configured to scan a known memory surface.

The PID 1 diagnostic loads these modules, verifies framebuffer ioctl metadata,
draws color bars and `OWNER KERNEL / RAM BOOT / DISPLAY TEST`, and checks 17 pixel
samples per plane. It logs results to the retained RAM console and executes the
previously proven USB diagnostic. Pixel readback does not prove panel visibility.
The existing hardware watchdog remains armed and is never fed by this test.

## Scope

- Owner kernel only: fixed physical base `0x01000000`, single CPU, Trusty warm
  restart initcalls blacklisted, MMC disabled. Never load these modules in stock.
- No panel timing, clock, HDMI, power, display-register, flash, or eMMC writes.
  Pixel writes target only the validated 1920×1080 ARGB8888 surfaces.
- No stock `/dev/fb0` pool read. The stock interface describes an allocation
  pool, which is different from the three verified active surfaces.
- `clk_ignore_unused` preserves inherited clock enables during owner boot.
- If automatic stock recovery fails, stop live tests until the owner returns.

## Build and bind

1. Build `simplefb.ko` and `owner_scanout.ko` with the exact relocated owner
   kernel's kbuild/compiler. Copy its `drivers/video/fbdev/simplefb.c` beside
   this Makefile first. Verify all imported symbols against owner exports.
2. Build `init.c` statically for ARM Linux musl. `pack_initramfs.py` packages it,
   the modules, and the original USB `/init` renamed `/usb-init`.
3. Preserve the successful USB-only Image/config/symbol map and rebuild the
   kernel with this initramfs. Refresh the host Image and symbol map used by
   the existing decompressor validation and binding tools.
4. Read fresh bounded OSD metadata from the same stock boot as the newly
   allocated RAM log. The private reader verifies live driver instructions
   against the archived module SHA256 before interpreting its metadata.
5. Run the existing relocated decompressor rebind. Then run `prepare_dtb.py`
   to reserve that boot's descriptor table and add owner display properties.
6. Verify the decompressor, output hash, physical mapping, DTB reservations,
   module imports, image readback, logger nonce, and dry run. Only then use the
   existing watchdog-backed capture helper.

Captured addresses are boot-specific. Re-read and reserve them on every trial;
an old binding must never be reused after a reboot.

Private evidence and artifacts: `private/display-2026-11-28/`.

## Build iteration note

The current VM's old `scripts/Kbuild.include` still uses backslash-based `#`
escaping in `make-cmd`. With its newer GNU Make, saved `.cmd` assignments contain
bare `#` characters, which truncate the command when Make reads it. This causes
unnecessary recompilation, including bounds/offset headers and their dependents.
Upstream addressed the incompatible escaping in
[Linux commit 9564a8cf422d](https://github.com/torvalds/linux/commit/9564a8cf422d).
The corresponding change is saved in
[`patches/linux-3.18-kbuild-make43.patch`](../../patches/linux-3.18-kbuild-make43.patch)
and applied to the VM. Existing command assignments were backed up and migrated,
then checked by reading a complete compiler command through GNU Make. The third
display build rebuilt the changed initramfs and linked the image without another
full C rebuild. The private decompressor rebinder now decodes literal
`$(pound)` before its strict command check. This changes build bookkeeping,
not the TV image's intended behavior.
