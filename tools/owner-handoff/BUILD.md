# Building owner_handoff.ko

The module must be built **on a Linux host** against the vendor Linux 3.18.25
source. Kbuild's host tools (`fixdep`, `modpost`, `genksyms`) do not build cleanly
on macOS — that is the wall the vendor kernel build hit — so this cannot be done on
the Mac. No persistent change to the TV is involved in building.

## What must match

The running stock kernel accepts a module only if its **vermagic** equals:

```
3.18.25 SMP preempt mod_unload ARMv7
```

`CONFIG_MODVERSIONS` and `CONFIG_MODULE_SIG` are **off** on this kernel, so there
are no per-symbol CRCs and no signature to match — **only the vermagic string**.
Any Linux 3.18.25 ARM tree configured `SMP=y PREEMPT=y MODULE_UNLOAD=y` produces
that string. Build against the **vendor source** anyway, so struct layouts
(`struct file`, `task_struct`, cpumask, …) match the running kernel exactly; with
MODVERSIONS off a layout mismatch would load and then crash, with no CRC to catch
it.

## Inputs (on disk)

- Source: `…/firmware/board-support/mg186/sources/panasonic-euidtv19m/linux-3.18.tgz`
  (SHA-256 `73a6b541…`, prefix dir `linux-3.18/`).
- Stock config: `stock-kernel-3.18.25.config` (this dir; pulled from the TV's
  `/proc/config.gz`). Use it as `.config`.
- Toolchain: the stock kernel was built with **Linaro GCC 4.8.2** (`arm-linux-gnueabihf`).
  Use that or a compatible `arm-linux-gnueabi(hf)-gcc`. (Clang built *objects* in the
  vendor attempt but did not complete a kernel link; GCC is the safe choice.)

## Steps (Linux host)

```sh
# 1. unpack the vendor source
tar xzf linux-3.18.tgz && cd linux-3.18

# 2. use the stock config and prepare the tree for out-of-tree modules
cp /path/to/stock-kernel-3.18.25.config .config
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- olddefconfig
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- modules_prepare

# 3. build the module against this prepared tree
make -C "$PWD" M=/path/to/Vizio-Root/tools/owner-handoff \
     ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- modules

# 4. VERIFY vermagic before copying anything to the TV
modinfo owner_handoff.ko | grep vermagic
#   expect: vermagic: 3.18.25 SMP preempt mod_unload ARMv7
```

If `modules_prepare` is already done in the tree codex reconstructs, skip to step 3
with `KDIR` pointing at it.

## Module API — validated against this source

Checked against `linux-3.18/` so it compiles against the vendor tree:

- `int kernel_read(struct file *, loff_t, char *, unsigned long)` — matches the read loop.
- `filp_open` / `filp_close`, `file_inode`, `i_size_read` — as used.
- `void soft_restart(unsigned long)` — present, resolved via `kallsyms_lookup_name`
  (not exported, but kallsyms finds it). `__soft_restart` does
  `setup_mm_for_reboot(); flush_cache_all(); cpu_proc_fin(); cpu_reset(phys)` — the
  primary route the module relies on.
- `disable_nonboot_cpus` / `cpu_down`, `set_cpus_allowed_ptr` — present.

Note: `flush_cache_all` and `cpu_reset` are **macros / asm**, not kallsyms symbols,
so the module's secondary `cpu_reset` fallback cannot resolve on this kernel. It is
not needed: `soft_restart` is present and is the route. The live preflight confirmed
`soft_restart`, `setup_mm_for_reboot`, `kallsyms_lookup_name`, `disable_nonboot_cpus`
and `cpu_down` are all in `/proc/kallsyms`.

## Before loading on the TV

Run `preflight.sh` (go/no-go, read-only). Note memory: the TV idles at ~18 MB free,
but `sync; echo 3 > /proc/sys/vm/drop_caches` frees ~300 MB and yields order-10
(4 MB) blocks, so the module's `alloc_pages(order=10)` succeeds **after** dropping
caches. Do that drop before `insmod … arm=1`. Then `arm=0` dry run first.
