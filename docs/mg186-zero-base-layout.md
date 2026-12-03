# MG186 zero-base linear mapping with relocated kernel text

**Verified on the TV:** the owner kernel keeps the factory driver's expected
zero-base address conversion while placing its own code above protected stock
text. The successful trial reached PID 1, loaded both owner display modules,
and passed all 51 pixel checks. The watchdog restored stock SSH in 98.743
seconds with all four CPUs online. The owner did not separately observe this
trial's panel; the earlier layout's visible pattern was already confirmed.

## Address layout

| Item | Earlier display kernel | New variant |
| --- | --- | --- |
| `CONFIG_PHYS_OFFSET` | `0x01000000` | `0x00000000` |
| `TEXT_OFFSET` | `0x00008000` | `0x01008000` |
| `PAGE_OFFSET` | `0xc0000000` | `0xc0000000` |
| Physical entry / `ZRELADDR` | `0x01008000` | `0x01008000` |
| Linked entry `_text` | `0xc0008000` | `0xc1008000` |
| Physical page directory | `0x01004000` | `0x01004000` |
| Normal RAM conversion | physical = virtual − `0xbf000000` | physical = virtual − `0xc0000000` |

The actual factory `PHYSICAL` and `VIRTUAL` instructions were executed offline
with an empty registered-mapping list. Five sample RAM buffers translate
correctly with the new layout. The previous layout is wrong by 16 MiB in each
case. Only the two locking calls were stubbed. This establishes the fallback
address arithmetic, not complete driver compatibility.

The new DTB explicitly reserves physical `0..0x01000000`. With the retained
`CONFIG_HOTPLUG_CPU=y`, the kernel also reserves the area below `_stext`.
The early RAM console asserts `_text` at physical `0x01008000`, virtual
`0xc1008000`, and a reservation covering the protected low area. Kernel entry
tests execute the actual ARM assembly, checking every linear-map section,
page-directory location, log handoff, BSS clearing, and all observed writes.
Those emulator tests stub CPU setup and MMU effects; live boot is separate
evidence.

## Changes and reproduction

The isolated build tree is `/var/tmp/mg-layout-build/linux-3.18` in the `mg` VM.
The earlier successful tree `/var/tmp/mg-log-build/linux-3.18` remains unchanged;
its Image still hashes to
`615629c1ad9569ca18c749036732155e7869ef536bdf3948d30c8374b0b95bee`.

- [Kernel layout patch](../patches/linux-3.18-mg186-zero-base-relocated-text.patch)
  splits an otherwise unencodable ARM immediate into two instructions and adds
  the runtime layout/reservation assertion.
