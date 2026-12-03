# USB profile diagnostic snapshot

`owner_usb_profile_check.ko` makes one preparation-only observation of the stock
`mtk_hcd` module. It acquires a real reference, checks the retained module profile,
checks the static kernel mapping metadata, releases the reference, then publishes
a receipt. It neither calls the stock USB driver nor reads USB registers. The
workspace lives in static storage, rather than a large kernel-stack allocation.

This source and recipe are for the reviewed MG186 ARM32 stock kernel. The exact
reviewed package passed a temporary read-only run on the tested TV on November
30, 2026; see the [live result](../../docs/mg186-usb-profile-diagnostic.md).
The diagnostic and uploaded file were removed, the boot/CPU/reference state and
captured kernel-log tail (last 80 lines) were unchanged, and no binding remained. Loading the module
successfully still does **not** mean the checks passed: check failures deliberately
leave it loaded so the receipt can be collected.

## Offline build and package

Use a fresh private build directory and an isolated, already prepared copy of the
reviewed stock Linux 3.18 build tree, configuration, generated headers and symbol
versions. Preserve the original tree and frozen evidence. Use the reviewed GCC
4.8.5 ARM toolchain; a module built for the owner kernel is not interchangeable.

The private generated include is selected vendor data. Keep it and the resulting
module private. The generator requires these exact input SHA256 values:

| Input | SHA256 |
| --- | --- |
| Archived candidate `mtk-hcd.ko` | `269ce90cdcaa276d7faa9837cdacc44550e73c5af4ca8ab2887916220138df0d` |
| Archived stock kallsyms | `39d4a7711bf635e874ece81a08947e986f126afea898f3b10436dfd7dc2fd3ec` |
| Frozen profile plan | `b9030abd66725bbcf81b79efcbd2a30c5b0510175f480d1fdbf1fbfa412e1d25` |

Set the following paths on the offline build machine. All paths must be absolute;
`DIAG_BUILD` must not already exist. These commands only prepare local files:

```sh
DIAG_REPO=/absolute/path/to/Vizio-Root
DIAG_BUILD=/absolute/path/to/new-private-diagnostic-build
DIAG_STOCK_BUILD=/absolute/path/to/isolated-prepared-stock-kernel
DIAG_CROSS=/absolute/path/to/gcc-4.8.5/bin/arm-linux-gnueabi-
DIAG_CANDIDATE=/absolute/path/to/pinned/mtk-hcd.ko
DIAG_KALLSYMS=/absolute/path/to/pinned/factory-kernel.kallsyms

mkdir "$DIAG_BUILD"
cp "$DIAG_REPO/tools/owner-handoff/owner_usb_profile_diag.c" \
   "$DIAG_REPO/tools/owner-handoff/usb_module_profile_linux.c" \
   "$DIAG_REPO/tools/owner-handoff/usb_module_profile_linux.h" \
   "$DIAG_REPO/tools/owner-handoff/usb_static_mapping_linux.c" \
   "$DIAG_REPO/tools/owner-handoff/usb_static_mapping_linux.h" \
   "$DIAG_REPO/tools/owner-handoff/usb_module_profile_data.h" "$DIAG_BUILD/"
python3 -B "$DIAG_REPO/tools/owner-handoff/generate_usb_module_profile.py" \
   "$DIAG_CANDIDATE" "$DIAG_KALLSYMS" \
   "$DIAG_BUILD/usb_module_profile_data.inc"
```

If the exact private research plan is available, the generator additionally
accepts `--plan /absolute/path/to/profile.json`; it is optional and is not
shipped in a clone.

Create this `Makefile` in that new build directory:

```make
obj-m := owner_usb_profile_check.o
owner_usb_profile_check-y := owner_usb_profile_diag.o usb_module_profile_linux.o usb_static_mapping_linux.o
ccflags-y += -mlong-calls -Werror -Wframe-larger-than=1024
ccflags-y += -DOWNER_USB_MODULE_PROFILE_DATA=\"usb_module_profile_data.inc\"
```

Build the composite module locally:

```sh
make -C "$DIAG_STOCK_BUILD" M="$DIAG_BUILD" ARCH=arm \
    CROSS_COMPILE="$DIAG_CROSS" modules
```

