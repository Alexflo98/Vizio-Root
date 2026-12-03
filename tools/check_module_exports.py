"""Compare an offline MG186 vmlinux and an extracted directory of factory modules."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import subprocess


def read_symbols(path, elf_type, nm):
    with path.open("rb") as stream:
        header = stream.read(20)
    if (len(header) != 20 or header[:6] != b"\x7fELF\x01\x01"
            or int.from_bytes(header[16:18], "little") != elf_type
            or int.from_bytes(header[18:20], "little") != 40):
        raise ValueError(f"Unexpected ELF type or architecture for {path}")
    result = subprocess.run([nm, "-P", str(path.resolve())], capture_output=True, text=True)
    if result.returncode or not result.stdout.strip():
        raise ValueError(f"Cannot read symbols from {path}: {result.stderr.strip()}")
    imports, exports = set(), set()
    for row in result.stdout.splitlines():
        name, kind, *_ = row.split()
        if kind == "U":
            imports.add(name)
        if kind in {"R", "r", "D", "d"} and name.startswith("__ksymtab_"):
            exports.add(name[len("__ksymtab_"):])
    return imports, exports


def compare(kernel, module_root, nm):
    _, kernel_exports = read_symbols(kernel, 2, nm)
    if not kernel_exports:
        raise ValueError("No Linux kernel export records found in vmlinux")
    imports_by_module = {}
    providers = defaultdict(set)
    for path in sorted(module_root.rglob("*.ko")):
        if path.name.startswith("._"):  # macOS metadata sidecar
            continue
        module = path.relative_to(module_root).as_posix()
        imports, exports = read_symbols(path, 1, nm)
        imports_by_module[module] = imports
        for symbol in exports:
            providers[symbol].add(module)
    if not imports_by_module:
        raise ValueError(f"No .ko modules found under {module_root}")

    results = {}
    for module, imports in imports_by_module.items():
        missing = []
        sole_peers = Counter()
        multiple_peers = 0
        for symbol in sorted(imports - kernel_exports):
            peers = providers.get(symbol, set()) - {module}
            if not peers:
                missing.append(symbol)
            elif len(peers) == 1:
                sole_peers.update(peers)
            else:
                multiple_peers += 1
        results[module] = {
            "required_imports": len(imports),
            "matched_in_kernel": len(imports & kernel_exports),
            "matched_in_one_peer": dict(sole_peers),
            "matched_in_multiple_peers": multiple_peers,
            "missing": missing,
        }
    return {"kernel_export_count": len(kernel_exports), "modules": results}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vmlinux", type=Path, help="unstripped ARM32 kernel ELF")
    parser.add_argument("module_root", type=Path, help="directory containing extracted .ko files")
    parser.add_argument("--nm", default="nm", help="path to an ARM ELF-capable GNU or LLVM nm")
    args = parser.parse_args()
    try:
        result = compare(args.vmlinux, args.module_root, args.nm)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(json.dumps(result, indent=2, sort_keys=True))