- [Display variant patch](../patches/owner-display-zero-base-long-calls.patch)
  changes only the expected physical-base build guard and adds `-mlong-calls`
  to the two owner display modules. GCC emits full-address calls for external
  functions. [GCC 4.8.5 ARM options](https://gcc.gnu.org/onlinedocs/gcc-4.8.5/gcc/ARM-Options.html)
- [Entry checker](../tools/owner-handoff/check-arm-entry-layout.py) accepts the
  Image, symbol map, physical base and text offset. Both the earlier and new
  layout passed, with tracing enabled and disabled.

Use `CONFIG_PHYS_OFFSET=0x00000000` and pass these overrides to every kbuild
invocation for this variant:

```text
TEXT_OFFSET=0x01008000 ZRELADDR=0x01008000
PARAMS_PHYS=0x01000100 INITRD_PHYS=0x01800000
```

The modules must be built against this exact tree. The runtime relocation
audit reproduces the earlier failing direct branch and verifies that the new
modules have no range-limited external branches. Their remaining external
relocations are `R_ARM_ABS32` and `R_ARM_NONE`, supported by this kernel's
unchanged loader. All imported names resolve.

The new private binder uses the isolated tree, checks the linked entry,
refreshes the decompressor's complete-Image checksum, and binds the image to a
fresh held high-RAM allocation and the current boot's OSD descriptors. The old
PHYS_OFFSET-16-MiB binder and DTB preparation helper must not be used unchanged.
The decompressor's `zreladdr`, 4 MiB staging mappings, full LZO output, final
branch registers, DTB reservations, upload readbacks and logger nonce are checked
before launch. The fixed stock handoff module remains unchanged.

## Trials

**Trial 1 — incorrect diagnostic symbol.** The kernel reached its early RAM
console with the correct zero-base mapping and low-memory reservation. The
new assertion mistakenly compared `_stext` (entry plus `0x2c0`) with the address
of `_text`. It intentionally panicked before display code ran. The watchdog
restored stock SSH in 91.311 seconds. Changing the check to `_text` fixed it;
offline execution of the compiled routine reproduces the old failure, accepts
the correct layout, and rejects an incomplete reservation or mutated entry.
Evidence: `private/driver-layout-2026-11-28/trial1-guard-symbol/`.

**Trial 2 — ARM module call range.** The layout assertion passed and PID 1 ran.
The loader rejected `simplefb.ko` because its direct call from `0xbf000088` to
`unregister_framebuffer` at `0xc11de874` exceeds the ARM branch range. No display
module initialized or pixels were drawn. Stock recovered in 94.174 seconds.
This source tree lacks `CONFIG_ARM_MODULE_PLTS`; compiling our two source
modules with full-address calls removes their out-of-range external branches.
Evidence: `private/driver-layout-2026-11-28/trial2-module-range/`.

**Trial 3 — complete display path restored.** The runtime layout assertion
passed, including the protected low-memory reservation. Both modules loaded
successfully. The three 1920×1080 surfaces were `0x4d705000`, `0x4deee000`, and
`0x4af78000`; their descriptor table was reserved at `0x17168000` for 8192 bytes.
The drawing program passed 17 pixel samples per framebuffer and completed
the three surfaces by 0.764 seconds after kernel entry.

The retained 57,289-byte console had zero wraps, identical cached/uncached
reads, and no kernel panic or Oops. Stock recovered automatically after 98.743
seconds with boot ID `9ea020f6-9df7-4fe4-8377-038fb495e453`, CPUs `0-3`, and
all four diagnostic modules absent. No factory module was loaded into the
owner kernel and no flash/eMMC was written.

| Artifact | SHA-256 |
| --- | --- |
| Owner Image | `f4f6315c2cc6341ed302d3f33ee630cbb029d3aa59b579f83ff650de1c61f5d6` |
| Bound zImage + DTB | `ed848c8dd3d429708735a89864542503ac916bfb897efb576946a5e1e58da311` |

Exact sources, patches, modules, initramfs, build arguments, image hashes,
validation results, RAM log, and recovery proof are archived in
`private/driver-layout-2026-11-28/trial3-success/`. Its log allocation and OSD
reservation belong to a completed boot: that bound image must not be reused
without fresh metadata and a new log allocation.

## Remaining native-driver work

The factory TV module has not been inserted into this kernel. In this preserved
build, its 218 strong imports resolve to 191 kernel exports and 18 peer-module
exports; nine names remain missing:

```text
MtkIommuGetCpuAddr  MtkIommuGetIova  boolEmmcResumeFinished
disable_uart0  dump_backtrace  msdc_partread  msdc_partwrite
restore_uart0  set_kernel_loglevel
```

The two `msdc_*` interfaces are absent because the diagnostic deliberately
disables eMMC. Earlier object-level work covers three of the other names but
has not been integrated into this booted kernel. Missing-name resolution alone
does not verify structure layouts, initialization behavior, or DMA operation.
Prebuilt factory modules also still contain direct branches and require a
separate branch-range solution; the compiler flag only fixes our source-built
modules. HDMI, audio, controls and persistent boot remain subsequent work.

The [subsequent module compatibility build](mg186-owner-module-progress.md)
integrates six of these interfaces and prepares nearby branch veneers for
copies of the prebuilt modules. It keeps this successful tree unchanged.