Stop on any failed preparation or build command. Keep the compiler version,
command/output log, source/header/include hashes, complete final `.ko` hash,
vermagic, undefined imports and compiled ABI checks with the private package.
The generated include must have SHA256
`f0ebbaf2262890a1cb5bb457ac077455bd872e94cc60046f7662677c3e424099`.
Bind the actual ARM validation result to that package's exact source/object
hashes; a source review or a successful build is not a TV result. This recipe
contains no transfer or automatic deployment step.

## Single observation procedure

The completed run does not make another attempt automatic. For a later agreed
observation, use the exact reviewed package for the matching stock TV, from a root shell.
Confirm `/sys/module/owner_usb_profile_check` is absent before starting; an old
loaded diagnostic has an old receipt. The expected user-visible action is a
brief diagnostic while stock TV operation continues. This module requests no
display change, sound, USB reconfiguration, reboot or kernel handoff.

After the reviewed `.ko` has been placed at `/tmp/owner_usb_profile_check.ko`,
choose a fresh run identity and perform **one** load:

```sh
DIAG_RUN="$(cat /proc/sys/kernel/random/uuid | tr -d '-')"
insmod /tmp/owner_usb_profile_check.ko arm=1 \
    profile=mg186-usb-profile-diag-v1 run="$DIAG_RUN"
```

Wait for `insmod` to return successfully before reading the receipt. If it fails,
record its error and stop this attempt; parameter parsing or module loading may
have failed before the diagnostic ran, leaving no receipt. Do not infer a result
from a previous module instance or automatically retry.

Read and save this file verbatim, together with the expected run identity and
the reviewed `.ko` hash:

```sh
cat /sys/module/owner_usb_profile_check/parameters/receipt
```

A successful diagnostic has this single-line shape (the actual run replaces the
placeholder):

```text
format=MG186-USB-PROFILE-DIAG-1 profile=mg186-usb-profile-diag-v1 run=<32-lowercase-hex> status=PASS stage=complete errno=0 reference=released snapshot=1 binding_retained=0 mmio=none
```

Require the exact format/profile, the requested run, `status=PASS`,
`stage=complete`, `errno=0` and `reference=released`. Every other receipt is
unsuccessful. In particular, `status=FAIL` remains a failure even though `insmod`
returned success. The root-readable parameter has no runtime write permission.
Any load-time `receipt=` value is replaced unconditionally by init.

| Failure stage | Meaning |
| --- | --- |
| `admission` | `arm` was not exactly 1 (`-EPERM`), or profile/run was invalid (`-EINVAL`). An invalid run is printed as `invalid`, never echoed. No target lookup occurred. |
| `pin` | The stock service/profile gate, module lookup, completed-init check or reference acquisition failed. No target reference was transferred. |
| `profile` | A real reference was held, but selected retained module metadata, bytes, relocations or anchors did not match. The reference was released. |
| `mapping` | The module profile matched, but the stock static mapping metadata check failed. The reference was released. |

The receipt retains the exact checker errno. `NOT_RUN`, a missing receipt, a
truncated line or a wrong run identity is not a pass. There is no retry entry
point in a loaded instance. Malformed or overlong kernel parameters can be
rejected by the kernel before init and therefore have no diagnostic receipt.

After saving the receipt, remove this diagnostic for either PASS or FAIL:

```sh
rmmod owner_usb_profile_check
```

Confirm its sysfs directory disappears. Unload only this diagnostic module; the
stock `mtk_hcd` module stays loaded. The diagnostic has already released its
target reference on every successful-pin path, and its exit routine has no
target mapping, timer, work item or driver operation to undo. Preserve an unload
error rather than forcing removal or restarting the attempt.

## Meaning of the result

PASS is a snapshot after releasing the module reference. It covers the selected
retained compatibility profile and the reviewed static mapping metadata. The
expected MAC aperture is `0xf0050000` with length `0x4000`; that expectation is
not a new observation of the current device tree. The receipt deliberately
publishes no private kernel addresses and retains no binding or ownership.

This check does not authenticate every module byte, verify discarded init code,
validate current OF resources or hardware page tables, bind controller/HCD
lifetimes, establish complete controller inventory, stop DMA, prove register
access safe, or approve a handoff/audio trial. The mapping observer relies on
ordinary initialized stock metadata; code matching and safe reads do not bound
corrupt-list traversal or bus stalls. There is no hard wall-clock completion or
recovery guarantee supplied by this diagnostic.
