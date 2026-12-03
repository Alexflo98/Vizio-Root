#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare the Panasonic Linux 3.18.25 source tree for the MG186 zero-base
interactive owner kernel build (offline / CI).

Applies the proven Nov 28 zero-base + 4 MiB staging + entry-trace + bootlog +
runtime OWNDCFG1 decompressor changes with strict anchor checks.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys


def run_patch(tree: Path, patch_file: Path):
    cmd = ["patch", "-p1", "--forward", "--batch", "-i", str(patch_file)]
    res = subprocess.run(cmd, cwd=tree, text=True, capture_output=True)
    if res.returncode != 0:
        sys.stderr.write(f"PATCH FAILED: {patch_file}\n{res.stdout}\n{res.stderr}\n")
        raise SystemExit(1)
    print(f"Applied {patch_file.name}")


def replace_once(path: Path, old: str, new: str, label: str):
    text = path.read_text()
    count = text.count(old)
    if count != 1:
        raise RuntimeError(f"{path}: expected 1 occurrence for {label}, found {count}")
    path.write_text(text.replace(old, new, 1))
    print(f"Patched {path.name}: {label}")


def patch_init_main_for_bootlog(tree: Path):
    main_c = tree / "init/main.c"
    text = main_c.read_text()
    if "owner_bootlog_init" not in text:
        replace_once(
            main_c,
            "asmlinkage __visible void __init start_kernel(void)",
            "extern void owner_bootlog_init(void);\nasmlinkage __visible void __init start_kernel(void)",
            "declare owner_bootlog_init",
        )
        replace_once(
            main_c,
            "\tsetup_arch(&command_line);\n\tmm_init_cpumask(&init_mm);",
            "\tsetup_arch(&command_line);\n\towner_bootlog_init();\n\tmm_init_cpumask(&init_mm);",
            "call owner_bootlog_init after setup_arch",
        )


def patch_decompressor_runtime(tree: Path, repo: Path):
    comp = tree / "arch/arm/boot/compressed"
    kb = repo / "tools/owner-handoff/kernel-build"

    shutil.copy2(kb / "owner_decompress_trace_runtime.h", comp / "owner_decompress_trace.h")
    shutil.copy2(kb / "owner_decompress_log_runtime.h", comp / "owner_decompress_log_runtime.h")

    head_s = comp / "head.S"
    replace_once(
        head_s,
        "\t.arch\tarmv7-a\n",
        '\t.arch\tarmv7-a\n#include "owner_decompress_trace.h"\n',
        "include runtime decompressor trace header",
    )
    replace_once(
        head_s,
        "\t\tbl\tdecompress_kernel\n\t\tbl\tcache_clean_flush\n\t\tbl\tcache_off\n",
        "\t\tbl\tdecompress_kernel\n"
        "\t\towner_decomp_stage 20\n"
        "\t\tbl\tcache_clean_flush\n"
        "\t\towner_decomp_stage 21\n"
        "\t\tbl\tcache_off\n"
        "\t\towner_decomp_stage 22\n",
        "trace decompress_kernel exit",
    )
    replace_once(
        head_s,
        "\t\tmcr\tp15, 0, r0, c1, c0\t@ turn MMU and cache off\n"
        "\t\tmov\tr12, lr\n"
        "\t\tbl\t__armv7_mmu_cache_flush\n",
        "\t\tmcr\tp15, 0, r0, c1, c0\t@ turn MMU and cache off\n"
        "\t\towner_decomp_stage 25\n"
        "\t\tmov\tr12, lr\n"
        "\t\tbl\t__armv7_mmu_cache_flush\n"
        "\t\towner_decomp_stage 26\n",
        "trace cache_off flush",
    )

    cfg_block = (
        "\t\t.align 4\n"
        "\t\t.globl owner_decomp_cfg\n"
        "owner_decomp_cfg:\n"
        '\t\t.ascii "OWNDCFG1"\n'
        "\t\t.word 0\t\t\t@ +8:  log_phys (patched per boot)\n"
        "\t\t.word 0\t\t\t@ +12: flags\n"
        "\t\t.word 0\t\t\t@ +16: expected_image_size\n"
        "\t\t.word 0\t\t\t@ +20: expected_image_fnv\n"
        "\t\t.word 0\t\t\t@ +24: reserved\n"
        "\t\t.word 0\t\t\t@ +28: reserved\n"
        "\n"
        "\t\t.globl owner_decomp_log_phys_get\n"
        "owner_decomp_log_phys_get:\n"
        "\t\tadr\tr0, owner_decomp_cfg\n"
        "\t\tldr\tr0, [r0, #8]\n"
        "\t\tmov\tpc, lr\n\n"
        "__enter_kernel:\n"
        "\t\towner_decomp_stage 23\n"
        "\t\towner_decomp_load_phys r3\n"
        "\t\tmovw\tr12, #0x4e52\n"
        "\t\tmovt\tr12, #0x4f57\n"
    )
    replace_once(head_s, "__enter_kernel:\n", cfg_block, "embed OWNDCFG1 and pass r3/r12")

    misc_c = comp / "misc.c"
    text = misc_c.read_text()
    # Replace the actual putstr() function definition (not its forward declaration).
    marker = "static void putstr(const char *ptr)\n{"
    idx = text.find(marker)
    if idx < 0:
        raise RuntimeError(f"{misc_c}: could not find `{marker}`")
    brace_start = text.find("{", idx)
    depth = 0
    end_idx = -1
    for i in range(brace_start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                end_idx = i + 1
                break
    if end_idx < 0:
        raise RuntimeError(f"{misc_c}: unmatched brace in putstr()")
    text = text[:idx] + '#include "owner_decompress_log_runtime.h"\n' + text[end_idx:]

    # Hook decompress_kernel entry, output MVA flush, and completion marker.
    dk_anchor = 'putstr("Uncompressing Linux...");'
    if text.count(dk_anchor) != 1:
        raise RuntimeError(f"{misc_c}: expected 1 `{dk_anchor}`, found {text.count(dk_anchor)}")
    text = text.replace(dk_anchor, "owner_decomp_init();\n\t" + dk_anchor, 1)

    done_anchor = 'putstr(" done, booting the kernel.\\n");'
    if text.count(done_anchor) != 1:
        raise RuntimeError(f"{misc_c}: expected 1 `{done_anchor}`, found {text.count(done_anchor)}")
    text = text.replace(
        done_anchor,
        "owner_decomp_commit_output(output_start, 16UL * 1024UL * 1024UL);\n\t"
        + done_anchor
        + "\n\towner_decomp_done();",
        1,
    )
    misc_c.write_text(text)
    print(f"Patched {misc_c.name}: runtime OWNDCFG1 logger + MVA output commit")


def main():
    p = argparse.ArgumentParser(description="Patch Panasonic Linux 3.18 tree for MG186 owner interactive kernel")
    p.add_argument("--kernel-tree", required=True, type=Path)
    p.add_argument("--repo-root", required=True, type=Path)
    args = p.parse_args()

    tree = args.kernel_tree.resolve()
    repo = args.repo_root.resolve()
    kb = repo / "tools/owner-handoff/kernel-build"
    patches = repo / "patches"

    # 1. Kbuild GNU Make 4.3 escaping fix.
    run_patch(tree, patches / "linux-3.18-kbuild-make43.patch")

    # 2. Early RAM bootlog + ARM entry tracing.
    shutil.copy2(kb / "owner_bootlog.c", tree / "arch/arm/kernel/owner_bootlog.c")
    shutil.copy2(kb / "owner_early_trace.h", tree / "arch/arm/kernel/owner_early_trace.h")
    arm_mk = tree / "arch/arm/kernel/Makefile"
    if "owner_bootlog.o" not in arm_mk.read_text():
        arm_mk.write_text(arm_mk.read_text() + "\nobj-y += owner_bootlog.o\n")
        print("Updated arch/arm/kernel/Makefile: added owner_bootlog.o")

    patch_init_main_for_bootlog(tree)
    run_patch(tree, kb / "kernel-entry-trace.patch")

    # 3. 4 MiB decompressor staging map + zero-base relocated text layout.
    run_patch(tree, kb / "decompress-staging-4mb.patch")
    run_patch(tree, patches / "linux-3.18-mg186-zero-base-relocated-text.patch")

    # 4. Runtime OWNDCFG1 decompressor logging & r3/r12 handoff.
    patch_decompressor_runtime(tree, repo)

    # 5. Disable broken vendor mmc_common unconditionally (zero flash/eMMC access!).
    drv_mk = tree / "drivers/Makefile"
    txt = drv_mk.read_text()
    lines = []
    for line in txt.splitlines(keepends=True):
        if "mmc_common/" in line and not line.lstrip().startswith("#"):
            lines.append("# " + line)
        else:
            lines.append(line)
    drv_mk.write_text("".join(lines))
    print("Disabled drivers/mmc_common in drivers/Makefile (zero eMMC access)")


if __name__ == "__main__":
    main()
